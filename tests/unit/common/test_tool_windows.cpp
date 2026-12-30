#include <QDir>
#include <QFont>
#include <QSqlDatabase>
#include <QSqlError>
#include <QTemporaryDir>

#include <memory>

#include "ToolWindowTestHost.hpp"
#include "models/Bands.hpp"
#include "models/CabrilloLog.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "models/FoxLog.hpp"
#include "widgets/CabrilloLogWindow.hpp"
#include "widgets/FoxLogWindow.hpp"
#include "widgets/colorhighlighting.h"
#include "widgets/itoneAndicw.h"
#include "widgets/messageaveraging.h"
#include "widgets/qsymonitor.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () {return 0;}

class TestToolWindows final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void geometry_data ()
  {
    QTest::addColumn<QString> ("key");
    QTest::newRow ("fox-log") << QString {"Fox Log Window/window/geometry"};
    QTest::newRow ("cabrillo-log") << QString {"Cabrillo Log Window/window/geometry"};
    QTest::newRow ("message-averaging") << QString {"MessageAveraging/window/geometry"};
    QTest::newRow ("qsy-monitor") << QString {"QSYMonitor/geometry"};
    QTest::newRow ("colors") << QString {"ColorScheme/window/geometry"};
  }

  void geometry ()
  {
    QFETCH (QString, key);
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    auto const name = QByteArray {QTest::currentDataTag ()};
    if (name == "message-averaging")
      {
        ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
          return std::make_unique<MessageAveraging> (&settings, QFont {}, parent);
        });
      }
    else if (name == "qsy-monitor")
      {
        ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
          return std::make_unique<QSYMonitor> (&settings, QFont {}, QSYMonitor::RegionProvider {}, parent);
        }, true, Qt::Window, {"QSYMonitor/window/pos"});
      }
    else if (name == "colors")
      {
        DecodeHighlightingModel highlights;
        ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
          return std::make_unique<ColorHighlighting> (&settings, highlights, parent);
        }, true, Qt::Dialog);
      }
    else
      {
        auto db = QSqlDatabase::addDatabase ("QSQLITE");
        db.setDatabaseName (":memory:");
        QVERIFY2 (db.open (), qPrintable (db.lastError ().text ()));
        {
          Bands bands;
          QDir const writeable_dir {dir.path ()};
          if (name == "fox-log")
            {
              FoxLog log {[] {
                return FoxLog::StationIdentity {QStringLiteral ("K1ABC"), QStringLiteral ("FN42"), QString {}};
              }};
              ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
                return std::make_unique<FoxLogWindow> (&settings, QFont {}, &bands, writeable_dir, &log, parent);
              });
            }
          else
            {
              CabrilloLog log {&bands, [] { return QStringLiteral ("K1ABC"); }};
              ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
                return std::make_unique<CabrilloLogWindow> (&settings, QFont {}, log.model (), parent);
              });
            }
        }
        auto const connection = db.connectionName ();
        db = {};
        QSqlDatabase::removeDatabase (connection);
      }
  }
};

QTEST_MAIN (TestToolWindows)
#include "test_tool_windows.moc"
