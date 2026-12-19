#include <QtTest/QtTest>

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

QTEST_MAIN (TestTxStartPolicy)

#include "test_tx_start_policy.moc"
