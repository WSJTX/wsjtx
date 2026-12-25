#include <QtTest/QtTest>

#include "NetworkTxHandoff.hpp"
#include "TxStartPolicy.hpp"

class TestTxStartPolicy final
  : public QObject
{
  Q_OBJECT

private slots:
  void standardMessageModesRequireText ();
  void generatedPayloadModesDoNotRequireText ();
  void unknownModesDefaultToStandardMessages ();
  void missingPayloadStopsOnlyStandardMessageModes ();
  void canStartTransmitRequiresPayloadAndOpenWindow ();
  void generatedPayloadModesRespectStartWindow ();
  void tuningCanStartWithoutPayload ();
  void rejectedGeneratedMessageBlocksTransmit ();
  void networkPreparationSelectsSlotParity ();
  void networkPreparationCrossesMidnight ();
  void networkPreparationUsesFt4MillisecondPeriods ();
  void networkPreparationMatchesDevelopLateStartWindow ();
  void networkPreparationRejectsRepeatedAttempts ();
  void preparedStreamWaitsForMatchingFinal ();
  void finalBeforePreparationSurvivesRollover ();
  void replacedReceptionCannotReleaseTx ();
  void unmonitoredSlotOnlyNeedsCurrentStream ();
  void radioIqExpectsNoFinalAfterTheWriterStartsOverWhileMonitoring ()
  {
    RadioIqRestart restart;
    restart.periodSent (7.5, 1000);
    QCOMPARE (restart.joinedSince (5000), qint64 {5000});   // Monitor turned on later
    QCOMPARE (restart.joinedSince (500), qint64 {1000});
    restart.periodSent (7.5, 9000);                         // the same period does not empty the writer
    QCOMPARE (restart.joinedSince (500), qint64 {1000});
    restart.periodSent (15.0, 18000);                       // FT4 to FT8
    QCOMPARE (restart.joinedSince (500), qint64 {18000});
    QVERIFY (!network_final_expected (NetworkRxStart::WholePeriods, restart.joinedSince (500),
                                      30000, 15000, 12960));
    restart.rigClosed ();
    restart.periodSent (15.0, 40000);                       // the rig opened again
    QCOMPARE (restart.joinedSince (500), qint64 {40000});
    restart.restarted (52000);                              // another stream rate
    QCOMPARE (restart.joinedSince (500), qint64 {52000});
    // The receiver sends rows of three bin widths, interleaved.
    auto rows = [&restart] (int rate, qint64 now) {
      for (std::size_t size : {16384u, 32768u, 196608u})
        {
          auto const bins = IqStreamRate::fftSizeFor (rate, size);
          restart.spectrumRow (static_cast<double> (rate) / bins, bins, now);
        }
    };
    rows (96000, 53000);
    rows (96000, 60000);
    QCOMPARE (restart.joinedSince (500), qint64 {52000});
    rows (48000, 61000);                                    // the reopen arrives later
    QCOMPARE (restart.joinedSince (500), qint64 {61000});
    rows (48000, 62000);
    QCOMPARE (restart.joinedSince (500), qint64 {61000});
  }

  void tciToRadioIqIsAnotherReceiveSource ()
  {
    QVERIFY (receive_source_changes (true, false, false, true));
    QVERIFY (receive_source_changes (false, true, true, false));
    QVERIFY (receive_source_changes (false, false, false, true));
    QVERIFY (!receive_source_changes (false, true, false, true));
    QVERIFY (!receive_source_changes (false, false, false, false));
  }

  void radioIqExpectsNoFinalForThePeriodUnderWayAtTheRestart ();
};

void TestTxStartPolicy::standardMessageModesRequireText ()
{
  for (auto const& mode : {"FT8", "FT4", "MSK144", "Q65", "JT65", "JT4", "FST4"})
    {
      QVERIFY (requires_standard_tx_message (mode));
      QVERIFY (!tx_payload_ready (mode, 0));
      QVERIFY (tx_payload_ready (mode, 1));
    }
}

