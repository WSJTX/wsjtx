// SPDX-License-Identifier: GPL-3.0-or-later

#include <QImage>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>

#include "ToolWindowTestHost.hpp"
#include "widgets/echograph.h"
#include "widgets/echoplot.h"
#include "widgets/fastgraph.h"
#include "widgets/fastplot.h"

float fast_green[703] {};
float fast_green2[703] {};
float fast_s[44992] {};
float fast_s2[44992] {};
int fast_jh {};
int fast_jh2 {};
QVector<QColor> g_ColorTbl;

namespace
{
  QImage renderAtDeviceDpr (QWidget& widget)
  {
    qreal const dpr = std::max<qreal> (1.0, widget.devicePixelRatioF ());
    QImage image (static_cast<int> (std::ceil (widget.width () * dpr)),
                  static_cast<int> (std::ceil (widget.height () * dpr)),
                  QImage::Format_RGB32);
    image.setDevicePixelRatio (dpr);
    image.fill (Qt::black);
    widget.render (&image, {}, {}, QWidget::DrawWindowBackground);
    return image;
  }

  int countSubLogicalPixelBlocks (QImage const& image, QRect logicalRect)
  {
    qreal const dpr = image.devicePixelRatio ();
    if (dpr < 2.0) return 0;
    int const scale = static_cast<int> (std::floor (dpr));
    int distinct = 0;
    for (int ly = logicalRect.top (); ly <= logicalRect.bottom (); ++ly) {
      for (int lx = logicalRect.left (); lx <= logicalRect.right (); ++lx) {
        int const px = lx * scale;
        int const py = ly * scale;
        if (px + 1 >= image.width () || py + 1 >= image.height ()) continue;
        auto const c00 = image.pixel (px, py);
        if (image.pixel (px + 1, py) != c00
            || image.pixel (px, py + 1) != c00
            || image.pixel (px + 1, py + 1) != c00) {
          ++distinct;
        }
      }
    }
    return distinct;
  }
}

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

  void echoScaleFollowsTheme ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    EchoGraph echo {&settings};
    auto * echoPlot = echo.findChild<EPlotter *> ("echoPlot");
    QVERIFY (echoPlot);
    echo.setAttribute (Qt::WA_DontShowOnScreen);
    echo.show ();
    QCoreApplication::processEvents ();

    echo.setPlotAppearance (Theme::Id::Light);
    QCOMPARE (renderAtDeviceDpr (*echoPlot).pixelColor (4, 4), QColor {Qt::white});

    echo.setPlotAppearance (Theme::Id::Dark);
    QCOMPARE (renderAtDeviceDpr (*echoPlot).pixelColor (4, 4), QColor {Qt::black});

    echo.setPlotAppearance (Theme::Id::ColorblindSafe);
    QCOMPARE (renderAtDeviceDpr (*echoPlot).pixelColor (4, 4), QColor {Qt::black});

    echo.setPlotAppearance (Theme::Id::NightRed);
    auto const echoNight = renderAtDeviceDpr (*echoPlot);
    for (int y = 0; y < echoNight.height (); ++y) {
      for (int x = 0; x < echoNight.width (); ++x) {
        auto const pixel = echoNight.pixel (x, y);
        QVERIFY2 (!qGreen (pixel) && !qBlue (pixel),
                  qPrintable (QString {"Unexpected Echo NightRed %1 at (%2, %3)"}
                    .arg (QColor::fromRgb (pixel).name ()).arg (x).arg (y)));
      }
    }
  }

  void echoScaleAtDisplayResolution ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};

    EchoGraph echo {&settings};
    auto * echoPlot = echo.findChild<EPlotter *> ("echoPlot");
    QVERIFY (echoPlot);
    echo.setAttribute (Qt::WA_DontShowOnScreen);
    echo.resize (640, 320);
    echo.show ();
    QCoreApplication::processEvents ();

    QCOMPARE (echoPlot->plotWidth (), echoPlot->width ());

    auto const echoImg = renderAtDeviceDpr (*echoPlot);

    if (echoImg.devicePixelRatio () >= 2.0) {
      int const echoSubPixels = countSubLogicalPixelBlocks (echoImg, QRect {0, 0, echoPlot->width () - 1, 29});
      QVERIFY2 (echoSubPixels > 50, qPrintable (QString {"Echo scale lacked 2x detail: %1"}.arg (echoSubPixels)));
    }
  }
};

QTEST_MAIN (TestGraphWindows)
#include "test_graph_windows.moc"
