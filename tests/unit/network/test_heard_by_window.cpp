// Tests for HeardByWindow: nothing is asked until it is shown, then the
// reports of the call in use arrive over the live feed and are all shown.
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QTableView>
#include <QDateTime>
#include <QScopedPointer>
#include <QSettings>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtTest>

#include "widgets/HeardByWindow.hpp"
#include "heard_by_fake_broker.hpp"
#include "livecq_fake_server.hpp"

Q_DECLARE_METATYPE (QList<HeardByReport>)

namespace
{
  QString band_of (quint64 f)
  {
    return f >= 144000000 && f < 148000000 ? QString {"2m"} : f >= 420000000 && f < 450000000 ? QString {"70cm"} : f > 10000000000ULL ? QString {"3cm"} : f > 2300000000ULL && f < 2450000000ULL ? QString {"13cm"}
      : f > 14000000 && f < 14350000 ? QString {"20m"} : QString {};
  }

  HeardByReport report (QString const& rx, QString const& grid, QString const& mode, quint64 f, int snr, qint64 when)
  {
    HeardByReport r;
    r.receiver = rx; r.locator = grid; r.mode = mode; r.frequency = f; r.snr = snr; r.when = when;
    r.id = HeardByReport::id_of (rx, when, f);
    return r;
  }

  QByteArray spot (QString const& rx, QString const& grid, int snr, qint64 when)
  {
    return fake_broker::json ({{"sc", "K1ABC"}, {"rc", rx}, {"rl", grid}, {"md", "FT8"},
                               {"f", 10489541745.0}, {"rp", snr}, {"t", double (when)}});
  }

  // nothing listens here: for the tests that never show the window
  HeardByMqtt::Options nowhere ()
  {
    return fake_broker::fast (1);
  }
}

