#include <QtTest>
#include "OperatingFrequency.hpp"
#include "FrequencyAdapter.hpp"

namespace
{
  using Owner = OperatingFrequency;
  using Path = RigFrequency::Path;
  using Outcome = RigFrequency::Outcome;
  using Basis = RigFrequency::Basis;
  constexpr Radio::Frequency rf = 10368200000ULL;
  constexpr Radio::Frequency intermediate = 144200000;
  Owner::Observation offline {false, false, false, 0, 0};
  Owner::Observation initial {true, false, false, intermediate, 0};
  Owner::Context automatic {false, true, true, true, false};
  RigFrequencyChangePolicy::Activity idle;

  struct IndependentRig
  {
    QVector<RigFrequency::Request> commands;
    Radio::Frequency appliedRx = intermediate;
    Radio::Frequency appliedTx = 0;
    quint64 serial = 0;
    bool accepted = true;

    bool operator() (RigFrequency::Request const& request)
    {
      commands.append (request);
      return accepted;
    }
    void apply (int index)
    {
      auto const& request = commands.at (index);
      (request.path == Path::Rx ? appliedRx : appliedTx) = request.target;
    }
    void result (Owner& owner, int index, Outcome outcome = Outcome::Established,
                 Basis basis = Basis::Readback)
    {
      auto const& request = commands.at (index);
      owner.handleResult ({request, outcome, basis,
                           request.path == Path::Rx ? appliedRx : appliedTx});
    }
    void establish (Owner& owner, int index)
    {
      apply (index);
      result (owner, index);
    }
    RigFrequency::Evidence evidence (Path path, RigFrequency::Request operation = {})
    {
      return {1, ++serial, path, path == Path::Rx ? appliedRx : appliedTx,
              Basis::Readback, operation};
    }
    Owner::Observation report (bool ptt = false, bool split = false) const
    { return {true, ptt, split, appliedRx, appliedTx}; }
  };

  void connectOwner (Owner& owner) { owner.setConnectionGeneration (1); }
  Owner::Context monitoring ()
  {
    auto context = automatic;
    context.monitoring = true;
    return context;
  }
}

