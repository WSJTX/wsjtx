#include "OperatingFrequency.hpp"
#include <limits>

std::optional<OperatingFrequency::Frequency> OperatingFrequency::shiftedDial (Frequency base, Delta delta)
{
  if (delta < 0)
    {
      auto const magnitude = static_cast<Frequency> (-(delta + 1)) + 1;
      if (base <= magnitude) return {};
      return base - magnitude;
    }
  auto const offset = static_cast<Frequency> (delta);
  if (base > std::numeric_limits<Frequency>::max () - offset) return {};
  return base + offset;
}

OperatingFrequency::Snapshot OperatingFrequency::snapshot () const
{
  return {rx_, tx_, remembered_, correctedRx (), correctedTx (),
          bool (rxState_.pending), bool (txState_.pending), recoveryRequired_,
          rxState_.established ? rxState_.established->basis : RigFrequency::Basis::Retained,
          txState_.established ? txState_.established->basis : RigFrequency::Basis::Retained,
          audioOffset_};
}

OperatingFrequency::Frequency OperatingFrequency::correctedRx () const
{
  return rxState_.established ? shiftedDial (rx_, rxState_.established->correction).value_or (rx_) : rx_;
}

OperatingFrequency::Frequency OperatingFrequency::correctedTx () const
{
  return txState_.established ? shiftedDial (tx_, txState_.established->correction).value_or (tx_) : tx_;
}

void OperatingFrequency::setDesiredCorrection (Delta rx, Delta tx)
{
  rxState_.desiredCorrection = rx;
  txState_.desiredCorrection = tx;
}

bool OperatingFrequency::dispatch (Path path, Frequency nominal, Dispatch const& send)
{
  auto& pathState = state (path);
  if (!online_ || recoveryRequired_ || pathState.pending) return false;
  auto const target = shiftedDial (nominal, pathState.desiredCorrection);
  if (!target || !*target) return false;
  // A retry still waiting is for another frequency: the established one must
  // be requested again so that the retry is replaced.
  if (!pathState.needsReapplication && !pathState.retrying && pathState.established
      && pathState.established->request.generation == generation_
      && pathState.established->nominal == nominal
      && pathState.established->correction == pathState.desiredCorrection)
    return true;

  Mapping mapping {{generation_, ++nextRequest_, path, *target}, nominal,
                   pathState.desiredCorrection};
  pathState.pending = mapping;
  if (send (mapping.request))
    {
      pathState.retrying.reset ();
      return true;
    }
  if (pathState.pending
      && RigFrequency::same_operation (pathState.pending->request, mapping.request))
    pathState.pending.reset ();
  return false;
}

bool OperatingFrequency::requestNominal (Frequency value, Dispatch const& send, bool dispatchToRig)
{
  if (!value || (dispatchToRig && !dispatch (Path::Rx, value, send))) return false;
  rx_ = tx_ = value;
  // Before the radio has ever been reached it cannot have been told: remember
  // that, so the frequency can be sent when the radio first appears.
  rxUndelivered_ = !dispatchToRig && !radioSeen_;
  return true;
}

bool OperatingFrequency::reapplyRx (Dispatch const& send)
{
  // The dial is unchanged but the radio's frequency for it is not (a station
  // offset was edited), so the established mapping is stale: send it again.
  if (!rx_) return false;
  rxState_.needsReapplication = true;
  return dispatch (Path::Rx, rx_, send);
}

bool OperatingFrequency::requestTx (Frequency value, Dispatch const& send, bool dispatchToRig)
{
  if (!value || (dispatchToRig && !dispatch (Path::Tx, value, send))) return false;
  tx_ = value;
  return true;
}

bool OperatingFrequency::requestTxPlan (TxPlan const& plan, Dispatch const& send,
                                       bool dispatchToRig, bool updateNominal)
{
  if (updateNominal && dispatchToRig && (!rx_ || rxUndelivered_)) return false;
  if (updateNominal && !requestTx (plan.nominal, send, dispatchToRig)) return false;
  audioOffset_ = plan.audioOffset;
  return true;
}

