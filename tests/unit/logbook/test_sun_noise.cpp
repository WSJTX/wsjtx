#include <cmath>
#include <vector>

#include <QtTest>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontMetrics>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QSettings>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "logbook/SunNoise.hpp"
#include "tests/unit/common/ToolWindowTestHost.hpp"
#include "widgets/SunNoiseDialog.hpp"

namespace
{
  // Learmonth's Quiet Solar (IFLUX) page, 24/11/26 04:11, as published
  QString const page = QStringLiteral (
    "<p>(last updated 24 Nov 2026 07:30 UT)</p>\n"
    "<p class='file-text'>IFLUX : Background Solar Radio Flux\n"
    "------------------------------------------\n"
    "\n"
    "Station      Date     Time    Status    Freq    QS flux   Quality\n"
    "Learmonth  24/11/26   04:11    final    1415       62       good\n"
    "                                        2695       85       good\n"
    "                                        4995      153        ?\n"
    "                                        15400     518       good\n"
    "\n"
    "==============================================================\n"
    "\n"
    "Interpolated value for 1540MHz: 64.6\n"
    "Interpolated value for 1707MHz: 68.0\n"
    "Interpolated value for 2300MHz: 78.7\n"
    "Interpolated value for 2401MHz: 80.3\n"
    "Interpolated value for 2790MHz: 87.9\n"
    "Interpolated value for 5625MHz: 174.0\n"
    "Interpolated value for 6000MHz: 186.6\n"
    "Interpolated value for 8000MHz: 254.8\n"
    "Interpolated value for 8200MHz: 261.7\n"
    "Interpolated value for 9410MHz: 303.8\n"
    "Interpolated value for 10400MHz: 338.6\n"
    "</p>\n");

  std::vector<SunNoise::Anchor> const anchors {{1415, 62}, {2695, 85}, {4995, 153}, {15400, 518}};
}

