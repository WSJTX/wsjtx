// Tests for LiveCQSpots: the question asked of the LiveCQ server and the
// spots read from its reply.
#include <QSignalSpy>
#include <QUrlQuery>
#include <QtTest>

#include "Network/LiveCQSpots.hpp"
#include "livecq_fake_server.hpp"

Q_DECLARE_METATYPE (QList<HeardByReport>)

namespace
{
  QByteArray const reply_json =
    "[{\"skedfreq\":\"144.120\",\"rxfreq\":478,\"rpol\":\"14\",\"dt\":\"0.3\",\"dB\":-13,\"msgtype\":\"CQ\","
    "\"callsign\":\"ve3wy\",\"grid\":\"FN04\",\"mode\":\"Q65-60B\",\"utcdatetime\":\"2026-11-23 14:04:00\","
    "\"spotter\":\"W9IP\",\"spottergrid\":\"FN12XX\",\"txpol\":\"--\",\"apptype\":\"QMAP\",\"band\":144},"
    "{\"skedfreq\":\"1295.960\",\"rxfreq\":0,\"dB\":\"-20\",\"callsign\":\"K1ABC\",\"grid\":\"FN42\",\"mode\":\"JT65B\","
    "\"utcdatetime\":\"2026-11-23 14:03:00\",\"spotter\":\"DK3RW\",\"spottergrid\":\"JO40\",\"band\":1290},"
    "{\"skedfreq\":\"0.01\",\"rxfreq\":0,\"dB\":0,\"callsign\":\"K9XX\",\"mode\":\"JT65B\","
    "\"utcdatetime\":\"2026-11-23 14:00:00\",\"spotter\":\"W9IP\",\"band\":0},"
    "{\"skedfreq\":\"144.120\",\"rxfreq\":10,\"dB\":-5,\"callsign\":\"K2ZZ\",\"mode\":\"Q65-60B\","
    "\"utcdatetime\":\"0000-00-00 00:00:00\",\"spotter\":\"W9IP\",\"band\":144},"
    "{\"skedfreq\":\"144.120\",\"rxfreq\":10,\"dB\":-5,\"callsign\":\"\",\"mode\":\"Q65-60B\","
    "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"W9IP\",\"band\":144}]";

  bool has_header (QString const& request, QString const& name, QString const& value)
  {
    auto const end = request.indexOf (QStringLiteral ("\r\n\r\n"));
    auto const head = end >= 0 ? request.left (end) : request;
    auto const want_name = name.toLower ();
    for (auto const& line : head.split (QLatin1Char {'\n'}))
      {
        auto const trimmed = line.trimmed ();
        auto const colon = trimmed.indexOf (QLatin1Char {':'});
        if (colon <= 0) continue;
        if (trimmed.left (colon).trimmed ().toLower () == want_name
            && trimmed.mid (colon + 1).trimmed () == value)
          return true;
      }
    return false;
  }
}

