#include <QtTest>
#include <cmath>
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QRegion>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "ToolWindowTestHost.hpp"
#include "widgets/AstroController.hpp"
#include "widgets/EchoRun.hpp"
#include "widgets/astro.h"
#include "widgets/itoneAndicw.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () { return 0; }

class TestAstro : public QObject
{
  Q_OBJECT

private slots:
  void keyboard_navigation ();
  void embedded_wheel_scrolls_without_editing_unfocused_spinboxes ();
  void window_visibility_and_position ();
  void restores_visible_position ();
  void preserves_position_across_available_screens ();
  void recovers_unavailable_position_data ();
  void recovers_unavailable_position ();
  void keeps_title_bar_visible_after_layout_growth ();
  void moon_now_agrees_with_the_window ();
  void preserves_tracking_across_views_data ();
  void preserves_tracking_across_views ();
  void binds_radio_button_state ();
  void round_trips_doppler_settings ();
  void computes_doppler_corrections ();
};

void TestAstro::keyboard_navigation ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  ToolWindowTestHost host;
  Astro panel {&settings, controller, &host};
  host.checkTabOrder ({"Doppler tracking"});
  auto * tracking = panel.findChild<QCheckBox *> ("cbDopplerTracking");
  auto * none = panel.findChild<QRadioButton *> ("rbNoDoppler");
  auto * set = panel.findChild<QPushButton *> ("pbSet");
  QVERIFY (tracking && none && set);
  QTest::keyClick (tracking, Qt::Key_Space);
  QVERIFY (tracking->isChecked ());
  host.checkTabOrder ({"Doppler tracking", "None", "Sked frequency (kHz)", "Set kHz",
                       "Transmit shift (MHz)", "Enable transmit shift", "Echo dither", "Lock sked frequency"});
  host.activate ();
  none->setFocus ();
  QVERIFY (none->hasFocus ());
  QTest::keyClick (none, Qt::Key_Up);
  QCOMPARE (controller.DopplerMethod (), 5);
  auto * callDX = panel.findChild<QRadioButton *> ("rbCallDx");
  QVERIFY (callDX);
  QCOMPARE (host.focusWidget (), callDX);
  QTest::keyClick (host.focusWidget (), Qt::Key_Tab, Qt::ShiftModifier);
  QCOMPARE (host.focusWidget (), tracking);
  QTest::keyClick (tracking, Qt::Key_Tab);
  QCOMPARE (host.focusWidget (), callDX);

  set->setFocus ();
  QSignalSpy changes {&panel, &Astro::skedFreq};
  QTest::keyClick (set, Qt::Key_Space);
  QCOMPARE (changes.count (), 1);
  QCOMPARE (host.focusWidget (), set);

  auto * keepAbove = panel.findChild<QCheckBox *> ("cbKeepAboveMainWindow");
  QVERIFY (keepAbove && keepAbove->isHidden ());
  panel.setKeepAboveMainWindowVisible (true);
  QVERIFY (!keepAbove->isHidden ());
  QCOMPARE (keepAbove->focusPolicy (), Qt::StrongFocus);
  QSignalSpy keepAboveChanges {&panel, &Astro::keepAboveMainWindowToggled};
  keepAbove->setFocus ();
  QTest::keyClick (keepAbove, Qt::Key_Space);
  QVERIFY (keepAbove->isChecked ());
  QCOMPARE (keepAboveChanges.count (), 1);
  QCOMPARE (keepAboveChanges.at (0).at (0).toBool (), true);
}