bool OperatingFrequency::applyCorrection (Path path,
  RigFrequencyChangePolicy::Activity const& activity, bool correctionsAllowed,
  Dispatch const& send)
{
  if (rxUndelivered_) return false;
  if (!RigFrequencyChangePolicy::evaluate (
        RigFrequencyChangePolicy::ChangeKind::TxPathCorrection,
        activity, correctionsAllowed).allowed) return false;
  auto const nominal = path == Path::Rx ? rx_ : tx_;
  return nominal && dispatch (path, nominal, send);
}

void OperatingFrequency::rememberMonitoredDial ()
{
  if (rx_ && !rxUndelivered_ && !recoveryRequired_ && !resynchronizing_ && !outstandingRxRequest ())
    remembered_ = rx_;
}

OperatingFrequency::Transition OperatingFrequency::enableMonitor (
  Context const& context, Dispatch const& send, bool dispatchToRig)
{
  auto result = transition ();
  if (!context.canMonitor ()) return result;
  result.monitor = true;
  result.restorationAccepted = !context.monitoring && context.restore && context.restoreReachable
    && !context.echo && requestNominal (remembered_, send, dispatchToRig);
  result.after = snapshot ();
  return result;
}

OperatingFrequency::Transition OperatingFrequency::reconcile (
  Observation const& previous, Observation const& current,
  Context const& observed, Dispatch const& send, bool dispatchToRig)
{
  Context context {observed};
  // A new slice at first discovery is treated like a rig with no frequency of its own.
  if (context.newSlice && !radioSeen_) context.restore = context.dummyRig = true;
  auto result = transition ();
  bool const firstOnline = !previous.online && current.online;
  bool const startup = firstOnline && context.canMonitor ();
  bool const monitoring = startup ? context.monitorAtStartup && !context.echo : context.monitoring;

  // Initial discovery has no earlier application mapping. Subsequent frequency
  // changes require fresh evidence rather than retained whole-state fields.
  if (current.online && current.rx && !rx_ && !recoveryRequired_)
    {
      rx_ = tx_ = current.rx;
      rxState_.observed = current.rx;
      if (monitoring && !(startup && context.restore && !context.echo)) remembered_ = rx_;
    }
  // Echo runs on its saved dial without monitoring. Rig None has no
  // independent radio frequency to follow.
  bool const independentOfMonitor = context.echo || context.dummyRig;
  bool const wantsRestore = context.restore && (monitoring || (independentOfMonitor && context.monitorAllowed));
  bool const deliver = wantsRestore && context.restoreReachable;
  result.restoreUnreachable = firstOnline && wantsRestore && !context.restoreReachable;
  // A WAV load or transmission can defer restoration. A missing input leaves
  // Monitor off until the operator retries, so keep only the remembered target.
  bool const holdForRestore = context.restore && context.restoreReachable && !context.monitorAllowed
    && (independentOfMonitor || (context.monitorAtStartup && context.inputAvailable));
  if (rxUndelivered_ && current.online && !recoveryRequired_)
    {
      if (deliver && dispatchToRig && rx_)
        {
          // The dial was set (typically restored at startup) while the radio could
          // not be reached. The radio is still where it was left, for a transverter
          // on its IF; unless the dial is sent now, the next observation of the
          // radio would be adopted as the dial and later retunes would start from it.
          if (requestNominal (rx_, send, true)) result.restorationAccepted = true;
        }
      else if (firstOnline && !deliver && !holdForRestore)
        {
          // Zero returns us to initial discovery. The first usable frequency
          // may arrive as evidence alone, without a matching state update.
          rx_ = tx_ = current.rx;
          if (current.rx) rxState_.observed = current.rx;
          rxUndelivered_ = false;
          if (result.restoreUnreachable && rx_) remembered_ = rx_;
        }
    }
  // The radio can come online before the saved dial was applied. Only
  // restore it on first discovery, never over a later operator retune.
  if (firstOnline && !radioSeen_ && independentOfMonitor && deliver && remembered_ && rx_ != remembered_
      && !result.restorationAccepted && !recoveryRequired_ && !resynchronizing_
      && !rxState_.pending && requestNominal (remembered_, send, dispatchToRig))
    result.restorationAccepted = true;
  if (startup)
    {
      result.monitor = monitoring;
      if (monitoring && !context.restore) rememberMonitoredDial ();
      if (monitoring && !context.monitoring && context.restore && !context.echo
          && !result.restorationAccepted)
        result.restorationAccepted = enableMonitor (context, send, dispatchToRig).restorationAccepted;
    }
  // observe() ignores the radio's reports until the dial has been settled, so
  // the radio counts as seen only once rxUndelivered_ is resolved (sent, or the
  // radio's frequency adopted). Otherwise both stay armed for the next report.
  if (current.online && !rxUndelivered_) radioSeen_ = true;
  result.after = snapshot ();
  return result;
}