class TestLiveCQSpots : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase () {qRegisterMetaType<QList<HeardByReport>> ();}

  void band_bits_follow_the_servers_bands ()
  {
    QCOMPARE (LiveCQSpots::band_sum_for (50313000), 1u);
    QCOMPARE (LiveCQSpots::band_sum_for (144120000), 2u);
    QCOMPARE (LiveCQSpots::band_sum_for (222100000), 4u);
    QCOMPARE (LiveCQSpots::band_sum_for (432065000), 8u);
    QCOMPARE (LiveCQSpots::band_sum_for (1296000000), 32u);
    QCOMPARE (LiveCQSpots::band_sum_for (10368100000ULL), 512u);
    QCOMPARE (LiveCQSpots::band_sum_for (47088000000ULL), 1024u);
    QCOMPARE (LiveCQSpots::band_sum_for (14074000), 0u);              // HF: LiveCQ has none
    QCOMPARE (LiveCQSpots::band_sum_for (0), 0u);
    QCOMPARE (LiveCQSpots::band_sum_for (902100000), 16u);
    QCOMPARE (LiveCQSpots::band_sum_for (2304100000ULL), 64u);
    QCOMPARE (LiveCQSpots::band_sum_for (3456100000ULL), 128u);
    QCOMPARE (LiveCQSpots::band_sum_for (5760100000ULL), 256u);
  }

  void the_question_names_the_band_the_last_hour_and_the_call ()
  {
    LiveCQSpots::Query q;
    q.band_sum = 2;
    auto const all = QUrlQuery {LiveCQSpots::url_for (QUrl {"https://w3sz.com/getlivecqMessagesLive3.php"}, q)};
    QCOMPARE (all.queryItemValue ("bandSum"), QString {"2"});
    QCOMPARE (all.queryItemValue ("lastHour"), QString {"true"});
    QCOMPARE (all.queryItemValue ("limit1"), QString {"200"});
    QVERIFY (!all.hasQueryItem ("useCallsign"));
    q.callsign = " pj4/k1abc ";
    auto const mine = QUrlQuery {LiveCQSpots::url_for (QUrl {"https://w3sz.com/getlivecqMessagesLive3.php"}, q)};
    QCOMPARE (mine.queryItemValue ("useCallsign"), QString {"true"});
    QCOMPARE (mine.queryItemValue ("callsignName", QUrl::FullyDecoded), QString {"PJ4/K1ABC"});
  }

  void a_reply_becomes_spots_and_unusable_rows_are_skipped ()
  {
    QList<HeardByReport> spots;
    QVERIFY (LiveCQSpots::parse (reply_json, spots));
    QCOMPARE (spots.size (), 2);                   // no date, no call, a placeholder row (0.01 MHz): skipped
    auto const& a = spots.at (0);
    QCOMPARE (a.sender, QString {"VE3WY"});
    QCOMPARE (a.sender_grid, QString {"FN04"});
    QCOMPARE (a.receiver, QString {"W9IP"});
    QCOMPARE (a.locator, QString {"FN12XX"});
    QCOMPARE (a.mode, QString {"Q65-60B"});
    QCOMPARE (a.snr, -13);
    auto const expected = QDateTime {QDate {2026, 11, 23}, QTime {14, 4, 0}, Qt::UTC}.toSecsSinceEpoch ();
    QCOMPARE (a.when, expected);
    QCOMPARE (a.frequency, quint64 {144120478});
    QCOMPARE (a.sked, QString {"144.120"});                         // LiveCQ's own values, as given
    QCOMPARE (a.rx_offset, QString {"478"});
    QCOMPARE (a.dt, QString {"0.3"});
    QCOMPARE (spots.at (1).sked, QString {"1295.960"});
    QCOMPARE (spots.at (1).dt, QString {});                         // none given
    QVERIFY (HeardByReport::Source::LiveCq == a.source);
    QVERIFY (a.id != 0);
    QCOMPARE (spots.at (1).frequency, quint64 {1295960000});
    // the audio offset is added to it, and a row whose sked frequency is not a usable number is dropped
    QList<HeardByReport> more;
    QVERIFY (LiveCQSpots::parse (
      "[{\"skedfreq\":\"1295.960\",\"rxfreq\":1500,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:03:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"1295.995\",\"rxfreq\":0,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:05:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"x\",\"rxfreq\":0,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"DK3RW\",\"band\":1290}]", more));
    QCOMPARE (more.size (), 2);
    QCOMPARE (more.at (0).frequency, quint64 {1295961500});
    QCOMPARE (more.at (1).frequency, quint64 {1295995000});
    // a sked or an offset the feed could not have sent: the row is dropped, with no frequency guessed
    QList<HeardByReport> odd;
    QVERIFY (LiveCQSpots::parse (
      "[{\"skedfreq\":\"inf\",\"rxfreq\":0,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:03:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"nan\",\"rxfreq\":0,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"1e300\",\"rxfreq\":0,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:05:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"1296.070\",\"rxfreq\":1e300,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:06:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"1296.070\",\"rxfreq\":\"nan\",\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:07:00\",\"spotter\":\"DK3RW\",\"band\":1290},"
      "{\"skedfreq\":\"1e300\",\"rxfreq\":0,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:08:00\",\"spotter\":\"DK3RW\",\"band\":1e300}]", odd));
    QCOMPARE (odd.size (), 0);
    // what is usable: 6 m and the bounds of the sked frequency and of the audio offset, and a dB that is a number
    auto const row = [] (QString const& sked, QString const& audio, QString const& db) {
      return QString {"{\"skedfreq\":\"%1\",\"rxfreq\":%2,\"dB\":%3,\"callsign\":\"K1ABC\",\"mode\":\"JT65B\","
                      "\"utcdatetime\":\"2026-11-23 14:03:00\",\"spotter\":\"DK3RW\",\"band\":50}"}.arg (sked, audio, db);
    };
    auto const frequencies = [] (QStringList const& rows) {
      QList<HeardByReport> got;
      [&] {QVERIFY (LiveCQSpots::parse (("[" + rows.join (',') + "]").toLatin1 (), got));} ();
      QList<quint64> result;
      for (auto const& r : got) result << r.frequency;
      return result;
    };
    QCOMPARE (frequencies ({row ("50.313", "0", "-10")}), (QList<quint64> {50313000}));       // 6 m
    QCOMPARE (frequencies ({row ("1", "0", "0")}), (QList<quint64> {1000000}));
    QCOMPARE (frequencies ({row ("0.999", "0", "0"), row ("1000000", "0", "0")}), (QList<quint64> {}));
    QCOMPARE (frequencies ({row ("999999.9", "0", "0")}), (QList<quint64> {999999900000}));
    QCOMPARE (frequencies ({row ("144.120", "1000000", "0"), row ("144.120", "-1000000", "0")}),
              (QList<quint64> {145120000, 143120000}));
    QCOMPARE (frequencies ({row ("144.120", "1000001", "0"), row ("144.120", "-1000001", "0"),
                            row ("144.120", "-1e300", "0")}), (QList<quint64> {}));
    QCOMPARE (frequencies ({row ("144.120", "0", "1000000"), row ("144.120", "0", "-1000000")}),
              (QList<quint64> {144120000, 144120000}));
    QCOMPARE (frequencies ({row ("144.120", "0", "1000001"), row ("144.120", "0", "-1000001")}), (QList<quint64> {}));
    QCOMPARE (frequencies ({row ("144.120", "0", "\"nan\""), row ("144.120", "0", "1e300"),
                            row ("144.120", "0", "-1e300")}), (QList<quint64> {}));
    QCOMPARE (spots.at (1).snr, -20);              // dB as a string
    QVERIFY (a.id != spots.at (1).id);
    QVERIFY (!LiveCQSpots::parse ("<html>", spots));
    QVERIFY (spots.isEmpty ());
    QVERIFY (!LiveCQSpots::parse ("{\"ok\":false}", spots));
  }

  // one spotter posts many stations in the same minute: they are different spots
  void spots_of_one_spotter_in_one_minute_have_different_ids_and_hashed_calls_lose_their_brackets ()
  {
    QByteArray const json =
      "[{\"skedfreq\":\"144.120\",\"rxfreq\":1,\"dB\":-1,\"callsign\":\"<K1ABC>\",\"mode\":\"Q65-60B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"W9IP\",\"band\":144},"
      "{\"skedfreq\":\"144.120\",\"rxfreq\":1,\"dB\":-2,\"callsign\":\"VE3WY\",\"mode\":\"Q65-60B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"W9IP\",\"band\":144},"
      "{\"skedfreq\":\"144.120\",\"rxfreq\":1,\"dB\":-3,\"callsign\":\"VE3WY\",\"mode\":\"JT65B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"W9IP\",\"band\":144}]";
    QList<HeardByReport> spots;
    QVERIFY (LiveCQSpots::parse (json, spots));
    QCOMPARE (spots.size (), 3);
    QCOMPARE (spots.at (0).sender, QString {"K1ABC"});
    QVERIFY (spots.at (0).id != spots.at (1).id);                  // another call
    QVERIFY (spots.at (1).id != spots.at (2).id);                  // another mode
    QVERIFY (spots.at (0).id != spots.at (2).id);
  }

  // the audio offset differs from reply to reply, the spot is the same
  void a_spot_has_the_same_id_whatever_its_audio_offset_and_the_spotter_loses_brackets ()
  {
    QByteArray const json =
      "[{\"skedfreq\":\"144.120\",\"rxfreq\":1000,\"dB\":-1,\"callsign\":\"VE3WY\",\"mode\":\"Q65-60B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"<W9IP>\",\"band\":144},"
      "{\"skedfreq\":\"144.120\",\"rxfreq\":1010,\"dB\":-1,\"callsign\":\"VE3WY\",\"mode\":\"Q65-60B\","
      "\"utcdatetime\":\"2026-11-23 14:04:00\",\"spotter\":\"W9IP\",\"band\":144}]";
    QList<HeardByReport> spots;
    QVERIFY (LiveCQSpots::parse (json, spots));
    QCOMPARE (spots.size (), 2);
    QCOMPARE (spots.at (0).receiver, QString {"W9IP"});
    QCOMPARE (spots.at (0).id, spots.at (1).id);
    QVERIFY (spots.at (0).frequency != spots.at (1).frequency);
  }

  void only_https_or_loopback_is_accepted ()
  {
    LiveCQSpots s;
    QSignalSpy failed {&s, &LiveCQSpots::failed};
    QVERIFY (!s.set_endpoint (QUrl {"http://w3sz.com/x.php"}));
    QVERIFY (!s.set_endpoint (QUrl {"ftp://w3sz.com/x.php"}));
    QCOMPARE (failed.count (), 2);
    QVERIFY (s.set_endpoint (QUrl {"https://w3sz.com/x.php"}));
    QVERIFY (s.set_endpoint (QUrl {"http://127.0.0.1:8080/x.php"}));
  }

  void fetch_sends_the_question_and_delivers_the_spots ()
  {
    LiveCQFakeServer server {reply_json};
    LiveCQSpots s;
    s.set_user_agent ("WSJT-X-test");
    QVERIFY (s.set_endpoint (server.url ()));
    QSignalSpy got {&s, &LiveCQSpots::spots};
    LiveCQSpots::Query q;
    q.band_sum = 2;
    s.fetch (q);
    QVERIFY (s.busy ());
    QTRY_COMPARE (got.count (), 1);
    QVERIFY (!s.busy ());
    QCOMPARE (got.at (0).at (0).value<QList<HeardByReport>> ().size (), 2);
    QVERIFY (server.request ().contains ("bandSum=2"));
    QVERIFY (has_header (server.request (), "User-Agent", "WSJT-X-test"));
    QVERIFY (has_header (server.request (), "Cache-Control", "no-store"));
  }

  void failures_are_reported_not_delivered ()
  {
    {
      LiveCQFakeServer server {"nope", 503};
      LiveCQSpots s;
      QVERIFY (s.set_endpoint (server.url ()));
      QSignalSpy got {&s, &LiveCQSpots::spots};
      QSignalSpy failed {&s, &LiveCQSpots::failed};
      s.fetch ({});
      QTRY_COMPARE (failed.count (), 1);
      QVERIFY (failed.at (0).at (0).toString ().contains ("503"));
      QCOMPARE (got.count (), 0);
    }
    {
      LiveCQFakeServer server {"<html>"};
      LiveCQSpots s;
      QVERIFY (s.set_endpoint (server.url ()));
      QSignalSpy failed {&s, &LiveCQSpots::failed};
      s.fetch ({});
      QTRY_COMPARE (failed.count (), 1);
      QVERIFY (failed.at (0).at (0).toString ().contains ("unexpected"));
    }
  }

  // Two askers with one share: the same question is sent once and both are answered; a reply a moment
  // old answers a later one; another question is sent.
  void a_share_sends_one_question_for_two_askers ()
  {
    LiveCQFakeServer server {reply_json};
    LiveCQSpotsShare share;
    LiveCQSpots a, b;
    for (auto * s : {&a, &b})
      {
        QVERIFY (s->set_endpoint (server.url ()));
        s->set_share (&share);
      }
    QSignalSpy got_a {&a, &LiveCQSpots::spots}, got_b {&b, &LiveCQSpots::spots};
    LiveCQSpots::Query q;
    q.band_sum = 2;
    a.fetch (q);
    b.fetch (q);                                             // while a's is in flight
    QVERIFY (a.busy () && b.busy ());
    QTRY_COMPARE (got_a.count (), 1);
    QCOMPARE (got_b.count (), 1);
    QCOMPARE (got_b.at (0).at (0).value<QList<HeardByReport>> ().size (), 2);
    QCOMPARE (server.requests ().size (), 1);
    QVERIFY (!a.busy () && !b.busy ());

    b.fetch (q);                                             // a reply of a moment ago answers it
    QVERIFY (b.busy ());
    QTRY_COMPARE (got_b.count (), 2);
    QCOMPARE (server.requests ().size (), 1);
    QVERIFY (!b.busy ());

    LiveCQSpots::Query other;
    other.band_sum = 2;
    other.callsign = "K1ABC";                                // another question
    b.fetch (other);
    QTRY_COMPARE (got_b.count (), 3);
    QCOMPARE (server.requests ().size (), 2);
    QCOMPARE (got_a.count (), 1);
  }

  void a_share_serves_the_follower_when_the_leader_gives_up ()
  {
    LiveCQFakeServer server {reply_json};
    LiveCQSpotsShare share;
    LiveCQSpots a, b;
    for (auto * s : {&a, &b})
      {
        QVERIFY (s->set_endpoint (server.url ()));
        s->set_share (&share);
      }
    QSignalSpy got_a {&a, &LiveCQSpots::spots}, got_b {&b, &LiveCQSpots::spots};
    LiveCQSpots::Query q;
    q.band_sum = 4;
    // a question dropped before anyone joined it is not left standing: the next asker sends it
    a.fetch (q);
    a.abort ();
    b.fetch (q);
    QTRY_COMPARE (got_b.count (), 1);
    q.band_sum = 5;
    a.fetch (q);
    b.fetch (q);
    a.abort ();                                              // not wanted any more by a
    QVERIFY (!a.busy ());
    QVERIFY (b.busy ());
    QTRY_COMPARE (got_b.count (), 2);
    QCOMPARE (got_a.count (), 0);

    // the follower gives up: the leader's reply still comes, only to the leader
    q.band_sum = 8;
    a.fetch (q);
    b.fetch (q);
    b.abort ();
    QVERIFY (!b.busy ());
    QTRY_COMPARE (got_a.count (), 1);
    QCOMPARE (got_b.count (), 2);

    // a failure goes to both, and is not kept
    LiveCQFakeServer bad {"nope", 503};
    for (auto * s : {&a, &b})
      QVERIFY (s->set_endpoint (bad.url ()));
    QSignalSpy failed_a {&a, &LiveCQSpots::failed}, failed_b {&b, &LiveCQSpots::failed};
    q.band_sum = 16;
    a.fetch (q);
    b.fetch (q);
    QTRY_COMPARE (failed_a.count (), 1);
    QCOMPARE (failed_b.count (), 1);
    QCOMPARE (bad.requests ().size (), 1);
    a.fetch (q);
    QTRY_COMPARE (failed_a.count (), 2);
    QCOMPARE (bad.requests ().size (), 2);
  }

  // A reply older than the share's freshness is not served again; the question is sent, and a
  // leader that has answered no longer holds it.
  void a_share_serves_a_reply_only_while_it_is_fresh ()
  {
    LiveCQFakeServer server {reply_json};
    LiveCQSpotsShare share;
    share.set_fresh_ms (0);                                  // a reply is stale at once
    LiveCQSpots a, b;
    for (auto * s : {&a, &b})
      {
        QVERIFY (s->set_endpoint (server.url ()));
        s->set_share (&share);
      }
    QSignalSpy got_a {&a, &LiveCQSpots::spots}, got_b {&b, &LiveCQSpots::spots};
    LiveCQSpots::Query q;
    q.band_sum = 2;
    a.fetch (q);
    QTRY_COMPARE (got_a.count (), 1);
    b.fetch (q);
    QTRY_COMPARE (got_b.count (), 1);
    QCOMPARE (server.requests ().size (), 2);
  }

  // A stored reply on its way to an asker that gives up is not delivered.
  void a_stored_reply_is_not_delivered_to_an_asker_that_gave_up ()
  {
    LiveCQFakeServer server {reply_json};
    LiveCQSpotsShare share;
    LiveCQSpots a, b;
    for (auto * s : {&a, &b})
      {
        QVERIFY (s->set_endpoint (server.url ()));
        s->set_share (&share);
      }
    QSignalSpy got_a {&a, &LiveCQSpots::spots}, got_b {&b, &LiveCQSpots::spots};
    LiveCQSpots::Query q;
    q.band_sum = 2;
    a.fetch (q);
    QTRY_COMPARE (got_a.count (), 1);
    b.fetch (q);                                             // answered from the store, a moment later
    QVERIFY (b.busy ());
    b.abort ();
    QVERIFY (!b.busy ());
    QTest::qWait (20);
    QCOMPARE (got_b.count (), 0);
    QCOMPARE (server.requests ().size (), 1);
  }
};

QTEST_MAIN (TestLiveCQSpots)
#include "test_livecq_spots.moc"
