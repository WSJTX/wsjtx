#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "MultiSettings.hpp"

class TestMultiSettingsPermissions final
  : public QObject
{
  Q_OBJECT

private slots:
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