void TestAstro::embedded_wheel_scrolls_without_editing_unfocused_spinboxes ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  QDateTime const t {QDate {2026, 11, 27}, QTime {12, 30}, Qt::UTC};
  ToolWindowTestHost host;
  auto * layout = new QVBoxLayout {&host};
  layout->setContentsMargins (0, 0, 0, 0);
  auto * scroll = new QScrollArea {&host};
  scroll->setFrameShape (QFrame::NoFrame);
  auto * panel = new Astro {&settings, controller, scroll->viewport ()};
  scroll->setWidget (panel);
  layout->addWidget (scroll);
  host.resize (320, 180);
  host.activate ();

  auto * tracking = panel->findChild<QCheckBox *> ("cbDopplerTracking");
  auto * shift = panel->findChild<QSpinBox *> ("sbibShift");
  auto * sked = panel->findChild<QSpinBox *> ("sbSked_kHz");
  auto * rit = panel->findChild<QSpinBox *> ("sbRIT");
  QVERIFY (tracking && shift && sked && rit);
  tracking->click ();
  controller.astroUpdate (t, "JN68lm", "FN20qi", false, 0., 0., 1296125000,
                          true, false, false, false, 6.);
  QCoreApplication::processEvents ();
  QVERIFY (shift->isVisible () && sked->isVisible () && rit->isEnabled ());
  QVERIFY (scroll->verticalScrollBar ()->maximum () > 0);
  QCOMPARE (scroll->verticalScrollBar ()->value (), 0);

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

  tracking->setFocus ();
  QVERIFY (!shift->hasFocus ());
  auto const initialShift = shift->value ();
  auto const initialSked = sked->value ();
  auto const initialRit = rit->value ();
  sendWheel (shift, -120);
  if (auto * edit = shift->findChild<QLineEdit *> ()) sendWheel (edit, -120);
  sendWheel (sked, -120);
  sendWheel (rit, -120);
  QCOMPARE (shift->value (), initialShift);
  QCOMPARE (controller.shift_mhz (), initialShift);
  QCOMPARE (sked->value (), initialSked);
  QCOMPARE (rit->value (), initialRit);
  QVERIFY (scroll->verticalScrollBar ()->value () > 0);

  shift->setFocus ();
  QVERIFY (shift->hasFocus ());
  sendWheel (shift, 120);
  QCOMPARE (shift->value (), initialShift + 1);
  QCOMPARE (controller.shift_mhz (), initialShift + 1);
}

void TestAstro::window_visibility_and_position ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  Astro window {&settings, controller};
  QVERIFY (window.isWindow ());
  QCOMPARE (window.windowType (), Qt::Dialog);
  QVERIFY (window.windowFlags ().testFlag (Qt::WindowTitleHint));
  QVERIFY (window.windowFlags ().testFlag (Qt::WindowCloseButtonHint));
  QVERIFY (!(window.windowFlags () & Qt::WindowMinMaxButtonsHint));
  window.setAttribute (Qt::WA_DontShowOnScreen);
  window.show ();
  window.move (QPoint {40, 60});
  auto const saved = window.pos ();
  QSignalSpy closed {&window, &Astro::closed};
  QTest::keyClick (&window, Qt::Key_Escape);
  QVERIFY (!window.isVisible ());
  QCOMPARE (closed.count (), 1);
  window.show ();
  QVERIFY (window.close ());
  QVERIFY (!window.isVisible ());
  QCOMPARE (closed.count (), 2);
  QCOMPARE (settings.value ("Astro/window/pos").toPoint (), saved);

  {
    ToolWindowTestHost host;
    Astro embedded {&settings, controller, &host};
    host.checkChild (embedded);
    embedded.save_position ();
  }
  QCOMPARE (settings.value ("Astro/window/pos").toPoint (), saved);
}

