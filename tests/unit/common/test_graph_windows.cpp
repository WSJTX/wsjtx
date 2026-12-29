// SPDX-License-Identifier: GPL-3.0-or-later

#include <QImage>
#include <QMainWindow>
#include <QSlider>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QTemporaryDir>
#include <QtMath>
#include <QtTest>

#include <algorithm>
#include <cmath>

#include "DockManager.h"
#include "DockWidget.h"
#include "FloatingDockContainer.h"
#include "ToolWindowTestHost.hpp"
#include "widgets/DockWorkspace.hpp"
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
  bool hasColor (QImage const& image, QColor const& expected)
  {
    for (int y = 0; y < image.height (); ++y)
      for (int x = 0; x < image.width (); ++x)
        if (image.pixelColor (x, y) == expected) return true;
    return false;
  }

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
    auto const savedGeometry = window.geometry ();
    QTest::keyClick (&window, Qt::Key_Escape);
    QVERIFY (!window.isVisible ());
    QVERIFY (settings.contains (group + "/PlotGain"));
    auto const saved = settings.value (key).toByteArray ();
    QVERIFY (!saved.isEmpty ());
    Graph restored {&settings};
    QCOMPARE (restored.geometry (), savedGeometry);

    {
      ToolWindowTestHost host;
      Graph embedded {&settings, &host};
      host.checkChild (embedded);
      embedded.saveSettings ();
    }
    QCOMPARE (settings.value (key).toByteArray (), saved);
  }

  template<typename Graph>
  void checkWorkspace (QString const& group, ads::DockWidgetArea edge)
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    auto const key = group + "/geometry";
    QWidget legacy;
    legacy.resize (680, 305);
    settings.setValue (key, legacy.saveGeometry ());
    QByteArray floatingGeometry;
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget);
      DockWorkspace workspace {window};
      auto * graph = new Graph {&settings, &window};
      auto * dock = graph->addToWorkspace (workspace);
      QVERIFY (!workspace.restoreLayout (settings));
      QVERIFY (!graph->isWindow ());
      QVERIFY (dock->isClosed ());
      auto * host = dock->floatingDockContainer ();
      QVERIFY (host);
      QCOMPARE (host->size (), legacy.size ());
      DockWorkspace::activate (dock);
      host->resize (100, 100);
      QVERIFY (graph->width () >= graph->minimumSizeHint ().width ());
      QVERIFY (graph->height () >= graph->minimumSizeHint ().height ());
      host->resize (700, 350);
      floatingGeometry = host->saveGeometry ();
      QTest::keyClick (graph, Qt::Key_Escape);
      QVERIFY (dock->isClosed ());
      QCOMPARE (settings.value (key).toByteArray (), floatingGeometry);

      DockWorkspace::activate (dock);
      workspace.manager ()->addDockWidget (edge, dock);
      window.resize (2450, 480);
      window.show ();
      QTRY_VERIFY (graph->isVisible () && graph->window () == &window);
      QTRY_VERIFY (graph->width () > 2048);
      if (auto * plot = graph->template findChild<EPlotter *> ())
        {
          QTRY_COMPARE (plot->plotWidth (), plot->width ());
        }
      QTest::keyClick (graph, Qt::Key_Escape);
      QVERIFY (!dock->isClosed ());
      auto * gain = graph->template findChild<QSlider *> ("gainSlider");
      QVERIFY (gain);
      gain->setValue (7);
      workspace.saveLayout (settings);
      workspace.savePanelSettings ();
      QCOMPARE (settings.value (group + "/PlotGain").toInt (), 7);
      QCOMPARE (settings.value (key).toByteArray (), floatingGeometry);
    }
    QMainWindow window;
    window.setCentralWidget (new QWidget);
    DockWorkspace workspace {window};
    auto * graph = new Graph {&settings, &window};
    auto * dock = graph->addToWorkspace (workspace);
    QVERIFY (workspace.restoreLayout (settings));
    QVERIFY (dock->isClosed ());
    window.show ();
    DockWorkspace::ensureVisible (dock);
    QTRY_COMPARE (graph->window (), &window);
    QVERIFY (graph->isVisible ());
    auto * gain = graph->template findChild<QSlider *> ("gainSlider");
    QVERIFY (gain);
    QCOMPARE (gain->value (), 7);
    workspace.resetLayout ({dock});
    QVERIFY (dock->isFloating ());
    QCOMPARE (settings.value (key).toByteArray (), floatingGeometry);
  }

