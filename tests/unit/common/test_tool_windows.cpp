#include <QNetworkAccessManager>
#include <QSqlDatabase>
#include <QSqlError>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <memory>

#include "Configuration.hpp"
#include "MetaDataRegistry.hpp"
#include "ToolWindowTestHost.hpp"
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
  void initTestCase ()
  {
    register_types ();
    QStandardPaths::setTestModeEnabled (true);
  }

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
          return std::make_unique<QSYMonitor> (&settings, QFont {}, nullptr, parent);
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
          QNetworkAccessManager network;
          Configuration config {&network, QDir {dir.path ()}, &settings};
          if (name == "fox-log")
            {
              FoxLog log {[&config] {
                return FoxLog::StationIdentity {config.my_callsign (), config.my_grid (), config.opCall ()};
              }};
              ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
                return std::make_unique<FoxLogWindow> (&settings, &config, &log, parent);
              });
            }
          else
            {
              CabrilloLog log {config.bands (), [&config] { return config.my_callsign (); }};
              ToolWindowTestHost::checkGeometry (settings, key, [&] (QWidget * parent) {
                return std::make_unique<CabrilloLogWindow> (&settings, &config, log.model (), parent);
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