// AstroController::moon_now (used by the Sun and Moon noise predictor) must give the
// distance and elevation the Astronomical Data window itself works out and shows.
void TestAstro::moon_now_agrees_with_the_window ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  Astro window {&settings, controller};
  QDateTime const t {QDate {2026, 11, 27}, QTime {12, 30, 0}, Qt::UTC};

  double window_distance {0.0}, window_elevation {0.0};
  QVERIFY (!controller.moon_distance_elevation (window_distance, window_elevation));   // nothing yet
  controller.astroUpdate (t, "JN68lm", "", false, 0.0, 0.0, 10368000000ull,
                      false, false, false, false, 60.0);
  QDateTime when;
  QVERIFY (controller.moon_distance_elevation (window_distance, window_elevation, &when));
  QCOMPARE (when, t);

  double distance {0.0}, elevation {0.0};
  QVERIFY (AstroController::moon_now (t, "JN68lm", false, 0.0, 0.0, QString {}, distance, elevation));
  QCOMPARE (distance, window_distance);
  QCOMPARE (elevation, window_elevation);

  // ... and they are what the window prints (El: in degrees, Dist: in whole km)
  auto const text = window.findChild<QLabel *> ("text_label")->text ();
  auto const shown_elevation = QRegularExpression {R"(El:\s+(-?\d+\.\d))"}.match (text);
  auto const shown_distance = QRegularExpression {R"(Dist:\s+(\d+))"}.match (text);
  QVERIFY2 (shown_elevation.hasMatch () && shown_distance.hasMatch (), qPrintable (text));
  QVERIFY (std::abs (shown_elevation.captured (1).toDouble () - elevation) < 0.06);
  QVERIFY (std::abs (shown_distance.captured (1).toDouble () - distance) < 1.0);

  // a real Moon: 356000-407000 km from the Earth's centre, give or take the
  // observer's radius; the elevation is an elevation
  QVERIFY (distance > 350000.0 && distance < 410000.0);
  QVERIFY (elevation >= -90.0 && elevation <= 90.0);

  // an unusable ephemeris or date gives nothing, not nonsense
  QVERIFY (!AstroController::moon_now (QDateTime {QDate {}, QTime {}, Qt::UTC}, "JN68lm", false, 0.0, 0.0,
                             QString {}, distance, elevation));
}

void TestAstro::restores_visible_position ()
{
  bool checked = false;
  for (auto screen : QGuiApplication::screens ())
    {
      for (auto tracking : {false, true})
        {
          QTemporaryDir directory;
          QVERIFY (directory.isValid ());
          QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
          auto const saved = screen->availableGeometry ().topLeft () + QPoint {20, 30};
          settings.setValue ("Astro/window/pos", saved);
          settings.setValue ("Astro/DopplerTracking", tracking);
          AstroController controller {&settings};
          Astro window {&settings, controller};
          window.findChild<QLabel *> ("text_label")->setText (QString {"UTC: 12:34:56\n"}.repeated (10));
          window.show ();
          QCoreApplication::processEvents ();
          if (!screen->availableGeometry ().contains (QRect {saved, window.frameGeometry ().size ()}))
            continue;
          checked = true;
          QCOMPARE (window.pos (), saved);
        }
    }
  if (!checked) QSKIP ("No screen has enough available space for the populated dialog");
}

void TestAstro::preserves_position_across_available_screens ()
{
  if (QGuiApplication::screens ().size () < 2)
    QSKIP ("No multi-screen desktop is available");
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  QPoint saved;
  QRegion available_region;
  {
    AstroController controller {&settings};
    Astro window {&settings, controller};
    auto const label = window.findChild<QLabel *> ("text_label");
    auto const tracking = window.findChild<QCheckBox *> ("cbDopplerTracking");
    label->setText (QString {"UTC: 12:34:56\n"}.repeated (10));
    window.show ();
    QCoreApplication::processEvents ();
    auto const compact_size = window.frameGeometry ().size ();
    tracking->setChecked (true);
    QCoreApplication::processEvents ();
    auto const expanded_size = window.frameGeometry ().size ();
    QVERIFY (expanded_size != compact_size);
    auto const frame_offset = window.frameGeometry ().topLeft () - window.pos ();
    bool located = false;
    for (auto screen : QGuiApplication::screens ())
      {
        auto const siblings = screen->virtualSiblings ();
        QRegion desktop;
        for (auto sibling : siblings) desktop += sibling->availableGeometry ();
        auto const straddles = [&] (QRect const& frame) {
          if (!QRegion {frame}.subtracted (desktop).isEmpty ()) return false;
          for (auto sibling : siblings)
            if (sibling->availableGeometry ().contains (frame)) return false;
          return true;
        };
        auto const first = screen->availableGeometry ();
        for (auto sibling : siblings)
          {
            if (sibling == screen) continue;
            auto const second = sibling->availableGeometry ();
            QPoint top_left;
            if (first.right () + 1 == second.left ())
              top_left = {second.left () - compact_size.width () / 2,
                          qMax (first.top (), second.top ()) + 20};
            else if (first.bottom () + 1 == second.top ())
              top_left = {qMax (first.left (), second.left ()) + 20,
                          second.top () - compact_size.height () / 2};
            else continue;
            if (!straddles (QRect {top_left, compact_size})
                || !straddles (QRect {top_left, expanded_size})) continue;
            saved = top_left - frame_offset;
            available_region = desktop;
            located = true;
            break;
          }
        if (located) break;
      }
    if (!located) QSKIP ("No available screen boundary fits both dialog layouts");
    tracking->setChecked (false);
    QCoreApplication::processEvents ();
    window.hide ();
    window.move (saved);
    window.show ();
    QCoreApplication::processEvents ();
    QCOMPARE (window.pos (), saved);
    QVERIFY (QRegion {window.frameGeometry ()}.subtracted (available_region).isEmpty ());
    tracking->setChecked (true);
    QCoreApplication::processEvents ();
    QVERIFY (window.frameGeometry ().size () != compact_size);
    QCOMPARE (window.pos (), saved);
    QVERIFY (QRegion {window.frameGeometry ()}.subtracted (available_region).isEmpty ());
    window.close ();
    QCOMPARE (settings.value ("Astro/window/pos").toPoint (), saved);
  }
  QCOMPARE (settings.value ("Astro/window/pos").toPoint (), saved);
  AstroController restored_controller {&settings};
  Astro restored {&settings, restored_controller};
  restored.findChild<QLabel *> ("text_label")->setText (QString {"UTC: 12:34:56\n"}.repeated (10));
  restored.show ();
  QCoreApplication::processEvents ();
  QCOMPARE (restored.pos (), saved);
  QVERIFY (QRegion {restored.frameGeometry ()}.subtracted (available_region).isEmpty ());
}