private slots:
  void upgradeGraphLayout ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    auto addPreviousPanels = [] (DockWorkspace& workspace) {
      auto * wide = workspace.addPanel ({"wideGraphDock", "Wide Graph",
          ads::TopDockWidgetArea | ads::BottomDockWidgetArea, "WideGraph/geometry", {700, 250},
          DockWorkspace::FloatingPlacement::BesideMainWindow, {}, DockWorkspace::EscapePolicy::CloseFloatingPanel},
          new QWidget);
      for (auto name : {"activeStationsDock", "heardByDock", "liveCQViewDock"})
        workspace.addPanel ({name, name, ads::LeftDockWidgetArea | ads::RightDockWidgetArea | ads::BottomDockWidgetArea,
            {}, {320, 240}, DockWorkspace::FloatingPlacement::ScreenCenter, {},
            DockWorkspace::EscapePolicy::CloseFloatingPanel, DockWorkspace::TabGroup::Companions}, new QWidget);
      return wide;
    };
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget);
      DockWorkspace workspace {window};
      auto * wide = addPreviousPanels (workspace);
      workspace.manager ()->addDockWidget (ads::TopDockWidgetArea, wide);
      DockWorkspace::ensureVisible (wide);
      workspace.saveLayout (settings);
    }
    QWidget legacy;
    legacy.resize (677, 311);
    auto const fastGeometry = legacy.saveGeometry ();
    settings.setValue ("FastGraph/geometry", fastGeometry);
    legacy.resize (693, 329);
    settings.setValue ("EchoGraph/geometry", legacy.saveGeometry ());

    QMainWindow window;
    window.setCentralWidget (new QWidget);
    DockWorkspace workspace {window};
    auto * fast = (new FastGraph {&settings, &window})->addToWorkspace (workspace);
    auto * echo = (new EchoGraph {&settings, &window})->addToWorkspace (workspace);
    auto * wide = addPreviousPanels (workspace);
    workspace.restoreLayout (settings);
    QCOMPARE (wide->dockContainer (), workspace.manager ());
    QVERIFY (fast->isClosed () && fast->floatingDockContainer ());
    QVERIFY (echo->isClosed () && echo->floatingDockContainer ());
    QCOMPARE (fast->floatingDockContainer ()->size (), QSize (677, 311));
    QCOMPARE (echo->floatingDockContainer ()->size (), QSize (693, 329));
    DockWorkspace::ensureVisible (wide);
    // An unused host can have different geometry after screen fitting.
    fast->floatingDockContainer ()->resize (700, 360);
    settings.remove ("EchoGraph/geometry");
    workspace.saveLayout (settings);
    workspace.savePanelSettings ();
    QCOMPARE (settings.value ("FastGraph/geometry").toByteArray (), fastGeometry);
    QVERIFY (!settings.contains ("EchoGraph/geometry"));
  }

  void floatingGraphBounds ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    QMainWindow window;
    window.setCentralWidget (new QWidget);
    DockWorkspace workspace {window};
    auto * graph = new EchoGraph {&settings, &window};
    auto * echo = graph->addToWorkspace (workspace);
    auto * fast = (new FastGraph {&settings, &window})->addToWorkspace (workspace);
    workspace.restoreLayout (settings);
    window.show ();
    DockWorkspace::ensureVisible (echo);
    auto * host = echo->floatingDockContainer ();
    QVERIFY (host);
    auto checkBounds = [&] {
      QTRY_VERIFY (host->minimumSize ().width () >= graph->minimumSizeHint ().width ());
      host->resize (100, 100);
      QTRY_COMPARE (graph->width (), graph->minimumSizeHint ().width ());
      QTRY_VERIFY (graph->height () >= graph->minimumSizeHint ().height ());
      host->resize (2500, 1100);
      QTRY_COMPARE (graph->size (), QSize (2048, 880));
      QVERIFY (host->width () < 2500 && host->height () < 1100);
    };
    checkBounds ();
    host->resize (710, 380);
    workspace.saveLayout (settings);
    auto const saved = host->saveGeometry ();
    QCOMPARE (settings.value ("EchoGraph/geometry").toByteArray (), saved);
    DockWorkspace::ensureVisible (fast);
    host->dockContainer ()->addDockWidget (ads::BottomDockWidgetArea, fast);
    QCOMPARE (host->dockWidgets ().size (), 2);
    QTRY_VERIFY (host->minimumSize ().height () >= graph->minimumSizeHint ().height ()
                 + fast->widget ()->minimumSizeHint ().height ());
    host->resize (100, 100);
    for (auto * panel : {echo, fast})
      {
        auto * content = panel->widget ();
        QTRY_VERIFY (content->width () >= content->minimumSizeHint ().width ());
        QTRY_VERIFY (content->height () >= content->minimumSizeHint ().height ());
      }
    host->resize (2500, 1100);
    QCOMPARE (host->size (), QSize (2500, 1100));
    workspace.saveLayout (settings);
    QCOMPARE (settings.value ("EchoGraph/geometry").toByteArray (), saved);
    workspace.manager ()->addDockWidget (ads::BottomDockWidgetArea, fast);
    QCOMPARE (host->dockWidgets ().size (), 1);
    checkBounds ();

    workspace.manager ()->addDockWidget (ads::TopDockWidgetArea, echo);
    window.resize (2700, 1300);
    QTRY_VERIFY (graph->width () > 2048);
    host = workspace.manager ()->addDockWidgetFloating (echo);
    QVERIFY (host);
    DockWorkspace::ensureVisible (echo);
    checkBounds ();
  }

  void graphWorkspace ()
  {
    for (auto edge : {ads::TopDockWidgetArea, ads::BottomDockWidgetArea})
      {
        checkWorkspace<FastGraph> ("FastGraph", edge);
        checkWorkspace<EchoGraph> ("EchoGraph", edge);
      }
  }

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

  void echoScaleLabelsStayInsideAndSeparated ()
  {
    EPlotter plot;
    plot.setPlotAppearance (Theme::Id::Light);
    plot.setAttribute (Qt::WA_DontShowOnScreen);
    for (int bins : {1, 2, 4})
      {
        plot.m_binsPerPixel = bins;
        for (int width : {340, 625, 2450})
          {
            plot.resize (width, 160);
            plot.show ();
            plot.DrawOverlay ();
            QCoreApplication::processEvents ();
            auto const image = renderAtDeviceDpr (plot);
            qreal const dpr = image.devicePixelRatio ();
            int const yBegin = qRound (3 * dpr);
            int const yEnd = qRound (16 * dpr);
            int const rightInside = std::max (0, qRound ((width - 2) * dpr));
            auto hasInkAtColumn = [&] (int px) {
              for (int py = yBegin; py <= yEnd && py < image.height (); ++py)
                if (image.pixelColor (px, py) != Qt::white) return true;
              return false;
            };
            QVERIFY2 (!hasInkAtColumn (rightInside),
                      qPrintable (QString {"Right-edge label crossed border at w=%1 bpp=%2"}.arg (width).arg (bins)));
            int const xBegin = qRound (1 * dpr);
            int const xEnd = std::min (image.width () - 1, qRound ((width - 2) * dpr));
            int runs = 0;
            int minGap = width;
            int gap = 0;
            bool inRun = false;
            for (int px = xBegin; px <= xEnd; ++px)
              {
                bool const ink = hasInkAtColumn (px);
                if (ink)
                  {
                    if (!inRun)
                      {
                        if (runs > 0) minGap = std::min (minGap, gap);
                        ++runs;
                        inRun = true;
                      }
                    gap = 0;
                  }
                else if (inRun)
                  {
                    // Allow small inter-character gaps within one multi-digit label (e.g. "-250").
                    ++gap;
                    if (gap >= qRound (4 * dpr)) inRun = false;
                  }
                else if (runs > 0)
                  {
                    ++gap;
                  }
              }
            QVERIFY2 (runs >= 3, qPrintable (QString {"Too few scale labels (%1) at w=%2 bpp=%3"}.arg (runs).arg (width).arg (bins)));
            QVERIFY2 (minGap >= qRound (4 * dpr),
                      qPrintable (QString {"Labels overlapped (gap=%1) at w=%2 bpp=%3"}.arg (minGap).arg (width).arg (bins)));
          }
      }
  }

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

  void fastGraphResizableAndMapsFastPick ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    FastGraph window {&settings};
    auto * plotter = window.findChild<FPlotter *> ("fastPlot");
    QVERIFY (plotter);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setMode ("JT9");
    window.setTRPeriod (30.0);
    window.show ();
    QCoreApplication::processEvents ();

    window.resize (480, 240);
    QCoreApplication::processEvents ();
    QVERIFY (plotter->width () < 703);

    window.resize (780, 420);
    QCoreApplication::processEvents ();
    QVERIFY (plotter->width () > 703);
    QVERIFY (plotter->height () > 300);

    window.saveSettings ();
    FastGraph restored {&settings};
    QWidget expected;
    QVERIFY (expected.restoreGeometry (settings.value ("FastGraph/geometry").toByteArray ()));
    QCOMPARE (restored.size (), expected.size ());

    window.resize (1100, 440);
    QCoreApplication::processEvents ();
    QVERIFY (plotter->width () > 1000);
    QVERIFY (plotter->height () > 350);

    QSignalSpy pickSpy (&window, &FastGraph::fastPick);
    int const midX = plotter->width () / 2;
    QTest::mouseClick (plotter, Qt::LeftButton, Qt::NoModifier, QPoint {midX, 50});
    QCOMPARE (pickSpy.size (), 1);
    int const upperMidCol = (pickSpy[0][0].toInt () + pickSpy[0][1].toInt ()) / 2;
    QVERIFY2 (std::abs (upperMidCol - 351) <= 3, qPrintable (QString::number (upperMidCol)));
    QVERIFY (pickSpy[0][2].toInt () <= 120);

    QTest::mouseClick (plotter, Qt::LeftButton, Qt::NoModifier, QPoint {midX, plotter->height () - 30});
    QCOMPARE (pickSpy.size (), 2);
    int const lowerMidCol = (pickSpy[1][0].toInt () + pickSpy[1][1].toInt ()) / 2;
    QVERIFY2 (std::abs (lowerMidCol - 351) <= 3, qPrintable (QString::number (lowerMidCol)));
    QVERIFY (pickSpy[1][2].toInt () > 120);
  }

  void fastGraphFirstRunPlotSize ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    FastGraph window {&settings};
    auto * plot = window.findChild<FPlotter *> ("fastPlot");
    QVERIFY (plot);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    QCoreApplication::processEvents ();

    // Restoring geometry limits the window to the screen, so only an axis with
    // enough space must have its preferred size.
    auto const preferred = window.sizeHint () + window.frameGeometry ().size () - window.size ();
    auto const available = window.screen ()->availableSize ();
    if (preferred.width () <= available.width ())
      QCOMPARE (plot->width (), plot->sizeHint ().width ());
    else
      QVERIFY (plot->width () >= plot->minimumSizeHint ().width () && plot->width () < plot->sizeHint ().width ());
    if (preferred.height () <= available.height ())
      QCOMPARE (plot->height (), plot->sizeHint ().height ());
    else
      QVERIFY (plot->height () >= plot->minimumSizeHint ().height () && plot->height () < plot->sizeHint ().height ());
  }

  void fastGraphKeepsIsolatedSignals_data ()
  {
    QTest::addColumn<QSize> ("size");
    QTest::newRow ("original") << QSize {703, 220};
    QTest::newRow ("shorter") << QSize {703, 180};
    QTest::newRow ("narrower") << QSize {596, 220};
    QTest::newRow ("minimum") << QSize {420, 180};
  }

  void fastGraphKeepsIsolatedSignals ()
  {
    QFETCH (QSize, size);
    constexpr int columns {703};
    constexpr int bins {64};
    constexpr float quiet {8000.f};
    constexpr float strong {50000.f};
    constexpr int quietLevel {40};
    constexpr int visibleLevel {90};
    auto const cleanup = qScopeGuard ([] {
      fast_jh = 0;
      fast_jh2 = 0;
      std::fill_n (fast_s, 44992, 0.f);
      std::fill_n (fast_s2, 44992, 0.f);
      g_ColorTbl.clear ();
    });
    g_ColorTbl.clear ();
    for (int i = 0; i < 255; ++i) g_ColorTbl.append (QColor {i, i, i});

    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    FastGraph window {&settings};
    auto * plot = window.findChild<FPlotter *> ("fastPlot");
    QVERIFY (plot);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setTRPeriod (15);
    window.show ();
    window.resize (size + window.size () - plot->size ());
    QCoreApplication::processEvents ();
    QCOMPARE (plot->size (), size);

    // The brightest level drawn in one panel for a range of signal columns.
    auto const brightest = [&] (QImage const& image, int panel, double first, double last) {
      qreal const dpr = image.devicePixelRatio ();
      double const panelHeight = (size.height () - 20) / 2;
      int const top = qCeil ((20 + panel * panelHeight + 2) * dpr);
      int const bottom = qFloor ((20 + panel * panelHeight + panelHeight * 0.6) * dpr);
      int const left = std::max (0, qFloor (first * size.width () * dpr / columns));
      int const right = std::min (image.width (), qCeil (last * size.width () * dpr / columns));
      int high {0};
      for (int x = left; x < right; ++x)
        for (int y = top; y < bottom; ++y) high = std::max (high, qRed (image.pixel (x, y)));
      return high;
    };

    // One-column signals, received in small steps, then moved to the lower panel.
    constexpr int spacing {12};
    std::fill_n (fast_s, 44992, quiet);
    for (int column = 5; column < columns; column += spacing)
      std::fill_n (fast_s + bins * column, bins, strong);
    for (fast_jh = 6; fast_jh < columns - 1; fast_jh += 14) window.plotSpec (true, 120000);
    fast_jh = columns - 1;
    window.plotSpec (true, 120000);
    std::copy_n (fast_s, 44992, fast_s2);
    auto const upper = renderAtDeviceDpr (*plot);
    fast_jh2 = fast_jh;
    fast_jh = 6;
    window.plotSpec (true, 120015);
    auto const lower = renderAtDeviceDpr (*plot);
    for (int column = 5; column < columns; column += spacing) {
      for (int panel : {0, 1}) {
        auto const& image = panel ? lower : upper;
        int const level = brightest (image, panel, column, column + 1);
        QVERIFY2 (level >= visibleLevel, qPrintable (QString {"Column %1 in panel %2 has level %3"}
          .arg (column).arg (panel).arg (level)));
        if (column + 9 < columns)
          QVERIFY (std::abs (brightest (image, panel, column + 4, column + 8) - quietLevel) <= 1);
      }
    }

    // One-bin signals, including those beside the scale frame and divider.
    for (int bin = 0; bin < bins; ++bin) {
      std::fill_n (fast_s, 44992, quiet);
      for (int column = 0; column < columns; ++column) fast_s[bins * column + bin] = strong;
      std::copy_n (fast_s, 44992, fast_s2);
      fast_jh = fast_jh2 = columns - 1;
      plot->setPlotGain (0);
      window.plotSpec (true, 120015);
      auto const image = renderAtDeviceDpr (*plot);
      qreal const dpr = image.devicePixelRatio ();
      int const x = image.width () / 2;
      int const panelHeight = (size.height () - 20) / 2;
      for (int panel : {0, 1}) {
        int level {0};
        // The first row of each panel belongs to the scale frame or divider.
        for (int y = qRound ((20 + panel * panelHeight + 1) * dpr);
             y < qFloor ((20 + (panel + 1) * panelHeight - 2) * dpr); ++y)
          level = std::max (level, qRed (image.pixel (x, y)));
        QVERIFY2 (level >= visibleLevel && level <= 250, qPrintable (QString {"Bin %1 in panel %2 has level %3"}
          .arg (bin).arg (panel).arg (level)));
      }
    }
  }

  void fastGraphThemes ()
  {
    auto const cleanup = qScopeGuard ([] {
      fast_jh = 0;
      fast_jh2 = 0;
      std::fill_n (fast_green, 703, 0.f);
      std::fill_n (fast_green2, 703, 0.f);
      std::fill_n (fast_s, 44992, 0.f);
      std::fill_n (fast_s2, 44992, 0.f);
      g_ColorTbl.clear ();
    });

    QVector<QColor> paletteColors;
    paletteColors.reserve (255);
    for (int i = 0; i < 255; ++i) {
      paletteColors.append (QColor {0, std::min (255, i), std::min (255, 40 + i)});
    }
    g_ColorTbl = paletteColors;
    fast_jh = 350;
    fast_jh2 = 350;
    for (int col = 0; col < 350; ++col) {
      fast_green[col] = 50.f;
      fast_green2[col] = 50.f;
      for (int bin = 0; bin < 64; ++bin) {
        fast_s[64 * col + bin] = 15000.f;
        fast_s2[64 * col + bin] = 15000.f;
      }
    }

    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    FastGraph window {&settings};
    auto * plotter = window.findChild<FPlotter *> ("fastPlot");
    QVERIFY (plotter);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setMode ("JT9");
    window.setTRPeriod (30.0);
    window.show ();
    QCoreApplication::processEvents ();
    window.plotSpec (true, 123456);
    QTest::mouseClick (plotter, Qt::LeftButton, Qt::NoModifier, QPoint {200, 60});

    window.setPlotAppearance (Theme::Id::Light);
    auto const light = renderAtDeviceDpr (*plotter);
    QVERIFY (hasColor (light, QColor {Qt::green}));
    QVERIFY (hasColor (light, QColor {Qt::yellow}));

    window.setPlotAppearance (Theme::Id::Dark);
    auto const dark = renderAtDeviceDpr (*plotter);
    QVERIFY (hasColor (dark, QColor {"#0A0C10"}));
    QVERIFY (hasColor (dark, QColor {"#3DDC84"}));
    QVERIFY (hasColor (dark, QColor {"#F2CA60"}));

    window.setPlotAppearance (Theme::Id::ColorblindSafe);
    auto const safe = renderAtDeviceDpr (*plotter);
    QVERIFY (hasColor (safe, QColor {"#4CC2FF"}));
    QVERIFY (!hasColor (safe, QColor {Qt::green}));

    window.setPlotAppearance (Theme::Id::NightRed);
    auto const night = renderAtDeviceDpr (*plotter);
    bool sawRed = false;
    for (int y = 0; y < night.height (); ++y) {
      for (int x = 0; x < night.width (); ++x) {
        auto const pixel = night.pixel (x, y);
        QVERIFY2 (!qGreen (pixel) && !qBlue (pixel),
                  qPrintable (QString {"Unexpected %1 at (%2, %3)"}
                    .arg (QColor::fromRgb (pixel).name ()).arg (x).arg (y)));
        sawRed |= qRed (pixel) > 0;
      }
    }
    QVERIFY (sawRed);

    QPalette contrastPalette;
    contrastPalette.setColor (QPalette::Base, QColor {"#080818"});
    contrastPalette.setColor (QPalette::Text, QColor {"#ffff80"});
    window.setPlotAppearance (Theme::Id::Light, contrastPalette);
    auto const contrast = renderAtDeviceDpr (*plotter);
    QVERIFY (hasColor (contrast, QColor {"#080818"}));
    QVERIFY (hasColor (contrast, QColor {"#ffff80"}));

    window.setPlotAppearance (Theme::Id::Light);
    QCOMPARE (g_ColorTbl, paletteColors);
    QVERIFY (hasColor (renderAtDeviceDpr (*plotter), QColor {Qt::green}));
  }

  void fastGraphOverlayLifetime ()
  {
    auto const cleanup = qScopeGuard ([] { fast_jh = 0; });
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    FastGraph graph {&settings};
    auto * plot = graph.findChild<FPlotter *> ("fastPlot");
    QVERIFY (plot);
    graph.setAttribute (Qt::WA_DontShowOnScreen);
    graph.setMode ("JT9");
    graph.setTRPeriod (30);
    graph.show ();
    fast_jh = 350;
    graph.plotSpec (true, 123400);

    auto const hover = [plot] {
      QPointF const pos {plot->width () / 2., 50.};
      QMouseEvent move {QEvent::MouseMove, pos, QPointF {plot->mapToGlobal (pos.toPoint ())},
                        Qt::NoButton, Qt::NoButton, Qt::NoModifier};
      QCoreApplication::sendEvent (plot, &move);
    };
    auto const plain = renderAtDeviceDpr (*plot);
    hover ();
    QVERIFY (renderAtDeviceDpr (*plot) != plain);
    graph.setTRPeriod (15);
    auto const changed = renderAtDeviceDpr (*plot);
    QEvent leave {QEvent::Leave};
    QCoreApplication::sendEvent (plot, &leave);
    QCOMPARE (renderAtDeviceDpr (*plot), changed);

    auto const hasBracket = [plot] {
      return hasColor (renderAtDeviceDpr (*plot), Qt::yellow);
    };
    auto const pick = [plot] {
      QTest::mouseClick (plot, Qt::LeftButton, Qt::NoModifier, QPoint {plot->width () / 2, 50});
    };
    QVERIFY (!hasBracket ());
    pick ();
    QVERIFY (hasBracket ());
    graph.resize (520, 280);
    ++fast_jh;
    graph.plotSpec (true, 123400);
    QVERIFY (hasBracket ());
    fast_jh = 7;
    graph.plotSpec (true, 123415);
    QVERIFY (!hasBracket ());
    pick ();
    QVERIFY (hasBracket ());
    graph.setMode ("MSK144");
    QVERIFY (!hasBracket ());
  }

  void fastScaleAtDisplayResolution ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    FastGraph graph {&settings};
    auto * plot = graph.findChild<FPlotter *> ("fastPlot");
    QVERIFY (plot);
    graph.setAttribute (Qt::WA_DontShowOnScreen);
    graph.setTRPeriod (30);
    graph.resize (514, 375);
    graph.show ();
    auto const image = renderAtDeviceDpr (*plot);
    if (image.devicePixelRatio () >= 2.0)
      QVERIFY (countSubLogicalPixelBlocks (image, QRect {0, 0, plot->width (), 20}) > 50);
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

    // Sample below the frequency labels and above the minor ticks.
    auto const scaleBackground = [&] {
      auto const image = renderAtDeviceDpr (*echoPlot);
      return image.pixelColor (QPoint {4, 22} * image.devicePixelRatio ());
    };

    echo.setPlotAppearance (Theme::Id::Light);
    QCOMPARE (scaleBackground (), QColor {Qt::white});

    echo.setPlotAppearance (Theme::Id::Dark);
    QCOMPARE (scaleBackground (), QColor {Qt::black});

    echo.setPlotAppearance (Theme::Id::ColorblindSafe);
    QCOMPARE (scaleBackground (), QColor {Qt::black});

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
