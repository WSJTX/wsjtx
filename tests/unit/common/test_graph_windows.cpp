// SPDX-License-Identifier: GPL-3.0-or-later

#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include "ToolWindowTestHost.hpp"
#include "widgets/echograph.h"
#include "widgets/fastgraph.h"
#include "widgets/fastplot.h"

float fast_green[703] {};
float fast_green2[703] {};
float fast_s[44992] {};
float fast_s2[44992] {};
int fast_jh {};
int fast_jh2 {};
QVector<QColor> g_ColorTbl;

class TestGraphWindows final : public QObject
{
  Q_OBJECT

  template<typename Graph>
  void checkGraph (QString const& group)
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    auto const key = group + "/geometry";
    Graph window {&settings};
    QVERIFY (window.isWindow ());
    QCOMPARE (window.windowType (), Qt::Window);
    QVERIFY (window.windowFlags ().testFlag (Qt::WindowCloseButtonHint));
    QVERIFY (window.windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));
    QVERIFY (!window.windowFlags ().testFlag (Qt::WindowMaximizeButtonHint));
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    window.move (QGuiApplication::primaryScreen ()->availableGeometry ().topLeft () + QPoint {35, 48});
    auto button = window.template findChild<QPushButton *> ();
    QVERIFY (button);
    QVERIFY (!button->autoDefault ());
    QVERIFY (!settings.contains (key));
    QTest::keyClick (&window, Qt::Key_Escape);
    QVERIFY (!window.isVisible ());
    QVERIFY (settings.contains (group + "/PlotGain"));
    auto const saved = settings.value (key).toByteArray ();
    QWidget expected;
    QVERIFY (expected.restoreGeometry (saved));
    Graph restored {&settings};
    QCOMPARE (restored.geometry (), expected.geometry ());

    {
      ToolWindowTestHost host;
      Graph embedded {&settings, &host};
      host.checkChild (embedded);
      embedded.saveSettings ();
    }
    QCOMPARE (settings.value (key).toByteArray (), saved);
  }

private slots:
  void fastGraph () {checkGraph<FastGraph> ("FastGraph");}
  void echoGraph () {checkGraph<EchoGraph> ("EchoGraph");}
};

QTEST_MAIN (TestGraphWindows)
#include "test_graph_windows.moc"
