// Tests for LiveCQViewWindow: nothing is asked until it is shown, LiveCQ is asked for the
// band in use only, and nothing of another band is kept.
#include <QCheckBox>
#include <QDateTime>
#include <QSettings>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtTest>

#include "widgets/LiveCQViewWindow.hpp"
#include "livecq_fake_server.hpp"

Q_DECLARE_METATYPE (QList<HeardByReport>)

namespace
{
  QString band_of (quint64 f)
  {
    return f >= 144000000 && f < 148000000 ? QString {"2m"} : f >= 420000000 && f < 450000000 ? QString {"70cm"} : f > 14000000 && f < 14350000 ? QString {"20m"} : QString {};
  }

  QString one (QString const& sender, QString const& skedfreq, int band)
  {
    static auto const stamp = QDateTime::currentDateTimeUtc ().toString ("yyyy-MM-dd HH:mm:ss");   // one time for every spot
    return QString {"{\"skedfreq\":\"%1\",\"rxfreq\":478,\"dB\":-13,\"callsign\":\"%2\",\"grid\":\"FN04\","
                    "\"mode\":\"Q65-60B\",\"utcdatetime\":\"%3\",\"spotter\":\"W9IP\",\"spottergrid\":\"FN12XX\",\"band\":%4}"}
      .arg (skedfreq, sender, stamp).arg (band);
  }

  // what the server gives for our call alone
  QByteArray own_reply ()
  {
    return ("[" + one ("K1ABC", "144.120", 144) + "]").toLatin1 ();
  }

  // a spot of K1ABC and of VE3WY on 2 m, and one of K1ABC on 70 cm
  QByteArray reply ()
  {
    return ("[" + one ("K1ABC", "144.120", 144) + "," + one ("VE3WY", "144.120", 144) + "," + one ("K1ABC", "432.065", 432) + "]").toLatin1 ();
  }

  using W = LiveCQViewWindow;
  W::Context const context {"K1ABC", "FN42", "Q65", "2m", 144120000};
}

