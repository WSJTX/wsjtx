#include <QtTest>
#include "Transceiver/DirectHamlibRecovery.hpp"

class TestDirectHamlibRecovery final : public QObject
{
  Q_OBJECT

private slots:
  void exactDelaysAndExhaustion ()
  {
    DirectHamlibRecovery recovery;
    recovery.begin ();
    qint64 now {100};
    int const delays[] {1000, 2000, 4000, 8000, 16000, 30000, 30000, 30000, 30000, 30000};
    for (int attempt = 0; attempt != 10; ++attempt)
      {
        // Teardown time is deliberately separate from the retry delay.
        now += 137;
        QVERIFY (recovery.schedule (now));
        QCOMPARE (recovery.remaining (now), qint64 {delays[attempt]});
        QVERIFY (!recovery.dispatch (now + delays[attempt] - 1));
        now += delays[attempt];
        QVERIFY (recovery.dispatch (now));
        QCOMPARE (recovery.attempts (), attempt + 1);
        QVERIFY (!recovery.dispatch (now));
      }
    QVERIFY (!recovery.schedule (now));
  }

  void pausePreservesRemainingDelay ()
  {
    DirectHamlibRecovery recovery;
    recovery.begin ();
    recovery.schedule (0);
    recovery.pause (true, 400);
    QCOMPARE (recovery.remaining (9000), qint64 {600});
    QVERIFY (!recovery.dispatch (9000));
    recovery.pause (false, 10000);
    QVERIFY (!recovery.dispatch (10599));
    QVERIFY (recovery.dispatch (10600));
    QCOMPARE (recovery.attempts (), 1);
  }

  void completionWhilePausedStartsDelayOnResume ()
  {
    DirectHamlibRecovery recovery;
    recovery.pause (true, 50);
    recovery.begin ();
    QVERIFY (recovery.schedule (5000));
    recovery.pause (false, 7000);
    QVERIFY (!recovery.dispatch (7999));
    QVERIFY (recovery.dispatch (8000));
  }

  void healthyIntervalExcludesPauseAndRejectsFlapping ()
  {
    DirectHamlibRecovery recovery;
    recovery.begin ();
    QVERIFY (!recovery.healthy (true, 0));
    QVERIFY (!recovery.healthy (true, 9999));
    QVERIFY (!recovery.healthy (false, 9999));
    QVERIFY (!recovery.healthy (true, 10000));
    recovery.pause (true, 15000);
    QVERIFY (!recovery.healthy (true, 60000));
    recovery.pause (false, 60000);
    QVERIFY (!recovery.healthy (true, 64999));
    QVERIFY (recovery.healthy (true, 65000));
  }

  void cancellationInvalidatesScheduledAttempt ()
  {
    DirectHamlibRecovery recovery;
    recovery.begin ();
    recovery.schedule (0);
    recovery.cancel ();
    QVERIFY (!recovery.dispatch (100000));
    QVERIFY (!recovery.active ());
    recovery.begin ();
    QCOMPARE (recovery.attempts (), 0);
    QVERIFY (recovery.schedule (100000));
    QVERIFY (recovery.dispatch (101000));
  }
};

QTEST_GUILESS_MAIN (TestDirectHamlibRecovery)
#include "test_direct_hamlib_recovery.moc"