void TestAstro::recovers_unavailable_position_data ()
{
  QTest::addColumn<QPoint> ("saved");
  QTest::addColumn<bool> ("tracking");
  auto bounds = QGuiApplication::primaryScreen ()->availableGeometry ();
  for (auto screen : QGuiApplication::screens ())
    bounds = bounds.united (screen->availableGeometry ());
  for (auto tracking : {false, true})
    {
      auto const suffix = tracking ? "-tracking" : "-compact";
      QTest::newRow (qPrintable (QString {"disconnected-right"} + suffix))
        << QPoint {bounds.right () + 1000, bounds.top ()} << tracking;
      QTest::newRow (qPrintable (QString {"disconnected-left"} + suffix))
        << QPoint {bounds.left () - 1000, bounds.top ()} << tracking;
      QTest::newRow (qPrintable (QString {"above-screens"} + suffix))
        << QPoint {bounds.left (), bounds.top () - 1000} << tracking;
      QTest::newRow (qPrintable (QString {"below-screens"} + suffix))
        << QPoint {bounds.left (), bounds.bottom () + 1000} << tracking;
      QTest::newRow (qPrintable (QString {"hidden-title-bar"} + suffix))
        << QPoint {bounds.left (), bounds.top () - 75} << tracking;
      QTest::newRow (qPrintable (QString {"clipped-right-edge"} + suffix))
        << QPoint {bounds.right () - 10, bounds.top ()} << tracking;
      QTest::newRow (qPrintable (QString {"clipped-bottom-edge"} + suffix))
        << QPoint {bounds.left (), bounds.bottom () - 10} << tracking;
    }
}

void TestAstro::recovers_unavailable_position ()
{
  QFETCH (QPoint, saved);
  QFETCH (bool, tracking);
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  settings.setValue ("Astro/window/pos", saved);
  settings.setValue ("Astro/DopplerTracking", tracking);
  QPoint recovered;
  {
    AstroController controller {&settings};
    Astro window {&settings, controller};
    window.findChild<QLabel *> ("text_label")->setText (QString {"UTC: 12:34:56\n"}.repeated (25));
    window.show ();
    QCoreApplication::processEvents ();
    bool accessible = false;
    for (auto screen : QGuiApplication::screens ())
      {
        auto const available = screen->availableGeometry ();
        auto const frame = window.frameGeometry ();
        auto const visible = frame.intersected (available);
        accessible |= available.contains (frame.topLeft ())
          && visible.size () == frame.size ().boundedTo (available.size ());
      }
    QVERIFY (accessible);
    QVERIFY (window.pos () != saved);
    recovered = window.pos ();
    window.close ();
    QCOMPARE (settings.value ("Astro/window/pos").toPoint (), recovered);
  }
  AstroController restored_controller {&settings};
  Astro restored {&settings, restored_controller};
  restored.findChild<QLabel *> ("text_label")->setText (QString {"UTC: 12:34:56\n"}.repeated (25));
  restored.show ();
  QCoreApplication::processEvents ();
  QCOMPARE (restored.pos (), recovered);
}

