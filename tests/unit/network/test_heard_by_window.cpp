// Tests for HeardByWindow: nothing is asked until it is shown, then the
// reports of the call in use arrive over the live feed and are listed.
#include <memory>
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableView>
#include <QDateTime>
#include <QScopedPointer>
#include <QSettings>
#include <QTextDocument>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtTest>

#include "widgets/HeardByWindow.hpp"
#include "../common/ToolWindowTestHost.hpp"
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

  void window_geometry ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    ToolWindowTestHost::checkGeometry (settings, "HeardBy/geometry", [&] (QWidget * parent) {
      return std::make_unique<HeardByWindow> (&settings, QFont {},
        [] {return HeardByWindow::Context {};}, band_of,
        HeardByModel::DistanceTo {}, HeardByModel::BearingTo {}, parent);
    }, false, Qt::Window, {"HeardBy/window/pos", "HeardBy/userWidth"});
  }

  void wrapped_filters_fit_above_the_table ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    QSettings settings {dir.filePath ("heard.ini"), QSettings::IniFormat};
    ToolWindowTestHost host;
    HeardByWindow w {&settings, QFont {}, [] {return HeardByWindow::Context {"", "", "FT8", "20m", 14074000};},
                     band_of, {}, {}, &host};
    host.activate ();
    w.resize (300, w.layout ()->minimumHeightForWidth (300));
    auto * table = w.findChild<QTableView *> ();
    auto * tls = w.findChild<QCheckBox *> ("tls");
    auto * source = w.findChild<QComboBox *> ();
    QVERIFY (table && tls && source);
    QWidget * controls[] {tls, source};
    for (auto * control : controls)
      {
        QVERIFY (control->isVisible ());
        QVERIFY (w.rect ().contains (control->geometry ()));
        QVERIFY (control->geometry ().bottom () < table->y ());
      }
  }

  void keyboard_navigation ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    ToolWindowTestHost host;
    HeardByWindow w {&settings, QFont {}, [] {return HeardByWindow::Context {"K1ABC", "FN42", "FT8", "3cm"};},
                     band_of, {}, {}, &host};
    w.set_mqtt (nowhere (), {});
    w.tick ();
    w.model ()->add_report (report ("W1AW", "FN31", "FT8", 10489541745ULL, 4, QDateTime::currentSecsSinceEpoch ()));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    host.activate ();
    QString const credit {"Data from PSK Reporter by Philip Gladstone. Live spots from mqtt.pskreporter.info "
                          "by Tom Fanning M0LTE. Spots from LiveCQ."};
    // Tab enters the label, then visits each of its three links.
    host.checkTabOrder ({"Encrypted (TLS)", "Spot source", "Reception reports", "Clear", credit, credit, credit, credit});
  }

  // Qt does not word-wrap a plain-text tooltip, so a long one runs across the screen; a rich-text one wraps.
  void the_tooltips_are_rich_text_so_that_they_wrap ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    int with_tooltip = 0;
    for (auto * control : w.findChildren<QWidget *> ())
      {
        if (control->toolTip ().isEmpty ()) continue;
        ++with_tooltip;
        QVERIFY2 (Qt::mightBeRichText (control->toolTip ()), qPrintable (control->toolTip ()));
      }
    QCOMPARE (with_tooltip, 3);                            // Clear, TLS and the source
  }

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
    QCOMPARE (w.model ()->all_groups (), 0);             // a change of band starts the list again
    w.model ()->add_report (report ("W1AW", "FN31", "FT8", 14074500, -5, now - 30));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    // columns: the ones an operator wants first, band, MHz and mode, then the bearing
    QStringList heads;
    for (int c = 0; c < HeardByModel::SkedFreq; ++c)
      heads << w.model ()->headerData (c, Qt::Horizontal, Qt::DisplayRole).toString ();
    QCOMPARE (heads, (QStringList {"UTC", "Ago", "Call", "Grid", "Heard by", "Rx grid", "dB", "km", "Band", "MHz", "Mode", "Brg", "Source"}));
    // LiveCQ's own columns are for LiveCQView
    for (auto c : {HeardByModel::SkedFreq, HeardByModel::RxFreq, HeardByModel::Dt})
      QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (c));
    // and the user sees the others, as before (the call and grid are always ours)
    QStringList listed;
    for (int c = 0; c < HeardByModel::SkedFreq; ++c)
      if (!w.findChild<QTableView *> ()->isColumnHidden (c)) listed << heads.at (c);
    QCOMPARE (listed, (QStringList {"UTC", "Ago", "Heard by", "Rx grid", "dB", "km", "Band", "MHz", "Mode", "Brg", "Source"}));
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
    timing.reconnect_delay_min_ms = 0;
    timing.reconnect_delay_max_ms = 0;
    w.set_mqtt (fast (feed.port ()), timing);
    QSignalSpy checks {w.mqtt (), &HeardByMqtt::feed_checked};
    w.show ();
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("silent"), 8000);
    QTRY_COMPARE_WITH_TIMEOUT (feed.connections (), 2, 8000);
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed (), 8000);
    QTRY_VERIFY_WITH_TIMEOUT (w.banner_text ().contains ("Reconnected"), 8000);
    auto const before = checks.count ();
    QTRY_VERIFY_WITH_TIMEOUT (checks.count () >= before + 2, 8000);   // two more silent verdicts after the reconnection
    w.tick ();                                           // nothing more is due: the reconnection was made once
    QVERIFY (w.mqtt ()->subscribed ());                  // a reconnection lets go of the subscription at once
    QCOMPARE (feed.connections (), 2);
    QVERIFY (!w.reconnect_armed ());
    QVERIFY (w.banner_text ().contains ("silent"));
    w.close ();
    feed.finish ();
  }

  // The reconnection waiting on a silent verdict is for the connection that was checked: when that
  // one drops and the feed reconnects by itself, the new connection is left alone.
  void a_reconnection_waiting_on_a_dropped_connection_does_not_close_its_replacement ()
  {
    using namespace fake_broker;
    auto const drop = std::make_shared<std::atomic<bool>> (false);
    Broker feed {{[drop] (Broker& br, Conn& c) {        // the first connection: dropped by the broker when told
        if (!br.handshake (c)) return;
        while (!drop->load () && br.running ()) QThread::msleep (10);
      }, [] (Broker& br, Conn& c) {                     // its replacement stays
        if (!br.handshake (c)) return;
        br.listen (c, 30000);
      }}};
    feed.start_and_wait ();
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.reconnect_delay_min_ms = 1500;               // after the replacement has subscribed
    timing.reconnect_delay_max_ms = 1500;
    w.set_mqtt (fast (feed.port ()), timing);
    w.show ();                                          // opens the feed
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed (), 8000);
    QCOMPARE (feed.connections (), 1);
    Q_EMIT w.mqtt ()->feed_checked (false);             // silent: a reconnection is waiting
    QVERIFY (w.reconnect_armed ());
    drop->store (true);
    QTRY_COMPARE_WITH_TIMEOUT (feed.connections (), 2, 8000);
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed (), 8000);
    QTRY_VERIFY_WITH_TIMEOUT (!w.reconnect_armed (), 8000);      // dropped with the old connection
    QVERIFY (w.mqtt ()->subscribed ());                          // and the replacement was not closed
    QCOMPARE (feed.connections (), 2);
    w.close ();
    feed.finish ();
  }

  // The same rule without a broker: any status change while not subscribed drops the waiting
  // reconnection (milliseconds, on any machine).
  void a_reconnection_is_dropped_when_the_connection_is_lost ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.reconnect_delay_min_ms = 600000;               // never reached in this test
    timing.reconnect_delay_max_ms = 600000;
    w.set_mqtt (nowhere (), timing);
    Q_EMIT w.mqtt ()->feed_checked (false);
    QVERIFY (w.reconnect_armed ());
    Q_EMIT w.mqtt ()->status_changed ("disconnected (test)");      // the client is not subscribed
    QVERIFY (!w.reconnect_armed ());
  }

  // A reconnection waits a random time and is dropped if the feed delivers again first, whether
  // by a spot of our own or by a status check.
  void a_reconnection_is_cancelled_when_the_feed_delivers_again ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.reconnect_delay_min_ms = 600000;               // never reached in this test
    timing.reconnect_delay_max_ms = 600000;
    w.set_mqtt (nowhere (), timing);
    Q_EMIT w.mqtt ()->feed_checked (false);
    QVERIFY (w.reconnect_armed ());
    Q_EMIT w.mqtt ()->spot (QJsonObject {}, false);       // a spot of our own
    QVERIFY (!w.reconnect_armed ());
    Q_EMIT w.mqtt ()->feed_checked (false);
    QVERIFY (w.reconnect_armed ());
    Q_EMIT w.mqtt ()->feed_checked (true);
    QVERIFY (!w.reconnect_armed ());
  }

  // A saved call that is not a callsign (a wildcard would match every sender) is never sent.
  void a_call_that_is_not_a_callsign_opens_no_feed ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"+", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (nowhere (), {});
    w.show ();
    QVERIFY (!w.mqtt ()->running ());
    QVERIFY (w.status_text ().contains ("not a valid callsign"));
    QVERIFY (!w.livecq ()->busy ());                       // nothing goes to LiveCQ either
    ctx.call = "#";
    w.tick ();
    QVERIFY (!w.mqtt ()->running ());
    ctx.call = "K1ABC/P";
    w.tick ();
    QVERIFY (w.mqtt ()->running ());                      // a call with a slash is one
    w.close ();
  }

  void workspace_tracks_both_feeds_while_the_tab_is_in_the_background ()
  {
    using namespace fake_broker;
    Broker feed {{[] (Broker& br, Conn& c) {
      if (br.handshake (c)) br.listen (c, 30000);
    }}};
    feed.start_and_wait ();
    LiveCQFakeServer livecq {"[]"};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    ToolWindowTestHost host;
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of,
                     [] (QString const&) {return -1.0;}, {}, &host};
    HeardByWindow::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_mqtt (fast (feed.port ()), timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    w.setWorkspaceActive (false);
    host.show ();
    QVERIFY (w.isVisible ());
    QVERIFY (!w.mqtt ()->running ());
    QVERIFY (!w.livecq ()->busy ());

    w.setWorkspaceActive (true);
    QTRY_VERIFY_WITH_TIMEOUT (w.mqtt ()->subscribed () && !w.livecq ()->busy (), 5000);
    QCOMPARE (livecq.requests ().size (), 1);
    w.hide ();
    QVERIFY (w.mqtt ()->subscribed ());
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QTRY_VERIFY_WITH_TIMEOUT (livecq.request ().contains ("bandSum=8"), 5000);
    QCOMPARE (feed.connections (), 1);

    w.setWorkspaceActive (false);
    w.show ();
    w.tick ();
    QVERIFY (!w.mqtt ()->running ());
    QVERIFY (!w.reconnect_armed ());
    QVERIFY (!w.livecq ()->busy ());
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

  // The source decides whether LiveCQ is asked (always for our call, the band in use) and whether the
  // PSK Reporter feed runs.
  void the_source_chooses_whether_livecq_is_asked_and_the_feed_runs ()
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
    QSignalSpy shown {&w, &HeardByWindow::visibility_changed};

    // PSK Reporter alone: LiveCQ is not asked
    w.set_source (HeardByWindow::Source::PskReporter);
    w.show ();
    QCOMPARE (shown.count (), 1);
    QVERIFY (shown.at (0).at (0).toBool ());
    QCOMPARE (w.findChildren<QCheckBox *> ().size (), 1);                       // the TLS box only
    w.resize (w.sizeHint ());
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
    QVERIFY (!w.livecq ()->busy ());

    // LiveCQ only: no feed; our call, the band in use
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.set_source (HeardByWindow::Source::LiveCq);
    QVERIFY (!w.mqtt ()->running ());
    QVERIFY (w.livecq ()->busy ());
    QTRY_COMPARE (got.count (), 1);
    QCOMPARE (livecq.requests ().size (), 1);
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (144120000))));   // the band in use only
    QVERIFY (livecq.request ().contains ("callsignName=K1ABC"));
    QCOMPARE (w.model ()->all_groups (), 1);                                      // received, but VE3WY is not us
    w.tick ();                                                                  // (the list is rebuilt once a second)
    QCOMPARE (w.model ()->rowCount (), 0);
    // one line of text a row
    auto own = report ("DK3RW", "JO40", "Q65", 144120000, -9, QDateTime::currentSecsSinceEpoch ());
    own.sender = "K1ABC";
    own.source = HeardByReport::Source::LiveCq;
    own.id = HeardByReport::id_of ("DK3RW", own.when, 144120000, "K1ABC");
    w.model ()->add_report (own);
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    auto * view = w.findChild<QTableView *> ();
    QCOMPARE (view->rowHeight (0), view->fontMetrics ().height () + 2);
    QVERIFY (view->isColumnHidden (HeardByModel::Sender));
    // the source choice also removes the other source's rows
    w.set_source (HeardByWindow::Source::PskReporter);
    QCOMPARE (w.model ()->rowCount (), 0);
    w.set_source (HeardByWindow::Source::LiveCq);
    QCOMPARE (w.model ()->rowCount (), 1);
    // another band shows no spots of this one, and 14 MHz is not asked of LiveCQ at all
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);
    ctx.band = "";                                                              // the rig is outside every band: nothing is "the band in use"
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 0);
    ctx.band = "20m";
    ctx.dial_hz = 14076000;
    w.tick ();
    QTRY_VERIFY (!w.livecq ()->busy ());
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());                                            // no request (the 50 MHz rule itself: livecq_changes_are_paced_and_a_dropped_question_is_asked_again)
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

  // With the settings a new user has (both sources) the own-call feed runs and LiveCQ is asked.
  void the_default_is_both_sources ()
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
      QCOMPARE (w.findChild<QComboBox *> ()->currentText (), QString {"LiveCQ + PSK Reporter"});
      w.set_source (HeardByWindow::Source::LiveCq);
      w.close ();                                                 // saves
    }
    QSettings settings {path, QSettings::IniFormat};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    QCOMPARE (w.findChild<QComboBox *> ()->currentText (), QString {"LiveCQ"});
  }

  // PSK Reporter's rows are the band in use, as LiveCQ's are, and the sender columns stay hidden.
  void psk_reporter_rows_are_the_band_in_use ()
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
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::Sender));
    QVERIFY (w.findChild<QTableView *> ()->isColumnHidden (HeardByModel::SenderGrid));
    QCOMPARE (w.status_text ().left (21), QString {"1 spot of K1ABC on 2m"});
    w.close ();
    feed.finish ();
  }

  // The width the user chose comes back when the window is opened again once rows have arrived.
  void the_width_is_remembered_across_runs ()
  {
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());
    auto const path = dir.filePath ("heard_by.ini");
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    auto const row = [] () {
      HeardByReport r;
      r.sender = "K1ABC"; r.sender_grid = "FN42"; r.receiver = "W9IP-LONGCALL"; r.locator = "FN12XX";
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
      w.show ();
      auto const empty = w.maximumWidth ();
      w.model ()->add_report (row ());
      w.tick ();
      auto const full = w.maximumWidth ();
      QVERIFY (full > empty);                          // rows make the columns wider
      wide = (empty + full) / 2;                       // the user's choice, not the widest
      w.resize (wide, w.height ());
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

  // The list is the band in use even for our own spots; those of another band are not kept.
  void psk_reporter_spots_of_another_band_are_not_kept ()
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
    QSignalSpy spots {w.mqtt (), &HeardByMqtt::spot};
    w.show ();
    QTRY_COMPARE_WITH_TIMEOUT (spots.count (), 1, 5000);
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);                                     // the main window is on 2 m: a 70 cm spot is not kept
    QCOMPARE (w.model ()->rowCount (), 0);
    w.close ();
    feed.finish ();
  }

  // A question that returns (a band with spots after one without) is asked only after the minimum gap,
  // and is then asked again.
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
    QVERIFY (w.livecq ()->busy ());                        // asked at once
    ctx.band = "20m";
    ctx.dial_hz = 14076000;                                // nothing below 50 MHz: the question is dropped
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    ctx.band = "2m";
    ctx.dial_hz = 144120000;                               // and back to it, too soon
    w.tick ();
    QVERIFY (!w.livecq ()->busy ());
    timing.livecq_min_gap_ms = 0;                          // the gap has passed
    w.set_mqtt (nowhere (), timing);
    w.tick ();
    QVERIFY (w.livecq ()->busy ());                        // asked again
    QTRY_VERIFY (!w.livecq ()->busy ());

    timing.livecq_min_gap_ms = 600000;
    w.set_mqtt (nowhere (), timing);
    ctx.call = "W9XYZ";                                    // a changed call is asked at once, whatever the gap
    w.tick ();
    QVERIFY (w.livecq ()->busy ());
    QTRY_VERIFY (livecq.request ().contains ("callsignName=W9XYZ"));
    w.close ();
  }

  // Only the band in use is held: LiveCQ is asked for it alone, spots of other bands in a reply are
  // not kept, and a change of band starts the list again and asks for the new band.
  void only_the_band_in_use_is_held_and_asked_for ()
  {
    auto const when = QDateTime::currentDateTimeUtc ().toString ("yyyy-MM-dd HH:mm:ss");
    auto const one = [&when] (QString const& skedfreq, int band) {
      return QString {"{\"skedfreq\":\"%1\",\"rxfreq\":478,\"dB\":-13,\"callsign\":\"K1ABC\",\"grid\":\"FN42\","
                      "\"mode\":\"Q65-60B\",\"utcdatetime\":\"%2\",\"spotter\":\"W9IP\",\"spottergrid\":\"FN12\",\"band\":%3}"}
        .arg (skedfreq, when).arg (band);
    };
    LiveCQFakeServer livecq {("[" + one ("144.120", 144) + "," + one ("432.065", 432) + "]").toLatin1 ()};
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::LiveCq));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "Q65", "2m", 144120000};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    HeardByWindow::Timing timing;
    timing.livecq_min_gap_ms = 0;
    w.set_mqtt (nowhere (), timing);
    QVERIFY (w.livecq ()->set_endpoint (livecq.url ()));
    QSignalSpy got {w.livecq (), &LiveCQSpots::spots};
    w.show ();
    QTRY_COMPARE (got.count (), 1);
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (144120000))));
    QCOMPARE (w.model ()->all_groups (), 1);                                    // the 70 cm spot of the reply is not kept
    ctx.band = "70cm";
    ctx.dial_hz = 432065000;
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);                                    // the list starts again
    QTRY_COMPARE (got.count (), 2);                                             // and the new band is asked for
    QVERIFY (livecq.request ().contains (QString {"bandSum=%1&"}.arg (LiveCQSpots::band_sum_for (432065000))));
    QCOMPARE (w.model ()->all_groups (), 1);                                    // only the 70 cm spot of that reply
    w.close ();
  }

  // A moment outside every band (tuning across, a transient reading) keeps the list; another band clears it.
  void a_moment_outside_every_band_keeps_the_list ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (nowhere (), {});
    auto const now = QDateTime::currentSecsSinceEpoch ();
    w.tick ();
    w.model ()->add_report (report ("DK3RW", "JO40PS", "FT8", 10489541745ULL, 4, now - 120));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    ctx.band = "";
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 1);               // kept
    ctx.band = "3cm";
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);                 // and listed again
    ctx.band = "20m";
    w.tick ();
    QCOMPARE (w.model ()->all_groups (), 0);               // another band: cleared
  }

  // Clear empties the list; spots no newer than the newest one that was listed stay out.
  void the_clear_button_starts_a_fresh_list_after_the_newest_spot ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    settings.setValue ("HeardBy/source", int (HeardByWindow::Source::PskReporter));
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (nowhere (), {});
    auto const now = QDateTime::currentSecsSinceEpoch ();
    auto * clear = w.findChild<QPushButton *> ("clear");
    QVERIFY (clear);
    w.tick ();
    w.model ()->add_report (report ("DK3RW", "JO40PS", "FT8", 10489541745ULL, 4, now - 300));
    w.model ()->add_report (report ("F6BLP", "IN94KP", "FT8", 10489541745ULL, 11, now - 120));
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 2);
    clear->click ();
    QCOMPARE (w.model ()->rowCount (), 0);
    QVERIFY (w.status_text ().startsWith ("0 spots of"));
    auto const no_id = [] (HeardByReport r) {r.id = 0; return r;};          // so that the repeat check does not decide
    QVERIFY (!w.model ()->add_report (no_id (report ("SM5ABC", "JO89", "FT8", 10489541745ULL, 4, now - 300))));   // older than the newest listed
    QVERIFY (!w.model ()->add_report (report ("G4XYZ", "IO91", "FT8", 10489541745ULL, 7, now - 200)));     // older than the newest listed
    QVERIFY (!w.model ()->add_report (report ("OH2LIY", "KP20", "FT8", 10489541745ULL, 1, now - 120)));    // as new as it: still ignored
    QVERIFY (w.model ()->add_report (report ("OH2LIY", "KP20", "FT8", 10489541745ULL, 1, now - 60)));      // newer
    w.tick ();
    QCOMPARE (w.model ()->rowCount (), 1);
    ctx.band = "20m";                                      // another band starts the list again, with no cutoff
    w.tick ();
    QVERIFY (w.model ()->add_report (report ("W1AW", "FN31", "FT8", 14074500, -5, now - 600)));
    w.tick ();
    clear->click ();
    QVERIFY (!w.model ()->add_report (no_id (report ("ON4ABC", "JO20", "FT8", 14074500, -5, now - 650))));
    ctx.call = "G4XYZ";                                    // another call starts the list again, with no cutoff
    w.tick ();
    QVERIFY (w.model ()->add_report (report ("W1AW", "FN31", "FT8", 14074500, -5, now - 600)));
  }

  // The LiveCQ status line counts the spots the list takes, not those Clear ignores.
  void the_livecq_status_counts_only_spots_not_ignored_since_clear ()
  {
    QTemporaryFile ini;
    QVERIFY (ini.open ());
    QSettings settings {ini.fileName (), QSettings::IniFormat};
    HeardByWindow::Context ctx {"K1ABC", "FN42", "FT8", "3cm"};
    HeardByWindow w {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    w.set_mqtt (nowhere (), {});
    auto const now = QDateTime::currentSecsSinceEpoch ();
    w.tick ();
    auto const livecq_text = [&w] {
      for (auto * l : w.findChildren<QLabel *> ())
        if (l->text ().startsWith ("LiveCQ:")) return l->text ();
      return QString {};
    };
    auto const lq = [] (QString const& rx, qint64 when) {
      auto r = report (rx, "JO40PS", "Q65-60B", 10489541745ULL, 4, when);
      r.source = HeardByReport::Source::LiveCq;
      r.id = 0;
      return r;
    };
    w.model ()->add_report (lq ("DK3RW", now - 300));
    w.tick ();
    w.model ()->clear_through_newest ();
    Q_EMIT w.livecq ()->spots (QList<HeardByReport> {lq ("DK3RW", now - 300), lq ("F6BLP", now - 350), lq ("OH2LIY", now - 60)});
    QVERIFY2 (livecq_text ().contains (": 1 spot of this band"), qPrintable (livecq_text ()));
    QVERIFY (livecq_text ().contains ("up to Clear"));
    // before any Clear the line is as it was, and Clear takes it down with the list
    HeardByWindow v {&settings, QFont {}, [&ctx] {return ctx;}, band_of, [] (QString const&) {return -1.0;}};
    v.set_mqtt (nowhere (), {});
    v.tick ();
    Q_EMIT v.livecq ()->spots (QList<HeardByReport> {lq ("OH2LIY", now - 60)});
    auto const text = [&v] {
      for (auto * l : v.findChildren<QLabel *> ())
        if (l->text ().startsWith ("LiveCQ:")) return l->text ();
      return QString {};
    };
    QVERIFY2 (text ().contains (": 1 spot of this band"), qPrintable (text ()));
    QVERIFY (!text ().contains ("Clear"));
    v.findChild<QPushButton *> ("clear")->click ();
    QVERIFY (text ().isEmpty ());
    // a failure message is not a count: Clear leaves it
    Q_EMIT v.livecq ()->failed ("LiveCQ: HTTP 500");
    v.findChild<QPushButton *> ("clear")->click ();
    QCOMPARE (text (), QString {"LiveCQ: HTTP 500"});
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