class TestSunNoise : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void sun_temperature_constant ()
  {
    // 2.4 m, eta 1, 1 sfu: about 16.4 K
    QVERIFY (std::abs (SunNoise::sun_temperature (2.4, 1.0, 1.0) - 16.38) < 0.05);
    // = 2.844 D^2 eta S
    QVERIFY (std::abs (SunNoise::sun_temperature (3.0, 0.55, 80.0)
                       - 2.844 * 9.0 * 0.55 * 80.0) < 0.5);
  }

  void receiver_temperature ()
  {
    // no loss: just the preamp; NF 1 dB at 290 K = 75.1 K
    // (k = 0: no temperature dependence of the preamp)
    QVERIFY (std::abs (SunNoise::receiver_temperature (0.0, 1.0, 290.0, 0.0) - 75.1) < 0.1);
    // 3 dB loss, ideal preamp: (2 - 1) * 290 = 288.6 K
    QVERIFY (std::abs (SunNoise::receiver_temperature (3.0, 0.0, 290.0, 0.0) - 288.6) < 0.2);
    // loss raises the temperature
    QVERIFY (SunNoise::receiver_temperature (0.5, 0.5, 290.0, 0.0)
             > SunNoise::receiver_temperature (0.0, 0.5, 290.0, 0.0));
  }

  void preamp_temperature_model ()
  {
    constexpr double k = 0.0034;
    auto const c = [] (double celsius) {return celsius + 273.15;};
    // at +20 C the entered NF is returned, whatever k is
    QVERIFY (std::abs (SunNoise::effective_nf_db (0.5, c (20), k) - 0.5) < 1e-9);
    QVERIFY (std::abs (SunNoise::preamp_temperature (0.5, c (20), k) - 35.4) < 0.1);
    // linear in temperature: Te20 (1 + k (T - 20))
    QVERIFY (std::abs (SunNoise::preamp_temperature (0.5, c (-20), k) - 35.4 * (1 - 0.136)) < 0.1);
    // proportional-model values (not the optimistic table that came with the research)
    QVERIFY (std::abs (SunNoise::effective_nf_db (0.5, c (0), k) - 0.467) < 0.005);
    QVERIFY (std::abs (SunNoise::effective_nf_db (0.5, c (-20), k) - 0.436) < 0.005);
    QVERIFY (std::abs (SunNoise::effective_nf_db (0.5, c (-50), k) - 0.386) < 0.002);
    // k = 0: no change; the NF-to-Te conversion is at 290 K whatever the temperature
    QVERIFY (std::abs (SunNoise::preamp_temperature (0.5, c (-50), 0.0)
                       - 290.0 * (std::pow (10.0, 0.05) - 1.0)) < 1e-9);
    // a silly k cannot make the noise negative
    QVERIFY (SunNoise::preamp_temperature (0.5, c (-50), 0.5) >= 0.0);
  }

  void step_and_y ()
  {
    QCOMPARE (SunNoise::y_factor (100.0, 0.0), 1.0);
    QVERIFY (std::abs (SunNoise::step_db (100.0, 100.0) - 3.0103) < 0.001);
  }

  void flux_at_anchors ()
  {
    // Learmonth's own interpolated values, same method: within 0.06 sfu
    auto const parsed = SunNoise::parse_learmonth (page);
    QCOMPARE (parsed.interpolated.size (), std::size_t {11});
    QVERIFY (SunNoise::worst_difference (anchors, parsed.interpolated) < 0.06);
    // below the lowest anchor: the slope of the lowest two
    auto const low = SunNoise::flux_at (1296.0, anchors);
    QVERIFY (low.valid);
    QVERIFY (low.kind == SunNoise::FluxKind::extrapolated_below);
    QVERIFY (std::abs (low.index - std::log (85.0 / 62.0) / std::log (2695.0 / 1415.0)) < 1e-12);
    QVERIFY (std::abs (low.flux - 59.39) < 0.01);
    // above the highest: the slope of the highest two
    auto const high = SunNoise::flux_at (24048.0, anchors);
    QVERIFY (high.kind == SunNoise::FluxKind::extrapolated_above);
    QVERIFY (std::abs (high.index - std::log (518.0 / 153.0) / std::log (15400.0 / 4995.0)) < 1e-12);
    QVERIFY (high.flux > 518.0);
    // exactly on an anchor, and between two
    QVERIFY (SunNoise::flux_at (2695.0, anchors).kind == SunNoise::FluxKind::measured);
    QCOMPARE (SunNoise::flux_at (2695.0, anchors).flux, 85.0);
    QVERIFY (SunNoise::flux_at (10368.0, anchors).kind == SunNoise::FluxKind::interpolated);
    // order and unusable anchors do not matter
    auto const shuffled = SunNoise::flux_at (1296.0, {{15400, 518}, {1415, 62}, {4995, 0}, {2695, 85}});
    QVERIFY (std::abs (shuffled.flux - low.flux) < 1e-9);
    QVERIFY (!SunNoise::flux_at (1296.0, {{1415, 62}}).valid);
    QVERIFY (!SunNoise::flux_at (1296.0, {{1415, 62}, {2695, -1}}).valid);
    QVERIFY (!SunNoise::flux_at (0.0, anchors).valid);
  }

  void beam_fill_and_dilution ()
  {
    // fill of a uniform disk in a Gaussian beam, checked against numerical integration
    QVERIFY (std::abs (SunNoise::beam_fill (0.05, 1.0) - 0.00172) < 0.0003);
    QVERIFY (std::abs (SunNoise::beam_fill (0.3, 1.0) - 0.06048) < 0.0003);
    QVERIFY (std::abs (SunNoise::beam_fill (1.0, 1.0) - 0.5) < 1e-12);
    QVERIFY (std::abs (SunNoise::beam_fill (2.0, 1.0) - 0.9375) < 1e-12);
    // small Sun: unchanged; the Sun filling the beam: much less than a point source
    QVERIFY (std::abs (SunNoise::dilution (0.01, 1.0) - 1.0) < 1e-3);
    QVERIFY (std::abs (SunNoise::dilution (1.0, 1.0) - 0.5 / std::log (2.0)) < 1e-12);
    QVERIFY (SunNoise::dilution (2.0, 1.0) < SunNoise::dilution (1.0, 1.0));
    // beam width and the Sun's radio disk
    QVERIFY (std::abs (SunNoise::beam_width_deg (1296.0, 2.4) - 70.0 * 0.2313 / 2.4) < 0.01);
    QVERIFY (std::abs (SunNoise::sun_disk_deg (1296.0) - 0.533 * 1.14) < 0.02);
    QVERIFY (SunNoise::sun_disk_deg (300.0) > SunNoise::sun_disk_deg (1296.0));
    QCOMPARE (SunNoise::sun_disk_deg (10368.0), SunNoise::sun_disk_deg (1420.0));   // held
  }

  void moon_geometry ()
  {
    // the Moon's size follows its distance: bigger near perigee
    QVERIFY (std::abs (SunNoise::moon_angle_deg (406000.0) - 0.4904) < 0.001);
    QVERIFY (std::abs (SunNoise::moon_angle_deg (384400.0) - 0.5179) < 0.001);
    QVERIFY (SunNoise::moon_angle_deg (356500.0) > SunNoise::moon_angle_deg (384400.0));
    QVERIFY (SunNoise::moon_angle_deg (384400.0) > SunNoise::moon_angle_deg (406700.0));
  }

  void moon_noise ()
  {
    SunNoise::Inputs in;
    in.freq_mhz = 10368.0;
    in.loss_db = 0.25;
    in.nf_db = 0.5;
    in.dish_m = 2.4;
    in.efficiency = 0.6;
    in.t_ant_cold = 60.0;
    in.flux = 0.0;                 // no solar flux at all: the Moon still works
    in.moon_km = 356500.0;
    auto const perigee = SunNoise::predict (in);
    QVERIFY (perigee.valid && perigee.moon_valid && !perigee.sun_valid);
    QVERIFY (std::abs (perigee.beam_deg - 0.84) < 0.01);
    QVERIFY (std::abs (perigee.moon_fill - 0.262) < 0.003);
    QVERIFY (std::abs (perigee.t_moon - 240.0 * perigee.moon_fill) < 1e-9);
    QVERIFY (std::abs (perigee.moon_step_db
                       - 10.0 * std::log10 ((perigee.t_sys_cold + perigee.t_moon) / perigee.t_sys_cold)) < 1e-9);
    // farther away the Moon is smaller, so it fills less of the beam
    in.moon_km = 406700.0;
    auto const apogee = SunNoise::predict (in);
    QVERIFY (apogee.moon_fill < perigee.moon_fill);
    QVERIFY (apogee.moon_step_db < perigee.moon_step_db);
    // 1296 MHz: a Moon far smaller than the beam gives hardly any noise
    in.freq_mhz = 1296.0;
    in.dish_m = 3.2;
    in.moon_km = 384400.0;
    auto const low = SunNoise::predict (in);
    QVERIFY (low.moon_step_db > 0.0 && low.moon_step_db < 0.2);
    // a beam far narrower than the Moon sees nearly all of it
    in.freq_mhz = 24048.0;
    in.dish_m = 10.0;
    QVERIFY (SunNoise::predict (in).moon_fill > 0.99);
    // unusable Moon inputs: no Moon result, the Sun side is unaffected
    in.moon_km = 0.0;
    in.flux = 340.0;
    auto const none = SunNoise::predict (in);
    QVERIFY (none.valid && none.sun_valid && !none.moon_valid);
  }

  void predict_full ()
  {
    SunNoise::Inputs in;
    in.loss_db = 0.3;
    in.nf_db = 0.4;
    in.dish_m = 3.0;
    in.efficiency = 0.55;
    in.t_ant_cold = 25.0;
    in.flux = 60.0;
    auto const r = SunNoise::predict (in);
    QVERIFY (r.valid && r.sun_valid && r.moon_valid);
    QVERIFY (std::abs (r.t_sys_cold - (r.t_rx + 25.0)) < 1e-9);
    QVERIFY (std::abs (r.t_sun - r.t_sun_point * r.dilution) < 1e-9);
    QVERIFY (std::abs (r.step_db - 10.0 * std::log10 ((r.t_sys_cold + r.t_sun) / r.t_sys_cold)) < 1e-9);
    QVERIFY (r.step_db > 8.0 && r.step_db < 12.0);   // Tsun ~ 845 K on Tsys ~ 100 K
    QVERIFY (r.dilution > 0.99);                     // 1296 MHz: the Sun is a point source
    // beam fill off: the point-source value
    in.beam_fill = false;
    auto const point = SunNoise::predict (in);
    QCOMPARE (point.dilution, 1.0);
    QVERIFY (std::abs (point.t_sun - point.t_sun_point) < 1e-9);
    // 24 GHz, 3 m: the Sun fills the beam, less than half the point-source value
    in.beam_fill = true;
    in.freq_mhz = 24048.0;
    in.flux = SunNoise::flux_at (24048.0, anchors).flux;
    auto const ghz24 = SunNoise::predict (in);
    QVERIFY (ghz24.valid);
    QVERIFY (ghz24.dilution < 0.5 && ghz24.dilution > 0.3);
    // a typed Sun diameter overrides the automatic one
    in.sun_deg = 0.2;
    QVERIFY (SunNoise::predict (in).dilution > ghz24.dilution);
    in.dish_m = 0.0;
    QVERIFY (!SunNoise::predict (in).valid);
  }

  void parse_learmonth_page ()
  {
    auto const d = SunNoise::parse_learmonth (page);
    QVERIFY (d.valid);
    QCOMPARE (d.rows.size (), std::size_t {4});
    QCOMPARE (d.rows[0].freq_mhz, 1415.0);
    QCOMPARE (d.rows[0].flux, 62.0);
    QCOMPARE (d.rows[0].quality, QStringLiteral ("good"));
    QCOMPARE (d.rows[2].freq_mhz, 4995.0);
    QCOMPARE (d.rows[2].quality, QStringLiteral ("?"));
    QCOMPARE (d.rows[3].freq_mhz, 15400.0);
    QCOMPARE (d.rows[3].flux, 518.0);
    QCOMPARE (d.date, QStringLiteral ("24/11/26"));
    QCOMPARE (d.time, QStringLiteral ("04:11"));
    QCOMPARE (d.status, QStringLiteral ("final"));
    QCOMPARE (d.updated, QStringLiteral ("24 Nov 2026 07:30 UT"));
    // the interpolated lines are not mistaken for measurements
    QCOMPARE (d.interpolated.front ().freq_mhz, 1540.0);
    QCOMPARE (d.interpolated.front ().flux, 64.6);
    QVERIFY (!SunNoise::parse_learmonth ("nothing here").valid);
    // only one frequency is not enough
    QVERIFY (!SunNoise::parse_learmonth ("Learmonth  24/11/26   04:11    final    1415       62       good\n").valid);
  }

  // Optional: SUN_NOISE_PICTURE=<png> saves a picture of the dialog.
  void picture ()
  {
    auto const path = qEnvironmentVariable ("SUN_NOISE_PICTURE");
    if (path.isEmpty ()) QSKIP ("SUN_NOISE_PICTURE not set");
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("p.ini"), QSettings::IniFormat};
    auto const freq = qEnvironmentVariable ("SUN_NOISE_PICTURE_FREQ");   // optional, MHz
    if (!freq.isEmpty ()) settings.setValue ("SunNoise/FreqMhz", freq.toDouble ());
    SunNoiseDialog d {&settings};
    d.learmonth_page (page);
    d.show ();
    QTest::qWait (300);
    QVERIFY (d.grab ().save (path));
  }

  // The dialog stays compact (in lines of text) whatever the font size.
  void dialog_is_compact_at_any_font_size ()
  {
    auto const original = QApplication::font ();
    for (double pt : {8.0, 10.0, 14.0})
      {
        auto font = original;
        font.setPointSizeF (pt);
        QApplication::setFont (font);
        QTemporaryDir dir;
        QSettings settings {dir.filePath ("f.ini"), QSettings::IniFormat};
        SunNoiseDialog d {&settings};
        d.learmonth_page (page);
        d.show ();
        QTest::qWait (50);
        auto const line_height = QFontMetrics {d.font ()}.height ();
        QVERIFY2 (d.sizeHint ().height () < 55 * line_height,
                  qPrintable (QStringLiteral ("%1 pt: preferred height %2 px, one line %3 px")
                              .arg (pt).arg (d.sizeHint ().height ()).arg (line_height)));
      }
    QApplication::setFont (original);
  }

  void dialog_is_compact_and_resizable ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("r.ini"), QSettings::IniFormat};
    SunNoiseDialog d {&settings};
    d.learmonth_page (page);
    d.show ();
    QTest::qWait (100);
    // compact, and the user can make it narrower or wider. How tall is "compact"
    // depends on the font (about 36 lines of text here; the single-column layout
    // it replaced was about 66), so measure in text lines, not pixels.
    auto const line_height = QFontMetrics {d.font ()}.height ();
    QVERIFY2 (d.sizeHint ().height () < 55 * line_height,
              qPrintable (QStringLiteral ("preferred height %1 px, one line %2 px")
                          .arg (d.sizeHint ().height ()).arg (line_height)));
    QVERIFY (d.minimumSizeHint ().width () < d.sizeHint ().width () + 1);
    auto const w = d.sizeHint ().width ();
    d.resize (w + 250, d.sizeHint ().height ());
    QTest::qWait (50);
    QCOMPARE (d.width (), w + 250);
    d.resize (d.minimumSizeHint ().width (), d.sizeHint ().height ());
    QTest::qWait (50);
    QCOMPARE (d.width (), d.minimumSizeHint ().width ());
    QVERIFY (d.minimumSizeHint ().width () <= w);
  }

  void result_fonts_follow_pixel_size ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    SunNoiseDialog window {&settings};
    window.learmonth_page (page);
    auto font = window.font ();
    font.setPixelSize (15);
    window.setFont (font);
    window.ensurePolished ();
    auto * tabs = window.findChild<QTabWidget *> ();
    QVERIFY (tabs);
    for (int i = 0; i < 2; ++i)
      {
        int results = 0;
        for (auto * label : tabs->widget (i)->findChildren<QLabel *> ())
          if (label->text ().endsWith (" dB"))
            {
              ++results;
              QVERIFY (label->font ().bold ());
              QCOMPARE (label->font ().pixelSize (), i == 0 ? 36 : 23);
            }
        QCOMPARE (results, 2);
      }
  }

  void dialog ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("t.ini"), QSettings::IniFormat};
    {
      SunNoiseDialog d {&settings};
      d.learmonth_page (page);
      QVERIFY (d.result ().valid);
      QVERIFY (std::abs (d.flux () - 59.39) < 0.01);   // 1296 MHz, extrapolated
      QVERIFY (d.result ().dilution > 0.99);
      d.show ();
      auto buttons = d.findChild<QDialogButtonBox *> ();
      QVERIFY (buttons);
      auto close = buttons->button (QDialogButtonBox::Close);
      QVERIFY (close);
      close->click ();
      QVERIFY (!d.isVisible ());
      QVERIFY (settings.contains ("SunNoise/S1415"));
    }
    // settings come back, all four fluxes included
    SunNoiseDialog again {&settings};
    QVERIFY (again.result ().valid);
    QVERIFY (std::abs (again.flux () - 59.39) < 0.01);
  }

  void keyboard_navigation ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    ToolWindowTestHost host;
    SunNoiseDialog panel {&settings, [] {return SunNoise::MoonNow {true, 372000.0, 33.0};}, &host};
    auto * tabs = panel.findChild<QTabWidget *> ();
    QVERIFY (tabs);
    host.checkTabOrder ({"Predict", "Frequency (MHz)", "Dish diameter", "Aperture efficiency",
                         "Loss ahead of preamp", "Preamp noise figure (at +20 C)",
                         "Cold-sky antenna temperature", "Fetch from Learmonth"});
    tabs->setCurrentIndex (1);
    host.checkTabOrder ({"Settings", "Cable and preamp temperature", "Preamp NF change per degree C",
                         "Sun disk diameter", "Apply beam fill to the Sun", "Moon temperature",
                         "Moon distance now, from my station", "Quiet-Sun flux at 1415 MHz",
                         "Quiet-Sun flux at 2695 MHz", "Quiet-Sun flux at 4995 MHz", "Quiet-Sun flux at 15400 MHz"});
  }

  void keyboard_details_and_close ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    SunNoiseDialog window {&settings};
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    auto * tabs = window.findChild<QTabWidget *> ();
    auto * buttons = window.findChild<QDialogButtonBox *> ();
    QVERIFY (tabs && buttons);
    tabs->tabBar ()->setFocus ();
    QTest::keyClick (tabs->tabBar (), Qt::Key_Right);
    QTest::keyClick (tabs->tabBar (), Qt::Key_Right);
    QCOMPARE (tabs->currentIndex (), 2);
    auto * details = tabs->currentWidget ()->findChild<QLabel *> ();
    QVERIFY (details && !details->text ().isEmpty ());
    QTest::keyClick (tabs->tabBar (), Qt::Key_Tab);
    QCOMPARE (window.focusWidget (), details);
    QTest::keySequence (details, QKeySequence::SelectAll);
    QVERIFY (details->hasSelectedText ());
    QTest::keyClick (details, Qt::Key_Tab);
    QCOMPARE (window.focusWidget (), buttons->button (QDialogButtonBox::Close));
    QTest::keyClick (window.focusWidget (), Qt::Key_Tab, Qt::ShiftModifier);
    QCOMPARE (window.focusWidget (), details);
  }

  void window_geometry_and_escape ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    SunNoiseDialog window {&settings};
    QVERIFY (window.isWindow ());
    QCOMPARE (window.windowType (), Qt::Dialog);
    QVERIFY (window.windowFlags ().testFlag (Qt::WindowCloseButtonHint));
    QVERIFY (!(window.windowFlags () & Qt::WindowMinMaxButtonsHint));
    window.setAttribute (Qt::WA_DontShowOnScreen);
    window.show ();
    window.move (window.screen ()->availableGeometry ().topLeft () + QPoint {30, 50});
    auto const reachableGeometry = window.geometry ();
    QTest::keyClick (&window, Qt::Key_Escape);
    QVERIFY (!window.isVisible ());
    auto const saved = settings.value ("SunNoise/window/geometryTabs").toByteArray ();
    QVERIFY (!saved.isEmpty ());
    SunNoiseDialog restored {&settings};
    QCOMPARE (restored.geometry (), reachableGeometry);

    {
      ToolWindowTestHost host;
      SunNoiseDialog embedded {&settings, {}, &host};
      host.checkChild (embedded);
      QVERIFY (!embedded.findChild<QDialogButtonBox *> ());
    }
    QCOMPARE (settings.value ("SunNoise/window/geometryTabs").toByteArray (), saved);
  }

  void embedded_note_scrolls_and_wheel_skips_unfocused_inputs ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    ToolWindowTestHost host;
    auto * hostLayout = new QVBoxLayout {&host};
    hostLayout->setContentsMargins (0, 0, 0, 0);
    auto * panel = new SunNoiseDialog {&settings, {}, &host};
    hostLayout->addWidget (panel);
    host.resize (300, 180);
    host.activate ();
    QCoreApplication::processEvents ();

    auto * tabs = panel->findChild<QTabWidget *> ();
    QVERIFY (tabs);
    for (auto * label : panel->findChildren<QLabel *> (QString {}, Qt::FindDirectChildrenOnly))
      QVERIFY (!label->text ().contains ("Single-polarisation"));
    for (int i = 0; i < tabs->count (); ++i)
      {
        auto * scroll = qobject_cast<QScrollArea *> (tabs->widget (i));
        QVERIFY (scroll);
        bool foundNote = false;
        for (auto * label : scroll->widget ()->findChildren<QLabel *> ())
          if (label->text ().contains ("Single-polarisation")) foundNote = true;
        QVERIFY (foundNote);
      }

    auto * predictScroll = qobject_cast<QScrollArea *> (tabs->widget (0));
    QVERIFY (predictScroll && predictScroll->verticalScrollBar ()->maximum () > 0);
    QCOMPARE (predictScroll->verticalScrollBar ()->value (), 0);
    auto * dish = predictScroll->findChild<QDoubleSpinBox *> ();
    auto * freq = predictScroll->findChild<QComboBox *> ();
    QVERIFY (dish && freq);

    auto sendWheel = [] (QWidget * target, int deltaY) {
      QPoint const global = target->mapToGlobal (target->rect ().center ());
      for (QWidget * w = target; w; w = w->parentWidget ())
        {
          QWheelEvent event {w->mapFromGlobal (global), global, QPoint {}, QPoint {0, deltaY},
                             Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false};
          QApplication::sendEvent (w, &event);
          if (event.isAccepted ()) break;
        }
    };

    tabs->tabBar ()->setFocus ();
    QVERIFY (!dish->hasFocus () && !freq->hasFocus ());
    auto const initialDish = dish->value ();
    auto const initialFreq = freq->currentText ();
    sendWheel (dish, -120);
    if (auto * edit = dish->findChild<QLineEdit *> ()) sendWheel (edit, -120);
    sendWheel (freq, -120);
    QCOMPARE (dish->value (), initialDish);
    QCOMPARE (freq->currentText (), initialFreq);
    QVERIFY (predictScroll->verticalScrollBar ()->value () > 0);

    dish->setFocus ();
    QVERIFY (dish->hasFocus ());
    sendWheel (dish, 120);
    QVERIFY (dish->value () > initialDish);
  }

  // Optional: SUN_NOISE_PICTURE_SETTINGS=<png> saves a picture of the Settings tab.
  void picture_settings_tab ()
  {
    auto const path = qEnvironmentVariable ("SUN_NOISE_PICTURE_SETTINGS");
    if (path.isEmpty ()) QSKIP ("SUN_NOISE_PICTURE_SETTINGS not set");
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    settings.setValue ("SunNoise/FreqMhz", 10368.0);
    SunNoiseDialog d {&settings, [] () {return SunNoise::MoonNow {true, 372000.0, 33.0};}};
    d.learmonth_page (page);
    if (auto * tabs = d.findChild<QTabWidget *> ()) tabs->setCurrentIndex (1);
    d.show ();
    QTest::qWait (300);
    QVERIFY (d.grab ().save (path));
  }

  // Optional: SUN_NOISE_PICTURE_DETAILS=<png> saves a picture of the Details tab.
  void picture_details_tab ()
  {
    auto const path = qEnvironmentVariable ("SUN_NOISE_PICTURE_DETAILS");
    if (path.isEmpty ()) QSKIP ("SUN_NOISE_PICTURE_DETAILS not set");
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("d.ini"), QSettings::IniFormat};
    SunNoiseDialog d {&settings, [] () {return SunNoise::MoonNow {true, 358820.0, 6.0};}};
    d.learmonth_page (page);
    if (auto * tabs = d.findChild<QTabWidget *> ()) tabs->setCurrentIndex (2);
    d.show ();
    QTest::qWait (300);
    QVERIFY (d.grab ().save (path));
  }

  void frequency_is_justified_like_the_other_numbers ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("a.ini"), QSettings::IniFormat};
    SunNoiseDialog d {&settings};
    auto * combo = d.findChild<QComboBox *> ();
    QVERIFY (combo && combo->isEditable ());
    QVERIFY (combo->lineEdit ()->alignment () & Qt::AlignRight);
    // the same as the spin boxes beside it
    auto * spin = d.findChild<QDoubleSpinBox *> ();
    QVERIFY (spin && (spin->alignment () & Qt::AlignRight));
  }

  void details_are_a_table ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("t2.ini"), QSettings::IniFormat};
    SunNoiseDialog d {&settings, [] () {return SunNoise::MoonNow {true, 358820.0, 6.0};}};
    d.show ();                     // the Moon's distance is asked for while it is on screen
    d.learmonth_page (page);
    // the working is a table, so the numbers line up whatever the font
    QString html;
    for (auto * label : d.findChildren<QLabel *> ())
      if (label->text ().startsWith ("<table")) html = label->text ();
    QVERIFY (!html.isEmpty ());
    QVERIFY (html.contains ("align=\"right\""));
    QVERIFY (html.contains ("Cold sky to Sun"));
    QVERIFY (html.contains ("Cold sky to Moon"));
    QVERIFY (html.contains ("extrapolated below"));          // 1296 MHz is below the lowest anchor
    QVERIFY (html.contains ("358820 km"));
  }

  void dialog_moon_distance_from_the_station ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("m.ini"), QSettings::IniFormat};
    int asked {0};
    SunNoiseDialog d {&settings, [&asked] () {
      ++asked;
      return SunNoise::MoonNow {true, 356000.0, 33.0};
    }};
    QCOMPARE (asked, 0);           // a window that is not on screen does not ask
    d.show ();
    QVERIFY (asked >= 1);          // ... but does as soon as it is shown
    d.learmonth_page (page);
    // the Moon's apparent size comes from the distance the station gave
    QVERIFY (d.result ().moon_valid && d.result ().sun_valid);
    QVERIFY (std::abs (d.result ().moon_deg - SunNoise::moon_angle_deg (356000.0)) < 1e-9);
    // the two answers show on both the Predict and the Settings tab
    QRegularExpression const answer {R"(^\d+\.\d\d dB$)"};
    int shown {0};
    QStringList texts;
    for (auto * label : d.findChildren<QLabel *> ())
      if (answer.match (label->text ()).hasMatch ()) {++shown; texts << label->text ();}
    QCOMPARE (shown, 4);
    texts.sort ();
    QCOMPARE (texts[0], texts[1]);
    QCOMPARE (texts[2], texts[3]);
    // without a provider the typed distance is used and the Moon still works
    QSettings other {dir.filePath ("n.ini"), QSettings::IniFormat};
    SunNoiseDialog alone {&other};
    QVERIFY (alone.result ().moon_valid);
    QVERIFY (std::abs (alone.result ().moon_deg
                       - SunNoise::moon_angle_deg (SunNoise::mean_moon_distance_km)) < 1e-9);
  }

  // The window stays alive when it is closed, so it must not keep asking for the
  // Moon while hidden, and must catch up when it is shown again.
  void moon_distance_only_while_visible ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("v.ini"), QSettings::IniFormat};
    int asked {0};
    double distance_km {360000.0};
    SunNoiseDialog d {&settings, [&asked, &distance_km] () {
      ++asked;
      return SunNoise::MoonNow {true, distance_km, 20.0};
    }};
    QTimer * timer {nullptr};
    for (auto * t : d.findChildren<QTimer *> (QString {}, Qt::FindDirectChildrenOnly))
      if (t->interval () == 60 * 1000) timer = t;
    QVERIFY (timer);
    auto const expire = [timer] {
      return QMetaObject::invokeMethod (timer, "timeout", Qt::DirectConnection);
    };

    QVERIFY (expire ());
    QCOMPARE (asked, 0);

    d.show ();
    QVERIFY (asked >= 1);
    QCOMPARE (d.result ().moon_deg, SunNoise::moon_angle_deg (distance_km));
    QVERIFY (!timer->isSingleShot ());
    for (double distance : {370000.0, 380000.0})
      {
        distance_km = distance;
        auto const before = asked;
        QVERIFY (timer->isActive ());
        QVERIFY (expire ());
        QCOMPARE (asked, before + 1);
        QCOMPARE (d.result ().moon_deg, SunNoise::moon_angle_deg (distance_km));
      }

    d.hide ();
    distance_km = 390000.0;
    auto const before = asked;
    QVERIFY (expire ());
    QCOMPARE (asked, before);

    d.show ();
    QVERIFY (asked > before);
    QCOMPARE (d.result ().moon_deg, SunNoise::moon_angle_deg (distance_km));
  }
};

int main (int argc, char * argv[])
{
  QApplication app {argc, argv};
  TestSunNoise t;
  return QTest::qExec (&t, argc, argv);
}

#include "test_sun_noise.moc"