void TestTxStartPolicy::generatedPayloadModesDoNotRequireText ()
{
  for (auto const& mode : {"Echo", "WSPR", "FST4W", "JTTY", "CW"})
    {
      QVERIFY (!requires_standard_tx_message (mode));
      QVERIFY (tx_payload_ready (mode, 0));
    }
}

void TestTxStartPolicy::unknownModesDefaultToStandardMessages ()
{
  for (auto const& mode : {"", "Unknown"})
    {
      QVERIFY (requires_standard_tx_message (mode));
      QVERIFY (!tx_payload_ready (mode, 0));
      QVERIFY (tx_payload_ready (mode, 1));
    }
}

void TestTxStartPolicy::missingPayloadStopsOnlyStandardMessageModes ()
{
  QVERIFY (should_stop_for_missing_tx_payload ("FT8", 0, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("FT8", 1, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("Echo", 0, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("WSPR", 0, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("FST4W", 0, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("JTTY", 0, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("CW", 0, false));
  QVERIFY (!should_stop_for_missing_tx_payload ("FT8", 0, true));
}

void TestTxStartPolicy::canStartTransmitRequiresPayloadAndOpenWindow ()
{
  QVERIFY (!can_start_transmit ("FT8", true, 0.5, 0, false));
  QVERIFY (can_start_transmit ("FT8", true, 0.5, 1, false));
  QVERIFY (!can_start_transmit ("FT8", true, 0.75, 1, false));
  QVERIFY (!can_start_transmit ("FT8", false, 0.5, 1, false));

  QVERIFY (can_start_transmit ("Echo", true, 0.5, 0, false));
  QVERIFY (!can_start_transmit ("Echo", false, 0.5, 0, false));
  QVERIFY (can_start_transmit ("WSPR", true, 0.5, 0, false));
  QVERIFY (can_start_transmit ("FST4W", true, 0.5, 0, false));

  QVERIFY (can_start_transmit ("JTTY", false, 0.95, 0, false));
  QVERIFY (can_start_transmit ("CW", false, 0.95, 0, false));
}

void TestTxStartPolicy::generatedPayloadModesRespectStartWindow ()
{
  QVERIFY (can_start_transmit ("Echo", true, 0.5, 0, false));
  QVERIFY (!can_start_transmit ("Echo", true, TxStartLatestPeriodFraction, 0, false));
  QVERIFY (!can_start_transmit ("Echo", true, 0.8, 0, false));
  QVERIFY (!can_start_transmit ("WSPR", true, TxStartLatestPeriodFraction, 0, false));
  QVERIFY (!can_start_transmit ("FST4W", true, 0.8, 0, false));
  QVERIFY (can_start_transmit ("JTTY", false, 0.95, 0, false));
}

void TestTxStartPolicy::tuningCanStartWithoutPayload ()
{
  QVERIFY (can_start_transmit ("FT8", false, 0.95, 0, true));
}

void TestTxStartPolicy::rejectedGeneratedMessageBlocksTransmit ()
{
  QVERIFY (should_block_generated_transmit ("*** bad message ***", false));
  QVERIFY (should_block_generated_transmit (
    QStringLiteral ("*** bad message ***").leftJustified (37, ' '), false));

  QVERIFY (!should_block_generated_transmit ("*** bad message ***", true));
  QVERIFY (!should_block_generated_transmit ("TUNE", false));
  QVERIFY (!should_block_generated_transmit ("ECHO", false));
  QVERIFY (!should_block_generated_transmit (
    QStringLiteral ("K1ABC W9XYZ R-10").leftJustified (22, ' '), false));
  QVERIFY (!should_block_generated_transmit (
    QStringLiteral ("CQ K1ABC FN42").leftJustified (37, ' '), false));
}

void TestTxStartPolicy::networkPreparationSelectsSlotParity ()
{
  auto plan = network_tx_start_plan (13499, 15000, false, 500);
  QCOMPARE (plan.slot_start_ms, qint64 {15000});
  QVERIFY (!plan.preparation_window_open);
  plan = network_tx_start_plan (13500, 15000, false, 500);
  QCOMPARE (plan.audio_start_ms, qint64 {15500});
  QVERIFY (plan.preparation_window_open);
  QVERIFY (network_tx_start_plan (15000, 15000, false, 500).preparation_window_open);
  plan = network_tx_start_plan (28500, 15000, true, 500);
  QCOMPARE (plan.slot_start_ms, qint64 {30000});
  QVERIFY (plan.preparation_window_open);
  plan = network_tx_start_plan (28500, 15000, false, 500);
  QCOMPARE (plan.slot_start_ms, qint64 {15000});
  QVERIFY (!plan.preparation_window_open);
}

void TestTxStartPolicy::networkPreparationCrossesMidnight ()
{
  auto const date = QDateTime::fromString (QStringLiteral ("2026-10-15T00:00:00Z"), Qt::ISODate);
  QVERIFY (date.isValid ());
  auto const midnight = date.toMSecsSinceEpoch ();
  auto const plan = network_tx_start_plan (midnight - 1500, 15000, true, 500);
  QCOMPARE (plan.slot_start_ms, midnight);
  QVERIFY (plan.preparation_window_open);
  auto const after = network_tx_start_plan (midnight + 1, 15000, true, 500);
  QCOMPARE (after.slot_start_ms, midnight);
  QVERIFY (after.preparation_window_open);
  QVERIFY (!network_tx_start_plan (midnight - 1500, 15000, false, 500)
    .preparation_window_open);
}

void TestTxStartPolicy::networkPreparationUsesFt4MillisecondPeriods ()
{
  auto plan = network_tx_start_plan (6000, 7500, false, 300);
  QCOMPARE (plan.slot_start_ms, qint64 {7500});
  QCOMPARE (plan.audio_start_ms, qint64 {7800});
  QVERIFY (plan.preparation_window_open);
  plan = network_tx_start_plan (13500, 7500, true, 300);
  QCOMPARE (plan.slot_start_ms, qint64 {15000});
  QVERIFY (plan.preparation_window_open);
  QVERIFY (network_tx_start_plan (7800, 7500, false, 300).preparation_window_open);
}

void TestTxStartPolicy::networkPreparationMatchesDevelopLateStartWindow ()
{
  for (auto const period : {qint64 {15000}, qint64 {7500}})
    {
      auto const mode = period == 15000 ? QStringLiteral ("FT8") : QStringLiteral ("FT4");
      auto const delay = period == 15000 ? 500 : 300;
      auto const cutoff = period * 3 / 4;
      for (auto const elapsed : {qint64 {0}, qint64 {delay}, qint64 {2000},
                                 cutoff - 1, cutoff, period - 1})
        {
          auto const plan = network_tx_start_plan (period + elapsed, period, false, delay);
          QCOMPARE (plan.slot_start_ms, period);
          QCOMPARE (plan.latest_start_ms, period + cutoff);
          QCOMPARE (plan.preparation_window_open,
                    can_start_transmit (mode, true, double (elapsed) / period, 1, false));
        }
      auto const next = network_tx_start_plan (3 * period - 1500, period, false, delay);
      QVERIFY (next.preparation_window_open);
      QCOMPARE (next.slot_start_ms, 3 * period);
    }
}

void TestTxStartPolicy::networkPreparationRejectsRepeatedAttempts ()
{
  QVERIFY (!network_tx_start_plan (15000, 15000, false, 500, 15000)
    .preparation_window_open);
  QVERIFY (!network_tx_start_plan (15499, 15000, false, 500, 15000)
    .preparation_window_open);
  QVERIFY (network_tx_start_plan (43500, 15000, false, 500, 15000)
    .preparation_window_open);
  QVERIFY (!network_tx_start_plan (0, 0, true, 500).preparation_window_open);
}

void TestTxStartPolicy::preparedStreamWaitsForMatchingFinal ()
{
  NetworkTxHandoff handoff;
  handoff.observe (15000, 8);
  auto const id = handoff.begin (network_tx_start_plan (28500, 15000, true, 500), 15000, true);
  QVERIFY (handoff.prepared (id));
  QVERIFY (!handoff.ready ());
  handoff.observe (30000, 9);
  QVERIFY (!handoff.submitted (9));
  QVERIFY (!handoff.ready ());
  // The preceding period's deferred final was accepted after RX rolled over.
  QVERIFY (handoff.submitted (8));
  QVERIFY (handoff.ready ());
  QCOMPARE (handoff.take (), id);
  QVERIFY (!handoff.ready ());
}

void TestTxStartPolicy::finalBeforePreparationSurvivesRollover ()
{
  NetworkTxHandoff handoff;
  handoff.observe (7500, 10);
  handoff.submitted (10);
  handoff.observe (15000, 11);
  auto const id = handoff.begin (network_tx_start_plan (15300, 7500, true, 300), 7500, true);
  QVERIFY (!handoff.waitingForFinal ());
  QVERIFY (!handoff.ready ());
  QVERIFY (handoff.prepared (id));
  QVERIFY (handoff.ready ());
}

void TestTxStartPolicy::replacedReceptionCannotReleaseTx ()
{
  NetworkTxHandoff handoff;
  handoff.observe (0, 1);
  handoff.submitted (1);
  handoff.observe (0, 2);
  auto const id = handoff.begin (network_tx_start_plan (6000, 7500, false, 300), 7500, true);
  QVERIFY (handoff.prepared (id));
  QVERIFY (!handoff.submitted (1));
  QVERIFY (!handoff.ready ());
  handoff.resetReception ();
  QVERIFY (!handoff.submitted (2));
  QVERIFY (!handoff.ready ());
}

void TestTxStartPolicy::unmonitoredSlotOnlyNeedsCurrentStream ()
{
  NetworkTxHandoff handoff;
  auto const plan = network_tx_start_plan (13500, 15000, false, 500);
  auto const cancelled = handoff.begin (plan, 15000, true);
  QCOMPARE (handoff.take (), cancelled);
  auto const current = handoff.begin (plan, 15000, false);
  QVERIFY (!handoff.prepared (cancelled));
  QVERIFY (!handoff.ready ());
  QVERIFY (handoff.prepared (current));
  QVERIFY (handoff.ready ());
  handoff.expectFinal (15000);
  QVERIFY (!handoff.ready ());
  handoff.observe (0, 12);
  QVERIFY (handoff.submitted (12));
  QVERIFY (handoff.ready ());
}

void TestTxStartPolicy::radioIqExpectsNoFinalForThePeriodUnderWayAtTheRestart ()
{
  // monitoring restarted 250 ms into the FT8 or FT4 period before the slot
  QVERIFY (!network_final_expected (NetworkRxStart::WholePeriods, 15250, 30000, 15000, 14400));
  QVERIFY (!network_final_expected (NetworkRxStart::WholePeriods, 7750, 15000, 7500, 6048));
  // at or before that period's start the writer delivers all of it
  QVERIFY (network_final_expected (NetworkRxStart::WholePeriods, 15000, 30000, 15000, 14400));
  QVERIFY (network_final_expected (NetworkRxStart::WholePeriods, 1000, 30000, 15000, 14400));
  QVERIFY (!network_final_expected (NetworkRxStart::WholePeriods, 30000, 30000, 15000, 14400));
  // local capture and positioned Hamlib audio do decode a period joined late
  QVERIFY (network_final_expected (NetworkRxStart::AtSampleZero, 15250, 30000, 15000, 14400));
  QVERIFY (!network_final_expected (NetworkRxStart::AtSampleZero, 16000, 30000, 15000, 14400));
  QVERIFY (network_final_expected (NetworkRxStart::Positioned, 29000, 30000, 15000, 14400));
}

QTEST_MAIN (TestTxStartPolicy)

#include "test_tx_start_policy.moc"
