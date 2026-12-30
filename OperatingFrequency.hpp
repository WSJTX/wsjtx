#ifndef OPERATING_FREQUENCY_HPP
#define OPERATING_FREQUENCY_HPP

#include <functional>
#include <optional>
#include "FrequencyControl.hpp"
#include "RigFrequencyChangePolicy.hpp"

class OperatingFrequency
{
public:
  using Frequency = Radio::Frequency;
  using Delta = Radio::FrequencyDelta;
  using Path = RigFrequency::Path;
  using Dispatch = std::function<bool (RigFrequency::Request const&)>;
  struct TxPlan
  {
    Frequency nominal;
    Delta audioOffset;
  };
  struct Snapshot
  {
    Frequency rx;
    Frequency tx;
    Frequency remembered;
    Frequency correctedRx;
    Frequency correctedTx;
    bool pendingRx;
    bool pendingTx;
    bool recoveryRequired;
    RigFrequency::Basis establishedRxBasis;
    RigFrequency::Basis establishedTxBasis;
    Delta audioOffset;
  };
  struct Observation
  {
    bool online;
    bool transmitting;
    bool split;
    Frequency rx;
    Frequency tx;
  };
  struct Context
  {
    bool monitoring;
    bool monitorAllowed;
    bool monitorAtStartup;
    bool restore;
    bool echo;
    bool transmitting = false;
    bool split = false;
    // False when the radio's reported ranges exclude the dial to be restored
    // (a transverter offset that puts the IF out of range, say). Sending it
    // would be refused and the refusal closes rig control.
    bool restoreReachable = true;
    bool inputAvailable = true;
    bool dummyRig = false;
    // The rig gives every connection a slice of its own at a default frequency, so the
    // first one found has nothing to follow: the saved dial is sent to it.
    bool newSlice = false;

    bool canMonitor () const { return monitorAllowed && inputAvailable; }
  };
  struct Transition
  {
    Snapshot before;
    Snapshot after;
    std::optional<bool> monitor;
    bool restorationAccepted = false;
    // A restore was wanted but the radio's reported ranges exclude the dial, so
    // nothing was sent and the dial follows the radio instead.
    bool restoreUnreachable = false;
  };

  explicit OperatingFrequency (Frequency remembered = 0) : remembered_ {remembered} {}
  Frequency const& rx () const { return rx_; }
  Frequency tx () const { return tx_; }
  Frequency remembered () const { return remembered_; }
  Delta audioOffset () const { return audioOffset_; }
  Snapshot snapshot () const;
  static std::optional<Frequency> shiftedDial (Frequency, Delta);
  RigFrequency::Request outstandingRxRequest () const
  {
    auto const& rx = rxState_.pending ? rxState_.pending : rxState_.retrying;
    return rx ? rx->request : RigFrequency::Request {};
  }
  // A receive request is on its way or being retried, but for another dial than the present one.
  bool outstandingRxOutdated () const
  {
    auto const& rx = rxState_.pending ? rxState_.pending : rxState_.retrying;
    return rx && rx->nominal != rx_;
  }
  void loadRemembered (Frequency value) { remembered_ = value; }
  void rememberMonitoredDial ();
  void setDesiredCorrection (Delta rx, Delta tx);
  Delta desiredRxCorrection () const { return rxState_.desiredCorrection; }
  Delta desiredTxCorrection () const { return txState_.desiredCorrection; }
  Frequency correctedRx () const;
  Frequency correctedTx () const;
  bool requestNominal (Frequency, Dispatch const&, bool dispatchToRig = true);
  // Send the current Rx dial again although it has not changed.
  bool reapplyRx (Dispatch const&);
  bool requestTx (Frequency, Dispatch const&, bool dispatchToRig = true);
  bool requestTxPlan (TxPlan const&, Dispatch const&, bool dispatchToRig = true,
                      bool updateNominal = true);
  bool applyCorrection (Path, RigFrequencyChangePolicy::Activity const&,
                        bool correctionsAllowed, Dispatch const&);
  Transition enableMonitor (Context const&, Dispatch const&, bool dispatchToRig = true);
  Transition reconcile (Observation const& previous, Observation const& current,
                        Context const&, Dispatch const&, bool dispatchToRig = true);
  Transition handleResult (RigFrequency::Result const&);
  // The dial to go back to after a result, already handled, said that the radio
  // refused the dial: where the radio is or, on a new connection that has not
  // accepted a frequency yet, the last dial accepted before. Zero when the
  // result is not about the dial in use.
  Frequency dialAfterRefusal (RigFrequency::Result const&) const;
  Transition observe (RigFrequency::Evidence const&, Context const&);
  void setConnectionGeneration (quint64, bool online = true);
  void disconnect ();
  void retry (quint64 generation);
  void requireRecovery ();
  bool recoveryRequired () const { return recoveryRequired_; }

private:
  struct Mapping
  {
    RigFrequency::Request request;
    Frequency nominal = 0;
    Delta correction = 0;
    RigFrequency::Basis basis = RigFrequency::Basis::Retained;
    std::optional<bool> observedWhileMonitoring {};
  };
  struct PathState
  {
    Delta desiredCorrection = 0;
    std::optional<Mapping> pending;
    // A deferred request that Configuration will retry: it blocks nothing,
    // but its confirmation is still matched to it.
    std::optional<Mapping> retrying;
    std::optional<Mapping> established;
    quint64 lastEvidenceSerial = 0;
    quint64 lastExternalResult = 0;
    std::optional<Frequency> observed;
    bool needsReapplication = false;
  };
  PathState& state (Path path) { return path == Path::Rx ? rxState_ : txState_; }
  PathState const& state (Path path) const { return path == Path::Rx ? rxState_ : txState_; }
  bool dispatch (Path, Frequency nominal, Dispatch const&);
  void recordEstablishedObservation (Mapping const&, bool monitoring);
  Transition transition () const { return {snapshot (), snapshot (), std::nullopt}; }
  Frequency rx_ = 0;
  Frequency tx_ = 0;
  Frequency remembered_;
  Delta audioOffset_ = 0;
  PathState rxState_;
  PathState txState_;
  quint64 generation_ = 0;
  quint64 nextRequest_ = 0;
  bool online_ = false;
  bool recoveryRequired_ = false;
  bool resynchronizing_ = false;
  // The last nominal Rx request (the restore at startup, say) was accepted
  // before the radio was ever reached, so the radio has not been told.
  bool rxUndelivered_ = false;
  bool radioSeen_ = false;
};

#endif
