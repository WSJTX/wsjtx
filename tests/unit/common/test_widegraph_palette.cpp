// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QFile>
#include <QScopeGuard>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLayout>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>
#include <QLocale>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>

#include "DockAreaWidget.h"
#include "DockManager.h"
#include "DockOverlay.h"
#include "DockWidget.h"
#include "DockWidgetTab.h"
#include "FloatingDockContainer.h"
#include "L10nLoader.hpp"
#include "Logger.hpp"
#include "ToolWindowTestHost.hpp"
#include "commons.h"
#include "widgets/DockWorkspace.hpp"
#include "widgets/widegraph.h"
#include "widgets/plotter.h"

namespace
{
  dec_data_t decoder_data {};
}
dec_data_t& dec_data = decoder_data;
QVector<QColor> g_ColorTbl;

namespace
{
  struct WideGraphHost
  {
    WideGraphHost (QMainWindow& window, QSettings& settings)
      : workspace {window}
      , manager {workspace.manager ()}
      , wideGraph {new WideGraph {&settings, &window}}
      , dock {wideGraph->addToWorkspace (workspace)}
    {
    }

    DockWorkspace workspace;
    ads::CDockManager * manager;
    WideGraph * wideGraph;
    ads::CDockWidget * dock;
  };

  DockWorkspace::PanelSpec companion (QString const& name)
  {
    return {name, name, ads::LeftDockWidgetArea | ads::RightDockWidgetArea | ads::BottomDockWidgetArea,
            name + "/geometry", {320, 220}, DockWorkspace::FloatingPlacement::ScreenCenter,
            {}, DockWorkspace::EscapePolicy::CloseFloatingPanel, DockWorkspace::TabGroup::Companions,
            name};
  }

  QList<ads::CDockOverlay *> newOverlays (QWidgetList const& previousWidgets)
  {
    QList<ads::CDockOverlay *> overlays;
    for (auto * widget : QApplication::allWidgets ())
      {
        if (previousWidgets.contains (widget)) continue;
        if (auto * overlay = qobject_cast<ads::CDockOverlay *> (widget)) overlays.append (overlay);
      }
    return overlays;
  }

  QImage renderPlot (CPlotter& plotter)
  {
    QImage image (plotter.size (), QImage::Format_RGB32);
    image.fill (Qt::black);
    plotter.render (&image, {}, {}, QWidget::DrawWindowBackground);
    return image;
  }
}

