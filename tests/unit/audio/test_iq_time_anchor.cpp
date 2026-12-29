#include <QtTest>

#include "Audio/IqTimeAnchor.hpp"

namespace
{
  constexpr double base_utc = 1796147000.0;   // UTC of stream time zero in these tests
}

class TestIqTimeAnchor : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void not_valid_before_the_first_reading ()
  {
    IqTimeAnchor a;
    QVERIFY (!a.valid ());
  }

  Q_SLOT void exact_stamps_give_the_true_zero ()
  {
    IqTimeAnchor a;
    for (int i = 0; i < 100; ++i)
      QVERIFY (a.addRead (i * 0.1, base_utc + i * 0.1));
    QVERIFY (a.valid ());
    QCOMPARE (a.utcOfStreamZero (), base_utc);
    QCOMPARE (a.utcOfElapsed (12.5), base_utc + 12.5);
    QCOMPARE (a.elapsedAtUtc (base_utc + 30.0), 30.0);
  }

  Q_SLOT void late_stamps_never_move_the_zero_later_than_the_least_late_one ()
  {
    IqTimeAnchor a;
    for (int i = 0; i < 100; ++i)
      {
        // every stamp late by 5..45 ms, the least late one is 5 ms
        double const late = 0.005 + 0.010 * (i % 5);
        a.addRead (i * 0.1, base_utc + i * 0.1 + late);
      }
    QVERIFY (qAbs (a.utcOfStreamZero () - (base_utc + 0.005)) < 1e-9);
  }

  Q_SLOT void a_stall_that_delays_many_readings_is_forgotten_after_the_window ()
  {
    IqTimeAnchor a {10.0, 2.0};
    for (int i = 0; i < 50; ++i) a.addRead (i * 0.1, base_utc + i * 0.1 + 0.01);
    for (int i = 50; i < 100; ++i) a.addRead (i * 0.1, base_utc + i * 0.1 + 0.9);   // stalled
    // the earlier readings are still inside the 10 s window
    QVERIFY (qAbs (a.utcOfStreamZero () - (base_utc + 0.01)) < 1e-9);
    for (int i = 100; i < 300; ++i) a.addRead (i * 0.1, base_utc + i * 0.1 + 0.9);
    // 20 s later only stalled readings remain: the zero follows them
    QVERIFY (qAbs (a.utcOfStreamZero () - (base_utc + 0.9)) < 1e-9);
  }

  Q_SLOT void an_implausible_reading_is_ignored_and_reported ()
  {
    IqTimeAnchor a {40.0, 2.0};
    QVERIFY (a.addRead (0.0, base_utc));
    QVERIFY (a.addRead (1.0, base_utc + 1.0));
    QVERIFY (!a.addRead (2.0, base_utc + 2.0 + 5.0));
    QCOMPARE (a.utcOfStreamZero (), base_utc);
    // the stream goes on as before
    QVERIFY (a.addRead (3.0, base_utc + 3.0));
  }

  Q_SLOT void a_step_of_the_host_clock_is_followed_after_enough_agreeing_readings ()
  {
    IqTimeAnchor a {40.0, 2.0, 20, 5.0};
    for (int i = 0; i < 10; ++i) QVERIFY (a.addRead (i * 0.1, base_utc + i * 0.1));
    // the host clock is stepped 3 s: readings are ignored until 20 of them agree over 5 s
    for (int i = 10; i < 60; ++i) QVERIFY (!a.addRead (i * 0.1, base_utc + i * 0.1 + 3.0));
    QCOMPARE (a.utcOfStreamZero (), base_utc);
    QVERIFY (a.addRead (6.0, base_utc + 6.0 + 3.0));
    QCOMPARE (a.utcOfStreamZero (), base_utc + 3.0);
    QVERIFY (a.addRead (6.1, base_utc + 6.1 + 3.0));
  }

  Q_SLOT void a_backlog_that_drains_after_a_stall_never_moves_the_zero ()
  {
    IqTimeAnchor a {40.0, 2.0, 20, 5.0};
    for (int i = 0; i < 10; ++i) QVERIFY (a.addRead (i * 0.1, base_utc + i * 0.1));
    // the reader stalls 5 s; the backlog is then read at once, stamped with
    // one host time, so the offset falls by a second per stream second
    for (int i = 10; i < 60; ++i) a.addRead (i * 0.1, base_utc + 6.0);
    QCOMPARE (a.utcOfStreamZero (), base_utc);
    for (int i = 60; i < 100; ++i) QVERIFY (a.addRead (i * 0.1, base_utc + i * 0.1));
    QCOMPARE (a.utcOfStreamZero (), base_utc);
  }

  Q_SLOT void scattered_outliers_never_start_over ()
  {
    IqTimeAnchor a {40.0, 2.0, 20};
    for (int i = 0; i < 200; ++i)
      {
        // every other reading is 5 s or more late, and later each time
        double const late = (i % 2) ? 5.0 + 0.1 * i : 0.0;
        a.addRead (i * 0.1, base_utc + i * 0.1 + late);
      }
    QCOMPARE (a.utcOfStreamZero (), base_utc);
  }

  Q_SLOT void interleaved_outliers_with_one_offset_never_start_over ()
  {
    IqTimeAnchor a {40.0, 2.0, 20};
    for (int i = 0; i < 200; ++i)
      a.addRead (i * 0.1, base_utc + i * 0.1 + ((i % 2) ? 3.0 : 0.0));
    // every bad reading agrees with the others, but a good one comes between them
    QCOMPARE (a.utcOfStreamZero (), base_utc);
  }

  Q_SLOT void readings_that_disagree_with_each_other_never_start_over ()
  {
    IqTimeAnchor a {40.0, 2.0, 20};
    for (int i = 0; i < 10; ++i) QVERIFY (a.addRead (i * 0.1, base_utc + i * 0.1));
    // 40 readings in a row, each 3 s later than the one before
    for (int i = 10; i < 50; ++i) QVERIFY (!a.addRead (i * 0.1, base_utc + i * 0.1 + 3.0 * (i - 9)));
    QCOMPARE (a.utcOfStreamZero (), base_utc);
  }

  Q_SLOT void a_first_reading_that_was_far_too_late_is_replaced ()
  {
    IqTimeAnchor a {40.0, 2.0, 20, 5.0};
    QVERIFY (a.addRead (0.0, base_utc + 3.0));
    for (int i = 1; i < 45; ++i) QVERIFY (!a.addRead (i * 0.1, base_utc + i * 0.1));
    QVERIFY (a.addRead (5.5, base_utc + 5.5));
    QCOMPARE (a.utcOfStreamZero (), base_utc);
  }

  Q_SLOT void reset_forgets_everything ()
  {
    IqTimeAnchor a;
    a.addRead (0.0, base_utc);
    a.reset ();
    QVERIFY (!a.valid ());
    // a new stream may have a different epoch: the first reading after
    // reset defines what is plausible
    QVERIFY (a.addRead (0.0, base_utc + 3600.0));
    QCOMPARE (a.utcOfStreamZero (), base_utc + 3600.0);
  }
};

QTEST_GUILESS_MAIN (TestIqTimeAnchor)

#include "test_iq_time_anchor.moc"