class TestLiveCQViewWindow : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase () {qRegisterMetaType<QList<HeardByReport>> ();}

  // Only what is on the band in use is kept; the list starts again on another band.
  void the_list_is_the_band_in_use_and_starts_again_when_it_changes ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_only_my_call (false);
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    QCOMPARE (w.in_use_text (), QString {"Q65 on 2m"});
    QCOMPARE (w.model ()->all_groups (), 2);                       // the 70 cm spot is not kept
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);                         // every station's, on 2 m
    QVERIFY (!w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Origin));
    QVERIFY (w.status_text ().startsWith ("2 spots on 2m"));
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (144120000))));
    QVERIFY (!livecq.request ().contains ("callsignName"));

    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);                       // started again
    QCOMPARE (w.in_use_text (), QString {"Q65 on 70cm"});
    QTRY_COMPARE (got.count (), 2);                                // asked for the new band at once
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (432065000))));
    QCOMPARE (w.model ()->all_groups (), 1);                       // only the 70 cm spot of the reply
    w.close ();
  }

  void only_my_call_asks_for_our_call_and_hides_only_wanted ()
  {
    LiveCQFakeServer livecq {reply ()};
    livecq.set_call_body (own_reply ());                           // as the server filters by call
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of, [] (QString const&) {return -1.0;}};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    bool wanted = true;
    w.set_wanted ([&wanted] (QString const&, QString const&) {return wanted;});
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    auto * mine = w.findChild<QCheckBox *> ("mycall");
    auto * only_wanted = w.findChild<QCheckBox *> ("wanted");
    QVERIFY (mine->isChecked ());                                  // the default
    QVERIFY (only_wanted->isHidden ());
    QTRY_COMPARE (got.count (), 1);
    QVERIFY (livecq.request ().contains ("callsignName=K1ABC"));
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (144120000))));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);                         // K1ABC on 2 m
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (w.status_text ().startsWith ("1 spot of K1ABC on 2m"));

    mine->setChecked (false);                                      // every station: asked again, the list is not emptied
    QCOMPARE (w.model ()->rowCount (), 1);                         // our spot, kept; the others' come with the reply
    QVERIFY (!only_wanted->isHidden ());
    QTRY_COMPARE (got.count (), 2);
    QVERIFY (!livecq.request ().contains ("callsignName"));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    only_wanted->setChecked (true);
    wanted = false;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                               // Only wanted asks for nothing
    QCOMPARE (w.model ()->rowCount (), 0);                         // nothing is wanted
    QCOMPARE (w.model ()->all_groups (), 2);                       // but the spots are still held
    wanted = true;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    QCOMPARE (w.model ()->rowCount (), 2);
    QCOMPARE (got.count (), 2);
    mine->setChecked (true);                                       // "only wanted" is hidden again and does nothing
    QCOMPARE (w.model ()->rowCount (), 1);                         // our call's spot, listed at once
    wanted = false;
    QTRY_COMPARE (got.count (), 3);
    w.tick ();
    QVERIFY (only_wanted->isHidden ());
    QCOMPARE (w.model ()->rowCount (), 1);
    w.close ();
  }

  void nothing_is_asked_while_hidden_or_below_50_MHz ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                       // hidden
    w.show ();
    QVERIFY (w.livecq ()->busy ());
    w.hide ();
    QVERIFY (!w.livecq ()->busy ());
    ctx.band = "20m";
    ctx.dial_hz = 14076000;
    w.show ();
    QVERIFY (!w.livecq ()->busy ());                       // nothing below 50 MHz
    w.close ();
  }

  void the_choices_are_saved_and_the_boxes_fit_at_the_default_size ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    auto const path = dir.filePath ("view.ini");
    LiveCQFakeServer livecq {"[]"};
    {
      QSettings settings {path, QSettings::IniFormat};
      W w {&settings, QFont {}, [] {return context;}, band_of, [] (QString const&) {return -1.0;}};
      QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
      w.set_only_my_call (false);
      w.set_only_wanted (true);
      w.show ();
      w.resize (w.sizeHint ());
      w.tick ();
      for (auto * box : w.findChildren<QCheckBox *> ())
        QVERIFY2 (box->width () >= box->sizeHint ().width (), qPrintable (box->text ()));
      w.close ();                                          // saves
    }
    QSettings settings {path, QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of, [] (QString const&) {return -1.0;}};
    QVERIFY (!w.findChild<QCheckBox *> ("mycall")->isChecked ());
    QVERIFY (w.findChild<QCheckBox *> ("wanted")->isChecked ());
  }

  // Every question is asked once, then again every interval, not at every tick; a changed question
  // waits for the minimum gap, and a call change does not.
  void asking_is_paced_by_the_interval_and_the_gap ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    W::Timing timing;
    timing.livecq_every_ms = 600000;
    timing.livecq_min_gap_ms = 600000;                     // (no clock to wait on: the gap is shortened below)
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                       // not due
    QCOMPARE (livecq.requests ().size (), 1);

    w.set_only_my_call (false);                            // another question, too soon
    w.set_only_my_call (true);                             // and back to the first, also too soon
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    timing.livecq_min_gap_ms = 0;                          // the gap has passed
    w.set_timing (timing);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());                        // the question changed: asked again once the gap has passed
    QTRY_COMPARE (got.count (), 2);

    timing.livecq_min_gap_ms = 600000;
    w.set_timing (timing);
    ctx.call = "W9XYZ";                                    // a new call is asked at once
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE (got.count (), 3);
    QVERIFY (livecq.request ().contains ("callsignName=W9XYZ"));

    ctx.band = "70cm";                                      // a new band waits for the gap
    ctx.dial_hz = 432065000;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE (got.count (), 4);
    w.close ();
  }

  void nothing_is_asked_without_a_call_or_a_band ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    ctx.call.clear ();
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();
    QVERIFY (!w.livecq ()->busy ());
    QCOMPARE (w.status_text (), QString {"Set your call in Settings"});
    ctx.call = "K1ABC";
    ctx.band.clear ();                                     // 144.12 MHz, but no band of WSJT-X's
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    ctx.band = "2m";
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (!w.livecq ()->busy ());
    w.close ();
  }

  // A moment outside every band keeps the list; another band clears it; nothing is held for none.
  void a_moment_outside_every_band_keeps_the_list ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_only_my_call (false);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    ctx.band.clear ();
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 2);               // kept
    QCOMPARE (w.model ()->rowCount (), 0);                 // but nothing is "the band in use"
    ctx.band = "2m";
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);                 // listed again
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);               // another band: cleared
    w.close ();
  }

  // Spots are held for an hour (LiveCQ is asked for the last hour).
  void spots_are_held_for_an_hour ()
  {
    LiveCQFakeServer livecq {own_reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of, [] (QString const&) {return -1.0;}};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    w.model ()->refresh (QDateTime::currentSecsSinceEpoch () + 3700);
    QCOMPARE (w.model ()->all_groups (), 0);
    w.close ();
  }

  // A call that is not a callsign is not sent to LiveCQ.
  void a_call_that_is_not_a_callsign_asks_nothing ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    auto ctx = context;
    ctx.call = "K1ABC+";
    W w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();
    QVERIFY (!w.livecq ()->busy ());
    QCOMPARE (livecq.requests ().size (), 0);
    ctx.call = "K1ABC";
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    w.close ();
  }

  // The saved "Only wanted" is in force once the application has given the window its predicate.
  void a_saved_only_wanted_applies_to_the_predicate_set_afterwards ()
  {
    LiveCQFakeServer livecq {reply ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("LiveCQView/onlyMyCall", false);
    settings.setValue ("LiveCQView/onlyWanted", true);
    W w {&settings, QFont {}, [] {return context;}, band_of, [] (QString const&) {return -1.0;}};
    W::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.set_wanted ([] (QString const&, QString const&) {return false;});     // nothing is wanted
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    QCOMPARE (w.model ()->all_groups (), 2);
    QCOMPARE (w.model ()->rowCount (), 0);
    w.close ();
  }

  // minimizing is not closing: LiveCQ is still asked
  void minimizing_keeps_asking ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    W w {&settings, QFont {}, [] {return context;}, band_of, [] (QString const&) {return -1.0;}};
    W::Timing timing;
    timing.livecq_every_ms = 0;
    w.set_timing (timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy visibility {&w, &W::visibility_changed};
    w.show ();
    QTRY_VERIFY (!w.livecq ()->busy ());
    auto const asked = livecq.requests ().size ();
    w.showMinimized ();                                  // the window system hides it: a spontaneous hide
    QVERIFY (w.isMinimized ());
    QTRY_VERIFY_WITH_TIMEOUT (livecq.requests ().size () > asked, 5000);   // the once-a-second timer still asks
    QCOMPARE (visibility.count (), 1);
    w.close ();
  }
};

QTEST_MAIN (TestLiveCQViewWindow)
#include "test_livecqview_window.moc"
