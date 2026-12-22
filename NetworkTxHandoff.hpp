#ifndef NETWORK_TX_HANDOFF_HPP
#define NETWORK_TX_HANDOFF_HPP

#include "Audio/IqStreamRate.hpp"
#include "TxStartPolicy.hpp"

// Monitor has to be cycled when receive audio comes from somewhere else. TCI audio and radio IQ
// both come from the radio, but from different connections.
inline bool receive_source_changes (bool wasTci, bool wasIq, bool nextTci, bool nextIq)
{
  return wasTci != nextTci || wasIq != nextIq;
}

// What the receive path delivers of a period that was already under way when monitoring started.
enum class NetworkRxStart
{
  AtSampleZero,     // local capture: from the first sample after the restart
  Positioned,       // positioned Hamlib audio fills the missing start
  WholePeriods      // radio IQ: nothing before the next period boundary
};

// Whether the period before the slot at slotMs will produce a final decode worth waiting for.
inline bool network_final_expected (NetworkRxStart rx, qint64 monitorStartedMs, qint64 slotMs,
                                    qint64 periodMs, qint64 captureMs)
{
  if (monitorStartedMs >= slotMs) return false;
  switch (rx)
    {
    case NetworkRxStart::Positioned: return true;
    case NetworkRxStart::WholePeriods: return monitorStartedMs <= slotMs - periodMs;
    default: return slotMs - monitorStartedMs >= captureMs;
    }
}

// When the radio IQ writer last started over: a new T/R period or stream rate, or a rig opened
// again, empties it while Monitor stays on, and it then delivers nothing before the next period boundary.
class RadioIqRestart
{
public:
  void periodSent (double period, qint64 nowMs)
  {
    if (period == period_) return;
    period_ = period;
    restarted (nowMs);
  }
  void restarted (qint64 nowMs) {atMs_ = nowMs;}
  // A stream reopened at another rate shows it in its spectrum rows, well after the rate was
  // chosen (after a transmission, or at the next poll). The bin widths are the same at every
  // rate, so the rate takes both the width and the number of bins.
  void spectrumRow (double binHz, std::size_t bins, qint64 nowMs)
  {
    int const rate = IqStreamRate::rateOfRow (binHz, bins);
    if (!rate) return;
    if (rate_ && rate != rate_) restarted (nowMs);
    rate_ = rate;
  }
  void rigClosed () {period_ = 0.0;}
  qint64 joinedSince (qint64 monitorStartedMs) const {return qMax (monitorStartedMs, atMs_);}

private:
  double period_ {0.0};
  int rate_ {0};
  qint64 atMs_ {-1};
};

// GUI-thread state. RX can finish before Enable Tx, and a deferred final can
// be submitted after capture has advanced to the following period.
class NetworkTxHandoff
{
  struct Reception
  {
    qint64 startMs {-1};
    quint64 epoch {0};
    bool submitted {false};
  };

public:
  void observe (qint64 startMs, quint64 epoch)
  {
    if (current_.epoch == epoch) return;
    if (current_.startMs != startMs) previous_ = current_;
    current_ = {startMs, epoch, false};
  }

  void resetReception ()
  {
    current_ = {};
    previous_ = {};
  }

  bool submitted (quint64 epoch)
  {
    if (!epoch) return false;
    auto& rx = current_.epoch == epoch ? current_ : previous_;
    if (rx.epoch != epoch) return false;
    rx.submitted = true;
    return id_ && rx.startMs == expectedStart_;
  }

  qint64 begin (NetworkTxStartPlan plan, qint64 periodMs, bool expectFinal)
  {
    Q_ASSERT (!id_);
    plan_ = plan;
    expectedStart_ = expectFinal ? plan.slot_start_ms - periodMs : -1;
    prepared_ = false;
    return id_ = ++serial_;
  }

  void expectFinal (qint64 periodMs)
  {
    Q_ASSERT (id_);
    expectedStart_ = plan_.slot_start_ms - periodMs;
  }

  bool prepared (qint64 id)
  {
    if (!id || id != id_) return false;
    prepared_ = true;
    return true;
  }

  bool waitingForFinal () const
  {
    return expectedStart_ >= 0
      && !(current_.startMs == expectedStart_ && current_.submitted)
      && !(previous_.startMs == expectedStart_ && previous_.submitted);
  }

  bool ready () const {return id_ && prepared_ && !waitingForFinal ();}
  qint64 id () const {return id_;}
  NetworkTxStartPlan const& plan () const {return plan_;}
  qint64 take ()
  {
    auto const id = id_;
    id_ = 0;
    return id;
  }

private:
  Reception current_;
  Reception previous_;
  NetworkTxStartPlan plan_;
  qint64 expectedStart_ {-1};
  qint64 serial_ {0};
  qint64 id_ {0};
  bool prepared_ {false};
};

#endif
