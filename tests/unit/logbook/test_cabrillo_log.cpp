#include "wsjtx_config.h"

#include <QtTest>
#include <QDateTime>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QTemporaryDir>
#include <QTextStream>
#include <memory>

#include "DataDirectories.hpp"
#include "logbook/AD1CCty.hpp"
#include "models/Bands.hpp"
#include "models/CabrilloLog.hpp"
#include "models/FoxLog.hpp"

class TestCabrilloLog final : public QObject
{
  Q_OBJECT

  QTemporaryDir data_dir_;
  DataDirectories data_directories_;
  Bands bands_;
  QSqlDatabase database_;
  std::unique_ptr<AD1CCty> countries_;
  std::unique_ptr<CabrilloLog> log_;

private Q_SLOTS:
  void initTestCase ();
  void init ();
  void cleanup ();
  void counts_dxcc_entities_per_band ();
  void exports_cabrillo_and_fox_logs_with_station_identity ();
};

void TestCabrilloLog::initTestCase ()
{
  QVERIFY (data_dir_.isValid ());
  data_directories_ = {QDir {data_dir_.path ()}, QDir {data_dir_.path ()}};
  QFile cty_file {data_dir_.filePath ("cty.dat")};
  QVERIFY (cty_file.open (QIODevice::WriteOnly | QIODevice::Text));
  QByteArray const contents {
    "Scotland:14:27:EU:56:4:0:GM\nGM,=G0FBJ;\n"
    "Shetland Islands:14:27:EU:60:1:0:*GM/s\n=G0FBJ;\n"
    "WAE-only Entity:15:28:EU:42:-21:-1:*Z6\nZ6;\n"};
  QCOMPARE (cty_file.write (contents), static_cast<qint64> (contents.size ()));
}

void TestCabrilloLog::init ()
{
  database_ = QSqlDatabase::addDatabase ("QSQLITE");
  database_.setDatabaseName (":memory:");
  QVERIFY2 (database_.open (), qPrintable (database_.lastError ().text ()));
}

void TestCabrilloLog::cleanup ()
{
  log_.reset ();
  countries_.reset ();
  auto const connection = database_.connectionName ();
  database_.close ();
  database_ = QSqlDatabase {};
  QSqlDatabase::removeDatabase (connection);
}

void TestCabrilloLog::counts_dxcc_entities_per_band ()
{
  countries_.reset (new AD1CCty {data_directories_});
  log_.reset (new CabrilloLog {&bands_, [] { return QStringLiteral ("K1ABC"); }});

  auto const when = QDateTime {QDate {2026, 10, 30}, QTime {12, 0}, Qt::UTC};
  QVERIFY (log_->add_QSO (14074000, "FT8", when, "GM0AAA", "001", "001"));
  QVERIFY (log_->add_QSO (14076000, "FT8", when, "G0FBJ", "002", "002"));
  QVERIFY (log_->add_QSO (7074000, "FT8", when, "G0FBJ", "003", "003"));
  QVERIFY (log_->add_QSO (14074000, "FT8", when, "Z6ABC", "004", "004"));
  QVERIFY (log_->add_QSO (14074000, "FT8", when, "ZZ9ABC", "005", "005"));
  QCOMPARE (log_->n_qso (), 5);

  auto const fallback = countries_->lookup ("Z6ABC");
  QCOMPARE (fallback.identity (AD1CCty::EntityView::DXCC).name, QString {"WAE-only Entity"});
  QVERIFY (fallback.dxcc.primary_prefix.isEmpty ());
  QVERIFY (countries_->lookup ("ZZ9ABC").dxcc.primary_prefix.isEmpty ());

  auto const entities = log_->unique_DXCC_entities (countries_.get ());
  QCOMPARE (entities.size (), 2);
  QVERIFY (entities.contains (CabrilloLog::worked_item {"20m", "GM"}));
  QVERIFY (entities.contains (CabrilloLog::worked_item {"40m", "GM"}));
}

void TestCabrilloLog::exports_cabrillo_and_fox_logs_with_station_identity ()
{
  QString callsign = QStringLiteral ("K1ABC");
  QString grid = QStringLiteral ("FN42");
  QString op_call = QStringLiteral ("W1OP");
  log_.reset (new CabrilloLog {&bands_, [&] { return callsign; }});

  auto const when = QDateTime {QDate {2026, 10, 30}, QTime {12, 34}, Qt::UTC};
  QVERIFY (log_->add_QSO (14074000, "FT8", when, "DL1AA", "599 001", "599 002"));

  // Update the station callsign after construction to verify export queries the provider lazily.
  callsign = QStringLiteral ("K2NEW");
  QString cabrillo_out;
  QTextStream cabrillo_stream {&cabrillo_out};
  log_->export_qsos (cabrillo_stream);
  QCOMPARE (cabrillo_out,
            QStringLiteral ("QSO: 14074 DG 2026-10-30 1234 K2NEW        599 001       DL1AA        599 002      \n"));

  FoxLog fox_log {[&] {
    return FoxLog::StationIdentity {callsign, grid, op_call};
  }};
  QVERIFY (fox_log.add_QSO (when, "DL1AA", "JO31", "-10", "-12", "20m"));
  callsign = QStringLiteral ("K3FOX");
  QString fox_out;
  QTextStream fox_stream {&fox_out};
  fox_log.export_qsos (fox_stream);
  QVERIFY (fox_out.contains ("<station_callsign:5>K3FOX"));
  QVERIFY (fox_out.contains ("<my_gridsquare:4>FN42"));
  QVERIFY (fox_out.contains ("<operator:4>W1OP"));
}

QTEST_GUILESS_MAIN (TestCabrilloLog)
#include "test_cabrillo_log.moc"