class TestHeardByWindow : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase () {qRegisterMetaType<QList<HeardByReport>> ();}

  void shows_every_report_and_the_label_follows_the_main_window ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (nowhere (), {});
    auto const now = QDateTime::currentSecsSinceEpoch ();
    w.tick ();                                           // first sight of the call (hidden: asks nothing)
    QVERIFY (!w.mqtt ()->running ());
    w.model ()->add_report (report ("DK3RW", "JO40PS", "FT8", 10489541745ULL, 4, now - 120));
    w.model ()->add_report (report ("F6BLP", "IN94KP", "FT8", 10489541745ULL, 11, now - 60));
    w.model ()->add_report (report ("W1AW", "FN31", "FT8", 14074500, -5, now - 30));
    w.model ()->add_report (report ("K2ZZ", "FN20", "Q65", 10489541745ULL, 2, now - 20));
    w.model ()->add_report (report ("UPLINKER", "JO40", "FT8", 2400041745ULL, 3, now - 10));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 3);               // the band in use (3cm), whatever the mode
    QCOMPARE (w.in_use_text (), QString {"FT8 on 3cm"});
    ctx.band = "20m";
    ctx.mode = "Q65";
    w.tick ();
    QCOMPARE (w.in_use_text (), QString {"Q65 on 20m"});
    QCOMPARE (w.model ()->rowCount (), 1);               // the list follows the band
    QCOMPARE (w.model ()->all_groups (), 5);             // the others are kept
    // columns: the ones an operator wants first, band, MHz and mode, then the bearing
    QStringList heads;
    for (int c = 0; c < w.model ()->columnCount (); ++c)
      heads << w.model ()->headerData (c, Qt::Horizontal, Qt::DisplayRole).toString ();
    QCOMPARE (heads, (QStringList {"UTC", "Ago", "Call", "Grid", "Heard by", "Rx grid", "dB", "km", "Band", "MHz", "Mode", "Brg", "Source"}));
    QCOMPARE (w.model ()->index (0, HeardByModel::Ago).data ().toString (), QString {"0m"});   // as "12m"
    ctx.call = "";
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);               // another call: list cleared
    QVERIFY (w.status_text ().contains ("Settings"));
  }

  void can_be_narrowed_to_the_first_columns_and_is_not_wider_than_the_columns ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow w {&settings, QFont {}, [] {return HeardByWindow::Context {"K1ABC", "FN42", "FT8", "3cm"};},
                     [] (quint64) {return QString {"3cm"};}, [] (QString const&) {return 100.0;}};
    w.set_mqtt (nowhere (), {});
    w.tick ();
    auto const now = QDateTime::currentSecsSinceEpoch ();
    w.model ()->add_report (report ("DK3RW", "JO40PS", "FT8", 10489541745ULL, 4, now - 120));
    w.model ()->add_report (report ("F6BLP", "IN94KP", "FT8", 10489541745ULL, 11, now - 60));
    w.show ();
    w.tick ();
    QTest::qWait (100);
    w.tick ();
    // no label keeps the window wide: UTC, Ago, Heard by and Grid fit
    QVERIFY2 (w.minimumSizeHint ().width () < 330, qPrintable (QString::number (w.minimumSizeHint ().width ())));
    // and it cannot be stretched into empty space beyond the last column
    QVERIFY (w.maximumWidth () < QWIDGETSIZE_MAX);
    QVERIFY (w.maximumWidth () > w.minimumSizeHint ().width ());
    w.resize (3000, 400);
    QVERIFY (w.width () <= w.maximumWidth ());
  }

  // Nothing is asked until the window is shown; then our own call's
  // topic and nothing else.  Closed, the feed is let go but the list is
  // kept, and a report repeated after opening again is counted once.
  void live_spots_only_while_shown_and_the_list_is_kept ()
  {
    using namespace fake_broker;
    auto const now = QDateTime::currentSecsSinceEpoch ();
    auto const first = spot ("DK3RW", "JO40PS", 4, now - 120);
    auto const second = spot ("G4XYZ", "IO91", 7, now - 5);
    Broker feed {{[first] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        Broker::send (c, Broker::publish ("pskr/filter/v2/3cm/FT8/K1ABC/DK3RW/FN42/JO40/291/230", first));
        br.listen (c, 30000);
      },
      [first, second] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        Broker::send (c, Broker::publish ("pskr/filter/v2/3cm/FT8/K1ABC/DK3RW/FN42/JO40/291/230", first));
        Broker::send (c, Broker::publish ("pskr/filter/v2/3cm/FT8/K1ABC/G4XYZ/FN42/IO91/291/223", second));
        br.listen (c, 30000);
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of,
                     [] (QString const& g) {return g.startsWith ("IO") ? 1000.0 : -1.0;},
                     [] (QString const& g) {return g.startsWith ("IO") ? 293.4 : -1.0;}};
    HeardByWindow::Timing timing;
    timing.silent_after_ms = 60000;                      // no feed check in this test
    w.set_mqtt (fast (feed.port ()), timing);
    w.tick ();                                           // hidden: nothing is asked
    QTest::qWait (200);
    QCOMPARE (feed.connections (), 0);
    w.show ();
    QTRY_COMPARE_WITH_TIMEOUT (w.model ()->rowCount (), 1, 5000);   // DK3RW
    QCOMPARE (feed.topics (), QStringList {HeardByMqtt::topic_for_sender ("K1ABC")});
    QVERIFY (feed.client_ids ().value (0).startsWith ("WSJT-X-K1ABC-"));
    QVERIFY (w.status_text ().contains ("1 spot of K1ABC on 3cm."));
    QVERIFY (w.status_text ().contains ("Live feed: subscribed"));
    QVERIFY (w.banner_text ().isEmpty ());
    w.close ();                                          // closed: the feed is let go, the list is kept
    QVERIFY (!w.mqtt ()->running ());
    QCOMPARE (w.model ()->all_groups (), 1);
    w.show ();
    QTRY_COMPARE_WITH_TIMEOUT (w.model ()->rowCount (), 2, 5000);   // + G4XYZ
    QCOMPARE (feed.connections (), 2);
    QCOMPARE (w.model ()->visible (0).receiver, QString {"G4XYZ"});
    QCOMPARE (w.model ()->index (0, HeardByModel::Distance).data ().toInt (), 1000);
    QCOMPARE (w.model ()->index (0, HeardByModel::Bearing).data ().toString (), QString::fromUtf8 ("293\xC2\xB0"));
    QCOMPARE (w.model ()->index (1, HeardByModel::Bearing).data ().toString (), QString {});   // JO40: not given
    w.close ();
    feed.finish ();
  }

  void silent_feed_banner_clears_when_spots_return ()
  {
    using namespace fake_broker;
    auto const now = QDateTime::currentSecsSinceEpoch ();
    auto const own = spot ("OH2LIY", "KP20", -3, now);
    std::atomic<bool> release {false};
    // quiet until released; the broker's "last spot" time does not move
    Broker feed {{[own, &release] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        while (!release && br.running ())
          br.listen (c, 50, [] (Conn& c, QString const& topic) {
              for (int i = 0; i < 2; ++i) Broker::send (c, Broker::publish (topic, "2026-11-21T10:00:00.000Z"));
            });
        Broker::send (c, Broker::publish ("pskr/filter/v2/3cm/FT8/K1ABC/OH2LIY/FN42/KP20/291/224", own));
        br.listen (c, 30000);
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.silent_after_ms = 500;
    timing.check_window_ms = 800;
    timing.check_every_ms = 600000;                      // one check only
    timing.reconnect_on_silent = false;                  // one connection in this test
    w.set_mqtt (fast (feed.port ()), timing);
    w.show ();
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed (), 5000);
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("checking"), 5000);
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("silent"), 5000);
    // one connection; our own call and the broker's status topic, nothing else
    QCOMPARE (feed.topics (), (QStringList {HeardByMqtt::topic_for_sender ("K1ABC"),
                                            HeardByMqtt::Options {}.status_topic}));
    QVERIFY (!w.mqtt ()->checking ());
    release = true;                                      // the feed recovers
    QTRY_COMPARE_WITH_TIMEOUT (w.model ()->rowCount (), 1, 5000);
    QVERIFY (!w.banner_text ().contains ("silent"));
    // quiet again: the feed is known to deliver, the check is not repeated
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("delivering"), 5000);
    QCOMPARE (feed.connections (), 1);
    QCOMPARE (feed.topics ().size (), 2);                // no second check
    w.close ();
    feed.finish ();
  }

  // A "silent" verdict can be wrong or go stale: the status topic is looked
  // at again soon, and the banner clears once it moves, with no spot of ours.
  void silent_verdict_is_rechecked_and_clears_without_a_spot ()
  {
    using namespace fake_broker;
    std::atomic<bool> moving {false};
    std::atomic<int> n {0};
    Broker feed {{[&moving, &n] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        br.listen (c, 30000, [&moving, &n] (Conn& c, QString const& topic) {
            for (int i = 0; i < 2; ++i)
              Broker::send (c, Broker::publish (topic, moving ? QByteArray::number (++n)
                                                              : QByteArray {"2026-11-21T10:00:00.000Z"}));
          });
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.silent_after_ms = 300;
    timing.check_window_ms = 500;
    timing.check_every_ms = 600000;                      // the normal interval would never come
    timing.silent_retry_ms = 700;
    w.set_mqtt (fast (feed.port ()), timing);
    w.show ();
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("silent"), 8000);
    moving = true;                                       // the feed recovers; no spot of ours arrives
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("delivering"), 8000);
    QVERIFY (!w.banner_text ().contains ("silent"));
    QCOMPARE (w.model ()->rowCount (), 0);
    w.close ();
    feed.finish ();
  }

  // The public name leads to London or Dallas: when the feed is silent a new
  // connection may reach the other one, so the connection is made again - once,
  // not again within reconnect_every_ms.
  void silent_feed_reconnects_once()
  {
    using namespace fake_broker;
    Broker feed {{[] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        br.listen (c, 30000, [] (Conn& c, QString const& topic) {   // status value never moves
            for (int i = 0; i < 2; ++i) Broker::send (c, Broker::publish (topic, "2026-11-21T10:00:00.000Z"));
          });
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.silent_after_ms = 300;
    timing.check_window_ms = 500;
    timing.check_every_ms = 600000;
    timing.silent_retry_ms = 700;
    timing.reconnect_every_ms = 600000;                  // once only in this test
    w.set_mqtt (fast (feed.port ()), timing);
    QSignalSpy checks {w.mqtt (), &HeardByMqtt::feed_checked};
    w.show ();
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("silent"), 8000);
    QTRY_COMPARE_WITH_TIMEOUT (feed.connections (), 2, 8000);
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed (), 8000);
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("Reconnected"), 8000);
    QTRY_VERIFY_WITH_TIMEOUT (checks.count () >= 2, 8000);   // checked again after the reconnection
    QCOMPARE (feed.connections (), 2);
    QVERIFY (w.banner_text ().contains ("silent"));
    w.close ();
    feed.finish ();
  }

  // Minimizing (a spontaneous hide) does not let go of the feed; closing or hiding does.
  void minimizing_keeps_the_feed ()
  {
    using namespace fake_broker;
    Broker feed {{[] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        br.listen (c, 30000);
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.silent_after_ms = 60000;                      // no feed check in this test
    w.set_mqtt (fast (feed.port ()), timing);
    QSignalSpy visibility {&w, &HeardByWindow::visibility_changed};
    w.show ();
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed (), 5000);
    w.showMinimized ();                                  // the window system hides it: a spontaneous hide
    QTest::qWait (200);
    QVERIFY (w.isMinimized ());
    QVERIFY (w.mqtt ()->running ());
    QVERIFY (w.mqtt ()->subscribed ());
    QCOMPARE (feed.connections (), 1);
    QCOMPARE (visibility.count (), 1);                   // only the show: minimizing is not closing
    w.hide ();
    QVERIFY (!w.mqtt ()->running ());
    QCOMPARE (visibility.count (), 2);
    feed.finish ();
  }

  // "Only my call", the source and "only wanted" decide what LiveCQ is asked and what is shown;
  // PSK Reporter is asked for our own call whatever they say.
  void the_boxes_choose_the_livecq_question_and_never_the_feed ()
  {
    auto const when = QDateTime::currentDateTimeUtc ().toString ("yyyy-MM-dd HH:mm:ss");
    LiveCQFakeServer livecq {QString {"[{\"skedfreq\":\"144.120\",\"rxfreq\":478,\"dB\":-13,\"callsign\":\"VE3WY\","
                              "\"grid\":\"FN04\",\"mode\":\"Q65-60B\",\"utcdatetime\":\"%1\",\"spotter\":\"W9IP\","
                              "\"spottergrid\":\"FN12XX\",\"band\":144}]"}.arg (when).toLatin1 ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    QFont big;
    big.setPointSize (20);
    HeardByWindow w {&settings, big, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_mqtt (nowhere (), timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    bool wanted = true;
    w.set_wanted ([&wanted] (QString const&, QString const&) {return wanted;});
    QSignalSpy shown {&w, &HeardByWindow::visibility_changed};

    // PSK Reporter alone: always our own call, so "Only my call" and "Only wanted" are not shown
    w.set_source (HeardByWindow::Source::PskReporter);
    w.set_only_my_call (false);
    w.show ();
    QCOMPARE (shown.count (), 1);
    QVERIFY (shown.at (0).at (0).toBool ());
    QVERIFY (w.findChild<QCheckBox *> ("mycall")->isHidden ());
    QVERIFY (w.findChild<QCheckBox *> ("wanted")->isHidden ());
    // the controls are really there at the default size (not squeezed to nothing)
    w.resize (w.sizeHint ());
    for (auto * box : w.findChildren<QCheckBox *> ())
      if (!box->isHidden ()) QVERIFY2 (box->width () >= box->sizeHint ().width (), qPrintable (box->text ()));
    QVERIFY (w.findChild<QComboBox *> ()->width () > 40);
    QCOMPARE (w.feed_topic (), HeardByMqtt::topic_for_sender ("K1ABC"));
    ctx.mode = "JT65";
    ctx.band = "23cm";
    ctx.dial_hz = 1296100000;
    w.tick ();
    QCOMPARE (w.feed_topic (), HeardByMqtt::topic_for_sender ("K1ABC"));        // whatever the mode and band
    ctx.mode = "Q65";
    ctx.band = "2m";
    ctx.dial_hz = 144120000;
    w.tick ();
    QVERIFY (w.mqtt ()->running ());
    w.set_only_my_call (true);
    QCOMPARE (w.feed_topic (), HeardByMqtt::topic_for_sender ("K1ABC"));
    QVERIFY (!w.livecq ()->busy ());                                            // PSK Reporter only: LiveCQ is not asked

    // LiveCQ only: no feed; the question follows "only my call" and the band
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.set_source (HeardByWindow::Source::LiveCq);
    QVERIFY (!w.mqtt ()->running ());
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE (got.count (), 1);
    QCOMPARE (livecq.requests ().size (), 1);
    QVERIFY (livecq.request ().contains ("bandSum=2047"));
    QVERIFY (livecq.request ().contains ("callsignName=K1ABC"));
    QCOMPARE (w.model ()->all_groups (), 1);                                      // received, but VE3WY is not us
    w.tick ();                                                                  // (the list is rebuilt once a second)
    QCOMPARE (w.model ()->rowCount (), 0);
    w.set_only_my_call (false);
    QTRY_COMPARE (got.count (), 2);
    QCOMPARE (livecq.requests ().size (), 2);
    QVERIFY (livecq.request ().contains ("bandSum=2&"));
    QVERIFY (!livecq.request ().contains ("callsignName"));
    QCOMPARE (w.model ()->rowCount (), 1);
    QCOMPARE (w.model ()->index (0, HeardByModel::Sender).data ().toString (), QString {"VE3WY"});
    QCOMPARE (w.model ()->index (0, HeardByModel::Origin).data ().toString (), QString {"LiveCQ"});
    // one line of text a row
    auto * view = w.findChild<QTableView *> ();
    QCOMPARE (view->rowHeight (0), view->fontMetrics ().height () + 2);
    // the source choice also removes the other source's rows
    w.set_source (HeardByWindow::Source::PskReporter);
    QCOMPARE (w.model ()->rowCount (), 0);
    w.set_source (HeardByWindow::Source::LiveCq);
    QCOMPARE (w.model ()->rowCount (), 1);
    // "only wanted" is for the other stations: with "only my call" it is hidden and does nothing
    auto own = report ("DK3RW", "JO40", "Q65", 144120000, -9, QDateTime::currentSecsSinceEpoch ());
    own.sender = "K1ABC";
    own.source = HeardByReport::Source::LiveCq;                                 // (Source is LiveCQ here)
    own.id = HeardByReport::id_of ("DK3RW", own.when, 144120000, "K1ABC");
    w.model ()->add_report (own);
    w.set_only_my_call (true);
    QVERIFY (w.findChild<QCheckBox *> ("wanted")->isHidden ());
    QVERIFY (!w.findChild<QCheckBox *> ("mycall")->isHidden ());                // LiveCQ: the box is there
    wanted = false;
    w.set_only_wanted (true);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);                                      // our own spot is not hidden by it
    w.set_only_my_call (false);
    QVERIFY (!w.findChild<QCheckBox *> ("wanted")->isHidden ());
    QCOMPARE (w.model ()->rowCount (), 0);                                      // now it applies: nothing is wanted
    wanted = true;
    w.set_only_wanted (false);
    // only wanted
    wanted = false;
    w.set_only_wanted (true);
    QCOMPARE (w.model ()->rowCount (), 0);
    wanted = true;
    w.set_only_wanted (false);
    w.set_only_wanted (true);
    QCOMPARE (w.model ()->rowCount (), 2);                                      // VE3WY from LiveCQ, and our own spot
    // another band shows no spots of this one, and 14 MHz is not asked of LiveCQ at all
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);
    QVERIFY (w.livecq ()->busy ());                                             // a new band: asked at once
    QTRY_VERIFY (!w.livecq ()->busy ());
    ctx.band = "20m";
    ctx.dial_hz = 14076000;
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                                            // nothing below 50 MHz
    w.set_only_my_call (true);
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                                            // not for our own call either
    w.close ();
    QCOMPARE (shown.count (), 2);
    QVERIFY (!shown.at (1).at (0).toBool ());
  }

  // LiveCQ is asked again every interval, and again at once when the window is shown again.
  void livecq_is_asked_again_and_not_while_the_window_is_hidden ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::LiveCq));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.livecq_every_ms = 60000;
    w.set_mqtt (nowhere (), timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                       // hidden: nothing is asked
    w.show ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (!w.livecq ()->busy ());
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                       // asked a moment ago, not due
    w.hide ();
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    w.show ();
    QVERIFY (w.livecq ()->busy ());                        // shown again: asked at once
    w.close ();
  }

  void livecq_is_asked_every_interval ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::LiveCq));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.livecq_every_ms = 0;
    w.set_mqtt (nowhere (), timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (!w.livecq ()->busy ());
    w.tick ();
    QVERIFY (w.livecq ()->busy ());                       // every interval, not only when the question changes
    w.close ();
  }

  // With the settings a new user has (both sources, only my call) the own-call feed runs and LiveCQ is asked.
  void the_default_is_both_sources_and_only_my_call ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    auto const path = dir.filePath ("heard_by.ini");
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    {
      QSettings settings {path, QSettings::IniFormat};
      HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
      w.set_mqtt (nowhere (), {});
      QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
      w.show ();
      QCOMPARE (w.feed_topic (), HeardByMqtt::topic_for_sender ("K1ABC"));
      QVERIFY (w.livecq ()->busy ());
      QVERIFY (w.findChild<QCheckBox *> ("mycall")->isChecked ());
      QVERIFY (!w.findChild<QCheckBox *> ("wanted")->isChecked ());
      QCOMPARE (w.findChild<QComboBox *> ()->currentText (), QString {"LiveCQ + PSK Reporter"});
      w.set_source (HeardByWindow::Source::LiveCq);
      w.set_only_my_call (false);
      w.set_only_wanted (true);
      w.close ();                                                 // saves
    }
    QSettings settings {path, QSettings::IniFormat};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    QCOMPARE (w.findChild<QComboBox *> ()->currentText (), QString {"LiveCQ"});
    QVERIFY (!w.findChild<QCheckBox *> ("mycall")->isChecked ());
    QVERIFY (w.findChild<QCheckBox *> ("wanted")->isChecked ());
  }

  // With "Only my call" unticked PSK Reporter is still asked for our own call only; the band in use
  // holds for its rows as it does for LiveCQ's, and the columns of other stations show.
  void psk_reporter_keeps_to_our_own_call_when_only_my_call_is_off ()
  {
    using namespace fake_broker;
    auto const now = QDateTime::currentSecsSinceEpoch ();
    auto const one = [now] (QString const& rx, double f) {
      return json ({{"sc", "K1ABC"}, {"sl", "FN42"}, {"rc", rx}, {"rl", "FN12"}, {"md", "Q65"}, {"f", f},
                    {"rp", -12}, {"t", double (now)}});
    };
    auto const here = one ("W9IP", 144120478.0);
    auto const elsewhere = one ("DK3RW", 432065000.0);
    Broker feed {{[here, elsewhere] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        Broker::send (c, Broker::publish ("pskr/filter/v2/2m/Q65/K1ABC/W9IP/FN42/FN12/291/291", here));
        Broker::send (c, Broker::publish ("pskr/filter/v2/70cm/Q65/K1ABC/DK3RW/FN42/JO40/291/230", elsewhere));
        br.listen (c, 30000);
      }}};
    feed.start_and_wait ();
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::Both));
    settings.setValue ("HeardBy/onlyMyCall", false);
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (fast (feed.port ()), {});
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy delivered {w.mqtt (), &HeardByMqtt::spot};
    w.show ();
    QTRY_COMPARE_WITH_TIMEOUT (delivered.count (), 2, 5000);
    QCOMPARE (feed.topics (), (QStringList {HeardByMqtt::topic_for_sender ("K1ABC")}));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);                                      // 2 m only
    QCOMPARE (w.model ()->index (0, HeardByModel::Receiver).data ().toString (), QString {"W9IP"});
    QVERIFY (!w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (!w.findChild<QCheckBox *> ("wanted")->isHidden ());
    w.set_source (HeardByWindow::Source::PskReporter);                          // PSK Reporter alone: our call, the same band
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (w.findChild<QCheckBox *> ("mycall")->isHidden ());
    QVERIFY (w.findChild<QCheckBox *> ("wanted")->isHidden ());
    w.set_source (HeardByWindow::Source::Both);                                 // the choice was kept
    QVERIFY (!w.findChild<QCheckBox *> ("mycall")->isHidden ());
    QVERIFY (!w.findChild<QCheckBox *> ("mycall")->isChecked ());
    QVERIFY (!w.findChild<QCheckBox *> ("wanted")->isHidden ());
    QVERIFY (w.status_text ().contains ("PSK Reporter: spots of K1ABC only."));
    // the second row (mode and band, and the two boxes) fits at the default size
    w.resize (w.sizeHint ());
    w.tick ();
    for (auto * box : {w.findChild<QCheckBox *> ("mycall"), w.findChild<QCheckBox *> ("wanted")})
      QVERIFY2 (box->width () >= box->sizeHint ().width (), qPrintable (box->text ()));
    w.close ();
    feed.finish ();
  }

  // The width the user chose comes back when the columns for other stations return, and when the
  // window is opened again once rows have arrived.
  void the_width_is_remembered_across_column_changes_and_runs ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    auto const path = dir.filePath ("heard_by.ini");
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    auto const row = [] () {
      HeardByReport r;
      r.sender = "VE3WY"; r.sender_grid = "FN04"; r.receiver = "W9IP-LONGCALL"; r.locator = "FN12XX";
      r.mode = "Q65-60B"; r.frequency = 144120478; r.snr = -13; r.when = QDateTime::currentSecsSinceEpoch ();
      r.id = 1;
      r.source = HeardByReport::Source::LiveCq;
      return r;
    };
    LiveCQFakeServer livecq {"[]"};
    int wide = 0;
    HeardByWindow::Timing wide_timing;
    wide_timing.width_limit = 100000;                  // (the offscreen screen is small)
    {
      QSettings settings {path, QSettings::IniFormat};
      settings.setValue ("HeardBy/source", int (HeardByWindow::Source::LiveCq));
      HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
      w.set_mqtt (nowhere (), wide_timing);
      QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
      w.set_only_my_call (false);
      w.show ();
      w.model ()->add_report (row ());
      w.tick ();
      auto const full = w.maximumWidth ();
      w.set_only_my_call (true);                       // the columns of other stations go
      auto const narrow = w.maximumWidth ();
      QVERIFY (narrow < full);
      w.set_only_my_call (false);
      wide = (narrow + full) / 2;                      // the user's choice, not the widest
      w.resize (wide, w.height ());
      QCOMPARE (w.width (), wide);
      w.set_only_my_call (true);
      QVERIFY (w.width () <= narrow);
      w.resize (w.width (), w.height () + 40);         // a change of height is not a width the user chose
      w.set_only_my_call (false);                      // the columns come back: so does the width
      QCOMPARE (w.width (), wide);
      w.close ();                                      // saves
    }
    QSettings settings {path, QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::LiveCq));
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (nowhere (), wide_timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();                                         // no rows yet: the columns are narrow
    w.model ()->add_report (row ());
    w.tick ();                                         // rows arrive
    QCOMPARE (w.width (), wide);
  }

  // The list is the band in use even for our own spots; those of another band are kept
  // and show when the main window moves to that band.
  void our_own_spots_of_another_band_show_when_the_band_changes ()
  {
    using namespace fake_broker;
    auto const payload = json ({{"sc", "K1ABC"}, {"sl", "FN42"}, {"rc", "DK3RW"}, {"rl", "JO40"}, {"md", "Q65"},
                                {"f", 432065000.0}, {"rp", -9}, {"t", double (QDateTime::currentSecsSinceEpoch ())}});
    Broker feed {{[payload] (Broker& br, Conn& c) {
        if (!br.handshake (c)) return;
        Broker::send (c, Broker::publish ("pskr/filter/v2/70cm/Q65/K1ABC/DK3RW/FN42/JO40/291/230", payload));
        br.listen (c, 30000);
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};      // the main window is on 2 m
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (fast (feed.port ()), {});
    w.show ();
    QTRY_COMPARE_WITH_TIMEOUT (w.model ()->all_groups (), 1, 5000);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);                                       // the main window is on 2 m
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    QCOMPARE (w.model ()->index (0, HeardByModel::Band).data ().toString (), QString {"70cm"});
    w.close ();
    feed.finish ();
  }

  // A changed choice is asked of LiveCQ only after the minimum gap, and a question dropped for
  // a newer one is asked again when the choice returns to it.
  void livecq_changes_are_paced_and_a_dropped_question_is_asked_again ()
  {
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::LiveCq));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.livecq_every_ms = 60000;
    timing.livecq_min_gap_ms = 600000;                     // (no clock to wait on: the gap is shortened below)
    w.set_mqtt (nowhere (), timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.show ();
    QVERIFY (w.livecq ()->busy ());                        // "only my call": asked at once
    w.set_only_my_call (false);                            // another question, too soon: the first is dropped
    QVERIFY (!w.livecq ()->busy ());
    w.set_only_my_call (true);                             // and back to the first, also too soon
    QVERIFY (!w.livecq ()->busy ());
    timing.livecq_min_gap_ms = 0;                          // the gap has passed
    w.set_mqtt (nowhere (), timing);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());                        // asked again
    w.close ();
  }

  // The feed is encrypted unless the user unticks the box, and the choice is saved.
  void tls_is_on_by_default_and_the_choice_is_saved ()
  {
    // (a settings file of our own in a folder of our own: QSettings replaces the
    // file when it saves, which a QTemporaryFile on Windows does not allow)
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    struct {QString path; QString fileName () const {return path;}} ini {dir.filePath ("heard_by.ini")};
    HeardByWindow::Context ctx {"", "FN42", "FT8", "3cm"};      // no call: nothing connects
    auto const make = [&ctx] (QSettings * s) {
      return new HeardByWindow {s, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    };
    {
      QSettings settings {ini.fileName (), QSettings::IniFormat};
      settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
      QScopedPointer<HeardByWindow> w {make (&settings)};
      auto * box = w->findChild<QCheckBox *> ("tls");
      QVERIFY (box);
      QVERIFY (box->isChecked ());                              // on by default
      QVERIFY (w->mqtt ()->options ().tls);
      box->setChecked (false);
      QVERIFY (!w->mqtt ()->options ().tls);
      w->show ();
      w->close ();                                              // saves
    }
    {
      QSettings settings {ini.fileName (), QSettings::IniFormat};
      settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));   // no LiveCQ requests in tests
      QScopedPointer<HeardByWindow> w {make (&settings)};
      QVERIFY (!w->findChild<QCheckBox *> ("tls")->isChecked ());    // remembered
      QVERIFY (!w->mqtt ()->options ().tls);
      w->findChild<QCheckBox *> ("tls")->setChecked (true);
      QVERIFY (w->mqtt ()->options ().tls);
    }
  }
};

QTEST_MAIN (TestHeardByWindow)
#include "test_heard_by_window.moc"