void TestAstro::keeps_title_bar_visible_after_layout_growth ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  Astro window {&settings, controller};
  window.show ();
  QCoreApplication::processEvents ();
  auto available = QGuiApplication::primaryScreen ()->availableGeometry ();
  for (auto screen : QGuiApplication::screens ())
    if (screen->availableGeometry ().bottom () > available.bottom ())
      available = screen->availableGeometry ();
  auto const initial_height = window.frameGeometry ().height ();
  window.move (available.bottomRight () - QPoint {window.frameGeometry ().width () - 1,
                                                initial_height - 1});
  window.findChild<QLabel *> ("text_label")->setText (QString {"UTC: 12:34:56\n"}.repeated (25));
  window.findChild<QCheckBox *> ("cbDopplerTracking")->setChecked (true);
  QCoreApplication::processEvents ();
  auto const frame = window.frameGeometry ();
  QVERIFY (frame.height () > initial_height);
  QVERIFY (available.contains (frame.topLeft ()));
  QVERIFY (frame.intersected (available).height () >= initial_height);
}

void TestAstro::preserves_tracking_across_views_data ()
{
  QTest::addColumn<bool> ("embedded");
  QTest::newRow ("standalone") << false;
  QTest::newRow ("embedded") << true;
}

void TestAstro::preserves_tracking_across_views ()
{
  QFETCH (bool, embedded);
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  ToolWindowTestHost host;
  auto * parent = embedded ? &host : nullptr;
  QDateTime const t {QDate {2026, 11, 27}, QTime {12, 30}, Qt::UTC};
  controller.set_sked_frequency (1296.125);

  QString message;
  double dgrd;
  {
    Astro view {&settings, controller, parent};
    view.setAttribute (Qt::WA_DontShowOnScreen);
    if (parent) parent->show ();
    view.show ();
    view.findChild<QCheckBox *> ("cbDopplerTracking")->click ();
    view.findChild<QRadioButton *> ("rbConstFreqOnMoon")->click ();
    QVERIFY (controller.doppler_tracking ());
    auto const correction = controller.astroUpdate (t, "JN68lm", "FN20qi", false, 0., 0.,
                                                     1296125000, false, false, false, false, 60.);
    QVERIFY (correction.rx != 0);
    dgrd = controller.getDgrd ();
    QVERIFY (std::isfinite (dgrd) && dgrd != 0.);
    message = view.findChild<QLabel *> ("text_label")->text ();
    QVERIFY (!message.isEmpty ());
    QSignalSpy tracking_changed {&controller, &AstroController::tracking_update};

    view.hide ();
    QVERIFY (!view.isVisible ());
    QVERIFY (controller.doppler_tracking ());
    QCOMPARE (controller.DopplerMethod (), 2);
    view.show ();
    QVERIFY (view.isVisible ());
    QVERIFY (view.close ());
    QVERIFY (!view.isVisible ());
    QCOMPARE (tracking_changed.count (), 0);
  }

  QVERIFY (controller.doppler_tracking ());
  QCOMPARE (controller.DopplerMethod (), 2);
  QCOMPARE (controller.getDgrd (), dgrd);
  {
    Astro view {&settings, controller, parent};
    QVERIFY (view.findChild<QCheckBox *> ("cbDopplerTracking")->isChecked ());
    QVERIFY (view.findChild<QRadioButton *> ("rbConstFreqOnMoon")->isChecked ());
    QCOMPARE (view.findChild<QLabel *> ("text_label")->text (), message);
    QCOMPARE (view.findChild<QSpinBox *> ("sbSked_kHz")->value (), 125);

    view.findChild<QRadioButton *> ("rbNoDoppler")->click ();
    controller.astroUpdate (t, "JN68lm", "", false, 0., 0., 1296125000,
                            true, false, false, false, 6.);
    auto * rit = view.findChild<QSpinBox *> ("sbRIT");
    QVERIFY (rit->isEnabled ());
    rit->setValue (-200);
    view.findChild<QCheckBox *> ("cbDither")->setChecked (true);
    QCOMPARE (controller.nfRIT (), -200);
  }

  Astro restored {&settings, controller, parent};
  auto * rit = restored.findChild<QSpinBox *> ("sbRIT");
  QVERIFY (rit->isEnabled ());
  QCOMPARE (rit->value (), -200);
  QCOMPARE (controller.nfRIT (), -200);
  QVERIFY (restored.findChild<QCheckBox *> ("cbDither")->isChecked ());
}