void OperatingFrequency::requireRecovery ()
{
  recoveryRequired_ = true;
}

void OperatingFrequency::recordEstablishedObservation (Mapping const& mapping, bool monitoring)
{
  state (mapping.request.path).observed = mapping.request.target;
  if (mapping.request.path == Path::Rx && monitoring && mapping.nominal == rx_)
    remembered_ = rx_;
}

OperatingFrequency::Transition OperatingFrequency::handleResult (RigFrequency::Result const& result)
{
  auto change = transition ();
  if (!online_ || result.request.generation != generation_) return change;
  auto& pathState = state (result.request.path);
  if (!pathState.pending && pathState.retrying
      && RigFrequency::same_operation (result.request, pathState.retrying->request)
      && result.request.target == pathState.retrying->request.target)
    {
      pathState.pending = pathState.retrying;
      pathState.retrying.reset ();
    }
  if (!pathState.pending
      || !RigFrequency::same_operation (result.request, pathState.pending->request)
      || result.request.target != pathState.pending->request.target)
    {
      if (result.outcome == RigFrequency::Outcome::Failed && pathState.established
          && RigFrequency::same_operation (result.request, pathState.established->request)
          && result.request.target == pathState.established->request.target)
        requireRecovery ();
      // Configuration reserves the high request-ID range for sync and mapping
      // operations that do not originate from nominal-frequency intent.
      if (result.request.id > nextRequest_ && result.request.id > pathState.lastExternalResult
          && result.outcome == RigFrequency::Outcome::Established
          && result.basis != RigFrequency::Basis::Retained)
        {
          pathState.lastExternalResult = result.request.id;
          if (pathState.established
              && result.applied != pathState.established->nominal + pathState.established->correction)
            pathState.needsReapplication = true;
        }
      change.after = snapshot ();
      return change;
    }
  switch (result.outcome)
    {
    case RigFrequency::Outcome::Pending: break;
    case RigFrequency::Outcome::Deferred:
      if (result.retry) pathState.retrying = pathState.pending;
      pathState.pending.reset ();
      break;
    case RigFrequency::Outcome::Established:
      if (result.basis == RigFrequency::Basis::Retained
          || result.applied != pathState.pending->request.target)
        {
          requireRecovery ();
          break;
        }
      pathState.established = pathState.pending;
      pathState.established->basis = result.basis;
      if (pathState.pending->observedWhileMonitoring.has_value ())
        recordEstablishedObservation (*pathState.established, *pathState.pending->observedWhileMonitoring);
      pathState.pending.reset ();
      pathState.needsReapplication = false;
      if (result.request.path == Path::Rx) resynchronizing_ = false;
      break;
    case RigFrequency::Outcome::Rejected:
    case RigFrequency::Outcome::Failed:
      requireRecovery ();
      break;
    }
  change.after = snapshot ();
  return change;
}

OperatingFrequency::Frequency OperatingFrequency::dialAfterRefusal (RigFrequency::Result const& result) const
{
  auto const& refused = rxState_.retrying;
  if (!result.refused || result.request.path != Path::Rx || rxState_.pending || !refused
      || !RigFrequency::same_operation (result.request, refused->request) || rx_ != refused->nominal)
    return 0;
  auto const& accepted = rxState_.established;
  if (accepted && accepted->request.generation != generation_ && accepted->nominal != rx_)
    return accepted->nominal;
  auto const dial = accepted ? shiftedDial (result.applied, -accepted->correction).value_or (0) : result.applied;
  return dial != rx_ ? dial : 0;
}

