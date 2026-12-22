#ifndef TXSTARTPOLICY_HPP__
#define TXSTARTPOLICY_HPP__

#include <QString>
#include <limits>

constexpr double TxStartLatestPeriodFraction = 0.75;

struct NetworkTxStartPlan
{
  qint64 slot_start_ms {-1};
  qint64 audio_start_ms {-1};
  qint64 latest_start_ms {-1};
  bool preparation_window_open {false};
};

inline NetworkTxStartPlan network_tx_start_plan (
  qint64 now_ms, qint64 period_ms, bool tx_first, qint64 nominal_audio_delay_ms,
  qint64 last_attempted_slot_ms = -1, qint64 lead_ms = 1500)
{
  if (now_ms < 0 || period_ms <= 0 || lead_ms < 0 || lead_ms >= period_ms
      || nominal_audio_delay_ms < 0 || nominal_audio_delay_ms >= period_ms
      || period_ms > (std::numeric_limits<qint64>::max () - now_ms) / 2)
    return {};

  auto const current_slot = now_ms / period_ms;
  auto const selected = (current_slot % 2 == 0) == tx_first;
  auto const slot_start = (current_slot + (selected ? 0 : 1)) * period_ms;
  auto const audio_start = slot_start + nominal_audio_delay_ms;
  auto const latest_start = slot_start
    + static_cast<qint64> (period_ms * TxStartLatestPeriodFraction);
  // Keep an already selected slot after its deadline so late arming cannot
  // silently retarget a partially elapsed transmission to the next cycle.
  return {slot_start, audio_start, latest_start,
          slot_start > last_attempted_slot_ms && now_ms >= slot_start - lead_ms
          && now_ms < latest_start};
}

inline bool requires_standard_tx_message (QString const& mode)
{
  // These modes synthesize their Tx payload outside the standard Tx1-Tx6 slots.
  return mode != "Echo" && mode != "WSPR" && mode != "FST4W" && mode != "JTTY"
    && mode != "CW";
}

inline bool tx_payload_ready (QString const& mode, int standard_message_length)
{
  return !requires_standard_tx_message (mode) || standard_message_length > 0;
}

inline bool should_stop_for_missing_tx_payload (QString const& mode,
                                                int standard_message_length,
                                                bool tuning)
{
  return !tuning && !tx_payload_ready (mode, standard_message_length);
}

inline bool tx_start_window_open (QString const& mode, bool tx_time, double period_fraction)
{
  // Live entry keys whenever the operator presses F9, with no T/R slots.
  return mode == "JTTY" || mode == "CW"
    || (tx_time && period_fraction < TxStartLatestPeriodFraction);
}

inline bool can_start_transmit (QString const& mode, bool tx_time,
                                double period_fraction, int standard_message_length,
                                bool tuning)
{
  return tuning || (tx_start_window_open (mode, tx_time, period_fraction)
                    && tx_payload_ready (mode, standard_message_length));
}

inline bool should_block_generated_transmit (QString const& generated_message, bool tuning)
{
  return !tuning
    && generated_message.trimmed () == QStringLiteral ("*** bad message ***");
}

#endif