void TestAstro::binds_radio_button_state ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  Astro view {&settings, controller};
  auto * none = view.findChild<QRadioButton *> ("rbNoDoppler");
  auto * full = view.findChild<QRadioButton *> ("rbFullTrack");
  QVERIFY (none && full && none->isChecked ());

  QSignalSpy tracking_changed {&controller, &AstroController::tracking_update};
  full->setChecked (true);
  QCOMPARE (controller.DopplerMethod (), 1);
  QCOMPARE (tracking_changed.count (), 1);

  controller.set_doppler_method (0);
  QVERIFY (none->isChecked ());
  QCOMPARE (none->focusPolicy (), Qt::StrongFocus);
  QCOMPARE (full->focusPolicy (), Qt::ClickFocus);
  QCOMPARE (tracking_changed.count (), 2);
  view.findChild<QCheckBox *> ("cbEnableShift")->setChecked (true);
  none->click ();
  QCOMPARE (controller.DopplerMethod (), 10);
  QCOMPARE (tracking_changed.count (), 3);
  controller.set_tracking_selected (true);
  controller.write_settings ();
  AstroController restarted {&settings};
  QVERIFY (!restarted.doppler_tracking ());
  QCOMPARE (restarted.DopplerMethod (), 10);
  restarted.set_shift_enabled (true);
  QVERIFY (restarted.doppler_tracking ());
  view.findChild<QCheckBox *> ("cbEnableShift")->click ();
  QVERIFY (!controller.doppler_tracking ());
  QCOMPARE (tracking_changed.count (), 5);
}

void TestAstro::round_trips_doppler_settings ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  controller.set_tracking_selected (true);
  controller.set_doppler_method (4);
  controller.set_shift_enabled (true);
  controller.set_shift_mhz (-7);
  controller.set_sked_locked (true);
  controller.nominal_frequency (1296065000, 1296065000, false);
  controller.nominal_frequency (1296070000, 1296070000, false);
  QCOMPARE (controller.nominal_rx (), Radio::Frequency {1296065000});
  controller.nominal_frequency (1296070000, 1296070000, true);
  QCOMPARE (controller.nominal_rx (), Radio::Frequency {1296070000});
  controller.write_settings ();
  settings.sync ();
  QCOMPARE (settings.status (), QSettings::NoError);
  QCOMPARE (settings.value ("Astro/EnableShift").toBool (), true);

  QSettings reopened {settings.fileName (), QSettings::IniFormat};
  AstroController restored {&reopened};
  QVERIFY (restored.doppler_tracking ());
  QCOMPARE (restored.DopplerMethod (), 4);
  QCOMPARE (restored.shift_mhz (), -7);
  QVERIFY (restored.sked_locked ());
  QVERIFY (!restored.shift_enabled ());
}