class TestOperatingFrequency : public QObject
{
  Q_OBJECT
private slots:
  void outOfRangeCorrectionsPreserveNominalDial ()
  {
    Owner frequency;
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (1000, -1000);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    rig.appliedRx = 500;
    frequency.observe (rig.evidence (Path::Rx), monitoring ());
    QCOMPARE (frequency.rx (), rf);
    QVERIFY (!frequency.requestTx (500, std::ref (rig)));
    frequency.setDesiredCorrection (-1000, 0);
    QVERIFY (!frequency.requestNominal (1000, std::ref (rig)));
    QVERIFY (!frequency.requestNominal (500, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (frequency.rx (), rf);
    QVERIFY (frequency.requestNominal (1001, std::ref (rig)));
    QCOMPARE (rig.commands.last ().target, Radio::Frequency {1});
  }

  void aRefusedDialGoesBack_data ()
  {
    QTest::addColumn<bool> ("reconnected");
    QTest::addColumn<qint64> ("correction");
    QTest::newRow ("same connection") << false << qint64 (0);
    QTest::newRow ("same connection, Doppler correction") << false << qint64 (300);
    QTest::newRow ("restored on a new connection") << true << qint64 (0);
  }

  void aRefusedDialGoesBack ()
  {
    QFETCH (bool, reconnected);
    QFETCH (qint64, correction);
    Owner frequency;
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (correction, -correction);
    QVERIFY (frequency.requestNominal (7074000, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestNominal (70154000, std::ref (rig)));
    if (reconnected)
      {
        frequency.setConnectionGeneration (2);
        frequency.retry (2);
        rig.appliedRx = 14100000;            // the new connection's own frequency
        QVERIFY (frequency.requestNominal (70154000, std::ref (rig)));
      }
    int const refused = rig.commands.size () - 1;
    // the order in which the answers arrive, here for the first attempt and one retry
    for (int attempt = 0; attempt < 2; ++attempt)
      {
        rig.result (frequency, refused, Outcome::Pending, Basis::Retained);
        RigFrequency::Result answer {rig.commands.at (refused), Outcome::Deferred, Basis::Retained, rig.appliedRx};
        answer.retry = true;
        frequency.handleResult (answer);
        QCOMPARE (frequency.dialAfterRefusal (answer), Radio::Frequency {0});   // deferred, not refused
        answer.refused = true;
        QCOMPARE (frequency.dialAfterRefusal (answer), Radio::Frequency {7074000});
      }
    RigFrequency::Result answer {rig.commands.at (refused), Outcome::Deferred, Basis::Retained, rig.appliedRx};
    answer.retry = answer.refused = true;
    QVERIFY (frequency.requestNominal (7074000, std::ref (rig)));
    QCOMPARE (rig.commands.size (), refused + 2);
    QCOMPARE (rig.commands.last ().target, Radio::Frequency (7074000 + correction));
    // a late answer about the refused dial does not undo the newer choice
    frequency.handleResult (answer);
    QCOMPARE (frequency.dialAfterRefusal (answer), Radio::Frequency {0});
    rig.establish (frequency, refused + 1);
    QCOMPARE (frequency.rx (), Radio::Frequency {7074000});
    QVERIFY (!frequency.recoveryRequired ());
  }

  void cfomCorrectionDeferredDuringStopTail_data ()
  {
    QTest::addColumn<qint64> ("initialCorrection");
    QTest::addColumn<qint64> ("step");
    QTest::newRow ("positive-fine") << qint64 (125) << qint64 (7);
    QTest::newRow ("negative-fine") << qint64 (-125) << qint64 (-7);
    QTest::newRow ("cross-zero-ten-hertz") << qint64 (-20) << qint64 (10);
    QTest::newRow ("twenty-hertz") << qint64 (40) << qint64 (-20);
    QTest::newRow ("hundred-hertz") << qint64 (300) << qint64 (100);
    QTest::newRow ("unchanged") << qint64 (125) << qint64 (0);
  }

  void cfomCorrectionDeferredDuringStopTail ()
  {
    QFETCH (qint64, initialCorrection);
    QFETCH (qint64, step);
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (initialCorrection, -initialCorrection);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestTx (rf, std::ref (rig)));
    rig.establish (frequency, 1);
    auto const context = monitoring ();
    frequency.observe (rig.evidence (Path::Rx), context);
    auto established = initialCorrection;
    for (int cycle = 1; cycle <= 8; ++cycle)
      {
        auto receiving = rig.report ();
        auto transmitting = rig.report (true, true);
        frequency.reconcile (receiving, transmitting, context, std::ref (rig));
        auto const desired = initialCorrection + cycle * step;
        frequency.setDesiredCorrection (desired, -desired);
        RigFrequencyChangePolicy::Activity tail;
        tail.stopDelayActive = true;
        tail.rigPtt = true;
        auto const count = rig.commands.size ();
        QVERIFY (!frequency.applyCorrection (Path::Rx, tail, false, std::ref (rig)));
        QCOMPARE (rig.commands.size (), count);
        frequency.reconcile (transmitting, receiving, context, std::ref (rig));
        frequency.observe (rig.evidence (Path::Rx), context);
        QCOMPARE (frequency.rx (), rf);
        QCOMPARE (frequency.tx (), rf);
        QCOMPARE (frequency.remembered (), rf);
        QCOMPARE (frequency.correctedRx (), rf + established);
        QCOMPARE (rig.appliedRx, rf + established);
        QVERIFY (frequency.applyCorrection (Path::Rx, idle, false, std::ref (rig)));
        if (desired != established) rig.establish (frequency, rig.commands.size () - 1);
        QVERIFY (frequency.applyCorrection (Path::Tx, idle, false, std::ref (rig)));
        if (desired != established) rig.establish (frequency, rig.commands.size () - 1);
        QCOMPARE (rig.appliedRx, rf + desired);
        QCOMPARE (rig.appliedTx, rf - desired);
        frequency.observe (rig.evidence (Path::Rx), context);
        frequency.observe (rig.evidence (Path::Tx), context);
        QCOMPARE (frequency.rx (), rf);
        QCOMPARE (frequency.tx (), rf);
        QCOMPARE (frequency.remembered (), rf);
        established = desired;
      }
  }

  void startupAndDoppler_data ()
  {
    QTest::addColumn<bool> ("responseFirst");
    QTest::addColumn<qint64> ("initialCorrection");
    QTest::newRow ("correction-before-response") << false << qint64 (0);
    QTest::newRow ("response-before-correction") << true << qint64 (0);
    QTest::newRow ("nonzero-correction-before-response") << false << qint64 (125);
    QTest::newRow ("nonzero-response-before-correction") << true << qint64 (125);
  }

  void startupAndDoppler ()
  {
    QFETCH (bool, responseFirst);
    QFETCH (qint64, initialCorrection);
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (initialCorrection, -50);
    auto context = automatic;
    auto const transition = frequency.reconcile (offline, initial, context, std::ref (rig));
    QVERIFY (transition.restorationAccepted);
    QVERIFY (transition.monitor && *transition.monitor);
    QCOMPARE (transition.before.rx, 0ULL);
    QCOMPARE (transition.after.rx, rf);
    QCOMPARE (transition.after.tx, rf);
    QCOMPARE (transition.after.remembered, rf);
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (rig.commands.first ().target, rf + initialCorrection);
    context.monitoring = true;
    if (responseFirst) rig.establish (frequency, 0);
    frequency.setDesiredCorrection (175, -50);
    if (!responseFirst)
      {
        QVERIFY (!frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
        rig.establish (frequency, 0);
      }
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    QCOMPARE (rig.commands.last ().target, rf + 175);
    rig.establish (frequency, 1);
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.tx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    auto const count = rig.commands.size ();
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    QCOMPARE (rig.commands.size (), count);
    auto duplicate = rig.evidence (Path::Rx);
    frequency.observe (duplicate, context);
    frequency.observe (duplicate, context);
    rig.appliedRx += 1000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf + 1000);
    QCOMPARE (frequency.remembered (), rf + 1000);
  }

  void manualMonitorPreservesSavedTarget ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    auto context = automatic;
    context.monitorAtStartup = false;
    auto transition = frequency.reconcile (offline, initial, context, std::ref (rig));
    QVERIFY (transition.monitor && !*transition.monitor);
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.tx (), intermediate);
    QCOMPARE (frequency.remembered (), rf);
    rig.appliedRx += 2000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rig.appliedRx);
    QCOMPARE (frequency.remembered (), rf);
    transition = frequency.enableMonitor (context, std::ref (rig));
    QVERIFY (transition.restorationAccepted);
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (rig.commands.first ().target, rf);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    // A discovery report queued behind restoration cannot overwrite its target.
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf);
    rig.establish (frequency, 0);
    QCOMPARE (rig.appliedRx, rf);
  }

  void restorationEligibility_data ()
  {
    QTest::addColumn<bool> ("restore");
    QTest::addColumn<bool> ("echo");
    QTest::addColumn<bool> ("allowed");
    QTest::newRow ("disabled") << false << false << true;
    QTest::newRow ("monitor-blocked") << true << false << false;
  }
  // (echo column kept for the rows above; Echo restoring is tested separately)

  void restoresWithoutMonitor_data ()
  {
    QTest::addColumn<bool> ("inputAvailable");
    QTest::addColumn<bool> ("dummy");
    QTest::addColumn<bool> ("monitorAtStartup");
    QTest::newRow ("echo") << true << false << true;
    QTest::newRow ("echo without input") << false << false << true;
    QTest::newRow ("rig none with Monitor off") << true << true << false;
    QTest::newRow ("rig none without input") << false << true << true;
  }

  void restoresWithoutMonitor ()
  {
    QFETCH (bool, inputAvailable);
    QFETCH (bool, dummy);
    QFETCH (bool, monitorAtStartup);
    // Orders: the radio's report is adopted first; the saved dial is applied
    // locally (radio unreachable) first; the dial arrives with the radio online.
    for (auto const order : {0, 1, 2})
      {
        Owner frequency {rf};
        IndependentRig rig;
        auto context = automatic;
        context.echo = !dummy;
        context.dummyRig = dummy;
        context.monitorAtStartup = monitorAtStartup;
        context.inputAvailable = inputAvailable;
        if (order == 2)
          {
            frequency.setConnectionGeneration (1, false);
            QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
            QVERIFY (rig.commands.isEmpty ());
          }
        connectOwner (frequency);
        if (order == 1)
          {
            frequency.observe (rig.evidence (Path::Rx), context);
            QCOMPARE (frequency.rx (), intermediate);
          }
        auto const transition = frequency.reconcile (offline, initial, context, std::ref (rig));
        QVERIFY (!transition.monitor.value_or (false));
        QVERIFY (transition.restorationAccepted);
        QCOMPARE (rig.commands.size (), 1);
        QCOMPARE (rig.commands.at (0).target, rf);
        QCOMPARE (frequency.rx (), rf);
        QCOMPARE (frequency.remembered (), rf);
      }
  }

  // A radio IQ slice is new at every connection: the saved dial is sent to it at start-up whatever
  // the Monitor options say, and only then.
  void aNewSliceGetsTheSavedDialAtStartup_data ()
  {
    QTest::addColumn<bool> ("newSlice");
    QTest::addColumn<bool> ("monitorAtStartup");
    QTest::newRow ("new slice, Monitor on") << true << true;
    QTest::newRow ("new slice, Monitor off") << true << false;
    QTest::newRow ("ordinary rig, Monitor on") << false << true;
  }

  void aNewSliceGetsTheSavedDialAtStartup ()
  {
    QFETCH (bool, newSlice);
    QFETCH (bool, monitorAtStartup);
    Owner frequency {rf};
    IndependentRig rig;
    auto context = automatic;
    context.restore = false;
    context.newSlice = newSlice;
    context.monitorAtStartup = monitorAtStartup;
    connectOwner (frequency);
    frequency.reconcile (offline, initial, context, std::ref (rig));
    QCOMPARE (rig.commands.size (), newSlice ? 1 : 0);
    if (newSlice)
      {
        QCOMPARE (rig.commands.at (0).target, rf);
        QCOMPARE (frequency.rx (), rf);
      }
    else
      {
        QCOMPARE (frequency.rx (), intermediate);
      }
  }

  // The restore belongs to the run's first online report. A later CAT reconnect
  // must not send the older saved dial after the operator has moved.
  void echoDoesNotResendItsDialAfterAReconnect ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    auto context = automatic;
    context.echo = true;
    QVERIFY (frequency.reconcile (offline, initial, context, std::ref (rig)).restorationAccepted);
    rig.establish (frequency, 0);
    // The operator tunes elsewhere; Echo follows the radio.
    rig.appliedRx = rf + 5000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf + 5000);
    auto const again = frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QVERIFY (!again.restorationAccepted);
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (frequency.rx (), rf + 5000);
  }

  void zeroAtStartupFollowsTheFirstUsableFrequency_data ()
  {
    QTest::addColumn<bool> ("evidenceFirst");
    QTest::newRow ("evidence-first") << true;
    QTest::newRow ("state-first") << false;
  }

  void zeroAtStartupFollowsTheFirstUsableFrequency ()
  {
    QFETCH (bool, evidenceFirst);
    Owner frequency {14074000};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (frequency.remembered (), std::ref (rig), false));
    connectOwner (frequency);
    auto context = automatic;
    context.restore = false;
    rig.appliedRx = 0;
    auto const zero = rig.report ();
    auto const startup = frequency.reconcile (offline, zero, context, std::ref (rig));
    QVERIFY (startup.monitor && *startup.monitor);
    context.monitoring = true;
    QCOMPARE (frequency.remembered (), 14074000ULL);

    rig.appliedRx = 10136000;
    if (evidenceFirst) frequency.observe (rig.evidence (Path::Rx), context);
    else frequency.reconcile (zero, rig.report (), context, std::ref (rig));
    QCOMPARE (frequency.rx (), rig.appliedRx);
    if (evidenceFirst) frequency.reconcile (zero, rig.report (), context, std::ref (rig));
    else frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.tx (), rig.appliedRx);
    QCOMPARE (frequency.remembered (), rig.appliedRx);
    rig.appliedRx += 1000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rig.appliedRx);
    QCOMPARE (frequency.tx (), rig.appliedRx);
    QCOMPARE (frequency.remembered (), rig.appliedRx);
    QVERIFY (rig.commands.isEmpty ());
  }

  void automaticCommandsWaitForTheStartupDial ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto context = automatic;
    context.restore = false;
    rig.appliedRx = 0;
    auto const checkUnresolved = [&] {
      QVERIFY (!frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
      QVERIFY (!frequency.requestTxPlan ({frequency.rx () + 500, 500}, std::ref (rig)));
      QVERIFY (rig.commands.isEmpty ());
    };
    checkUnresolved ();
    frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    checkUnresolved ();

    context.monitoring = true;
    rig.appliedRx = intermediate;
    frequency.observe (rig.evidence (Path::Rx), context);
    QVERIFY (frequency.requestTxPlan ({frequency.rx () + 500, 500}, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (rig.commands.first ().path, Path::Tx);
    QCOMPARE (rig.commands.first ().target, intermediate + 500);
  }

  void unavailableInputFollowsTheRadioUntilManualMonitor_data ()
  {
    QTest::addColumn<bool> ("restore");
    QTest::newRow ("follow") << false;
    QTest::newRow ("restore") << true;
  }

  void unavailableInputFollowsTheRadioUntilManualMonitor ()
  {
    QFETCH (bool, restore);
    Owner frequency {rf};
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto context = automatic;
    context.restore = restore;
    context.inputAvailable = false;
    frequency.observe (rig.evidence (Path::Rx), context);
    auto const startup = frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QVERIFY (!startup.monitor.value_or (false));
    QCOMPARE (frequency.rx (), intermediate);
    rig.appliedRx += 1000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rig.appliedRx);
    QCOMPARE (frequency.tx (), rig.appliedRx);
    QCOMPARE (frequency.remembered (), rf);
    QVERIFY (rig.commands.isEmpty ());

    context.inputAvailable = true;
    auto const retry = frequency.enableMonitor (context, std::ref (rig));
    QVERIFY (retry.monitor && *retry.monitor);
    QCOMPARE (retry.restorationAccepted, restore);
    QCOMPARE (frequency.rx (), restore ? rf : rig.appliedRx);
    QCOMPARE (rig.commands.size (), restore ? 1 : 0);
    if (restore)
      {
        QCOMPARE (rig.commands.first ().path, Path::Rx);
        QCOMPARE (rig.commands.first ().target, rf);
      }
  }

  // A WAV file is loading when the radio comes online, so Monitor cannot start.
  // With the last frequency not restored the dial still has to follow the radio:
  // the first report was dropped as undelivered and nothing asks for another.
  void firstFrequencyIsFollowedWhileMonitorIsBlocked ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto context = automatic;
    context.restore = false;
    context.monitorAllowed = false;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf);  // dropped: the radio has not been told yet
    frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QCOMPARE (frequency.rx (), intermediate);
    QVERIFY (rig.commands.isEmpty ());
    // Settled: later reports are followed as usual.
    rig.appliedRx += 1000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), intermediate + 1000);
  }

  // A restore that cannot run yet (Monitor blocked) leaves the dial as set and
  // the radio unseen; the radio's IF is still not adopted, and Monitor sends the
  // dial when it can.
  void blockedRestoreKeepsTheSavedDialUntilMonitorStarts ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto context = automatic;
    context.monitorAllowed = false;
    frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QCOMPARE (frequency.rx (), rf);
    QVERIFY (rig.commands.isEmpty ());
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf);
    context.monitorAllowed = true;
    QVERIFY (frequency.enableMonitor (context, std::ref (rig)).restorationAccepted);
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (rig.commands.at (0).target, rf);
  }

  // The first send is refused: the dial must stay undelivered and the radio
  // unseen together, so a later reading (the IF) is not adopted and re-sent.
  void refusedFirstSendKeepsTheDialUndelivered ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    rig.accepted = false;
    auto const context = monitoring ();
    QVERIFY (!frequency.reconcile (offline, rig.report (), context, std::ref (rig)).restorationAccepted);
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf);
    // The radio is reconciled again once it accepts the request.
    rig.accepted = true;
    QVERIFY (frequency.reconcile (rig.report (), rig.report (), context, std::ref (rig)).restorationAccepted);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (rig.commands.last ().target, rf);
  }

  // A station offset changed for the same dial: the established mapping is
  // stale, so the dial is sent again; without it nothing would go out.
  void reapplyRxSendsTheUnchangedDialAgain ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 1);
    QVERIFY (frequency.reapplyRx (std::ref (rig)));
    QCOMPARE (rig.commands.size (), 2);
    QCOMPARE (rig.commands.at (1).target, rig.commands.at (0).target);
    QVERIFY (frequency.snapshot ().pendingRx);
  }

  // The radio's reported ranges exclude the saved dial (a transverter offset that
  // puts the IF out of range). Sending it would be refused, and the refusal closes
  // rig control, so nothing is sent: the dial follows the radio and later
  // requests work.
  void unreachableSavedDialIsNotSentAndTheDialFollowsTheRadio ()
  {
    for (auto const echo : {false, true})
      {
        Owner frequency {rf};
        IndependentRig rig;
        frequency.setConnectionGeneration (1, false);
        QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
        connectOwner (frequency);
        auto context = monitoring ();
        context.echo = echo;
        context.monitoring = !echo;
        context.restoreReachable = false;
        frequency.observe (rig.evidence (Path::Rx), context);
        auto const result = frequency.reconcile (offline, rig.report (), context, std::ref (rig));
        QVERIFY (!result.restorationAccepted);
        QVERIFY (result.restoreUnreachable);
        QVERIFY (rig.commands.isEmpty ());
        QVERIFY (!frequency.recoveryRequired ());
        QCOMPARE (frequency.rx (), intermediate);
        QCOMPARE (frequency.remembered (), intermediate);
        // Not locked out: a request for a reachable dial is sent.
        QVERIFY (frequency.requestNominal (intermediate + 2000, std::ref (rig)));
        QCOMPARE (rig.commands.size (), 1);
      }
  }

  // Reachable (or no ranges known) behaves as before.
  void reachableSavedDialIsStillRestored ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto const context = monitoring ();
    QVERIFY (context.restoreReachable);
    frequency.observe (rig.evidence (Path::Rx), context);
    auto const result = frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QVERIFY (result.restorationAccepted);
    QVERIFY (!result.restoreUnreachable);
    QCOMPARE (rig.commands.at (0).target, rf);
  }
  void echoWithoutRestoreFollowsTheRadio ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    auto context = automatic;
    context.echo = true;
    context.restore = false;
    QVERIFY (!frequency.reconcile (offline, initial, context, std::ref (rig)).restorationAccepted);
    QVERIFY (rig.commands.isEmpty ());
    QCOMPARE (frequency.rx (), intermediate);
  }

  void restorationEligibility ()
  {
    QFETCH (bool, restore);
    QFETCH (bool, echo);
    QFETCH (bool, allowed);
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    auto context = automatic;
    context.restore = restore;
    context.echo = echo;
    context.monitorAllowed = allowed;
    auto transition = frequency.reconcile (offline, initial, context, std::ref (rig));
    QVERIFY (!transition.restorationAccepted);
    QVERIFY (rig.commands.isEmpty ());
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.remembered (), !restore && allowed && !echo ? intermediate : rf);
    frequency.enableMonitor (context, std::ref (rig));
    QVERIFY (rig.commands.isEmpty ());
  }

  void startupEvidencePrecedesState ()
  {
    for (auto const restore : {false, true})
      {
        Owner frequency {rf};
        connectOwner (frequency);
        IndependentRig rig;
        auto context = automatic;
        context.restore = restore;
        frequency.observe (rig.evidence (Path::Rx), context);
        QCOMPARE (frequency.remembered (), rf);
        auto transition = frequency.reconcile (offline, initial, context, std::ref (rig));
        QCOMPARE (frequency.rx (), restore ? rf : intermediate);
        QCOMPARE (frequency.remembered (), restore ? rf : intermediate);
        QCOMPARE (transition.restorationAccepted, restore);
      }
  }

  void rejectionAndReconnect ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    rig.accepted = false;
    auto context = automatic;
    auto transition = frequency.reconcile (offline, initial, context, std::ref (rig));
    QVERIFY (!transition.restorationAccepted);
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.tx (), intermediate);
    QCOMPARE (frequency.remembered (), rf);
    context.monitoring = true;
    frequency.reconcile (initial, initial, context, std::ref (rig));
    frequency.reconcile (initial, offline, context, std::ref (rig));
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.remembered (), rf);
    Owner::Observation zero {true, false, false, 0, 0};
    frequency.reconcile (initial, zero, context, std::ref (rig));
    QCOMPARE (frequency.remembered (), rf);
    frequency.reconcile (offline, initial, context, std::ref (rig));
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (frequency.remembered (), rf);
    context.monitoring = false;
    rig.accepted = true;
    transition = frequency.reconcile (offline, initial, context, std::ref (rig));
    QVERIFY (transition.restorationAccepted);
    QCOMPARE (rig.commands.size (), 2);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
  }

  void acceptedRequestsAndTxReports ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    auto const* stableRx = &frequency.rx ();
    frequency.setDesiredCorrection (125, 50);
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig)));
    QCOMPARE (rig.commands.last ().target, intermediate + 125);
    QCOMPARE (*stableRx, intermediate);
    QCOMPARE (frequency.tx (), intermediate);
    rig.establish (frequency, 0);
    rig.accepted = false;
    QVERIFY (!frequency.requestNominal (432200000, std::ref (rig)));
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.tx (), intermediate);
    QCOMPARE (frequency.remembered (), rf);
    QVERIFY (!frequency.requestNominal (0, std::ref (rig)));
    auto const context = monitoring ();
    rig.appliedRx = 432200125;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), 432200000ULL);
    QCOMPARE (frequency.remembered (), 432200000ULL);
    rig.accepted = true;
    QVERIFY (frequency.requestTx (432201000, std::ref (rig)));
    rig.establish (frequency, rig.commands.size () - 1);
    auto txContext = context;
    txContext.transmitting = txContext.split = true;
    frequency.observe (rig.evidence (Path::Tx), txContext);
    QCOMPARE (frequency.tx (), 432201000ULL);
    QCOMPARE (frequency.rx (), 432200000ULL);
    rig.appliedTx += 500;
    frequency.observe (rig.evidence (Path::Tx), txContext);
    QCOMPARE (frequency.tx (), 432201500ULL);
    frequency.setDesiredCorrection (125, 0);
    QVERIFY (frequency.applyCorrection (Path::Tx, idle, true, std::ref (rig)));
    rig.establish (frequency, rig.commands.size () - 1);
    rig.appliedTx = 432202000;
    frequency.observe (rig.evidence (Path::Tx), txContext);
    QCOMPARE (frequency.tx (), 432202000ULL);
    rig.accepted = false;
    QVERIFY (!frequency.requestTxPlan ({432203000, 500}, std::ref (rig)));
    QCOMPARE (frequency.tx (), 432202000ULL);
    QCOMPARE (frequency.audioOffset (), 0);
    rig.accepted = true;
    frequency.setDesiredCorrection (125, -25);
    QVERIFY (frequency.requestTxPlan ({432203000, 250}, std::ref (rig)));
    rig.establish (frequency, rig.commands.size () - 1);
    QCOMPARE (frequency.correctedTx (), 432202975ULL);
    QCOMPARE (frequency.rx (), 432200000ULL);
    QCOMPARE (frequency.audioOffset (), 250);
    QCOMPARE (frequency.snapshot ().audioOffset, 250);
    auto const commandCount = rig.commands.size ();
    QVERIFY (frequency.requestTxPlan ({0, 0}, std::ref (rig), true, false));
    QCOMPARE (rig.commands.size (), commandCount);
    QCOMPARE (frequency.tx (), 432203000ULL);
    QCOMPARE (frequency.audioOffset (), 0);
  }

  void retainedDuplicateAndStaleEvidence ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, 0);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    auto const context = monitoring ();
    auto old = rig.evidence (Path::Rx);
    frequency.observe (old, context);
    frequency.setDesiredCorrection (175, 0);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    auto retained = rig.evidence (Path::Rx);
    retained.basis = Basis::Retained;
    retained.value += 1000;
    frequency.observe (retained, context);
    QVERIFY (frequency.snapshot ().pendingRx);
    frequency.reconcile (rig.report (true), rig.report (false), context, std::ref (rig));
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.correctedRx (), rf + 125);
    rig.establish (frequency, 1);
    auto newest = rig.evidence (Path::Rx, rig.commands.at (1));
    frequency.observe (newest, context);
    frequency.observe (newest, context);
    frequency.observe (old, context);
    rig.result (frequency, 0);
    QCOMPARE (frequency.correctedRx (), rf + 175);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    auto wrongGeneration = newest;
    wrongGeneration.generation = 2;
    wrongGeneration.value += 5000;
    frequency.observe (wrongGeneration, context);
    QCOMPARE (frequency.rx (), rf);
  }

  void correctionRemovalAndCoalescing ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, -125);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    frequency.setDesiredCorrection (150, -150);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    for (int correction = 151; correction <= 1000; ++correction)
      {
        frequency.setDesiredCorrection (correction, -correction);
        QVERIFY (!frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
      }
    QCOMPARE (rig.commands.size (), 2);
    rig.establish (frequency, 1);
    QCOMPARE (frequency.correctedRx (), rf + 150);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    QCOMPARE (rig.commands.last ().target, rf + 1000);
    rig.result (frequency, 2, Outcome::Deferred);
    QVERIFY (!frequency.recoveryRequired ());
    QCOMPARE (frequency.correctedRx (), rf + 150);
    frequency.setDesiredCorrection (0, 0);
    RigFrequencyChangePolicy::Activity tail;
    tail.stopDelayActive = true;
    QVERIFY (!frequency.applyCorrection (Path::Rx, tail, false, std::ref (rig)));
    frequency.observe (rig.evidence (Path::Rx), monitoring ());
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.correctedRx (), rf + 150);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, false, std::ref (rig)));
    QCOMPARE (rig.commands.last ().target, rf);
    rig.establish (frequency, rig.commands.size () - 1);
    QCOMPARE (frequency.correctedRx (), rf);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
  }

  void deferredRequestThatWillBeRetried_data ()
  {
    QTest::addColumn<bool> ("retry");
    QTest::newRow ("retry-expected") << true;
    QTest::newRow ("cancelled") << false;
  }

  void deferredRequestThatWillBeRetried ()
  {
    QFETCH (bool, retry);
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig)));
    auto const request = rig.commands.at (0);
    RigFrequency::Result deferred {request, Outcome::Deferred, Basis::Retained, 0};
    deferred.retry = retry;
    frequency.handleResult (deferred);
    // A deferred request does not block a newer one either way.
    QVERIFY (!frequency.snapshot ().pendingRx);
    QVERIFY (!frequency.recoveryRequired ());
    rig.appliedRx = request.target;
    frequency.observe (rig.evidence (Path::Rx, request), monitoring ());
    QVERIFY (!frequency.recoveryRequired ());
    QCOMPARE (frequency.remembered (), rf);
    frequency.handleResult ({request, Outcome::Established, Basis::Readback, request.target});
    // The retry's accepted result completes the request only when it was kept.
    QCOMPARE (frequency.remembered (), retry ? intermediate : rf);
    QCOMPARE (frequency.snapshot ().establishedRxBasis, retry ? Basis::Readback : Basis::Retained);
  }

  void aRetryIsDroppedWhenANewerRequestIsDispatched ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig)));
    auto const first = rig.commands.at (0);
    RigFrequency::Result deferred {first, Outcome::Deferred, Basis::Retained, 0};
    deferred.retry = true;
    frequency.handleResult (deferred);
    QVERIFY (frequency.requestNominal (432200000, std::ref (rig)));
    auto const second = rig.commands.at (1);
    // The older request's late confirmation says nothing about the newer one.
    rig.appliedRx = first.target;
    frequency.observe (rig.evidence (Path::Rx, first), monitoring ());
    QVERIFY (frequency.snapshot ().pendingRx);
    QCOMPARE (frequency.remembered (), rf);
    rig.appliedRx = second.target;
    frequency.observe (rig.evidence (Path::Rx, second), monitoring ());
    QVERIFY (frequency.snapshot ().pendingRx);
    frequency.handleResult ({second, Outcome::Established, Basis::Readback, second.target});
    QVERIFY (!frequency.snapshot ().pendingRx);
    QCOMPARE (frequency.remembered (), 432200000ULL);
    // Nor can it complete in the newer request's place afterwards.
    rig.appliedRx = first.target;
    frequency.observe (rig.evidence (Path::Rx, first), monitoring ());
    QVERIFY (!frequency.recoveryRequired ());
    QCOMPARE (frequency.remembered (), 432200000ULL);
    QCOMPARE (frequency.correctedRx (), 432200000ULL);
    // The newer request is still the established one: asking again sends nothing.
    QVERIFY (frequency.requestNominal (432200000, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 2);
  }

  void aRefusedRequestKeepsTheRetry ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig)));
    auto const request = rig.commands.at (0);
    RigFrequency::Result deferred {request, Outcome::Deferred, Basis::Retained, 0};
    deferred.retry = true;
    frequency.handleResult (deferred);
    rig.accepted = false;
    QVERIFY (!frequency.requestNominal (432200000, std::ref (rig)));
    // Configuration still retries the first request, so it still completes it.
    rig.appliedRx = request.target;
    frequency.observe (rig.evidence (Path::Rx, request), monitoring ());
    QCOMPARE (frequency.remembered (), rf);
    frequency.handleResult ({request, Outcome::Established, Basis::Readback, request.target});
    QCOMPARE (frequency.remembered (), intermediate);
  }

  void returningToTheEstablishedFrequencyDuringARetryReplacesTheRetry ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestNominal (432200000, std::ref (rig)));
    RigFrequency::Result deferred {rig.commands.at (1), Outcome::Deferred, Basis::Retained, 0};
    deferred.retry = true;
    frequency.handleResult (deferred);
    QCOMPARE (rig.commands.size (), 2);
    // Asking for the established frequency again must not leave the radio
    // to the retry of the one that was abandoned.
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 3);
    QCOMPARE (rig.commands.last ().target, intermediate);
  }

  void independentPathResults_data ()
  {
    QTest::addColumn<bool> ("rxFirst");
    QTest::addColumn<bool> ("failed");
    QTest::newRow ("rx-established-tx-deferred") << true << false;
    QTest::newRow ("tx-established-rx-deferred") << false << false;
    QTest::newRow ("rx-established-tx-failed") << true << true;
    QTest::newRow ("tx-established-rx-failed") << false << true;
  }

  void independentPathResults ()
  {
    QFETCH (bool, rxFirst);
    QFETCH (bool, failed);
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestTx (rf, std::ref (rig)));
    rig.apply (1);
    rig.result (frequency, 1, Outcome::Established, Basis::BackendOperation);
    frequency.setDesiredCorrection (175, -50);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    QVERIFY (frequency.applyCorrection (Path::Tx, idle, true, std::ref (rig)));
    rig.apply (rxFirst ? 2 : 3);
    rig.result (frequency, rxFirst ? 2 : 3, Outcome::Established, Basis::Emulated);
    rig.result (frequency, rxFirst ? 3 : 2, failed ? Outcome::Failed : Outcome::Deferred);
    QCOMPARE (frequency.correctedRx (), rf + (rxFirst ? 175 : 0));
    QCOMPARE (frequency.correctedTx (), rf - (rxFirst ? 0 : 50));
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.tx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    QCOMPARE (frequency.recoveryRequired (), failed);
    QCOMPARE (frequency.snapshot ().establishedRxBasis, rxFirst ? Basis::Emulated : Basis::Readback);
    QCOMPARE (frequency.snapshot ().establishedTxBasis, rxFirst ? Basis::BackendOperation : Basis::Emulated);
    if (!failed)
      {
        QVERIFY (frequency.applyCorrection (rxFirst ? Path::Tx : Path::Rx,
                                            idle, true, std::ref (rig)));
        rig.establish (frequency, rig.commands.size () - 1);
        QCOMPARE (rig.appliedRx, rf + 175);
        QCOMPARE (rig.appliedTx, rf - 50);
      }
  }

  void unresolvedRequiresExplicitRetry ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, -50);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    frequency.setDesiredCorrection (175, -50);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    rig.result (frequency, 1, Outcome::Failed);
    QVERIFY (frequency.recoveryRequired ());
    frequency.disconnect ();
    frequency.setConnectionGeneration (2);
    auto report = rig.evidence (Path::Rx);
    report.generation = 2;
    report.value += 5000;
    frequency.observe (report, monitoring ());
    frequency.reconcile (offline, rig.report (), monitoring (), std::ref (rig));
    QVERIFY (!frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    rig.result (frequency, 1);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    QCOMPARE (frequency.correctedRx (), rf + 125);
    frequency.retry (2);
    frequency.observe (report, monitoring ());
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    QCOMPARE (rig.commands.last ().generation, 2ULL);
    QCOMPARE (rig.commands.last ().target, rf + 175);
    rig.establish (frequency, rig.commands.size () - 1);
    QCOMPARE (frequency.correctedRx (), rf + 175);
    QCOMPARE (frequency.rx (), rf);
    QVERIFY (!frequency.recoveryRequired ());
  }

  void commandEvidenceWaitsForResult_data ()
  {
    QTest::addColumn<bool> ("accepted");
    QTest::addColumn<bool> ("monitor");
    QTest::newRow ("accepted-monitoring") << true << true;
    QTest::newRow ("accepted-monitor-off") << true << false;
    QTest::newRow ("failed-after-matching-observation") << false << true;
  }

  void commandEvidenceWaitsForResult ()
  {
    QFETCH (bool, accepted);
    QFETCH (bool, monitor);
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, 0);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    frequency.setDesiredCorrection (175, 0);
    auto const next = rf + 1000;
    QVERIFY (frequency.requestNominal (next, std::ref (rig)));
    auto const request = rig.commands.last ();
    auto context = monitoring ();
    context.monitoring = monitor;
    frequency.observe (rig.evidence (Path::Rx, request), context);
    QVERIFY (frequency.snapshot ().pendingRx);
    QCOMPARE (frequency.correctedRx (), next + 125);
    rig.apply (1);
    auto evidence = rig.evidence (Path::Rx, request);
    evidence.basis = Basis::BackendOperation;
    frequency.observe (evidence, context);
    QVERIFY (!frequency.recoveryRequired ());
    QVERIFY (frequency.snapshot ().pendingRx);
    QCOMPARE (frequency.snapshot ().establishedRxBasis, Basis::Readback);
    QCOMPARE (frequency.correctedRx (), next + 125);
    QCOMPARE (frequency.remembered (), rf);

    rig.result (frequency, 1, accepted ? Outcome::Established : Outcome::Failed,
                Basis::BackendOperation);
    QCOMPARE (frequency.recoveryRequired (), !accepted);
    QCOMPARE (frequency.rx (), next);
    QCOMPARE (frequency.correctedRx (), next + (accepted ? 175 : 125));
    QCOMPARE (frequency.remembered (), accepted && monitor ? next : rf);
    if (accepted)
      {
        QVERIFY (!frequency.snapshot ().pendingRx);
        QCOMPARE (frequency.snapshot ().establishedRxBasis, Basis::BackendOperation);
        // An unchanged poll cannot override a subsequent local-only selection.
        QVERIFY (frequency.requestNominal (intermediate, std::ref (rig), false));
        frequency.observe (rig.evidence (Path::Rx), context);
        QCOMPARE (frequency.rx (), intermediate);
      }
  }

  void retryReappliesUnchangedIntent ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, -50);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestTx (rf, std::ref (rig)));
    rig.establish (frequency, 1);
    frequency.requireRecovery ();
    frequency.retry (1);
    QVERIFY (frequency.applyCorrection (Path::Rx, idle, true, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 3);
    rig.establish (frequency, 2);
    QVERIFY (frequency.applyCorrection (Path::Tx, idle, true, std::ref (rig)));
    QCOMPARE (rig.commands.size (), 4);
    rig.establish (frequency, 3);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.tx (), rf);
    QCOMPARE (frequency.remembered (), rf);
  }

  void invalidResultCannotEstablishMapping ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, 0);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    auto mismatched = rig.commands.at (0);
    ++mismatched.target;
    frequency.handleResult ({mismatched, Outcome::Established, Basis::Readback, mismatched.target});
    QVERIFY (frequency.snapshot ().pendingRx);
    QVERIFY (!frequency.recoveryRequired ());
    QCOMPARE (frequency.correctedRx (), rf);
    rig.apply (0);
    rig.result (frequency, 0, Outcome::Established, Basis::Retained);
    QVERIFY (frequency.recoveryRequired ());
    QCOMPARE (frequency.correctedRx (), rf);
    QCOMPARE (frequency.rx (), rf);
  }

  void productionAdapterStopTailSequence ()
  {
    Owner frequency {rf};
    FrequencyAdapter adapter;
    adapter.new_connection ();
    frequency.setConnectionGeneration (adapter.generation ());
    FrequencyAdapter::Projection projection;
    projection.offset = Radio::FrequencyDelta (intermediate) - Radio::FrequencyDelta (rf);
    IndependentRig rig;
    auto const submit = [&adapter, &projection] (RigFrequency::Request const& request) {
      return adapter.submit (request, projection);
    };
    auto const dispatch = [&] (Path path) {
      auto command = adapter.take_dispatch (path);
      if (command) rig.commands.append (*command);
      return bool (command);
    };
    auto const complete = [&] (int index, Outcome outcome) {
      auto const& command = rig.commands.at (index);
      auto translated = adapter.complete ({command, outcome, Basis::Readback,
        command.path == Path::Rx ? rig.appliedRx : rig.appliedTx});
      if (translated) frequency.handleResult (*translated);
      return bool (translated);
    };
    auto const observe = [&] (Path path, Basis basis) {
      auto evidence = rig.evidence (path);
      evidence.basis = basis;
      if (auto translated = adapter.observe (evidence))
        frequency.observe (*translated, monitoring ());
    };
    frequency.setDesiredCorrection (125, -125);
    QVERIFY (frequency.requestNominal (rf, submit));
    QVERIFY (dispatch (Path::Rx));
    QCOMPARE (rig.commands.at (0).target, intermediate + 125);
    rig.apply (0);
    QVERIFY (complete (0, Outcome::Established));
    QVERIFY (frequency.requestTx (rf, submit));
    QVERIFY (dispatch (Path::Tx));
    rig.apply (1);
    QVERIFY (complete (1, Outcome::Established));
    for (auto const correction : {175, -75, 0})
      {
        RigFrequencyChangePolicy::Activity tail;
        tail.stopDelayActive = tail.rigPtt = true;
        auto const before = rig.report (true, true);
        frequency.setDesiredCorrection (correction, -correction);
        QVERIFY (!frequency.applyCorrection (Path::Rx, tail, false, submit));
        frequency.reconcile (before, rig.report (false, true), monitoring (), submit);
        observe (Path::Rx, Basis::Retained);
        observe (Path::Tx, Basis::Retained);
        QCOMPARE (frequency.rx (), rf);
        QCOMPARE (frequency.tx (), rf);
        QCOMPARE (frequency.remembered (), rf);
        QVERIFY (frequency.applyCorrection (Path::Rx, idle, false, submit));
        QVERIFY (dispatch (Path::Rx));
        auto index = rig.commands.size () - 1;
        // The backend can still defer a request dispatched before PTT releases.
        QVERIFY (complete (index, Outcome::Deferred));
        QVERIFY (!frequency.recoveryRequired ());
        QVERIFY (frequency.applyCorrection (Path::Rx, idle, false, submit));
        adapter.resume_deferred ();
        QVERIFY (dispatch (Path::Rx));
        index = rig.commands.size () - 1;
        QCOMPARE (rig.commands.at (index).target, intermediate + correction);
        rig.apply (index);
        QVERIFY (complete (index, Outcome::Established));
        QVERIFY (frequency.applyCorrection (Path::Tx, idle, false, submit));
        QVERIFY (dispatch (Path::Tx));
        index = rig.commands.size () - 1;
        QCOMPARE (rig.commands.at (index).target, intermediate - correction);
        rig.apply (index);
        QVERIFY (complete (index, Outcome::Established));
        observe (Path::Rx, Basis::Readback);
        observe (Path::Tx, Basis::Readback);
        QCOMPARE (frequency.rx (), rf);
        QCOMPARE (frequency.tx (), rf);
        QCOMPARE (frequency.remembered (), rf);
        QCOMPARE (frequency.correctedRx (), rf + correction);
        QCOMPARE (frequency.correctedTx (), rf - correction);
      }
  }

  void monitorResumeReappliesEstablishedTxPlan ()
  {
    Owner frequency {rf};
    FrequencyAdapter adapter;
    adapter.new_connection ();
    frequency.setConnectionGeneration (adapter.generation ());
    FrequencyAdapter::Projection projection;
    projection.offset = Radio::FrequencyDelta (intermediate) - Radio::FrequencyDelta (rf);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, -50);
    auto const submit = [&] (RigFrequency::Request const& request) {
      return adapter.submit (request, projection);
    };
    auto const apply = [&] (Path path) {
      auto command = adapter.take_dispatch (path);
      if (!command) return false;
      rig.commands.append (*command);
      rig.apply (rig.commands.size () - 1);
      auto translated = adapter.complete ({*command, Outcome::Established, Basis::Emulated,
        command->path == Path::Rx ? rig.appliedRx : rig.appliedTx});
      if (translated) frequency.handleResult (*translated);
      return bool (translated);
    };
    QVERIFY (frequency.requestNominal (rf, submit));
    QVERIFY (apply (Path::Rx));
    QVERIFY (frequency.requestTx (rf + 1000, submit));
    QVERIFY (apply (Path::Tx));
    auto const txOperation = adapter.snapshot (Path::Tx).established->request;
    QCOMPARE (rig.appliedTx, intermediate + 950);
    RigFrequency::Request monitorOff {adapter.generation (), (quint64 {1} << 63) + 1,
                                     Path::Tx, 0};
    QVERIFY (adapter.submit (monitorOff, projection));
    QVERIFY (apply (Path::Tx));
    QCOMPARE (rig.appliedTx, 0ULL);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.tx (), rf + 1000);
    QCOMPARE (frequency.remembered (), rf);
    QCOMPARE (frequency.correctedTx (), rf + 950);
    // Inactive-VFO reports while Monitor is stopped cannot replace the plan.
    auto report = rig.evidence (Path::Tx);
    if (auto translated = adapter.observe (report)) frequency.observe (*translated, automatic);
    QVERIFY (frequency.requestTx (rf + 1000, submit));
    QVERIFY (frequency.snapshot ().pendingTx);
    QVERIFY (apply (Path::Tx));
    QCOMPARE (rig.appliedTx, intermediate + 950);
    QCOMPARE (frequency.tx (), rf + 1000);
    QCOMPARE (frequency.remembered (), rf);
    // Duplicate synchronization results cannot invalidate its newer replacement.
    frequency.handleResult ({monitorOff, Outcome::Established, Basis::Emulated, 0});
    QVERIFY (frequency.requestTx (rf + 1000, submit));
    QVERIFY (!frequency.snapshot ().pendingTx);
    QVERIFY (!adapter.take_dispatch (Path::Tx));
    frequency.handleResult ({txOperation, Outcome::Failed, Basis::Emulated, txOperation.target});
    QVERIFY (!frequency.recoveryRequired ());
    auto restoredOperation = adapter.snapshot (Path::Tx).established->request;
    frequency.handleResult ({restoredOperation, Outcome::Failed, Basis::Emulated,
                            restoredOperation.target});
    QVERIFY (frequency.recoveryRequired ());
    QCOMPARE (frequency.correctedTx (), rf + 950);
    QCOMPARE (frequency.tx (), rf + 1000);
  }

  void offlineIntentAndSynchronousEmulation ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setDesiredCorrection (125, -50);
    QVERIFY (frequency.requestNominal (intermediate, std::ref (rig), false));
    QVERIFY (rig.commands.isEmpty ());
    QVERIFY (!frequency.snapshot ().pendingRx);
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.remembered (), rf);
    connectOwner (frequency);
    auto const emulate = [&frequency] (RigFrequency::Request const& request) {
      frequency.handleResult ({request, Outcome::Established, Basis::Emulated, request.target});
      return true;
    };
    QVERIFY (frequency.requestTx (intermediate + 500, emulate));
    QVERIFY (!frequency.snapshot ().pendingTx);
    QCOMPARE (frequency.correctedTx (), intermediate + 450);
    QCOMPARE (frequency.correctedRx (), intermediate);
    QCOMPARE (frequency.snapshot ().establishedTxBasis, Basis::Emulated);
    QCOMPARE (frequency.snapshot ().establishedRxBasis, Basis::Retained);
    frequency.requireRecovery ();
    frequency.setConnectionGeneration (2);
    QVERIFY (frequency.recoveryRequired ());
    QVERIFY (!frequency.requestTx (intermediate + 1000, emulate));
    QCOMPARE (frequency.tx (), intermediate + 500);
  }

  // A transverter user restarts: the saved dial is re-applied before the radio
  // can be reached (no command), then the radio reports its IF. The IF must not
  // become the dial; the saved dial is sent to the radio instead.
  void savedDialSurvivesTheRadiosFirstReport ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    QVERIFY (rig.commands.isEmpty ());
    connectOwner (frequency);
    // The radio's first reading arrives as evidence before the owner is told
    // the radio is online.
    frequency.observe (rig.evidence (Path::Rx), automatic);
    QCOMPARE (frequency.rx (), rf);
    auto const result = frequency.reconcile (offline, rig.report (), monitoring (), std::ref (rig));
    QVERIFY (result.restorationAccepted);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (rig.commands.size (), 1);
    QCOMPARE (rig.commands.at (0).target, rf);
    QVERIFY (frequency.snapshot ().pendingRx);
  }

  // "Monitor returns to last used frequency" off: the radio is never moved at
  // startup, whatever the saved dial was; the dial follows the radio.
  void noRestoreLeavesTheRadioAlone ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto context = monitoring ();
    context.restore = false;
    frequency.observe (rig.evidence (Path::Rx), context);
    auto const result = frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QVERIFY (!result.restorationAccepted);
    QVERIFY (rig.commands.isEmpty ());
    QCOMPARE (frequency.rx (), intermediate);
    QCOMPARE (frequency.remembered (), intermediate);
  }

  // Not monitoring: the dial still follows the radio, as before.
  void unmonitoredStartupFollowsTheRadio ()
  {
    Owner frequency {rf};
    IndependentRig rig;
    frequency.setConnectionGeneration (1, false);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig), false));
    connectOwner (frequency);
    auto context = automatic;
    context.monitorAtStartup = false;
    frequency.observe (rig.evidence (Path::Rx), context);
    frequency.reconcile (offline, rig.report (), context, std::ref (rig));
    QCOMPARE (frequency.rx (), intermediate);
    QVERIFY (rig.commands.isEmpty ());
    rig.appliedRx += 1000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), intermediate + 1000);
  }

  void connectedLocalIntentSurvivesUnchangedPolling ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    auto context = automatic;
    context.monitorAtStartup = false;
    frequency.reconcile (offline, initial, context, std::ref (rig));
    frequency.observe (rig.evidence (Path::Rx), context);
    QVERIFY (frequency.requestNominal (432200000, std::ref (rig), false));
    frequency.observe (rig.evidence (Path::Rx), context);
    frequency.observe (rig.evidence (Path::Rx), context);
    frequency.reconcile (initial, initial, context, std::ref (rig));
    QCOMPARE (frequency.rx (), 432200000ULL);
    QCOMPARE (frequency.tx (), 432200000ULL);
    QCOMPARE (frequency.remembered (), rf);
    rig.appliedRx += 1000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), intermediate + 1000);
    QCOMPARE (frequency.tx (), intermediate + 1000);
    QCOMPARE (frequency.remembered (), rf);
  }

  void readbackFollowsActiveFrequencyPath ()
  {
    Owner frequency {rf};
    connectOwner (frequency);
    IndependentRig rig;
    frequency.setDesiredCorrection (125, -50);
    QVERIFY (frequency.requestNominal (rf, std::ref (rig)));
    rig.establish (frequency, 0);
    QVERIFY (frequency.requestTx (rf + 1000, std::ref (rig)));
    rig.apply (1);
    auto commandEvidence = rig.evidence (Path::Tx, rig.commands.at (1));
    frequency.observe (commandEvidence, monitoring ());
    QVERIFY (frequency.snapshot ().pendingTx);
    rig.result (frequency, 1);
    QVERIFY (!frequency.snapshot ().pendingTx);
    QCOMPARE (frequency.correctedTx (), rf + 950);
    rig.appliedTx += 5000;
    auto context = monitoring ();
    context.split = true;
    frequency.observe (rig.evidence (Path::Tx), context);
    QCOMPARE (frequency.tx (), rf + 1000);
    context.split = false;
    frequency.observe (rig.evidence (Path::Tx), context);
    QCOMPARE (frequency.tx (), rf + 1000);
    context.transmitting = context.split = true;
    frequency.observe (rig.evidence (Path::Tx), context);
    QCOMPARE (frequency.tx (), rf + 6000);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    rig.appliedRx += 2000;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf);
    context.split = false;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.tx (), rf + 2125);
    QCOMPARE (frequency.rx (), rf);
    QCOMPARE (frequency.remembered (), rf);
    context.transmitting = false;
    frequency.observe (rig.evidence (Path::Rx), context);
    QCOMPARE (frequency.rx (), rf + 2000);
    QCOMPARE (frequency.tx (), rf + 2000);
    QCOMPARE (frequency.remembered (), rf + 2000);
  }
};

QTEST_GUILESS_MAIN (TestOperatingFrequency)
#include "test_operating_frequency.moc"