OperatingFrequency::Transition OperatingFrequency::observe (
  RigFrequency::Evidence const& evidence, Context const& context)
{
  auto change = transition ();
  if (!online_ || evidence.generation != generation_ || !evidence.value
      || evidence.basis == RigFrequency::Basis::Retained || recoveryRequired_) return change;
  auto& pathState = state (evidence.path);
  if (evidence.serial && evidence.serial <= pathState.lastEvidenceSerial) return change;
  pathState.lastEvidenceSerial = evidence.serial;
  if (evidence.operation)
    {
      // Command-associated observations cannot be reinterpreted as dial tuning.
      if (evidence.operation.generation != evidence.generation
          || evidence.operation.path != evidence.path
          || evidence.value != evidence.operation.target) return change;
      if (pathState.pending && RigFrequency::same_operation (pathState.pending->request, evidence.operation)
          && evidence.value == pathState.pending->request.target)
        {
          auto& monitored = pathState.pending->observedWhileMonitoring;
          monitored = monitored.value_or (false) || context.monitoring;
        }
      else if (pathState.retrying && RigFrequency::same_operation (pathState.retrying->request, evidence.operation)
               && evidence.value == pathState.retrying->request.target)
        {
          auto& monitored = pathState.retrying->observedWhileMonitoring;
          monitored = monitored.value_or (false) || context.monitoring;
        }
      else if (pathState.established
               && RigFrequency::same_operation (pathState.established->request, evidence.operation)
               && evidence.value == pathState.established->request.target)
        recordEstablishedObservation (*pathState.established, context.monitoring);
      change.after = snapshot ();
      return change;
    }
  if (pathState.pending || pathState.needsReapplication || resynchronizing_)
    {
      // The backend resolves observations interleaved with frequency application.
      return change;
    }
  if (evidence.path == Path::Tx && (!context.transmitting || !context.split)) return change;
  if (evidence.path == Path::Rx && context.transmitting)
    {
      if (!context.split) tx_ = evidence.value;
      change.after = snapshot ();
      return change;
    }
  if (evidence.path == Path::Rx && pathState.observed
      && *pathState.observed == evidence.value) return change;
  // The dial was set while the radio could not be reached, so the radio has not
  // been told and what it reports (a transverter's IF, say) is not the dial.
  // reconcile() sends the dial, or adopts the radio's frequency if not monitoring.
  if (evidence.path == Path::Rx && rxUndelivered_ && !radioSeen_) return change;
  auto const correction = pathState.established ? pathState.established->correction : 0;
  if (correction == std::numeric_limits<Delta>::min ()) return change;
  auto const dial = shiftedDial (evidence.value, -correction);
  if (!dial) return change;
  pathState.observed = evidence.value;
  auto const nominal = *dial;
  if (evidence.path == Path::Rx)
    {
      if (rx_ != nominal) tx_ = nominal;
      rx_ = nominal;
      if (context.monitoring) remembered_ = rx_;
    }
  else tx_ = nominal;
  if (pathState.established) pathState.established->nominal = nominal;
  change.after = snapshot ();
  return change;
}

void OperatingFrequency::setConnectionGeneration (quint64 generation, bool online)
{
  if (generation != generation_)
    {
      if (rxState_.pending || txState_.pending) requireRecovery ();
      rxState_.pending.reset ();
      txState_.pending.reset ();
      rxState_.retrying.reset ();
      txState_.retrying.reset ();
      rxState_.lastEvidenceSerial = txState_.lastEvidenceSerial = 0;
      rxState_.lastExternalResult = txState_.lastExternalResult = 0;
      generation_ = generation;
    }
  online_ = online;
}

void OperatingFrequency::disconnect ()
{
  online_ = false;
  if (rxState_.pending || txState_.pending) requireRecovery ();
}

void OperatingFrequency::retry (quint64 generation)
{
  rxState_.pending.reset ();
  txState_.pending.reset ();
  rxState_.retrying.reset ();
  txState_.retrying.reset ();
  rxState_.lastEvidenceSerial = txState_.lastEvidenceSerial = 0;
  rxState_.needsReapplication = txState_.needsReapplication = true;
  generation_ = generation;
  online_ = true;
  recoveryRequired_ = false;
  resynchronizing_ = true;
}
