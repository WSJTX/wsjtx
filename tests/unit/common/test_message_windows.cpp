#include <QtTest>
#include <QPlainTextEdit>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextBrowser>

#include "ToolWindowTestHost.hpp"
#include "widgets/HelpTextWindow.hpp"
#include "widgets/itoneAndicw.h"
#include "widgets/messageaveraging.h"
#include "widgets/qsymonitor.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () { return 0; }

class TestMessageWindows final : public QObject
{
  Q_OBJECT

private slots:
  void read_only_messages ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    ToolWindowTestHost host;
    MessageAveraging averaging {&settings, QFont {}, &host};
    QSYMonitor monitor {&settings, QFont {}, QSYMonitor::RegionProvider {}, &host};
    auto * messages = averaging.findChild<QPlainTextEdit *> ();
    auto * announcements = monitor.findChild<QTextBrowser *> ();
    QVERIFY (messages && announcements);
    averaging.displayAvg ("K1ABC");
    announcements->setPlainText ("W1AW");
    host.activate ();
    host.checkTabOrder ({"Averaged messages", "QSY announcements", "Clear"});
    messages->setFocus ();
    QTest::keyClick (messages, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE (messages->textCursor ().selectedText (), QString {"K"});
    QTest::keyClick (messages, Qt::Key_Delete);
    QCOMPARE (messages->toPlainText (), QString {"K1ABC"});
    announcements->setFocus ();
    QVERIFY (announcements->hasFocus ());
    QTest::keyClick (announcements, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE (announcements->textCursor ().selectedText (), QString {"W"});
    QTest::keyClick (announcements, Qt::Key_Delete);
    QCOMPARE (announcements->toPlainText (), QString {"W1AW"});
    QTest::keyClick (announcements, Qt::Key_Tab);
    QTest::keyClick (host.focusWidget (), Qt::Key_Space);
    QVERIFY (announcements->toPlainText ().isEmpty ());
  }

  void select_help_text ()
  {
    HelpTextWindow help {"Keyboard Shortcuts", "F11"};
    help.setAttribute (Qt::WA_DontShowOnScreen);
    help.show ();
    help.setFocus ();
    QTest::keyClick (&help, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE (help.selectedText (), QString {"F"});
  }

  void qsyMonitorRestoresLegacyPosition ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("settings.ini");
    auto const workArea = QGuiApplication::primaryScreen ()->availableGeometry ();
    auto desktop = workArea;
    for (auto const * screen : QGuiApplication::screens ())
      desktop = desktop.united (screen->availableGeometry ());
    {
      QSettings settings {file, QSettings::IniFormat};
      settings.setValue ("QSYMonitor/window/pos", desktop.bottomRight () + QPoint {1000, 1000});
      settings.sync ();
      QCOMPARE (settings.status (), QSettings::NoError);
    }

    QSettings settings {file, QSettings::IniFormat};
    QSYMonitor window {&settings, QFont {}};
    QVERIFY (workArea.contains (window.frameGeometry ().topLeft ()));
    QVERIFY (workArea.intersects (window.geometry ()));
  }
};

QTEST_MAIN (TestMessageWindows)
#include "test_message_windows.moc"
