#include <QtTest>

#include <algorithm>

#include "Audio/IqHuntQueue.hpp"
#include "Audio/IqHuntRun.hpp"

using namespace IqHuntRun;

namespace
{
  bool has (std::vector<std::string> const& a, std::string const& x)
  {
    return std::find (a.begin (), a.end (), x) != a.end ();
  }
  std::string after (std::vector<std::string> const& a, std::string const& x)
  {
    auto it = std::find (a.begin (), a.end (), x);
    return it == a.end () || it + 1 == a.end () ? std::string {} : *(it + 1);
  }
}

class TestIqHuntQueueRun : public QObject
{
  Q_OBJECT
private slots:
  void earliestDeadlineFirst ()
  {
    IqHuntQueue q;
    q.setBudget (45.0);
    q.add ({0, 100.0, 120.0, 1});     // WSPR: deadline 265
    q.add ({1, 190.0, 15.0, 2});      // FT8: deadline 250
    q.add ({2, 200.0, 15.0, 3});      // FT8: deadline 260
    QCOMPARE (q.take (210.0)->payload, std::uint64_t (2));
    QCOMPARE (q.take (210.0)->payload, std::uint64_t (3));
    QCOMPARE (q.take (210.0)->payload, std::uint64_t (1));
    QVERIFY (!q.take (210.0));
  }
  void expiredJobsAreDroppedAndCounted ()
  {
    IqHuntQueue q;
    q.setBudget (45.0);
    q.add ({0, 0.0, 15.0, 10});       // deadline 60
    q.add ({1, 0.0, 15.0, 11});       // deadline 60
    q.add ({1, 30.0, 15.0, 12});      // deadline 90
    std::vector<std::uint64_t> freed;
    auto j = q.take (61.0, &freed);
    QVERIFY (j);
    QCOMPARE (j->payload, std::uint64_t (12));
    QCOMPARE (freed.size (), size_t (2));
    QCOMPARE (q.dropped (0), 1);
    QCOMPARE (q.dropped (1), 1);
    QCOMPARE (q.droppedTotal (), 2);
    // a job exactly at its deadline still runs
    q.add ({0, 0.0, 15.0, 13});
    QVERIFY (q.take (60.0));
  }
  void expireDropsWithoutTakingAJob ()
  {
    IqHuntQueue q;
    q.setBudget (45.0);
    q.add ({0, 0.0, 15.0, 10});       // deadline 60
    q.add ({1, 30.0, 15.0, 11});      // deadline 90
    std::vector<std::uint64_t> freed;
    q.expire (61.0, &freed);
    QCOMPARE (freed.size (), size_t (1));
    QCOMPARE (freed.at (0), std::uint64_t (10));
    QCOMPARE (q.dropped (0), 1);
    QCOMPARE (q.pending (), size_t (1));
  }
  void removeSlotTakesOnlyThatSlotAndCountsNothing ()
  {
    IqHuntQueue q;
    q.add ({0, 0.0, 15.0, 1});
    q.add ({1, 0.0, 15.0, 2});
    q.add ({0, 15.0, 15.0, 3});
    std::vector<std::uint64_t> removed;
    q.removeSlot (0, &removed);
    QCOMPARE (removed.size (), size_t (2));
    QCOMPARE (q.pending (), size_t (1));
    QCOMPARE (q.droppedTotal (), 0);
    QCOMPARE (q.take (0.0)->payload, std::uint64_t (2));
  }
  void resetDroppedZeroesEverySlotAndKeepsWaitingJobs ()
  {
    IqHuntQueue q;
    q.setBudget (45.0);
    q.add ({0, 0.0, 15.0, 10});       // deadline 60
    q.add ({1, 0.0, 15.0, 11});       // deadline 60
    q.add ({2, 100.0, 15.0, 12});     // deadline 160
    q.expire (61.0);
    QCOMPARE (q.droppedTotal (), 2);
    q.resetDropped ();
    QCOMPARE (q.dropped (0), 0);
    QCOMPARE (q.dropped (1), 0);
    QCOMPARE (q.droppedTotal (), 0);
    QCOMPARE (q.pending (), size_t (1));
    // counting starts again from zero
    q.add ({0, 0.0, 15.0, 13});
    q.expire (61.0);
    QCOMPARE (q.dropped (0), 1);
  }
  void tiesGoToTheEarlierPeriodThenSlot ()
  {
    IqHuntQueue q;
    q.add ({2, 0.0, 30.0, 1});        // deadline 75
    q.add ({1, 15.0, 15.0, 2});       // deadline 75
    q.add ({0, 15.0, 15.0, 3});       // deadline 75
    QCOMPARE (q.take (0.0)->payload, std::uint64_t (1));
    QCOMPARE (q.take (0.0)->payload, std::uint64_t (3));
    QCOMPARE (q.take (0.0)->payload, std::uint64_t (2));
  }
  void jt9OptionsPerMode ()
  {
    auto ft8 = jt9Args ({Mode::FT8}, "D", "w.wav", "W3SZ");
    QVERIFY (has (ft8, "--ft8"));
    QCOMPARE (after (ft8, "-c"), std::string ("W3SZ"));       // never jt9's default K1ABC
    QCOMPARE (after (ft8, "-a"), std::string ("D"));
    QCOMPARE (ft8.back (), std::string ("w.wav"));
    QVERIFY (!has (ft8, "-X"));
    QCOMPARE (after (ft8, "-L"), std::string ("200"));
    QCOMPARE (after (ft8, "-H"), std::string ("4900"));
    auto ft4 = jt9Args ({Mode::FT4}, "D", "w.wav", "W3SZ");
    QVERIFY (has (ft4, "--ft4"));
    QCOMPARE (after (ft4, "-p"), std::string ("7"));
    QCOMPARE (after (ft4, "-L"), std::string ("200"));
    QCOMPARE (after (ft4, "-H"), std::string ("4900"));
    auto jt65 = jt9Args ({Mode::JT65, 'B'}, "D", "w.wav", "W3SZ");
    QCOMPARE (after (jt65, "-d"), std::string ("35"));        // deep search reads CALL3.TXT
    QCOMPARE (after (jt65, "-b"), std::string ("B"));
    QCOMPARE (after (jt65, "-X"), std::string ("64"));
    QCOMPARE (after (jt65, "-c"), std::string ("W3SZ"));
    // -F 1000 keeps the whole band in the search (below 1000 jt9 looks only near -f)
    QCOMPARE (after (jt65, "-f"), std::string ("1500"));
    QCOMPARE (after (jt65, "-F"), std::string ("1000"));
    QCOMPARE (after (jt65, "-L"), std::string ("200"));
    QCOMPARE (after (jt65, "-H"), std::string ("4900"));
    auto q65 = jt9Args ({Mode::Q65, 'E', 120}, "D", "w.wav", "W3SZ");
    QVERIFY (has (q65, "--q65"));
    QCOMPARE (after (q65, "-b"), std::string ("E"));
    QCOMPARE (after (q65, "-p"), std::string ("120"));
    QCOMPARE (after (q65, "-X"), std::string ("64"));
    QCOMPARE (after (q65, "-f"), std::string ("1500"));
    QCOMPARE (after (q65, "-F"), std::string ("1000"));
    QCOMPARE (after (q65, "-L"), std::string ("200"));
    QCOMPARE (after (q65, "-H"), std::string ("4900"));
    QVERIFY (jt9Args ({Mode::WSPR}, "D", "w.wav", "W3SZ").empty ());
    QVERIFY (!has (jt9Args ({Mode::FT8}, "D", "w.wav", ""), "-c"));
  }
  void periods ()
  {
    QCOMPARE (periodSeconds ({Mode::FT8}), 15.0);
    QCOMPARE (periodSeconds ({Mode::FT4}), 7.5);
    QCOMPARE (periodSeconds ({Mode::JT65}), 60.0);
    QCOMPARE (periodSeconds ({Mode::Q65, 'A', 300}), 300.0);
    QCOMPARE (periodSeconds ({Mode::WSPR}), 120.0);
  }
  void wsprdArguments ()
  {
    auto a = wsprdArgs ("D", "w.wav", 14.0956);
    QCOMPARE (after (a, "-f"), std::string ("14.095600"));
    QCOMPARE (after (a, "-a"), std::string ("D"));
    QCOMPARE (a.back (), std::string ("w.wav"));
  }
  void wsprLines ()
  {
    auto s = parseWsprLine ("150426 0918  -9  1.13  14.0970463  ND6P DM04 30            0  0.68  1  1    0  0   0     1   612");
    QVERIFY (s);
    QCOMPARE (s->utc, std::string ("0918"));
    QCOMPARE (s->snr, -9);
    QCOMPARE (s->dt, 1.13);
    QCOMPARE (s->freq_mhz, 14.0970463);
    QCOMPARE (s->call, std::string ("ND6P"));
    QCOMPARE (s->grid, std::string ("DM04"));
    QCOMPARE (s->power_dbm, 30);
    auto t2 = parseWsprLine ("150426 0918 -12  0.50  14.0970000  K1ABC/P 37            0  0.68  1  1    0  0   0     1   612");
    QVERIFY (t2);
    QCOMPARE (t2->call, std::string ("K1ABC/P"));
    QVERIFY (t2->grid.empty ());
    QCOMPARE (t2->power_dbm, 37);
    auto t3 = parseWsprLine ("150426 0918 -12  0.50  14.0970000  <K1ABC> FN42AB 37   0  0.68  1  1    0  0   0     1   612");
    QVERIFY (t3);
    QCOMPARE (t3->grid, std::string ("FN42AB"));
    QVERIFY (!parseWsprLine (""));
    QVERIFY (!parseWsprLine ("garbage line with not enough fields here"));
  }
};

QTEST_APPLESS_MAIN (TestIqHuntQueueRun)
#include "test_iq_hunt_queue_run.moc"
