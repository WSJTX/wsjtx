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
  void checkGraph (QString const& group, QString const& firstControl)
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
    button->setFocus ();
    QTest::keyClick (button, Qt::Key_Tab);
    auto * first = window.template findChild<QWidget *> (firstControl);
    QVERIFY (first);
    QCOMPARE (window.focusWidget (), first);
    QTest::keyClick (first, Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE (window.focusWidget (), button);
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
  void keyboardNavigation ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    ToolWindowTestHost fastHost;
    FastGraph fast {&settings, &fastHost};
    fastHost.checkTabOrder ({"Waterfall gain", "Waterfall zero", "Spectrum zero", "Auto Level"});

    ToolWindowTestHost echoHost;
    EchoGraph echo {&settings, &echoHost};
    echoHost.checkTabOrder ({"Bins per pixel", "Echo spectrum gain", "Echo spectrum zero",
                             "Baseline", "Echo spectrum smoothing", "Colors"});
  }

  void fastGraph () {checkGraph<FastGraph> ("FastGraph", "gainSlider");}
  void echoGraph () {checkGraph<EchoGraph> ("EchoGraph", "binsPerPixelSpinBox");}

  void echoControlsAtMinimumWidth ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    EchoGraph window {&settings};
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    window.resize (window.minimumWidth (), window.height ());

    for (auto name : {"binsPerPixelSpinBox", "smoothSpinBox", "pbColors"})
      {
        auto control = window.findChild<QWidget *> (name);
        QVERIFY (control);
        QVERIFY2 (control->width () >= control->sizeHint ().width (), name);
      }
  }
};

QTEST_MAIN (TestGraphWindows)
#include "test_graph_windows.moc"