void TestAstro::computes_doppler_corrections ()
{
  QTemporaryDir directory;
  QVERIFY (directory.isValid ());
  QSettings settings {directory.filePath ("settings.ini"), QSettings::IniFormat};
  AstroController controller {&settings};
  QDateTime const t {QDate {2026, 11, 27}, QTime {12, 30}, Qt::UTC};
  auto const update = [&] (QDateTime const& at, bool midpoint, bool auto_tx = false) {
    return controller.astroUpdate (at, "JN68lm", "FN20qi", false, 0., 0., 10368000000ull,
                                   false, false, auto_tx, midpoint, 60.);
  };
  auto const dx = update (t, false);
  auto const self = update (t, false, true);
  EchoRun run;
  auto const echo = [&] (bool auto_tx) {
    return controller.astroUpdate (t, "JN68lm", "FN20qi", false, 0., 0., 10368000000ull,
                                   true, false, run.useOwnPath (auto_tx), false, 60.);
  };
  QVERIFY (std::isfinite (self.width) && self.width > 0. && self.width != dx.width);
  auto const monitor = echo (false);
  QCOMPARE (monitor.dop, dx.dop);
  QCOMPARE (monitor.width, dx.width);
  auto const echo_running = echo (true);
  run.transmitted ();
  QVERIFY (!run.finishMeasurement (true));
  QCOMPARE (echo (false).dop, dx.dop);
  QCOMPARE (echo (false).width, dx.width);
  QVERIFY (run.stopIfMeasured ());
  QVERIFY (!run.stopIfMeasured ());
  run.transmitted ();
  QVERIFY (!run.finishMeasurement (true));
  run.transmitted ();
  QVERIFY (!run.stopIfMeasured ());
  auto const echo_stopped = echo (false);
  QVERIFY (run.finishMeasurement (false));
  QVERIFY (!run.finishMeasurement (false));
  QCOMPARE (echo (false).dop, dx.dop);
  run.transmitted ();
  run.reset ();
  QCOMPARE (echo (false).width, dx.width);
  auto const blank = controller.astroUpdate (t, "JN68lm", "", false, 0., 0.,
                                              10368000000ull, false, false, false, false, 60.);
  QCOMPARE (echo_stopped.dop, self.dop);
  QCOMPARE (echo_stopped.width, self.width);
  QCOMPARE (echo_running.dop, self.dop);
  QCOMPARE (echo_running.width, self.width);
  QCOMPARE (blank.dop, self.dop);
  QCOMPARE (blank.width, self.width);
  auto const dx_midpoint = update (t.addSecs (30), false);
  QVERIFY (std::isfinite (dx.dop) && std::isfinite (self.dop) && std::isfinite (dx_midpoint.dop));
  QVERIFY (dx.dop != self.dop && dx.dop != dx_midpoint.dop);
  QVERIFY (std::isfinite (dx.width) && dx.width > 0.);
  QVERIFY (std::isfinite (dx.techo) && dx.techo > 0.);
  QCOMPARE (dx.rx, Radio::FrequencyDelta {0});
  QCOMPARE (dx.tx, Radio::FrequencyDelta {0});

  controller.set_tracking_selected (true);
  controller.set_doppler_method (4);
  auto const tracked_monitor = echo (false);
  QCOMPARE (tracked_monitor.dop, dx.dop);
  QCOMPARE (tracked_monitor.rx, Radio::FrequencyDelta (dx.dop));
  controller.set_doppler_method (1);
  auto const full = update (t, false);
  QCOMPARE (full.rx, Radio::FrequencyDelta (dx.dop));
  QCOMPARE (full.tx, -full.rx);
  QCOMPARE (full.dop, dx.dop);
  QCOMPARE (full.width, dx.width);
  QCOMPARE (full.techo, dx.techo);

  auto const midpoint = update (t, true);
  QCOMPARE (midpoint.rx, full.rx);
  QCOMPARE (midpoint.tx, -Radio::FrequencyDelta (dx_midpoint.dop));
  QCOMPARE (midpoint.techo, dx_midpoint.techo);

  controller.set_doppler_method (2);
  auto const moon = update (t, false);
  QCOMPARE (moon.rx, Radio::FrequencyDelta (self.dop) / 2);
  QCOMPARE (moon.tx, -moon.rx);
  controller.set_tracking_selected (false);
  auto const disabled = update (t, false);
  QCOMPARE (disabled.rx, Radio::FrequencyDelta {0});
  QCOMPARE (disabled.tx, Radio::FrequencyDelta {0});
  QCOMPARE (disabled.dop, dx.dop);
}

QTEST_MAIN (TestAstro)
#include "test_astro.moc"
