#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "MultiSettings.hpp"
#include "SettingsBackup.hpp"
#include <QSettings>

class TestMultiSettingsPermissions final
  : public QObject
{
  Q_OBJECT

private slots:
  void closingFlushesTheLastValueOnce ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const path = directory.filePath ("settings.ini");
    MultiSettings settings {{}, path};
    settings.settings ()->setValue ("Configuration/MyCall", "K1ABC");
    QCOMPARE (settings.finalize (), MultiSettings::Finalization::Complete);
    QVERIFY (!QFileInfo::exists (path + ".lock"));
    auto const backups = SettingsBackup::backups (path);
    QCOMPARE (backups.size (), 1);
    QVERIFY (SettingsBackup::file_holds_value (backups.first (), "MyCall", "K1ABC"));
    QVERIFY (QFile::remove (backups.first ()));
    QCOMPARE (settings.finalize (), MultiSettings::Finalization::Complete);
    QVERIFY (SettingsBackup::backups (path).isEmpty ());
  }

  void closingReportsBackupFailure ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const path = directory.filePath ("settings.ini");
    MultiSettings settings {{}, path};
    QFile obstacle {SettingsBackup::backup_directory (path)};
    QVERIFY (obstacle.open (QFile::WriteOnly));
    settings.settings ()->setValue ("Configuration/MyCall", "K1ABC");
    QCOMPARE (settings.finalize (), MultiSettings::Finalization::BackupFailed);
    QVERIFY (SettingsBackup::file_holds_value (path, "MyCall", "K1ABC"));
  }

  void settingsFileIsOwnerOnly ()
  {
#ifndef Q_OS_WIN
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const path = directory.filePath ("WSJT-X.ini");

    {
      MultiSettings settings {QString {}, path};
    }

    QFile file {path};
    QVERIFY (file.exists ());
    auto const permissions = file.permissions ();
    QVERIFY (permissions.testFlag (QFileDevice::ReadOwner));
    QVERIFY (permissions.testFlag (QFileDevice::WriteOwner));
    QVERIFY (!permissions.testFlag (QFileDevice::ReadGroup));
    QVERIFY (!permissions.testFlag (QFileDevice::WriteGroup));
    QVERIFY (!permissions.testFlag (QFileDevice::ReadOther));
    QVERIFY (!permissions.testFlag (QFileDevice::WriteOther));
#endif
  }
};

QTEST_MAIN (TestMultiSettingsPermissions)

#include "test_multi_settings_permissions.moc"