class TestWideGraphPalette final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase ()
  {
    Logger::disable ();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    qRegisterMetaTypeStreamOperators<WFPalette::Colours> ("WFPalette::Colours");
#else
    qRegisterMetaType<WFPalette::Colours> ("WFPalette::Colours");
#endif
  }

  void firstModeOverlayUsesDefaults_data ()
  {
    QTest::addColumn<QString> ("mode");
    QTest::addColumn<int> ("storagePattern");
    for (auto const& mode : {"JT4", "JT65", "Q65", "JTTY", "FST4", "FST4W", "FreqCal"}) {
      for (int pattern : {600, 1400}) {
        auto const name = QString {"%1-%2"}.arg (mode).arg (pattern);
        QTest::newRow (qPrintable (name)) << QString {mode} << pattern;
      }
    }
  }

  void firstModeOverlayUsesDefaults ()
  {
    QFETCH (QString, mode);
    QFETCH (int, storagePattern);
    alignas(CPlotter) std::array<unsigned char, sizeof (CPlotter)> storage {};
    // Allocator reuse must not determine the first mode's frequency markers.
    for (std::size_t offset = 0; offset + sizeof (storagePattern) <= storage.size (); offset += sizeof (storagePattern)) {
      std::memcpy (storage.data () + offset, &storagePattern, sizeof (storagePattern));
    }
    auto * plotter = new (storage.data ()) CPlotter;
    auto const destroyPlotter = qScopeGuard ([plotter] {plotter->~CPlotter ();});
    plotter->setSingleDecode (false);
    plotter->setBars (false);
    plotter->setTimestamp (0);
    plotter->setBinsPerPixel (4);
    plotter->setNsps (60, 6912);
    plotter->setMode (mode);
    plotter->resize (800, 300);
    plotter->setAttribute (Qt::WA_DontShowOnScreen);
    plotter->show ();
    auto const initial = renderPlot (*plotter).copy (0, 0, plotter->width (), 30);

    plotter->setFST4_FreqRange (600, 1400);
    plotter->setTol (100);
    plotter->setVHF (false);
    QCOMPARE (renderPlot (*plotter).copy (0, 0, plotter->width (), 30), initial);
  }

  void q65SyncRejectsIncompleteHeader_data ()
  {
    QTest::addColumn<QByteArray> ("header");
    QTest::newRow ("empty") << QByteArray {};
    QTest::newRow ("dt-only") << QByteArray {"0.25"};
    QTest::newRow ("missing-maximum") << QByteArray {"0.25 -1"};
    QTest::newRow ("invalid-dt") << QByteArray {"invalid -1 2\n"};
    QTest::newRow ("invalid-minimum") << QByteArray {"0.25 invalid 2\n"};
    QTest::newRow ("invalid-maximum") << QByteArray {"0.25 -1 invalid\n"};
  }

  void q65SyncRejectsIncompleteHeader ()
  {
    QFETCH (QByteArray, header);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/Percent2D", 50);
    WideGraph window {&settings};
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    QVERIFY (plotter);
    plotter->setSingleDecode (false);
    plotter->setNsps (60, 6912);
    plotter->setTol (100);
    plotter->setMode ("Q65");
    plotter->setQ65_Sync (true);
    plotter->setBars (false);
    plotter->setTimestamp (0);
    plotter->setRedFile (directory.filePath ("red.dat"));
    window.resize (800, 400);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();

    std::array<float, MAX_SCREENSIZE> samples;
    samples.fill (1.e30f);
    auto const redraw = [&] {
      plotter->drawRed (0, 0, samples.data ());
      return renderPlot (*plotter);
    };
    auto const writeSyncFile = [&] (QByteArray const& contents) {
      QFile file {directory.filePath ("red.dat")};
      if (!file.open (QIODevice::WriteOnly | QIODevice::Truncate)) return false;
      return file.write (contents) == contents.size ();
    };
    auto const noSync = redraw ();
    QVERIFY (writeSyncFile (header));
    QCOMPARE (redraw (), noSync);

    QByteArray const valid {"0.25 -1 2\n600 2 4\n1000 3 5\n1400 1 3\n"};
    QVERIFY (writeSyncFile (valid));
    auto const withSync = redraw ();
    QVERIFY (withSync != noSync);
    QVERIFY (writeSyncFile (header));
    QCOMPARE (redraw (), noSync);
    QVERIFY (writeSyncFile (valid));
    QCOMPARE (redraw (), withSync);
  }

  // A window narrowed to its limit in one mode must not be pushed wider by another.
  void controlsWidthDoesNotGrowForJtty ()
  {
    QTemporaryDir directory;
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    WideGraph graph {&settings, nullptr};
    graph.setAttribute (Qt::WA_DontShowOnScreen);
    graph.resize (600, 500);
    graph.show ();
    auto const width = [&graph] (QString const& mode) {
      graph.setMode (mode);
      for (int i = 0; i < 5; ++i) QCoreApplication::processEvents ();
      return graph.findChild<QLayout *> ("gridLayout")->minimumSize ().width ();
    };
    int const q65 = width ("Q65");
    QVERIFY (width ("JTTY") <= q65);
    QVERIFY (graph.findChild<QCheckBox *> ("cbCallTx")->isVisible ());
  }

  void keyboardNavigation ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/HideControls", true);
    ToolWindowTestHost host;
    WideGraph graph {&settings, &host};
    graph.setMode ("FT8");
    graph.setReferenceSpectrumAvailable (false);
    auto * controls = graph.findChild<QCheckBox *> ("cbControls");
    auto * spectrum = graph.findChild<QComboBox *> ("spec2dComboBox");
    QVERIFY (controls && spectrum);
    host.checkTabOrder ({"Show Wide Graph controls"});
    controls->setFocus ();
    QTest::keyClick (controls, Qt::Key_Space);
    QVERIFY (controls->isChecked ());
    QStringList order {"Show Wide Graph controls", "Show frequency bars", "Show frequency at cursor",
                       "Show decoded callsigns", "Bins per pixel", "Automatic bins per pixel", "Time stamp position",
                       "Start frequency (Hz)", "Waterfall averaging", "Adjust waterfall palette",
                       "Waterfall palette", "Flatten spectrum", "Spectrum display",
                       "Waterfall gain", "Waterfall zero", "Spectrum gain", "Spectrum zero",
                       "Spectrum height (%)"};
    host.checkTabOrder (order);

    graph.setMode ("JTTY");
    graph.setReferenceSpectrumAvailable (true);
    spectrum->setCurrentIndex (2); // Linear Avg
    order.removeAll ("Show decoded callsigns");
    order.insert (order.indexOf ("Adjust waterfall palette"), "Set transmit frequency on callsign click");
    order.insert (order.indexOf ("Spectrum display"), "Use reference spectrum");
    order.append ("Linear average smoothing");
    host.checkTabOrder (order);

    graph.setMode ("FST4");
    graph.setPlotAppearance (Theme::Id::NightRed);
    order.removeAll ("Set transmit frequency on callsign click");
    order.removeAll ("Time stamp position");
    order.removeAll ("Adjust waterfall palette");
    host.checkTabOrder (order);
  }

  void spinBoxesAtMinimumWidth_data ()
  {
    QTest::addColumn<QString> ("mode");
    for (auto mode : {"FT8", "FST4", "FST4W"})
      QTest::newRow (mode) << QString::fromLatin1 (mode);
  }

  void spinBoxesAtMinimumWidth ()
  {
    QFETCH (QString, mode);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    WideGraph graph {&settings};
    graph.setAttribute (Qt::WA_DontShowOnScreen);
    graph.setMode (mode);
    auto * bins = graph.findChild<QSpinBox *> ("bppSpinBox");
    auto * percent = graph.findChild<QSpinBox *> ("sbPercent2dPlot");
    QVERIFY (bins && percent);
    bins->setValue (bins->maximum ());
    percent->setValue (percent->maximum ());
    graph.resize (graph.maximumWidth (), graph.height ());
    graph.show ();
    graph.layout ()->activate ();
    auto const wide = graph.width ();
    graph.resize (graph.minimumWidth (), graph.height ());
    QVERIFY (graph.width () < wide);
    for (auto * spin : {bins, percent})
      {
        QVERIFY (spin->isVisible ());
        QVERIFY2 (spin->width () >= spin->sizeHint ().width (), qPrintable (spin->objectName ()));
      }
  }

  void restoresPaletteAcrossLanguages_data ()
  {
    QTest::addColumn<QString> ("saved_palette");
    QTest::addColumn<QString> ("language");
    QTest::addColumn<QString> ("expected_id");
    QTest::newRow ("legacy Hungarian to English") << "Hungarian custom palette" << "en" << "User Defined";
    QTest::newRow ("legacy German to Hungarian") << "German custom palette" << "hu" << "User Defined";
    QTest::newRow ("English to German") << "User Defined" << "de" << "User Defined";
    QTest::newRow ("named palette to Hungarian") << "Digipan" << "hu" << "Digipan";
  }

  void restoresPaletteAcrossLanguages ()
  {
    QFETCH (QString, saved_palette);
    QFETCH (QString, language);
    QFETCH (QString, expected_id);
    L10nLoader loader {qApp, QLocale {"en_US"}, language};
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto const file = directory.filePath ("settings.ini");
    WFPalette::Colours const colours {QColor {10, 20, 30}, QColor {100, 150, 200}};
    {
      QSettings settings {file, QSettings::IniFormat};
      settings.setValue ("WideGraph/WaterfallPalette", saved_palette);
      settings.setValue ("WideGraph/UserPalette", QVariant::fromValue (colours));
    }

    for (int launch = 0; launch < 2; ++launch)
      {
        QSettings settings {file, QSettings::IniFormat};
        QStringList warnings;
        QTimer dismiss_warnings;
        connect (&dismiss_warnings, &QTimer::timeout, [&warnings] {
            if (auto box = qobject_cast<QMessageBox *> (QApplication::activeModalWidget ()))
              {
                warnings.append (box->text ());
                box->accept ();
              }
          });
        dismiss_warnings.start (0);
        WideGraph window {&settings};
        dismiss_warnings.stop ();
        QVERIFY2 (warnings.isEmpty (), qPrintable (warnings.join ('\n')));
        auto combo = window.findChild<QComboBox *> ("paletteComboBox");
        QVERIFY (combo);
        QCOMPARE (combo->currentData ().toString (), expected_id);
        if (expected_id == "User Defined")
          {
            QCOMPARE (combo->currentText (), QCoreApplication::translate ("WideGraph", "User Defined"));
            QCOMPARE (g_ColorTbl, WFPalette {colours}.interpolate ());
          }
        else
          QCOMPARE (g_ColorTbl, WFPalette {":/Palettes/Digipan.pal"}.interpolate ());
        window.saveSettings ();
        QCOMPARE (settings.value ("WideGraph/WaterfallPalette").toString (), expected_id);
        QCOMPARE (settings.value ("WideGraph/UserPalette").value<WFPalette::Colours> (), colours);
      }
  }

  void nightOverrideReplaysWaterfallAndRestoresPalette ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    WFPalette::Colours const colors {QColor {0, 50, 150}, QColor {50, 150, 200}};
    settings.setValue ("WideGraph/WaterfallPalette", "User Defined");
    settings.setValue ("WideGraph/UserPalette", QVariant::fromValue (colors));
    WideGraph window {&settings};
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    auto * combo = window.findChild<QComboBox *> ("paletteComboBox");
    auto * adjust = window.findChild<QPushButton *> ("adjust_palette_push_button");
    QVERIFY (plotter && combo && adjust);
    plotter->setMode ("FT8");
    plotter->setNsps (15, 6912);
    plotter->setFlatten (false, false);
    plotter->setWaterfallAvg (2);
    plotter->setBars (false);
    plotter->setTimestamp (0);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    QCoreApplication::processEvents ();

    std::array<float, MAX_SCREENSIZE> samples {};
    samples.fill (1.0);
    plotter->draw (samples.data (), true, false);
    samples.fill (8.0);
    plotter->draw (samples.data (), true, false);

    QPoint const newest {10, plotter->waterfallTop ()};
    QPoint const older {10, plotter->waterfallTop () + 1};
    auto const before = renderPlot (*plotter);
    QVERIFY (before.pixelColor (newest) != before.pixelColor (older));
    QVERIFY (before.pixelColor (older).blue () > 0);

    window.setPlotAppearance (Theme::Id::NightRed);
    QVERIFY (!adjust->isEnabled ());
    auto const night = renderPlot (*plotter);
    for (int y = 0; y < night.height (); ++y) {
      for (int x = 0; x < night.width (); ++x) {
        auto const pixel = night.pixel (x, y);
        QVERIFY2 (!qGreen (pixel) && !qBlue (pixel),
                  qPrintable (QString {"Unexpected %1 at (%2, %3)"}
                    .arg (QColor::fromRgb (pixel).name ()).arg (x).arg (y)));
      }
    }
    QVERIFY (night.pixelColor (newest).red () > night.pixelColor (older).red ());

    window.setPlotAppearance (Theme::Id::Light);
    QVERIFY (adjust->isEnabled ());
    auto const restored = renderPlot (*plotter);
    QCOMPARE (restored.pixelColor (newest), before.pixelColor (newest));
    QCOMPARE (restored.pixelColor (older), before.pixelColor (older));
    QCOMPARE (g_ColorTbl, WFPalette {colors}.interpolate ());
    QCOMPARE (combo->currentData ().toString (), QString {"User Defined"});
    window.saveSettings ();
    QCOMPARE (settings.value ("WideGraph/UserPalette").value<WFPalette::Colours> (), colors);
    QCOMPARE (settings.value ("WideGraph/WaterfallPalette").toString (), QString {"User Defined"});
  }

  void idleSpectrumGridSurvivesResize_data ()
  {
    QTest::addColumn<int> ("theme");
    QTest::addColumn<bool> ("contrast");
    QTest::newRow ("night red") << int (Theme::Id::NightRed) << false;
    QTest::newRow ("high contrast light") << int (Theme::Id::Light) << true;
    QTest::newRow ("high contrast dark") << int (Theme::Id::Dark) << true;
  }

  void idleSpectrumGridSurvivesResize ()
  {
    QFETCH (int, theme);
    QFETCH (bool, contrast);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/HideControls", true);
    settings.setValue ("WideGraph/Percent2D", 30);
    settings.setValue ("WideGraph/Bars", false);
    WideGraph window {&settings};
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    QVERIFY (plotter);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.resize (800, 400);
    window.show ();

    QPalette palette;
    palette.setColor (QPalette::Base, QColor {"#080818"});
    palette.setColor (QPalette::Text, QColor {"#ffff80"});
    window.setPlotAppearance (static_cast<Theme::Id> (theme), contrast ? std::optional<QPalette> {palette} : std::nullopt);
    auto const grid = contrast ? palette.color (QPalette::Text) : QColor {"#740000"};
    auto const background = contrast ? palette.color (QPalette::Base) : QColor {Qt::black};
    auto const checkGrid = [&] {
      QVERIFY (!plotter->scaleOK ());
      auto const image = renderPlot (*plotter);
      int const spectrumHeight = image.height () * 30 / 100;
      int const y = image.height () - spectrumHeight + spectrumHeight / VERT_DIVS;
      int dots = 0;
      int gaps = 0;
      for (int x = 10; x < 100; ++x)
        {
          auto const pixel = image.pixelColor (x, y);
          if (pixel == grid) ++dots;
          if (pixel == background) ++gaps;
        }
      QVERIFY (dots > 5 && gaps > 5);
    };

    checkGrid ();
    auto const height = plotter->height ();
    window.resize (window.width (), window.height () + 100);
    QTRY_VERIFY (plotter->height () > height);
    checkGrid ();
  }

  void themeSwitchRepaintsWideGraphAndDistinguishesOverlappingGuides ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    QColor const signal {255, 232, 195};
    WFPalette::Colours const userPalette {signal, signal};
    settings.setValue ("WideGraph/WaterfallPalette", "User Defined");
    settings.setValue ("WideGraph/UserPalette", QVariant::fromValue (userPalette));
    WideGraph window {&settings};
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    QVERIFY (plotter);
    std::fill_n (dec_data.savg, NSMAX, 1.f);
    plotter->setMode ("FT8");
    plotter->setNsps (15, 6912);
    plotter->setFlatten (false, false);
    plotter->setTimestamp (0);
    plotter->setBars (true);
    plotter->setCurrent (false);
    plotter->setCumulative (true);
    plotter->setLinearAvg (false);
    plotter->setReference (false);
    plotter->setQ65_Sync (false);
    plotter->setTotalPower (false);
    plotter->setRxFreq (800);
    plotter->setTxFreq (1400);
    window.resize (900, 420);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    QCoreApplication::processEvents ();

    std::array<float, MAX_SCREENSIZE> samples;
    samples.fill (1.f);
    for (int row = 0; row < 40; ++row) plotter->draw (samples.data (), true, false);
    samples.fill (1.e30f);
    plotter->draw (samples.data (), true, false);
    samples.fill (2.e30f);
    plotter->draw (samples.data (), true, false);

    WaterfallScale scale;
    scale.setWidth (plotter->width ());
    scale.setStartHz (plotter->startFreq ());
    scale.setBinsPerPixel (plotter->binsPerPixel ());
    scale.setFftBinWidthHz (plotter->fSpan () / (plotter->width () * plotter->binsPerPixel ()));
    auto const rx = scale.xFromFreqHz (800);
    auto const tx = scale.xFromFreqHz (1400);
    auto const top = plotter->waterfallTop ();
    auto const light = renderPlot (*plotter);
    QCOMPARE (light.pixelColor (10, top), QColor {Qt::red});
    QCOMPARE (light.pixelColor (10, top + 1), QColor {Qt::green});
    QCOMPARE (light.pixelColor (10, top + 2), signal);

    window.setPlotAppearance (Theme::Id::Dark);
    auto const dark = renderPlot (*plotter);
    QCOMPARE (dark.pixelColor (10, top), QColor {"#D9534F"});
    QCOMPARE (dark.pixelColor (10, top + 1), QColor {"#2EA043"});
    QCOMPARE (dark.pixelColor (10, top + 2), signal);
    QCOMPARE (dark.pixelColor (rx, top + 6), QColor {"#3DDC84"});
    QCOMPARE (dark.pixelColor (tx, top + 6), QColor {"#FF5C5C"});

    window.setPlotAppearance (Theme::Id::ColorblindSafe);
    auto const safe = renderPlot (*plotter);
    QColor const cyan {"#4CC2FF"};
    QColor const coral {"#FF7A59"};
    for (int x = 10; x < 40; ++x) QCOMPARE (safe.pixelColor (x, top + 1), cyan);
    bool sawBoundaryDash = false;
    bool sawBoundaryGap = false;
    for (int x = 10; x < 40; ++x) {
      auto const pixel = safe.pixelColor (x, top);
      QVERIFY (pixel == coral || pixel == Qt::black);
      sawBoundaryDash |= pixel == coral;
      sawBoundaryGap |= pixel == Qt::black;
    }
    QVERIFY (sawBoundaryDash && sawBoundaryGap);
    QCOMPARE (safe.pixelColor (10, top + 2), signal);
    QCOMPARE (safe.pixelColor (rx, 26), cyan);
    QCOMPARE (safe.pixelColor (tx, 12), coral);
    bool sawTx = false;
    bool sawSignal = false;
    for (int y = top + 2; y < top + 35; ++y) {
      QCOMPARE (safe.pixelColor (rx, y), cyan);
      QCOMPARE (safe.pixelColor (rx - 1, y), QColor {Qt::black});
      auto const pixel = safe.pixelColor (tx, y);
      QVERIFY (pixel == coral || pixel == signal);
      sawTx |= pixel == coral;
      sawSignal |= pixel == signal;
    }
    QVERIFY (sawTx && sawSignal);
    auto const spectrumTop = plotter->height () * 7 / 10 + 1;
    auto const spectrum = safe.copy (0, spectrumTop, 100, safe.height () - spectrumTop);
    QVERIFY (spectrum != light.copy (0, spectrumTop, spectrum.width (), spectrum.height ()));
    bool sawGrid = false;
    bool sawTrace = false;
    for (int y = 0; y < spectrum.height (); ++y)
      for (int x = 0; x < spectrum.width (); ++x) {
        auto const pixel = spectrum.pixelColor (x, y);
        sawGrid |= pixel == QColor {"#5C6673"};
        sawTrace |= pixel == cyan;
      }
    QVERIFY (sawGrid && sawTrace);

    plotter->setTxFreq (800);
    auto const shared = renderPlot (*plotter);
    bool sawSharedRx = false;
    bool sawSharedTx = false;
    for (int y = top + 2; y < top + 35; ++y) {
      auto const pixel = shared.pixelColor (rx, y);
      QVERIFY (pixel == cyan || pixel == coral);
      sawSharedRx |= pixel == cyan;
      sawSharedTx |= pixel == coral;
    }
    QVERIFY (sawSharedRx && sawSharedTx);
    plotter->setTxFreq (1400);

    window.setPlotAppearance (Theme::Id::Light);
    auto const restored = renderPlot (*plotter);
    QCOMPARE (restored, light);

    window.setPlotAppearance (Theme::Id::ColorblindSafe);
    plotter->draw (samples.data (), true, false);  // another TX period
    QCOMPARE (renderPlot (*plotter).copy (10, top, 30, 1), safe.copy (10, top, 30, 1));

    window.saveSettings ();
    QCOMPARE (settings.value ("WideGraph/WaterfallPalette").toString (), QString {"User Defined"});
    QCOMPARE (settings.value ("WideGraph/UserPalette").value<WFPalette::Colours> (), userPalette);
  }

  void selectionUsesStableItemData ()
  {
    L10nLoader loader {qApp, QLocale {"en_US"}, "hu"};
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    WideGraph window {&settings};
    auto combo = window.findChild<QComboBox *> ("paletteComboBox");
    QVERIFY (combo);
    for (auto const& palette : {"User Defined", "Digipan"})
      {
        auto const index = combo->findData (QString {palette});
        QVERIFY (index >= 0);
        combo->setItemText (index, "Changed display label");
        combo->setCurrentIndex (index);
        QVERIFY (QMetaObject::invokeMethod (combo, "activated", Qt::DirectConnection, Q_ARG (int, index)));
        window.saveSettings ();
        QCOMPARE (settings.value ("WideGraph/WaterfallPalette").toString (), QString {palette});
      }
  }

  void standaloneWindowAndKeyHandling ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    WideGraph window {&settings};
    QVERIFY (window.isWindow ());
    QCOMPARE (window.windowType (), Qt::Window);
    QVERIFY (window.windowFlags ().testFlag (Qt::WindowCloseButtonHint));
    QVERIFY (window.windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));

    QSignalSpy f11f12Spy {&window, &WideGraph::f11f12};
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    QCoreApplication::processEvents ();

    QTest::keyClick (&window, Qt::Key_F11);
    QTest::keyClick (&window, Qt::Key_F12);
    QTest::keyClick (&window, Qt::Key_F11, Qt::ControlModifier);
    QTest::keyClick (&window, Qt::Key_F12, Qt::ControlModifier);
    QCOMPARE (f11f12Spy.count (), 4);
    QCOMPARE (f11f12Spy.at (0).at (0).toInt (), 11);
    QCOMPARE (f11f12Spy.at (1).at (0).toInt (), 12);
    QCOMPARE (f11f12Spy.at (2).at (0).toInt (), 111);
    QCOMPARE (f11f12Spy.at (3).at (0).toInt (), 112);

    QVERIFY (!settings.contains ("WideGraph/geometry"));
    QTest::keyClick (&window, Qt::Key_Escape);
    QVERIFY (!window.isVisible ());
    QVERIFY (settings.contains ("WideGraph/geometry"));
    auto const savedGeometry = settings.value ("WideGraph/geometry").toByteArray ();
    QVERIFY (!savedGeometry.isEmpty ());

    struct CancelHost final : QWidget
    {
      int cancels {0};
      void keyPressEvent (QKeyEvent * event) override
      {
        if (event->matches (QKeySequence::Cancel)) ++cancels;
        else QWidget::keyPressEvent (event);
      }
    } host;
    host.setAttribute (Qt::WA_DontShowOnScreen);
    WideGraph embedded {&settings, &host};
    QVERIFY (!embedded.isWindow ());
    QCOMPARE (embedded.windowFlags (), QWidget {&host}.windowFlags ());
    host.show ();
    embedded.show ();
    QCoreApplication::processEvents ();
    QTest::keyClick (&embedded, Qt::Key_Escape);
    QVERIFY (embedded.isVisible ());
    QCOMPARE (host.cancels, 1);
    embedded.saveSettings ();
    QCOMPARE (settings.value ("WideGraph/geometry").toByteArray (), savedGeometry);
  }

  void adsDropTargetsStayCenteredDuringDrag ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    QMainWindow mainWindow;
    mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
    mainWindow.setCentralWidget (new QWidget {&mainWindow});
    WideGraphHost host {mainWindow, settings};
    mainWindow.resize (876, 500);
    mainWindow.show ();

    // Windows detaches the overlays and crosses from the manager during setup.
    QList<ads::CDockOverlay *> overlays;
    QList<ads::CDockOverlayCross *> crosses;
    for (auto * widget : QApplication::allWidgets ())
      {
        if (auto * overlay = qobject_cast<ads::CDockOverlay *> (widget)) overlays.append (overlay);
        if (auto * cross = qobject_cast<ads::CDockOverlayCross *> (widget)) crosses.append (cross);
      }
    QCOMPARE (overlays.size (), 2);
    QCOMPARE (crosses.size (), 2);
#ifdef Q_OS_WIN
    QList<QWidget *> overlayWindows;
    for (auto * overlay : overlays) overlayWindows.append (overlay);
    for (auto * cross : crosses) overlayWindows.append (cross);
    for (auto * overlay : overlayWindows)
      {
        QVERIFY (!overlay->parentWidget ());
        QVERIFY (overlay->testAttribute (Qt::WA_ShowWithoutActivating));
        QVERIFY (overlay->windowFlags ().testFlag (Qt::WindowDoesNotAcceptFocus));
        QVERIFY (overlay->windowFlags ().testFlag (Qt::WindowStaysOnTopHint));
      }
#endif
    auto const center = host.manager->mapToGlobal (host.manager->rect ().center ());
    for (auto * overlay : overlays)
      {
        overlay->setAllowedAreas (ads::AllDockAreas);
        QCOMPARE (overlay->allowedAreas (), ads::TopDockWidgetArea | ads::BottomDockWidgetArea);
        overlay->showOverlay (host.manager, center);
        auto const cross = std::find_if (crosses.cbegin (), crosses.cend (),
                                         [] (auto * widget) { return widget->isVisible (); });
        QVERIFY (cross != crosses.cend ());
        (*cross)->layout ()->activate ();

        ads::DockWidgetAreas targets;
        for (auto * indicator : (*cross)->findChildren<QWidget *> (QString {}, Qt::FindDirectChildrenOnly))
          {
            if (!indicator->isVisible ()) continue;
            auto const y = indicator->mapToGlobal (indicator->rect ().center ()).y ();
            auto const area = y < center.y () ? ads::TopDockWidgetArea : ads::BottomDockWidgetArea;
            QVERIFY (!targets.testFlag (area));
            targets |= area;
            auto const offset = indicator->width () / 4;
            for (int dx : {-offset, offset})
              {
                QPoint const pos {center.x () + dx, y};
                // Qt-ADS refreshes the outer areas on each move. Release can precede the next layout pass.
                overlay->setAllowedAreas (ads::OuterDockAreas);
                QCOMPARE (overlay->showOverlay (host.manager, pos), area);
                QCOMPARE (overlay->dropAreaUnderCursor (pos), area);
              }
          }
        QCOMPARE (targets, ads::TopDockWidgetArea | ads::BottomDockWidgetArea);
        QCOMPARE (overlay->allowedAreas (), targets);
        overlay->hideOverlay ();
      }
  }

  void adsRestoresReachableFloatingGeometry ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    auto const available = QApplication::primaryScreen ()->availableGeometry ();
    QRect savedFrame;
    {
      QMainWindow mainWindow;
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      host.workspace.resetLayout ();
      auto * floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      floating->setAttribute (Qt::WA_DontShowOnScreen);
      floating->move (available.topLeft () + QPoint {-150, 100});
      savedFrame = floating->frameGeometry ();
      QVERIFY (savedFrame.left () < available.left ());
      QVERIFY (savedFrame.intersected (available).width () >= 48);
      host.workspace.saveLayout (settings);
    }
    {
      QMainWindow mainWindow;
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      QVERIFY (host.workspace.restoreLayout (settings));
      QVERIFY (host.dock->isClosed ());
      auto * floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      floating->setAttribute (Qt::WA_DontShowOnScreen);
      DockWorkspace::ensureVisible (host.dock);
      QCOMPARE (floating->frameGeometry (), savedFrame);
    }
  }

  void adsDockHostMigrationPersistenceEscapeAndReset ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    auto const originalAppName = QApplication::applicationName ();
    QApplication::setApplicationName (QStringLiteral ("WSJT-X - Rig1"));
    struct AppNameGuard {
      QString previous;
      ~AppNameGuard () { QApplication::setApplicationName (previous); }
    } appNameGuard {originalAppName};

    QSize const legacySize {std::min (900, QApplication::primaryScreen ()->availableGeometry ().width ()), 320};
    QByteArray legacyGeometry;
    {
      WideGraph legacy {&settings};
      legacy.setAttribute (Qt::WA_DontShowOnScreen);
      legacy.resize (legacySize);
      legacy.saveSettings ();
      legacyGeometry = settings.value ("WideGraph/geometry").toByteArray ();
      QVERIFY (!legacyGeometry.isEmpty ());
    }

    // 1. First upgrade (empty state) migrates to floating with legacy geometry.
    QByteArray dockedState;
    {
      struct CancelMainWindow final : QMainWindow
      {
        int cancels {0};
        void keyPressEvent (QKeyEvent * event) override
        {
          if (event->matches (QKeySequence::Cancel)) ++cancels;
          else QMainWindow::keyPressEvent (event);
        }
      } mainWindow;
      mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      QVERIFY (host.manager && host.dock && host.wideGraph);
      QCOMPARE (host.dock->objectName (), QStringLiteral ("wideGraphDock"));
      QVERIFY (!host.wideGraph->isWindow ());
      QVERIFY (DockWorkspace::isHidden (host.dock));

      QVERIFY (!host.workspace.restoreLayout (settings));
      QVERIFY (host.dock->isInFloatingContainer ());
      QVERIFY (host.dock->isClosed ());
      QCOMPARE (host.dock->windowTitle (), QStringLiteral ("WSJT-X - Rig1 - Wide Graph"));
      auto * floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      QCOMPARE (floating->parentWidget (), nullptr);
      QVERIFY (floating->windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));
      floating->setAttribute (Qt::WA_DontShowOnScreen);
      QCOMPARE (floating->size (), legacySize);

      // Floating Escape closes the dock, persists waterfall settings immediately,
      // leaves legacy WideGraph/geometry untouched, and does not reach MainWindow.
      DockWorkspace::ensureVisible (host.dock);
      QCoreApplication::processEvents ();
      QVERIFY (!host.dock->isClosed ());
      QVERIFY (host.dock->isFloating ());
      QCOMPARE (host.wideGraph->window (), floating);
      auto * fStart = host.wideGraph->findChild<QSpinBox *> ("fStartSpinBox");
      QVERIFY (fStart);
      fStart->setValue (300);
      QTest::keyClick (host.wideGraph, Qt::Key_Escape);
      QVERIFY (host.dock->isClosed ());
      QCOMPARE (settings.value ("WideGraph/StartFreq").toInt (), 300);
      QCOMPARE (settings.value ("WideGraph/geometry").toByteArray (), legacyGeometry);
      QCOMPARE (mainWindow.cancels, 0);

      DockWorkspace::ensureVisible (host.dock);
      floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      floating->setAttribute (Qt::WA_DontShowOnScreen);
      floating->hide ();
      QVERIFY (!host.dock->isClosed ());
      QVERIFY (floating->isHidden ());
      DockWorkspace::ensureVisible (host.dock);
      QVERIFY (floating->isVisible ());

      floating->setWindowState (Qt::WindowMinimized);
      QVERIFY (floating->isMinimized ());
      DockWorkspace::ensureVisible (host.dock);
      QVERIFY (!floating->isMinimized ());
      QVERIFY (floating->isVisible ());

      // Showing or activating an already maximized window must preserve its size.
      floating->showMaximized ();
      QTRY_VERIFY (floating->isMaximized ());
      DockWorkspace::ensureVisible (host.dock);
      QVERIFY (floating->isMaximized ());
      DockWorkspace::activate (host.dock);
      QVERIFY (floating->isMaximized ());
      floating->showNormal ();
      QCoreApplication::processEvents ();

      // Docking into Bottom area updates the title and lets Escape propagate to MainWindow.
      host.manager->addDockWidget (ads::BottomDockWidgetArea, host.dock);
      mainWindow.show ();
      DockWorkspace::ensureVisible (host.dock);
      QCoreApplication::processEvents ();
      QVERIFY (!host.dock->isFloating ());
      QCOMPARE (host.wideGraph->window (), &mainWindow);
      QCOMPARE (host.dock->windowTitle (), QStringLiteral ("Wide Graph"));
      QTest::keyClick (host.wideGraph, Qt::Key_Escape);
      QVERIFY (!host.dock->isClosed ());
      QCOMPARE (mainWindow.cancels, 1);

      // hide() followed by ensureVisible() keeps the docked placement.
      DockWorkspace::hide (host.dock);
      QVERIFY (host.dock->isClosed ());
      QVERIFY (DockWorkspace::isHidden (host.dock));
      DockWorkspace::ensureVisible (host.dock);
      QVERIFY (!host.dock->isClosed ());
      QVERIFY (!DockWorkspace::isHidden (host.dock));
      QVERIFY (!host.dock->isFloating ());

      // Save with the same ADS version as the original Wide Graph host.
      dockedState = host.manager->saveState (1);
      QVERIFY (!dockedState.isEmpty ());
    }

    // 2. Subsequent launch restores the Bottom-docked state while keeping initial
    //    visibility closed until caller shows it, and resetLayout floats at default size.
    {
      QMainWindow mainWindow;
      mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      auto * const start = host.wideGraph->findChild<QSpinBox *> ("fStartSpinBox");
      QVERIFY (start);
      start->setValue (300);
      settings.setValue ("WideGraph/StartFreq", 500);

      settings.setValue ("MainWindow/adsState", dockedState);
      QVERIFY (host.workspace.restoreLayout (settings));
      QVERIFY (host.dock->isClosed ());
      QVERIFY (!host.dock->isFloating ());
      QCOMPARE (host.dock->windowTitle (), QStringLiteral ("Wide Graph"));
      QCOMPARE (settings.value ("WideGraph/StartFreq").toInt (), 500);

      mainWindow.show ();
      DockWorkspace::ensureVisible (host.dock);
      QCoreApplication::processEvents ();
      QVERIFY (!host.dock->isClosed ());
      QVERIFY (!host.dock->isFloating ());

      host.workspace.resetLayout ();
      QVERIFY (host.dock->isFloating ());
      QVERIFY (!host.dock->isClosed ());
      auto * floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      QVERIFY (floating->size () != legacySize);
      QCOMPARE (host.dock->windowTitle (), QStringLiteral ("WSJT-X - Rig1 - Wide Graph"));
    }

    // 3. Corrupt saved state falls back to floating at legacyGeometry.
    {
      QMainWindow mainWindow;
      mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};

      settings.setValue ("MainWindow/adsState", QByteArrayLiteral ("corrupt-state"));
      QVERIFY (!host.workspace.restoreLayout (settings));
      QVERIFY (host.dock->isInFloatingContainer ());
      QVERIFY (host.dock->isClosed ());
      auto * floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      QCOMPARE (floating->size (), legacySize);
      QCOMPARE (host.dock->windowTitle (), QStringLiteral ("WSJT-X - Rig1 - Wide Graph"));
    }

    // 4. A previously saved sideways docked layout is normalized back to floating on restore.
    QByteArray sidewaysState;
    {
      QMainWindow mainWindow;
      mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      host.manager->addDockWidget (ads::LeftDockWidgetArea, host.dock);
      mainWindow.show ();
      DockWorkspace::ensureVisible (host.dock);
      QCoreApplication::processEvents ();
      sidewaysState = host.manager->saveState (1);
      QVERIFY (!sidewaysState.isEmpty ());
    }
    {
      QMainWindow mainWindow;
      mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      settings.setValue ("MainWindow/adsState", sidewaysState);
      QVERIFY (!host.workspace.restoreLayout (settings));
      QVERIFY (host.dock->isInFloatingContainer ());
      QVERIFY (DockWorkspace::isHidden (host.dock));
      QCOMPARE (host.dock->windowTitle (), QStringLiteral ("WSJT-X - Rig1 - Wide Graph"));
    }
  }

  void adsWorkspaceUsesDraggedPanelAreas ()
  {
    auto const previousWidgets = QApplication::allWidgets ();
    QMainWindow window;
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setCentralWidget (new QWidget {&window});
    DockWorkspace workspace {window};
    auto * vertical = workspace.addPanel ({"vertical", "Vertical", ads::TopDockWidgetArea,
                                           {}, {240, 120}, DockWorkspace::FloatingPlacement::ScreenCenter,
                                           {}, DockWorkspace::EscapePolicy::Propagate}, new QWidget);
    auto * horizontal = workspace.addPanel ({"horizontal", "Horizontal", ads::LeftDockWidgetArea,
                                             {}, {300, 150}, DockWorkspace::FloatingPlacement::ScreenCenter,
                                             {}, DockWorkspace::EscapePolicy::Propagate}, new QWidget);
    auto * manager = workspace.manager ();
    manager->addDockWidget (ads::TopDockWidgetArea, vertical);
    manager->addDockWidget (ads::LeftDockWidgetArea, horizontal);
    DockWorkspace::ensureVisible (vertical);
    DockWorkspace::ensureVisible (horizontal);
    window.resize (800, 600);
    window.show ();

    auto const overlays = newOverlays (previousWidgets);
    QCOMPARE (overlays.size (), 2);

    for (auto * dock : {vertical, horizontal, vertical})
      {
        auto const allowed = dock == vertical ? ads::TopDockWidgetArea : ads::LeftDockWidgetArea;
        auto const rejected = dock == vertical ? ads::LeftDockWidgetArea : ads::TopDockWidgetArea;
        auto * tab = dock->tabWidget ();
        QTest::mousePress (tab, Qt::LeftButton);
        for (auto * overlay : overlays)
          {
            overlay->setAllowedAreas (ads::AllDockAreas);
            overlay->showOverlay (manager, manager->mapToGlobal (manager->rect ().center ()));
            QCOMPARE (overlay->allowedAreas (), ads::DockWidgetAreas {allowed});
            overlay->setAllowedAreas (ads::OuterDockAreas);
            QVERIFY (!overlay->allowedAreas ().testFlag (rejected));
            QVERIFY (overlay->allowedAreas ().testFlag (allowed));
            overlay->hideOverlay ();
          }
        QTest::mouseRelease (tab, Qt::LeftButton);
      }
  }

  void adsCompanionDropTargets ()
  {
    auto const previousWidgets = QApplication::allWidgets ();
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    QMainWindow window;
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setCentralWidget (new QWidget {&window});
    WideGraphHost host {window, settings};
    auto * central = host.manager->findDockWidget ("mainWindowCentral");
    QVERIFY (central);
    auto * roster = host.workspace.addPanel (companion ("Roster"), new QWidget);
    auto * heard = host.workspace.addPanel (companion ("HeardBy"), new QWidget);
    host.manager->addDockWidget (ads::TopDockWidgetArea, host.dock);
    host.manager->addDockWidget (ads::LeftDockWidgetArea, roster);
    host.manager->addDockWidget (ads::RightDockWidgetArea, heard);
    window.resize (1100, 600);
    window.show ();

    auto const overlays = newOverlays (previousWidgets);
    QCOMPARE (overlays.size (), 2);
    for (auto * source : {roster, host.dock, roster})
      {
        auto * tab = source->tabWidget ();
        QTest::mousePress (tab, Qt::LeftButton);
        QVERIFY (!central->dockAreaWidget ()->allowedAreas ().testFlag (ads::CenterDockWidgetArea));
        auto const edges = source == roster ? companion ("Roster").allowedAreas
          : ads::TopDockWidgetArea | ads::BottomDockWidgetArea;
        for (auto * target : {heard->dockAreaWidget (), host.dock->dockAreaWidget ()})
          {
            bool const compatible = source == roster && target == heard->dockAreaWidget ();
            QCOMPARE (target->allowedAreas ().testFlag (ads::CenterDockWidgetArea), compatible);
            auto const title = target->titleBarGeometry ();
            QVERIFY (title.isValid ());
            auto const pos = target->mapToGlobal (title.center ());
            for (auto * overlay : overlays)
              {
                overlay->setAllowedAreas (target->allowedAreas ());
                overlay->showOverlay (target, pos);
                QCOMPARE (overlay->allowedAreas () & ads::OuterDockAreas, edges);
                QCOMPARE (overlay->allowedAreas ().testFlag (ads::CenterDockWidgetArea), compatible);
                // ADS also accepts a drop over the title bar without a center indicator.
                overlay->setAllowedAreas (ads::NoDockWidgetArea);
                QCOMPARE (overlay->dropAreaUnderCursor (pos) == ads::CenterDockWidgetArea, compatible);
                overlay->hideOverlay ();
              }
          }
        QTest::mouseRelease (tab, Qt::LeftButton);
      }
  }

  void adsCompanionDropSurvivesQueuedRelease ()
  {
    auto const previousWidgets = QApplication::allWidgets ();
    QMainWindow window;
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setCentralWidget (new QWidget {&window});
    window.setMinimumWidth (750);
    DockWorkspace workspace {window};
    auto * roster = workspace.addPanel (companion ("Roster"), new QWidget);
    auto * heard = workspace.addPanel (companion ("HeardBy"), new QWidget);
    auto * manager = workspace.manager ();
    auto * target = manager->addDockWidget (ads::RightDockWidgetArea, roster);
    DockWorkspace::ensureVisible (roster);
    DockWorkspace::ensureVisible (heard);
    window.resize (876, 600);
    window.show ();
    QVERIFY (manager->centralWidget ()->width () >= 750);

    auto * source = heard->widget ();
    QTest::mousePress (source, Qt::LeftButton);
    auto const pos = target->mapToGlobal (target->titleBarGeometry ().center ());
    auto const overlays = newOverlays (previousWidgets);
    QCOMPARE (overlays.size (), 2);
    for (auto * overlay : overlays)
      {
        overlay->setAllowedAreas (target->allowedAreas ());
        overlay->showOverlay (target, pos);
      }
    QTest::mouseRelease (source, Qt::LeftButton);
    // Native title-bar drops dispatch pending callbacks before ADS reads
    // the target a second time to commit the drop.
    QCoreApplication::sendPostedEvents (manager, QEvent::MetaCall);
    QVERIFY (target->allowedAreas ().testFlag (ads::CenterDockWidgetArea));
    for (auto * overlay : overlays) overlay->hideOverlay ();
    QCoreApplication::sendPostedEvents (manager, QEvent::MetaCall);
    QVERIFY (!target->allowedAreas ().testFlag (ads::CenterDockWidgetArea));
  }

  void adsWideGraphOnlyUpgrade ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget {&window});
      WideGraphHost host {window, settings};
      host.manager->addDockWidget (ads::BottomDockWidgetArea, host.dock);
      settings.setValue ("MainWindow/adsState", host.manager->saveState (1));
    }

    auto const origin = QApplication::primaryScreen ()->availableGeometry ().topLeft ();
    QWidget legacy;
    legacy.setGeometry (QRect {origin + QPoint {40, 60}, QSize {393, 241}});
    auto rosterSpec = companion ("ActiveStations");
    rosterSpec.legacyGeometryKey = "ActiveStations/window/geometry";
    settings.setValue (rosterSpec.legacyGeometryKey, legacy.saveGeometry ());
    auto const position = origin + QPoint {72, 84};
    settings.setValue ("HeardBy/window/pos", position);
    settings.setValue ("LiveCQView/geometry", legacy.saveGeometry ());
    settings.setValue ("LiveCQView/userWidth", 457);
    QMainWindow window;
    window.setCentralWidget (new QWidget {&window});
    WideGraphHost host {window, settings};
    auto * roster = host.workspace.addPanel (rosterSpec, new QWidget);
    auto * heard = host.workspace.addPanel (companion ("HeardBy"), new QWidget);
    auto * live = host.workspace.addPanel (companion ("LiveCQView"), new QWidget);
    host.workspace.restoreLayout (settings);
    QVERIFY (host.dock->dockContainer () == host.manager);
    for (auto * dock : {roster, heard, live})
      {
        QVERIFY (dock->isClosed ());
        QVERIFY (dock->floatingDockContainer ());
        QCOMPARE (dock->floatingDockContainer ()->dockWidgets ().size (), 1);
      }
    QCOMPARE (roster->floatingDockContainer ()->size (), legacy.size ());
    QCOMPARE (heard->floatingDockContainer ()->pos (), position);
    QCOMPARE (live->floatingDockContainer ()->size (), QSize (457, legacy.height ()));
  }

  void adsCompanionFloatingGeometry ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    QMainWindow window;
    window.setCentralWidget (new QWidget {&window});
    DockWorkspace workspace {window};
    auto astroSpec = companion ("Astro");
    astroSpec.legacyGeometryKey.clear ();
    astroSpec.title = "Astronomical Data";
    astroSpec.tabTitle = "Astro";
    auto * astro = workspace.addPanel (astroSpec, new QWidget);
    auto * log = workspace.addPanel (companion ("Log"), new QWidget);
    auto const position = QApplication::primaryScreen ()->availableGeometry ().topLeft () + QPoint {46, 54};
    settings.setValue ("Astro/window/pos", position);
    workspace.restoreLayout (settings);
    QCOMPARE (astro->floatingDockContainer ()->pos (), position);
    DockWorkspace::ensureVisible (astro);
    DockWorkspace::ensureVisible (log);
    astro->floatingDockContainer ()->move (position + QPoint {10, 12});
    log->floatingDockContainer ()->resize (410, 270);
    DockWorkspace::saveFloatingGeometry (astro, settings);
    DockWorkspace::saveFloatingGeometry (log, settings);
    auto const saved = settings.value ("Log/geometry").toByteArray ();
    QCOMPARE (saved, log->floatingDockContainer ()->saveGeometry ());
    auto const moved = astro->floatingDockContainer ()->pos ();
    QCOMPARE (settings.value ("Astro/window/pos").toPoint (), moved);

    workspace.manager ()->addDockWidgetTabToArea (log, astro->dockAreaWidget ());
    astro->floatingDockContainer ()->resize (510, 310);
    DockWorkspace::saveFloatingGeometry (log, settings);
    QCOMPARE (settings.value ("Log/geometry").toByteArray (), saved);
    workspace.manager ()->addDockWidget (ads::RightDockWidgetArea, astro);
    QCOMPARE (astro->windowTitle (), astroSpec.tabTitle);
    DockWorkspace::saveFloatingGeometry (astro, settings);
    QCOMPARE (settings.value ("Astro/window/pos").toPoint (), moved);
  }

  void adsCompanionKeepAboveMainWindow ()
  {
    QMainWindow window;
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setCentralWidget (new QWidget {&window});
    DockWorkspace workspace {window};
    auto * astro = workspace.addPanel (companion ("Astro"), new QWidget);
    auto * log = workspace.addPanel (companion ("Log"), new QWidget);
    window.show ();
    DockWorkspace::ensureVisible (astro);
    DockWorkspace::ensureVisible (log);

    auto * astroFloating = astro->floatingDockContainer ();
    auto * logFloating = log->floatingDockContainer ();
    QVERIFY (astroFloating && logFloating);
    QVERIFY (!astroFloating->parentWidget ());
    QVERIFY (astroFloating->windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));
    QVERIFY (!astroFloating->windowFlags ().testFlag (Qt::WindowStaysOnTopHint));

    auto const beforeGeometry = astroFloating->geometry ();
    workspace.setFloatingKeepAboveMainWindow (astro, true);
    QVERIFY (DockWorkspace::floatingKeepAboveMainWindow (astro));
    QCOMPARE (astroFloating->parentWidget (), static_cast<QWidget *> (workspace.manager ()));
    QVERIFY (!astroFloating->windowFlags ().testFlag (Qt::WindowStaysOnTopHint));
    QVERIFY (!astroFloating->windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));
    QVERIFY (astroFloating->isVisible ());
    QCOMPARE (astroFloating->geometry (), beforeGeometry);
    QVERIFY (!logFloating->parentWidget ());

    // Tabbing onto another floating container keeps it above MainWindow while Astro stays open.
    workspace.manager ()->addDockWidgetTabToArea (astro, log->dockAreaWidget ());
    QCOMPARE (logFloating->parentWidget (), static_cast<QWidget *> (workspace.manager ()));
    astro->closeDockWidget ();
    QVERIFY (!logFloating->parentWidget ());
    QVERIFY (logFloating->windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));

    DockWorkspace::ensureVisible (astro);
    QCOMPARE (logFloating->parentWidget (), static_cast<QWidget *> (workspace.manager ()));
    workspace.manager ()->addDockWidget (ads::RightDockWidgetArea, astro);
    QVERIFY (!logFloating->parentWidget ());

    workspace.resetLayout ();
    QVERIFY (astro->isFloating () && astro->floatingDockContainer ());
    QCOMPARE (astro->floatingDockContainer ()->parentWidget (), static_cast<QWidget *> (workspace.manager ()));
    QVERIFY (!log->floatingDockContainer ()->parentWidget ());

    workspace.setFloatingKeepAboveMainWindow (astro, false);
    QVERIFY (!DockWorkspace::floatingKeepAboveMainWindow (astro));
    QVERIFY (!astro->floatingDockContainer ()->parentWidget ());
    QVERIFY (astro->floatingDockContainer ()->windowFlags ().testFlag (Qt::WindowMinimizeButtonHint));
  }

  void adsCompanionTabs_data ()
  {
    QTest::addColumn<bool> ("floating");
    QTest::newRow ("docked") << false;
    QTest::newRow ("floating") << true;
  }

  void adsCompanionTabs ()
  {
    QFETCH (bool, floating);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget {&window});
      DockWorkspace workspace {window};
      auto * roster = workspace.addPanel (companion ("Roster"), new QWidget);
      auto * heard = workspace.addPanel (companion ("HeardBy"), new QWidget);
      auto * live = workspace.addPanel (companion ("LiveCQView"), new QWidget);
      if (!floating) workspace.manager ()->addDockWidget (ads::RightDockWidgetArea, roster);
      DockWorkspace::ensureVisible (roster);
      auto * area = roster->dockAreaWidget ();
      workspace.manager ()->addDockWidgetTabToArea (heard, area);
      workspace.manager ()->addDockWidgetTabToArea (live, area);
      DockWorkspace::hide (live);
      area->setCurrentDockWidget (roster);
      if (floating)
        {
          auto * frame = roster->floatingDockContainer ();
          QVERIFY (frame);
          frame->resize (420, 250);
          frame->move (QApplication::primaryScreen ()->virtualGeometry ().topRight () + QPoint {100, 0});
        }
      workspace.saveLayout (settings);
    }

    QMainWindow window;
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setCentralWidget (new QWidget {&window});
    DockWorkspace workspace {window};
    auto * live = workspace.addPanel (companion ("LiveCQView"), new QWidget);
    auto * heard = workspace.addPanel (companion ("HeardBy"), new QWidget);
    auto * roster = workspace.addPanel (companion ("Roster"), new QWidget);
    QVERIFY (workspace.restoreLayout (settings));
    window.show ();
    DockWorkspace::ensureVisible (roster);
    DockWorkspace::ensureVisible (heard);
    workspace.restoreTabSelection ();
    auto * area = roster->dockAreaWidget ();
    QVERIFY (area);
    QList<ads::CDockWidget *> const savedOrder {roster, heard, live};
    QCOMPARE (area->dockWidgets (), savedOrder);
    QCOMPARE (area->currentDockWidget (), roster);
    QCOMPARE (roster->isInFloatingContainer (), floating);
    QVERIFY (live->isClosed ());
    if (floating)
      {
        auto * frame = roster->floatingDockContainer ();
        QVERIFY (frame);
        QCOMPARE (frame->windowTitle (), roster->windowTitle ());
        area->setCurrentDockWidget (heard);
        QCOMPARE (frame->windowTitle (), heard->windowTitle ());
        area->setCurrentDockWidget (roster);
        QVERIFY (QApplication::primaryScreen ()->availableGeometry ().contains (frame->frameGeometry ().topLeft ()));
      }
    QTest::keyClick (roster->widget (), Qt::Key_Escape);
    QCOMPARE (roster->isClosed (), floating);
    QVERIFY (!heard->isClosed ());
    workspace.resetLayout ();
    QCOMPARE (roster->isClosed (), floating);
    QVERIFY (!heard->isClosed ());
    QVERIFY (live->isClosed ());
    for (auto * dock : {roster, heard, live})
      {
        QVERIFY (dock->floatingDockContainer ());
        QCOMPARE (dock->floatingDockContainer ()->dockWidgets ().size (), 1);
      }
  }

  void adsRejectsIncompatibleSavedTabs_data ()
  {
    QTest::addColumn<bool> ("central");
    QTest::newRow ("central") << true;
    QTest::newRow ("spectrum") << false;
  }

  void adsRejectsIncompatibleSavedTabs ()
  {
    QFETCH (bool, central);
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget {&window});
      WideGraphHost host {window, settings};
      auto * roster = host.workspace.addPanel (companion ("Roster"), new QWidget);
      host.manager->addDockWidget (ads::BottomDockWidgetArea, host.dock);
      auto * target = central ? host.manager->findDockWidget ("mainWindowCentral") : host.dock;
      QVERIFY (target);
      host.manager->addDockWidgetTabToArea (roster, target->dockAreaWidget ());
      DockWorkspace::hide (roster);
      host.workspace.saveLayout (settings);
    }
    QMainWindow window;
    window.setCentralWidget (new QWidget {&window});
    WideGraphHost host {window, settings};
    auto * roster = host.workspace.addPanel (companion ("Roster"), new QWidget);
    QVERIFY (!host.workspace.restoreLayout (settings));
    auto * controls = host.manager->findDockWidget ("mainWindowCentral");
    QVERIFY (controls && controls->dockAreaWidget ());
    QCOMPARE (controls->dockAreaWidget ()->dockWidgetsCount (), 1);
    QVERIFY (roster->isClosed () && roster->isInFloatingContainer ());
    QVERIFY (roster->dockAreaWidget () != host.dock->dockAreaWidget ());
  }

  void adsWorkspaceRestoresAndResetsEachPanel ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    auto const verticalSpec = DockWorkspace::PanelSpec {
      "vertical", "Vertical", ads::TopDockWidgetArea, {}, {240, 120},
      DockWorkspace::FloatingPlacement::ScreenCenter, {}, DockWorkspace::EscapePolicy::Propagate};
    auto const horizontalSpec = DockWorkspace::PanelSpec {
      "horizontal", "Horizontal", ads::LeftDockWidgetArea, {}, {300, 150},
      DockWorkspace::FloatingPlacement::ScreenCenter, {}, DockWorkspace::EscapePolicy::Propagate};
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget {&window});
      DockWorkspace workspace {window};
      auto * vertical = workspace.addPanel (verticalSpec, new QWidget);
      auto * horizontal = workspace.addPanel (horizontalSpec, new QWidget);
      workspace.manager ()->addDockWidget (ads::TopDockWidgetArea, vertical);
      workspace.manager ()->addDockWidget (ads::LeftDockWidgetArea, horizontal);
      workspace.saveLayout (settings);
      QVERIFY (!settings.value ("MainWindow/adsState").toByteArray ().isEmpty ());
    }
    {
      QMainWindow window;
      window.setAttribute (Qt::WA_DontShowOnScreen);
      window.setCentralWidget (new QWidget {&window});
      DockWorkspace workspace {window};
      auto * horizontal = workspace.addPanel (horizontalSpec, new QWidget);
      auto * vertical = workspace.addPanel (verticalSpec, new QWidget);
      QVERIFY (workspace.restoreLayout (settings));
      QVERIFY (vertical->isClosed () && !vertical->isInFloatingContainer ());
      QVERIFY (horizontal->isClosed () && !horizontal->isInFloatingContainer ());

      workspace.resetLayout ();
      QVERIFY (vertical->isFloating () && !vertical->isClosed ());
      QVERIFY (horizontal->isFloating () && !horizontal->isClosed ());
      QCOMPARE (vertical->floatingDockContainer ()->size (), verticalSpec.floatingSize);
      QCOMPARE (horizontal->floatingDockContainer ()->size (), horizontalSpec.floatingSize);
      QTest::keyClick (vertical, Qt::Key_Escape);
      QVERIFY (!vertical->isClosed ());
    }
    {
      QMainWindow window;
      window.setCentralWidget (new QWidget {&window});
      DockWorkspace workspace {window};
      auto bottomSpec = verticalSpec;
      bottomSpec.allowedAreas = ads::BottomDockWidgetArea;
      auto * vertical = workspace.addPanel (bottomSpec, new QWidget);
      auto * horizontal = workspace.addPanel (horizontalSpec, new QWidget);
      QVERIFY (!workspace.restoreLayout (settings));
      QVERIFY (vertical->isClosed () && vertical->isInFloatingContainer ());
      QVERIFY (horizontal->isClosed () && !horizontal->isInFloatingContainer ());
    }
  }

  void autoBinsAcrossDockingAndRestart ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/BinsPerPixel", 5);
    settings.setValue ("WideGraph/HideControls", true);
    int target;
    QString manualTip;
    QString autoTip;
    {
      QMainWindow mainWindow;
      mainWindow.setAttribute (Qt::WA_DontShowOnScreen);
      mainWindow.setCentralWidget (new QWidget {&mainWindow});
      WideGraphHost host {mainWindow, settings};
      auto& graph = *host.wideGraph;
      graph.setMode ("FT8");
      graph.setPeriod (15, 6912);
      auto * automatic = graph.findChild<QCheckBox *> ("cbAutoBins");
      auto * bins = graph.findChild<QSpinBox *> ("bppSpinBox");
      auto * start = graph.findChild<QSpinBox *> ("fStartSpinBox");
      QVERIFY (automatic && bins && start);
      QVERIFY (!automatic->isChecked ());
      manualTip = automatic->toolTip ();
      QVERIFY (!manualTip.isEmpty ());
      QVERIFY (bins->isEnabled ());
      mainWindow.resize (700, 600);
      mainWindow.show ();
      QVERIFY (!host.workspace.restoreLayout (settings));
      auto * floating = host.dock->floatingDockContainer ();
      QVERIFY (floating);
      floating->setAttribute (Qt::WA_DontShowOnScreen);
      DockWorkspace::ensureVisible (host.dock);
      floating->resize (900, 320);
      QTRY_VERIFY (graph.Fmax () > 3100);
      target = graph.Fmax ();
      floating->resize (700, 320);
      QTRY_VERIFY (graph.Fmax () < target);
      QCOMPARE (bins->value (), 5);
      floating->resize (900, 320);
      QTRY_COMPARE (graph.Fmax (), target);
      automatic->click ();
      QVERIFY (!bins->isEnabled ());
      autoTip = automatic->toolTip ();
      QVERIFY (autoTip.contains (QLocale ().toString (target)));
      floating->resize (700, 320);
      QTRY_VERIFY (bins->value () > 5);
      QVERIFY (graph.Fmax () > target);
      QCOMPARE (automatic->toolTip (), autoTip);
      floating->resize (900, 320);
      QTRY_COMPARE (graph.Fmax (), target);
      host.manager->addDockWidget (ads::BottomDockWidgetArea, host.dock);
      DockWorkspace::ensureVisible (host.dock);
      QTRY_VERIFY (!host.dock->isFloating () && bins->value () > 5);
      QVERIFY (graph.Fmax () >= target);
      int const narrowBins = bins->value ();
      graph.findChild<QCheckBox *> ("cbControls")->click ();
      QTRY_VERIFY (bins->isVisible () && bins->width () >= bins->sizeHint ().width ()
                   && bins->height () >= bins->sizeHint ().height ());
      QVERIFY (automatic->isVisible () && automatic->width () >= automatic->sizeHint ().width ());
      auto * spectrum = graph.findChild<QComboBox *> ("spec2dComboBox");
      QVERIFY (spectrum);
      QTRY_VERIFY (spectrum->geometry ().left () > automatic->geometry ().right ()
                   || spectrum->geometry ().top () > automatic->geometry ().bottom ());
      start->setValue (1000);
      QCOMPARE (graph.nStartFreq (), 1000);
      QVERIFY (bins->value () < narrowBins && graph.Fmax () >= target);
      start->setValue (0);
      graph.setPeriod (120, 40960);
      QVERIFY (bins->value () > narrowBins && graph.Fmax () >= target);
      graph.setPeriod (15, 6912);
      mainWindow.resize (1100, 600);
      QTRY_VERIFY (bins->value () < narrowBins);
      QVERIFY (graph.Fmax () >= target);
      for (int width : {1100, 845, 800, 700})
        {
          mainWindow.resize (width, 600);
          QTRY_COMPARE (graph.width (), width);
          QTRY_COMPARE (bins->parentWidget ()->width (), width);
          QTRY_COMPARE (bins->parentWidget ()->height (), bins->parentWidget ()->sizeHint ().height ());
          QTRY_VERIFY (bins->width () >= bins->sizeHint ().width ());
        }
      QTRY_COMPARE (bins->value (), narrowBins);
      graph.saveSettings ();
      QCOMPARE (settings.value ("WideGraph/BinsPerPixel").toInt (), 5);
    }
    WideGraph restored {&settings};
    restored.setAttribute (Qt::WA_DontShowOnScreen);
    restored.resize (700, 320);
    restored.show ();
    auto * automatic = restored.findChild<QCheckBox *> ("cbAutoBins");
    auto * bins = restored.findChild<QSpinBox *> ("bppSpinBox");
    QVERIFY (automatic->isChecked () && !bins->isEnabled ());
    QVERIFY (restored.Fmax () >= target);
    QCOMPARE (automatic->toolTip (), autoTip);
    automatic->click ();
    QCOMPARE (automatic->toolTip (), manualTip);
    QVERIFY (bins->isEnabled ());
    QCOMPARE (bins->value (), 5);
    QCOMPARE (restored.Fmax (), 2563);
    restored.saveSettings ();
    QCOMPARE (settings.value ("WideGraph/AutoEndHz").toInt (), 0);
  }

  void hidpiScaleAndWaterfallTimestamps ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/BinsPerPixel", 4);
    settings.setValue ("WideGraph/HideControls", true);
    WideGraph window {&settings};
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    QVERIFY (plotter);
    plotter->setMode ("FT8");
    plotter->setNsps (15, 6912);
    plotter->setCurrent (false);
    plotter->setCumulative (false);
    plotter->setLinearAvg (false);
    plotter->setReference (false);
    plotter->setQ65_Sync (false);
    plotter->setFlatten (false, false);
    plotter->setWaterfallAvg (2);
    plotter->setBars (false);
    plotter->setTimestamp (1);
    plotter->setDiskUTC (123456);
    plotter->setDataFromDisk (true);
    plotter->setRxBand ("40m");
    window.resize (800, 380);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    QCoreApplication::processEvents ();

    int const labelHeight = plotter->fontMetrics ().height ();
    std::array<float, MAX_SCREENSIZE> values {};
    values.fill (1.1e30f);
    plotter->draw (values.data (), true, false);
    values.fill (0.f);
    values[300] = 1000.f;
    for (int row = 0; row < labelHeight; ++row) {
      plotter->draw (values.data (), true, false);
    }

    window.findChild<QCheckBox *> ("cbAutoBins")->click ();
    window.resize (400, 380);
    QCOMPARE (plotter->binsPerPixel (), 8);
    auto const narrow = renderPlot (*plotter);
    int const y = plotter->waterfallTop ();
    QVERIFY (narrow.pixel (150, y) != narrow.pixel (149, y));
    QCOMPARE (narrow.pixel (300, y), narrow.pixel (149, y));
    values[300] = 0;
    values[150] = 1000.f;
    plotter->draw (values.data (), true, false);
    window.resize (800, 380);
    QCOMPARE (plotter->binsPerPixel (), 4);
    auto const wide = renderPlot (*plotter);
    QCOMPARE (wide.pixel (300, y), wide.pixel (300, y + 1));
    QVERIFY (wide.pixel (300, y) != wide.pixel (150, y));

    qreal const dpr = std::max<qreal> (1.0, plotter->devicePixelRatioF ());
    QImage image (static_cast<int> (std::ceil (plotter->width () * dpr)),
                  static_cast<int> (std::ceil (plotter->height () * dpr)),
                  QImage::Format_RGB32);
    image.setDevicePixelRatio (dpr);
    image.fill (Qt::black);
    plotter->render (&image, {}, {}, QWidget::DrawWindowBackground);

    // Verify zero fractional-DPR waterfall scroll drift: the green separator sits
    // at exact logical row waterfallTop() + labelHeight.
    int const sepLogicalY = plotter->waterfallTop () + labelHeight + 1;
    int const sepPhysicalY = std::clamp (static_cast<int> (std::floor ((sepLogicalY + 0.5) * dpr)),
                                         0, image.height () - 1);
    QCOMPARE (image.pixelColor (static_cast<int> (20 * dpr), sepPhysicalY), QColor {Qt::green});

    // Verify timestamp glyphs are present above the separator line.
    int const wfTopPhys = static_cast<int> (std::floor (plotter->waterfallTop () * dpr));
    int const sepTopPhys = static_cast<int> (std::floor (sepLogicalY * dpr));
    bool sawTimestampInk = false;
    for (int py = wfTopPhys; py < sepTopPhys && !sawTimestampInk; ++py) {
      for (int px = 0; px < std::min (image.width (), static_cast<int> (200 * dpr)); ++px) {
        if (image.pixelColor (px, py) != QColor {Qt::black}) {
          sawTimestampInk = true;
          break;
        }
      }
    }
    QVERIFY (sawTimestampInk);

    if (dpr >= 2.0) {
      int const scale = static_cast<int> (std::floor (dpr));
      auto const countSubPixels = [&] (QRect logicalRect) {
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
      };
      int const scaleSubPixels = countSubPixels (QRect {0, 0, plotter->width () - 1, 29});
      int const tsSubPixels = countSubPixels (QRect {0, plotter->waterfallTop (), 200, labelHeight - 1});
      QVERIFY2 (scaleSubPixels > 50, qPrintable (QString {"WideGraph scale lacked 2x detail: %1"}.arg (scaleSubPixels)));
      QVERIFY2 (tsSubPixels > 20, qPrintable (QString {"Waterfall timestamp lacked 2x detail: %1"}.arg (tsSubPixels)));
    }
  }

  void startChangesDoNotSmearFlattenedRows ()
  {
    auto const makePlot = [] (QSettings& settings, int startHz, int bpp, int width, int height) {
      settings.setValue ("WideGraph/BinsPerPixel", bpp);
      settings.setValue ("WideGraph/StartFreq", startHz);
      settings.setValue ("WideGraph/HideControls", true);
      settings.setValue ("WideGraph/Flatten", true);
      settings.setValue ("WideGraph/UseRef", false);
      settings.setValue ("WideGraph/Percent2D", 30);
      auto window = std::make_unique<WideGraph> (&settings);
      window->setAttribute (Qt::WA_DontShowOnScreen);
      window->resize (width, height);
      window->show ();
      QCoreApplication::processEvents ();
      auto * plotter = window->findChild<CPlotter *> ("widePlot");
      plotter->setMode ("FT8");
      plotter->setNsps (15, 6912);
      plotter->setCurrent (true);
      plotter->setCumulative (false);
      plotter->setLinearAvg (false);
      plotter->setReference (false);
      plotter->setQ65_Sync (false);
      plotter->setFlatten (true, false);
      plotter->setWaterfallAvg (15);
      plotter->setPlotGain (0);
      plotter->setPlotZero (50);
      plotter->setPlot2dGain (0);
      plotter->setPlot2dZero (20);
      plotter->setBars (false);
      plotter->setTimestamp (0);
      return std::pair {std::move (window), plotter};
    };

    double const df = 1500.0 / 2048.0;

    // 1. Decreasing Start exposes missing low frequencies (500 -> 0 Hz).
    {
      QTemporaryDir directory;
      QVERIFY (directory.isValid ());
      QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
      auto [window, plotter] = makePlot (settings, 500, 5, 1400, 320);
      std::array<float, MAX_SCREENSIZE> values {};
      int const jz = static_cast<int> (5000.0 / (5 * df));
      std::fill_n (values.begin (), jz, 100.f);
      int const peakPx = static_cast<int> (std::lround ((1500.0 - 500.0) / (5 * df)));
      values[peakPx] = 5000.f;
      plotter->draw (values.data (), true, false);
      plotter->setStartFreq (0);
      auto const image = renderPlot (*plotter);
      int const y = plotter->waterfallTop ();
      int const floorPx = static_cast<int> (std::lround (1000.0 / (5 * df)));
      int const floorPx2 = static_cast<int> (std::lround (3000.0 / (5 * df)));
      int const shiftedPeakPx = static_cast<int> (std::lround (1500.0 / (5 * df)));
      int const missingPx = static_cast<int> (std::lround (200.0 / (5 * df)));
      QColor const floorColor {image.pixel (floorPx, y)};
      QVERIFY (floorColor != QColor {Qt::black});
      QCOMPARE (QColor {image.pixel (missingPx, y)}, QColor {Qt::black});
      QCOMPARE (QColor {image.pixel (floorPx2, y)}, floorColor);
      QVERIFY (QColor {image.pixel (shiftedPeakPx, y)} != floorColor);

      // The 2D Current trace must draw valid data and omit the missing [0, 500 Hz) region.
      int const spectrumTop = plotter->height () * 7 / 10;
      int const spectrumBottom = plotter->height () - 2;
      auto const hasGreenInk = [&] (int px) {
        for (int py = spectrumTop + 2; py < spectrumBottom; ++py) {
          auto const c = QColor {image.pixel (px, py)};
          if (c.green () > c.red () + 40 && c.green () > c.blue () + 40) return true;
        }
        return false;
      };
      QVERIFY (hasGreenInk (floorPx));
      QVERIFY (!hasGreenInk (missingPx));
    }

    // 2. Increasing Start at bpp = 5 pulls the trailing zero at jz = 1365 into view.
    {
      QTemporaryDir directory;
      QVERIFY (directory.isValid ());
      QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
      auto [window, plotter] = makePlot (settings, 0, 5, 1400, 320);
      std::array<float, MAX_SCREENSIZE> values {};
      int const jz = static_cast<int> (5000.0 / (5 * df));
      std::fill_n (values.begin (), jz, 100.f);
      plotter->draw (values.data (), true, false);
      plotter->setStartFreq (500);
      auto const image = renderPlot (*plotter);
      int const y = plotter->waterfallTop ();
      int const floorPx = static_cast<int> (std::lround ((1500.0 - 500.0) / (5 * df)));
      int const nearEdgePx = static_cast<int> (std::lround ((4900.0 - 500.0) / (5 * df)));
      QColor const floorColor {image.pixel (floorPx, y)};
      QVERIFY (floorColor != QColor {Qt::black});
      QCOMPARE (QColor {image.pixel (nearEdgePx, y)}, floorColor);
    }

    // 3. Increasing Start at bpp = 2 crosses the 2048-pixel storage limit (~3000 Hz).
    {
      QTemporaryDir directory;
      QVERIFY (directory.isValid ());
      QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
      auto [window, plotter] = makePlot (settings, 0, 2, 1000, 320);
      std::array<float, MAX_SCREENSIZE> values {};
      values.fill (100.f);
      plotter->draw (values.data (), true, false);
      plotter->setStartFreq (2000);
      auto const image = renderPlot (*plotter);
      int const y = plotter->waterfallTop ();
      int const floorPx = static_cast<int> (std::lround ((2200.0 - 2000.0) / (2 * df)));
      int const floorPx2 = static_cast<int> (std::lround ((2800.0 - 2000.0) / (2 * df)));
      int const missingPx = static_cast<int> (std::lround ((3200.0 - 2000.0) / (2 * df)));
      QColor const floorColor {image.pixel (floorPx, y)};
      QVERIFY (floorColor != QColor {Qt::black});
      QCOMPARE (QColor {image.pixel (floorPx2, y)}, floorColor);
      QCOMPARE (QColor {image.pixel (missingPx, y)}, QColor {Qt::black});
    }
  }

  void hoverGoalpostsMatchSignalBandwidth ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/BinsPerPixel", 4);
    settings.setValue ("WideGraph/StartFreq", 0);
    settings.setValue ("WideGraph/HideControls", true);
    settings.setValue ("WideGraph/Bars", true);
    settings.setValue ("WideGraph/Freq", false);
    settings.setValue ("WideGraph/Flatten", false);
    settings.setValue ("WideGraph/Percent2D", 30);
    WideGraph window {&settings};
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    QVERIFY (plotter);
    plotter->setMode ("FT8");
    plotter->setNsps (15, 6912);
    plotter->setRxFreq (1500);
    plotter->setTxFreq (1800);
    plotter->setCurrent (false);
    plotter->setCumulative (false);
    plotter->setLinearAvg (false);
    plotter->setReference (false);
    plotter->setQ65_Sync (false);
    plotter->setFlatten (false, false);
    plotter->setWaterfallAvg (2);
    plotter->setPlotGain (0);
    plotter->setPlotZero (50);
    plotter->setTimestamp (0);
    plotter->setBars (true);
    window.resize (860, 320);
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    QCoreApplication::processEvents ();

    double const df = 1500.0 / 2048.0;
    auto const drawFt8SignalAt = [&] (double baseHz) {
      std::array<float, MAX_SCREENSIZE> values {};
      values.fill (0.f);
      double const hzPerPx = plotter->binsPerPixel () * df;
      int const startPx = static_cast<int> (std::lround ((baseHz - plotter->startFreq ()) / hzPerPx));
      int const endPx = static_cast<int> (std::lround ((baseHz + 50.0 - plotter->startFreq ()) / hzPerPx));
      for (int px = std::max (0, startPx); px <= std::min (MAX_SCREENSIZE - 1, endPx); ++px) {
        values[px] = 2000.f;
      }
      for (int row = 0; row < 40; ++row) {
        plotter->draw (values.data (), true, false);
      }
    };
    drawFt8SignalAt (1200.0);

    auto const measureHoverSpan = [&] (int hoverX) -> int {
      QPointF const pos {static_cast<qreal> (hoverX), static_cast<qreal> (plotter->waterfallTop () + 20)};
      QMouseEvent move {QEvent::MouseMove, pos, pos, Qt::NoButton, Qt::NoButton, Qt::NoModifier};
      QApplication::sendEvent (plotter, &move);
      QCoreApplication::processEvents ();

      qreal const dpr = std::max<qreal> (1.0, plotter->devicePixelRatioF ());
      QImage image (static_cast<int> (std::ceil (plotter->width () * dpr)),
                    static_cast<int> (std::ceil (plotter->height () * dpr)),
                    QImage::Format_RGB32);
      image.setDevicePixelRatio (dpr);
      image.fill (Qt::black);
      plotter->render (&image, {}, {}, QWidget::DrawWindowBackground);

      // Inspect a row in the lower (unfilled black) portion of the waterfall where only
      // the vertical hover/passband bars appear.
      int const probeLogicalY = plotter->waterfallTop () + 80;
      int const probePhysY = std::clamp (static_cast<int> (std::floor ((probeLogicalY + 0.5) * dpr)),
                                         0, image.height () - 1);
      QVector<double> whiteCentersPx;
      int runStart = -1;
      for (int px = std::max (0, static_cast<int> (std::floor ((hoverX - 2) * dpr))); px <= image.width (); ++px) {
        bool const isWhite = px < image.width () && [&] {
          auto const c = image.pixelColor (px, probePhysY);
          return c.red () > 235 && c.green () > 235 && c.blue () > 235;
        }();
        if (isWhite && runStart < 0) {
          runStart = px;
        } else if (!isWhite && runStart >= 0) {
          whiteCentersPx.append (0.5 * (runStart + (px - 1)));
          runStart = -1;
        }
      }
      if (whiteCentersPx.size () < 2) return 0;
      return static_cast<int> (std::lround ((whiteCentersPx[1] - whiteCentersPx[0]) / dpr));
    };

    int const expectedFt8Bpp4 = qRound (plotter->signalBandwidth () / (4 * df));
    int const hover1200 = static_cast<int> (std::lround (1200.0 / (4 * df)));
    QCOMPARE (measureHoverSpan (hover1200), expectedFt8Bpp4);

    // Clamped m_rxFreq near the right edge of the visible span (narrowed/docked Wide Graph).
    int const fmax = plotter->Fmax ();
    plotter->setRxFreq (fmax - 11);
    QCOMPARE (measureHoverSpan (hover1200), expectedFt8Bpp4);
    plotter->setRxFreq (fmax + 300);
    QCOMPARE (measureHoverSpan (hover1200), expectedFt8Bpp4);

    // Clamped m_rxFreq below Start frequency.
    plotter->setStartFreq (500);
    plotter->setRxFreq (468);
    int const hover1200Start500 = static_cast<int> (std::lround ((1200.0 - 500.0) / (4 * df)));
    QCOMPARE (measureHoverSpan (hover1200Start500), expectedFt8Bpp4);
    plotter->setRxFreq (200);
    QCOMPARE (measureHoverSpan (hover1200Start500), expectedFt8Bpp4);

    // Mode change without a following setNsps/setRxFreq must refresh hover width immediately.
    plotter->setStartFreq (0);
    plotter->setRxFreq (1500);
    plotter->setMode ("JT4");
    plotter->setSubMode (0);
    plotter->setNsps (60, 6912);
    plotter->setMode ("FT8");
    QCOMPARE (measureHoverSpan (hover1200), expectedFt8Bpp4);

    // Submode change (Q65-60A -> Q65-60C, 4x wider) must refresh hover width immediately.
    plotter->setMode ("Q65");
    plotter->setSubMode (0);
    plotter->setNsps (60, 6912);
    plotter->setSubMode (2);
    int const expectedQ65C = qRound (plotter->signalBandwidth () / (4 * df));
    QCOMPARE (measureHoverSpan (hover1200), expectedQ65C);

    // Auto Bins/Pixel resize must keep hover span aligned with the new Hz/pixel.
    plotter->setMode ("FT8");
    plotter->setSubMode (0);
    plotter->setNsps (15, 6912);
    window.findChild<QCheckBox *> ("cbAutoBins")->click ();
    window.resize (430, 320);
    QCoreApplication::processEvents ();
    int const expectedAuto = qRound (plotter->signalBandwidth () / (plotter->binsPerPixel () * df));
    int const hoverAuto = static_cast<int> (std::lround (1200.0 / (plotter->binsPerPixel () * df)));
    QCOMPARE (measureHoverSpan (hoverAuto), expectedAuto);
  }

  void controlRowTransitionIsMonotonicAcrossWidths ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("WideGraph/HideControls", false);

    WideGraph window {&settings};
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.setMode ("FT8");
    window.setPeriod (15, 6912);
    window.resize (1300, 320);
    window.show ();
    QCoreApplication::processEvents ();

    auto * controls = window.findChild<QWidget *> ("controls_widget");
    auto * rows = window.findChild<QBoxLayout *> ("controlRows");
    auto * line2 = window.findChild<QFrame *> ("line_2");
    auto * labPalette = window.findChild<QLabel *> ("labPalette");
    auto * spec2d = window.findChild<QComboBox *> ("spec2dComboBox");
    auto * smooth = window.findChild<QSpinBox *> ("smoSpinBox");
    auto * bins = window.findChild<QSpinBox *> ("bppSpinBox");
    QVERIFY (controls && rows && line2 && labPalette && spec2d && smooth && bins);

    auto const setWidth = [&] (int width) {
      window.resize (width, 320);
      QTRY_COMPARE (controls->width (), width);
      QCoreApplication::processEvents ();
    };

    auto const verifySweep = [&] (char const * label) {
      int const minWidth = controls->minimumWidth ();
      QVERIFY2 (minWidth > 0 && minWidth < 960, label);

      // Direct resize from wide to narrow must not be blocked by full-label minimums.
      int const wideWidth = std::max (1600, 2 * minWidth + 400);
      setWidth (wideWidth);
      QVERIFY2 (rows->direction () == QBoxLayout::LeftToRight, label);
      QVERIFY2 (!labPalette->isHidden (), label);
      QVERIFY2 (!line2->isHidden (), label);

      setWidth (minWidth);
      QVERIFY2 (rows->direction () == QBoxLayout::TopToBottom, label);
      QVERIFY2 (line2->isHidden (), label);

      bool sawSingleRow = false;
      bool sawFullLabels = false;
      int singleRowHeight = 0;
      for (int w = minWidth; w <= wideWidth; w += 20) {
        setWidth (w);
        bool const singleRow = rows->direction () == QBoxLayout::LeftToRight;
        bool const fullLabels = !labPalette->isHidden ();
        if (singleRow) {
          if (!sawSingleRow) singleRowHeight = controls->height ();
          sawSingleRow = true;
          QVERIFY2 (!line2->isHidden (), label);
          QVERIFY2 (controls->height () <= singleRowHeight,
                    qPrintable (QString ("%1 height grew from %2 to %3 at width %4")
                                  .arg (label).arg (singleRowHeight).arg (controls->height ()).arg (w)));
          QVERIFY2 (bins->width () >= bins->sizeHint ().width (), label);
        } else {
          QVERIFY2 (!sawSingleRow,
                    qPrintable (QString ("%1 reverted to two rows at width %2").arg (label).arg (w)));
          QVERIFY2 (line2->isHidden (), label);
        }
        if (fullLabels) {
          QVERIFY2 (singleRow,
                    qPrintable (QString ("%1 enabled full labels while wrapped at width %2").arg (label).arg (w)));
          sawFullLabels = true;
        } else {
          QVERIFY2 (!sawFullLabels,
                    qPrintable (QString ("%1 reverted to compact labels at width %2").arg (label).arg (w)));
        }
      }
      QVERIFY2 (sawSingleRow && sawFullLabels, label);
    };

    verifySweep ("FT8/Cumulative");

    // Showing Smooth (Linear Avg) widens the spectrum group; transitions must stay monotonic.
    spec2d->setCurrentIndex (2);
    QCoreApplication::processEvents ();
    QVERIFY (!smooth->isHidden ());
    verifySweep ("FT8/LinearAvg");

    // Switching back and testing JTTY (adds Tx on call) and FST4 (hides Time stamp).
    spec2d->setCurrentIndex (1);
    window.setMode ("JTTY");
    QCoreApplication::processEvents ();
    verifySweep ("JTTY/Cumulative");

    window.setMode ("FST4");
    QCoreApplication::processEvents ();
    verifySweep ("FST4/Cumulative");

    // Larger fonts must preserve the ordering of wrapping and full-label transitions.
    QFont largerFont = window.font ();
    largerFont.setPixelSize (std::max (16, window.fontMetrics ().height () + 2));
    window.setFont (largerFont);
    window.setMode ("FT8");
    spec2d->setCurrentIndex (1);
    QCoreApplication::processEvents ();
    verifySweep ("FT8/LargerFont");

    spec2d->setCurrentIndex (2);
    QCoreApplication::processEvents ();
    verifySweep ("FT8/LargerFont/LinearAvg");

    // Diagonal resizes crossing the wrap boundary must tile plot and controls without gap or overlap.
    auto * plotter = window.findChild<CPlotter *> ("widePlot");
    auto * outerLayout = qobject_cast<QBoxLayout *> (window.layout ());
    QVERIFY (plotter && outerLayout);
    auto const verifyTiled = [&] (int targetW, int targetH, QBoxLayout::Direction expectedDir, char const * step) {
      window.resize (targetW, targetH);
      QTRY_COMPARE (controls->width (), targetW);
      QTRY_COMPARE (rows->direction (), expectedDir);
      QTRY_COMPARE (controls->height (), controls->sizeHint ().height ());
      QCoreApplication::processEvents ();
      QCOMPARE (controls->height (), controls->sizeHint ().height ());
      QCOMPARE (plotter->geometry ().top (), 0);
      QCOMPARE (controls->geometry ().top (), plotter->geometry ().bottom () + 1 + outerLayout->spacing ());
      QCOMPARE (controls->geometry ().bottom (), targetH - 1);
      QVERIFY2 (controls->height () >= controls->minimumSizeHint ().height (), step);
    };
    window.setFont (QApplication::font ());
    window.setMode ("FT8");
    spec2d->setCurrentIndex (1);
    QCoreApplication::processEvents ();
    int const narrowWidth = controls->minimumWidth ();
    int const wideWidth = std::max (1300, 2 * narrowWidth + 400);
    verifyTiled (narrowWidth, 320, QBoxLayout::TopToBottom, "narrow baseline");
    verifyTiled (wideWidth, 600, QBoxLayout::LeftToRight, "narrow to wide+tall");
    verifyTiled (wideWidth, 320, QBoxLayout::LeftToRight, "wide baseline");
    verifyTiled (narrowWidth, 600, QBoxLayout::TopToBottom, "wide to narrow+tall");

    // Starting with controls hidden (default Cumulative spectrum) must keep the 100 px plot floor,
    // and hiding controls while wrapped must restore it.
    QSettings hiddenSettings {directory.filePath ("hidden.ini"), QSettings::IniFormat};
    hiddenSettings.setValue ("WideGraph/HideControls", true);
    WideGraph hiddenWindow {&hiddenSettings};
    hiddenWindow.setAttribute (Qt::WA_DontShowOnScreen);
    hiddenWindow.setMode ("FT8");
    hiddenWindow.setPeriod (15, 6912);
    hiddenWindow.resize (700, 320);
    hiddenWindow.show ();
    QCoreApplication::processEvents ();
    auto * hiddenPlot = hiddenWindow.findChild<CPlotter *> ("widePlot");
    auto * hiddenControls = hiddenWindow.findChild<QWidget *> ("controls_widget");
    auto * cbControls = hiddenWindow.findChild<QCheckBox *> ("cbControls");
    auto * hiddenRows = hiddenWindow.findChild<QBoxLayout *> ("controlRows");
    QVERIFY (hiddenPlot && hiddenControls && cbControls && hiddenRows);
    QVERIFY (hiddenControls->isHidden ());
    QCOMPARE (hiddenPlot->minimumHeight (), 100);

    hiddenWindow.resize (500, 320);
    QCoreApplication::processEvents ();
    cbControls->click ();
    QTRY_COMPARE (hiddenRows->direction (), QBoxLayout::TopToBottom);
    QCOMPARE (hiddenPlot->minimumHeight (), hiddenPlot->minimumSizeHint ().height ());
    cbControls->click ();
    QTRY_VERIFY (hiddenControls->isHidden ());
    QCOMPARE (hiddenPlot->minimumHeight (), 100);
  }
};

QTEST_MAIN (TestWideGraphPalette)
#include "test_widegraph_palette.moc"
