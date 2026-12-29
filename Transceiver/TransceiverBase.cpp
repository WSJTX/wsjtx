#include "TransceiverBase.hpp"

#include <algorithm>
#include <exception>

#include <QString>
#include <QTimer>
#include <QThread>
#include <QDebug>

#include "moc_TransceiverBase.cpp"

namespace
{
  auto const unexpected = TransceiverBase::tr ("Unexpected rig error");

  struct depth_guard
  {
    unsigned& depth;
    explicit depth_guard (unsigned& d) : depth {d} {++depth;}
    ~depth_guard () {--depth;}
  };
}

void TransceiverBase::start (unsigned sequence_number) noexcept
{
  CAT_TRACE ("#: " << sequence_number);
  failure_reported_ = false;

  QString message;
  try
    {
      last_sequence_number_ = sequence_number;
      may_update u {this, true};
      shutdown ();
      startup ();
    }
  catch (std::exception const& e)
    {
      CAT_TRACE ("#: " << sequence_number << " what: " << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_TRACE ("#: " << sequence_number);
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
}

// States held while another set () was in a wait run in order when that set ()
// returns: a PTT-on that arrived during a wait it must not run inside
// (ptt_on_must_wait), and every state that arrived while a key change was
// waiting for its acknowledgement (ptt_acknowledgement_pending). A PTT set
// that arrives meanwhile waits behind them. A PTT-off drops the held PTT-ons
// but not an earlier held PTT-off; shutting down or going offline drops all.
void TransceiverBase::run_postponed ()
{
  if (postponed_.isEmpty ()) return;
  if (!requested_.online ())
    {
      postponed_.clear ();
      return;
    }
  if (set_depth_ > 0)
    {
      QTimer::singleShot (20, this, [this] {run_postponed ();});
      return;
    }
  auto const next = postponed_.takeFirst ();
  replaying_ = true;
  set (next.first, next.second);
  if (!postponed_.isEmpty ())
    {
      QTimer::singleShot (0, this, [this] {run_postponed ();});
    }
}

void TransceiverBase::set (TransceiverState const& s,
                           unsigned sequence_number) noexcept
{
  CAT_TRACE ("#: " << s);
  bool const replay {replaying_};
  replaying_ = false;
  if (!replay)
    {
      auto const hold = [this, &s, sequence_number] {
        bool const first {postponed_.isEmpty ()};
        postponed_.append ({s, sequence_number});
        // the replay runs from the event loop, after the outer set () returns
        if (first) QTimer::singleShot (20, this, [this] {run_postponed ();});
      };
      bool const waiting_for_ack {set_depth_ > 0 && ptt_acknowledgement_pending ()};
      if (!s.ptt ())
        {
          using namespace RigFrequency;
          QList<Request> displaced;
          postponed_.erase (std::remove_if (postponed_.begin (), postponed_.end (),
            [&displaced] (auto const& held) {
              if (!held.first.ptt ()) return false;
              for (auto path : {Path::Rx, Path::Tx})
                {
                  auto const allowed = path == Path::Tx
                    ? held.first.tx_frequency_command () : held.first.rx_frequency_command ();
                  auto const req = held.first.frequency_request (path);
                  if (req && allowed) displaced.append (req);
                }
              return true;
            }), postponed_.end ());
          bool const halt_held = !postponed_.isEmpty ();
          // The adapter dispatches each request once and needs an outcome if
          // cancelling a held key-down also removes its frequency command.
          while (!displaced.isEmpty ())
            {
              auto const req = displaced.takeLast ();
              auto const is_tx = req.path == Path::Tx;
              auto carries_req = [&req, is_tx] (TransceiverState const& state) {
                auto const allowed = is_tx
                  ? state.tx_frequency_command () : state.rx_frequency_command ();
                return allowed && same_operation (req, state.frequency_request (req.path));
              };
              if (std::any_of (displaced.cbegin (), displaced.cend (),
                               [&req] (Request const& r) {return same_operation (req, r);})
                  || carries_req (s)
                  || std::any_of (postponed_.cbegin (), postponed_.cend (),
                                  [&] (auto const& held) {return carries_req (held.first);}))
                continue;
              auto const& previous = frequency_results_[is_tx];
              if (req.generation >= frequency_generation_
                  && !(same_operation (req, previous.request) && previous.outcome != Outcome::Deferred))
                Q_EMIT frequency_result (Result {req, Outcome::Deferred, Basis::Retained,
                  is_tx ? actual_.tx_frequency () : actual_.frequency ()});
            }
          if (waiting_for_ack || halt_held
              || (set_depth_ > 0 && requested_.ptt () && !actual_.ptt () && frequency_wait_active ()))
            {
              // A key change is waiting for its acknowledgement, a held halt
              // has not been sent, or a PTT-on is being prepared inside a
              // frequency wait. In the first two nothing can be sent to the
              // radio yet and the radio may be keyed, so the held state waits
              // until the set () that waits returns, and none of its
              // operations can fail while no unkey can be sent. In the third
              // the radio is not keyed yet: a PTT-off cancels the keying, and
              // holding it keeps the split-off it carries and avoids
              // re-entering the Tx wait.
              if (requested_.ptt ()) requested_.ptt (false);
              hold ();
              return;
            }
        }
      else if (!postponed_.isEmpty () || waiting_for_ack
               || (set_depth_ > 0 && !requested_.ptt () && ptt_on_must_wait (s)))
        {
          hold ();
          return;
        }
    }
  depth_guard guard {set_depth_};
  // Not before the hold above: a held command must not change what a
  // command still under way sends to the Rx VFO.
  commanded_rx_mode_ = s.rx_mode_differs () ? s.rx_mode () : UNK;

  try {
        do_txvolume (s.txvolume());
  } catch(...) {printf("Setting tx attenuation failed");}

  try {
      do_volume (s.volume());
  } catch(...) {printf("Setting rx attenuation failed");}

  QString message;
  try
    {
      last_sequence_number_ = sequence_number;
      if (!s.ptt ()) ptt_refused_ = false;
      may_update u {this, true};
      bool was_online {requested_.online ()};
      if (!s.online () && was_online)
        {
          shutdown ();
        }
      else if (s.online () && !was_online)
        {
          shutdown ();
          startup ();
        }
      if (requested_.online ())
        {
          bool const prepare_mode = s.mode () != UNK && !s.ptt ();
          if (prepare_mode) begin_mode_command (s, sequence_number);
          bool mode_deferred {false};
          bool audio_cmd {false};
          if (requested_.receive_policy () != s.receive_policy ()) {
            do_receive_policy (s.receive_policy ());
            requested_.receive_policy (s.receive_policy ());
          }
          if (requested_.receive_context () != s.receive_context ()) {
            do_receive_context (s.receive_context ());
            requested_.receive_context (s.receive_context ());
          }
          if (requested_.blocksize() != s.blocksize()) {
            do_blocksize (s.blocksize());
            audio_cmd = true;
            requested_.blocksize (s.blocksize ());
          }
          if (requested_.rx_antenna() != s.rx_antenna()) {
            do_rx_antenna (s.rx_antenna());
            audio_cmd = true;
            requested_.rx_antenna (s.rx_antenna ());
          }
          if (requested_.iq_center() != s.iq_center()) {
            // A center that the radio refuses is sent again with the next state, and it is an audio
            // command only once accepted: while it is refused, every later state would otherwise
            // skip its PTT and frequency changes. The state that finally takes it may also key or
            // unkey, and neither is held behind it.
            if (do_iq_center (s.iq_center())) {
              requested_.iq_center (s.iq_center ());
              if (requested_.ptt () == s.ptt ()) audio_cmd = true;
            }
          }
          if (requested_.iq_attenuation() != s.iq_attenuation()) {
            do_iq_attenuation (s.iq_attenuation());
            audio_cmd = true;
            requested_.iq_attenuation (s.iq_attenuation ());
          }
          if (requested_.tx_antenna() != s.tx_antenna()) {
            do_tx_antenna (s.tx_antenna());
            audio_cmd = true;
            requested_.tx_antenna (s.tx_antenna ());
          }
          if (!period_applied_ || applied_period_ != s.period()) {
            bool const had_applied_period {period_applied_};
            do_period (s.period());
            requested_.period (s.period ());
            applied_period_ = s.period ();
            period_applied_ = true;
            audio_cmd = audio_cmd || had_applied_period;
          }
          if (requested_.spread() != s.spread()) {
            do_spread (s.spread());
            audio_cmd = true;
            requested_.spread (s.spread ());
          }
          if (requested_.nsym() != s.nsym()) {
            do_nsym (s.nsym());
            audio_cmd = true;
            requested_.nsym (s.nsym ());
          }
          if (requested_.trfrequency() != s.trfrequency()) {
            do_trfrequency (s.trfrequency());
            audio_cmd = true;
            requested_.trfrequency (s.trfrequency ());
          }
          if (requested_.audio() != s.audio()) {
            do_audio (s.audio());
            audio_cmd = true;
            requested_.audio (s.audio ());
          }
          if (requested_.tx_audio() != s.tx_audio()) {
            if (s.tx_audio()) {
              do_modulator_start (s.tx_request ());
              requested_.tx_request (s.tx_request ());
            } else {
              do_modulator_stop(s.quick ());
              requested_.quick (s.quick ());
            }
            audio_cmd = true;

            requested_.tx_audio (s.tx_audio ());
          }

          if (requested_.tune() != s.tune()) {
            do_tune (s.tune());
            audio_cmd = true;
            requested_.tune (s.tune ());
          }
          if (!audio_cmd) {
            // A held state can predate the latest VFO A confirmation.
            auto const rx_dial = [this, &s] {
              return !s.rx_frequency_command () && actual_.frequency ()
                ? actual_.frequency () : s.frequency ();
            };
            bool ptt_on {false};
            bool ptt_off {false};
            // A refused key-down is not repeated by a later send of the same
            // state (Enable Tx, a Tx frequency change); the next PTT-on after a
            // PTT-off tries again.
            if (s.ptt () != requested_.ptt () && !(s.ptt () && ptt_refused_))
              {
                ptt_on = s.ptt ();
                ptt_off = !s.ptt ();
              }
            if (s.ptt ())
              {
                // A keying attempt keeps its target: only the PTT-on itself,
                // or a newer accepted request for the path, replaces it.
                auto const tx_request = s.tx_frequency_command ()
                  ? s.frequency_request (RigFrequency::Path::Tx)
                  : RigFrequency::Request {};
                if (ptt_on
                    || (tx_request && !RigFrequency::same_operation (tx_request, key_tx_request_)))
                  {
                    key_tx_frequency_ = s.tx_frequency ();
                    key_tx_request_ = tx_request;
                  }
                auto const rx_request = s.rx_frequency_command ()
                  ? s.frequency_request (RigFrequency::Path::Rx)
                  : RigFrequency::Request {};
                if (ptt_on
                    || (rx_request && !RigFrequency::same_operation (rx_request, key_rx_request_)))
                  {
                    key_rx_frequency_ = rx_dial ();
                    key_rx_request_ = rx_request;
                  }
              }
            if (ptt_on) requested_.ptt (true);
            // A replayed state that was held behind a PTT-off is treated like a
            // PTT-off, and so is the held PTT-off itself, whose own request
            // flag was cleared when it was held.
            bool const key_up {ptt_off || (replay && !s.ptt ())};
            if (ptt_off)
              {
                do_ptt (false);
                do_post_ptt (false);
                if (!requested_.audio()) QThread::msleep (100); // some rigs cannot process CAT
                                       // commands while switching from
                                       // Tx to Rx
                requested_.ptt (false);
              }

          auto const rx_request = s.rx_frequency_command ()
            ? s.frequency_request (RigFrequency::Path::Rx)
            : RigFrequency::Request {};
          auto const tx_request = s.tx_frequency_command ()
            ? s.frequency_request (RigFrequency::Path::Tx)
            : RigFrequency::Request {};
          bool rx_superseded {false};
          if (s.rx_frequency_command () && !rx_request && s.frequency ())
            {
              // An untagged RX write (such as Fake It restoring RX on key-up
              // after startup or manual tuning) supersedes any pending request
              // still waiting on the physical RX slot for another path or dial.
              auto& pending = frequency_results_[0];
              if (pending.request && pending.outcome == RigFrequency::Outcome::Pending
                  && (pending.request.path != RigFrequency::Path::Rx
                      || !RigFrequency::within_resolution (s.frequency (), pending.request.target, frequency_resolution_)))
                {
                  auto const superseded = pending;
                  pending = {};
                  frequency_polls_remaining_[0] = 0;
                  rx_superseded = true;
                  Q_EMIT frequency_result (RigFrequency::Result {
                    superseded.request, RigFrequency::Outcome::Deferred,
                    RigFrequency::Basis::Retained, actual_.frequency (), superseded.start_serial});
                }
            }
          bool const rx_change = s.frequency ()
            && ((s.rx_frequency_command () && (rx_superseded || s.frequency () != requested_.frequency ()))
                || (s.mode () != UNK && (s.mode () != requested_.mode ()
                                      || s.rx_mode () != requested_.rx_mode ())));
          if (rx_request || tx_request)
            {
              if (rx_request) apply_frequency (s, RigFrequency::Path::Rx, key_up);
              if (tx_request) apply_frequency (s, RigFrequency::Path::Tx, ptt_on);
              // A mode that comes with a frequency request waits while the Rx
              // request is deferred; the retry carries the mode again. A
              // deferred Tx request does not hold it: some rigs defer Tx until
              // the key goes down.
              auto const& rx_result = frequency_results_[0];
              bool const rx_matched = rx_request
                && RigFrequency::same_operation (rx_request, rx_result.request);
              mode_deferred = rx_matched && rx_result.outcome == RigFrequency::Outcome::Deferred;
              auto const& tx_result = frequency_results_[1];
              bool const tx_matched = tx_request
                && RigFrequency::same_operation (tx_request, tx_result.request);
              bool const tx_applied = tx_matched
                && (tx_result.outcome == RigFrequency::Outcome::Pending
                    || tx_result.outcome == RigFrequency::Outcome::Established);
              if (!mode_deferred && s.mode () != UNK
                  && (s.mode () != requested_.mode ()
                      || s.rx_mode () != requested_.rx_mode ()))
                {
                  // The readback corrects the Rx mode, but not the Tx mode
                  // when the Rx VFO has one of its own.
                  requested_.mode (s.mode ());
                  requested_.rx_mode (s.rx_mode ());
                  do_mode (s.mode ());
                  do_post_mode (s.mode ());
                }
              if (rx_matched
                  && (rx_result.outcome == RigFrequency::Outcome::Pending
                      || rx_result.outcome == RigFrequency::Outcome::Established))
                requested_.frequency (actual_.frequency ());
              if (tx_applied)
                {
                  requested_.tx_frequency (actual_.tx_frequency ());
                  requested_.split (actual_.split ());
                  if (tx_result.outcome == RigFrequency::Outcome::Established) partial_split_ = false;
                }
            }
          else if (rx_change)
            {
              auto const rx = rx_dial ();
              requested_.frequency (rx);
              requested_.mode (s.mode ());
              requested_.rx_mode (s.rx_mode ());
              invoke_frequency (rx, s.mode (), key_up);
              do_post_frequency (rx, s.mode ());

              requested_.frequency (actual_.frequency ());
              track_mode (actual_.mode ());
            }
          // RX preparation can dispatch another command while waiting for the rig.
          bool const key_tx = ptt_on && requested_.ptt ();
          auto const tx = key_tx ? key_tx_frequency_ : s.tx_frequency ();
          if (s.tx_frequency_command () && !tx_request
              && (key_tx || (!ptt_on && !rx_request && !rx_change))
              && (!tx || (tx > 10000 && tx < std::numeric_limits<Frequency>::max () - 10000)))
            {
              // The RX mode operation already handled an established split's mode
              // best-effort. A second combined TX frequency/mode write can defeat it.
              bool const rx_prepared_split = tx && !rx_request && rx_change && s.mode () != UNK
                && actual_.split () && requested_.split ()
                && RigFrequency::within_resolution (actual_.tx_frequency (), tx, frequency_resolution_)
                && RigFrequency::within_resolution (requested_.tx_frequency (), tx, frequency_resolution_);
              if (!rx_prepared_split
                  && (tx != requested_.tx_frequency ()
                      || (s.mode () != UNK && (s.mode () != requested_.mode ()
                                      || s.rx_mode () != requested_.rx_mode ()))
                      || (key_tx && (tx || actual_.split ()))))
                {
                  requested_.tx_frequency (tx);
                  requested_.split (tx != 0);
                  invoke_tx_frequency (tx, s.tx_mode (), key_tx);
                  do_post_tx_frequency (tx, s.tx_mode ());
                  if (actual_.split () && RigFrequency::within_resolution (actual_.tx_frequency (), tx, frequency_resolution_))
                    partial_split_ = false;

                  requested_.tx_frequency (actual_.tx_frequency ());
                  requested_.split (actual_.split ());
                }
            }
          if (prepare_mode)
            {
              if (mode_deferred) hold_mode_command (sequence_number);
              else finish_mode_command (sequence_number);
            }
          if (ptt_on && requested_.ptt () && s.restore_partial_split ()
              && !key_tx_frequency_ && partial_split_)
            {
              invoke_tx_frequency (0, UNK, true);
              do_post_tx_frequency (0, UNK);
              if (!actual_.split ())
                {
                  requested_.tx_frequency (0);
                  requested_.split (false);
                }
              else if (requested_.ptt () && !key_tx_frequency_)
                throw error {tr ("Could not disable split before transmitting")};
            }
          if (ptt_on && requested_.ptt ())
            {
              do_ptt (true);
              if (requested_.ptt ())
                {
                  do_post_ptt (true);
                  QThread::msleep (100); // some rigs cannot process CAT
                                         // commands while switching from
                                         // Rx to Tx
                }
              else if (actual_.ptt ())
                {
                  // cancelled while the key-down was being acknowledged
                  do_ptt (false);
                  do_post_ptt (false);
                }
            }

          // record what actually changed
            if (ptt_on || ptt_off) requested_.ptt (actual_.ptt ());
        }
          else
            {
              if (prepare_mode)
                {
                  do_mode (s.mode ());
                  do_post_mode (s.mode ());
                  finish_mode_command (sequence_number);
                }
              for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx})
                {
                  auto const allowed = path == RigFrequency::Path::Tx
                    ? s.tx_frequency_command () : s.rx_frequency_command ();
                  auto const request = allowed ? s.frequency_request (path) : RigFrequency::Request {};
                  auto& result = frequency_results_[path == RigFrequency::Path::Tx];
                  if (request && !(RigFrequency::same_operation (request, result.request)
                                   && result.outcome == RigFrequency::Outcome::Established))
                    {
                      auto const start_serial = RigFrequency::same_operation (request, result.request)
                        ? result.start_serial : std::nullopt;
                      result = {request, RigFrequency::Outcome::Deferred, RigFrequency::Basis::Retained,
                        path == RigFrequency::Path::Tx ? actual_.tx_frequency () : actual_.frequency (), start_serial};
                      Q_EMIT frequency_result (result);
                    }
                }
            }
    }
	}
  catch (std::exception const& e)
    {
      CAT_TRACE ("#: " << sequence_number << " what: " << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_TRACE ("#: " << sequence_number << " " << sequence_number);
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx})
        {
          auto const allowed = path == RigFrequency::Path::Tx
            ? s.tx_frequency_command () : s.rx_frequency_command ();
          auto const request = allowed ? s.frequency_request (path) : RigFrequency::Request {};
          auto& result = frequency_results_[path == RigFrequency::Path::Tx];
          if (request && (!RigFrequency::same_operation (request, result.request)
                          || result.outcome == RigFrequency::Outcome::Pending))
            {
              auto const start_serial = RigFrequency::same_operation (request, result.request)
                ? result.start_serial : std::nullopt;
              result = {request, RigFrequency::Outcome::Failed, RigFrequency::Basis::Retained,
                path == RigFrequency::Path::Tx ? actual_.tx_frequency () : actual_.frequency (), start_serial};
              result.failure_reason = message;
              Q_EMIT frequency_result (result);
            }
        }
      offline (message);
    }
}

void TransceiverBase::startup ()
{
  CAT_TRACE ("startup\n");
  failure_reported_ = false;
  for (auto& basis : frequency_basis_) basis = RigFrequency::Basis::Retained;
  for (auto& serial : frequency_readback_serial_) serial = 0;
  polled_split_.reset ();
  for (auto& result : frequency_results_) result = RigFrequency::Result {};
  QString message;
  try
    {
      actual_.online (true);
      requested_.online (true);
      auto res = do_start ();
      frequency_resolution_ = RigFrequency::resolution_hz (res);
      do_post_start ();
      Q_EMIT resolution (res);
    }
  catch (std::exception const& e)
    {
      CAT_TRACE ("startup" << " what: " << e.what () << '\n');
      message = e.what ();
    }
  catch (...)
    {
      CAT_TRACE ("startup error: unexpected\n");
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
}

void TransceiverBase::shutdown ()
{
  postponed_.clear ();
  CAT_TRACE ("shutdown\n");
  if (mode_timer_) mode_timer_->stop ();
  mode_command_active_ = false;
  mode_settling_ = false;
  mode_held_ = false;
  mode_observation_pending_ = false;
  mode_expected_ = UNK;
  mode_observed_ = UNK;
  mode_published_ = UNK;
  mode_published_kind_ = ModeStatusKind::Unavailable;
  may_update u {this};
  if (requested_.online ())
    {
      try
        {
          // try and ensure PTT isn't left set
          do_cancel_key_down ();
          do_ptt (false);
          do_post_ptt (false);
          if (requested_.split () || partial_split_)
            {
              // try and reset split mode
              invoke_tx_frequency (0, UNK, true);
              do_post_tx_frequency (0, UNK);
              update_split(false); //w3sz tci
            }
        }
      catch (...)
        {
          CAT_TRACE ("shutdown\n");
          // don't care about exceptions
        }
    }
  do_stop();
  do_post_stop ();
  actual_ = TransceiverState {};
  requested_ = TransceiverState {};
  partial_split_ = false;
  ptt_refused_ = false;
  period_applied_ = false;
  applied_period_ = 0.0;
}

void TransceiverBase::stop () noexcept
{
  CAT_TRACE ("stop");
  QString message;
  try
    {
      shutdown ();
    }
  catch (std::exception const& e)
    {
      CAT_TRACE ("stop" << " what: " << e.what ());
      message = e.what ();
    }
  catch (...)
    {
      CAT_TRACE ("stop");
      message = unexpected;
    }
  if (!message.isEmpty ())
    {
      offline (message);
    }
  Q_EMIT finished ();
}

void TransceiverBase::invoke_frequency (Frequency f, MODE m, bool no_ignore)
{
  depth_guard guard {frequency_setter_depth_[0]};
  do_frequency (f, m, no_ignore);
}

void TransceiverBase::invoke_tx_frequency (Frequency tx, MODE m, bool no_ignore)
{
  depth_guard guard {frequency_setter_depth_[1]};
  do_tx_frequency (tx, m, no_ignore);
}

void TransceiverBase::apply_frequency (TransceiverState const& s, RigFrequency::Path path, bool force)
{
  using namespace RigFrequency;
  auto const index = path == Path::Tx;
  auto const request = s.frequency_request (path);
  if (!request) return;
  auto const cached = frequency_results_[index];
  if (request.generation < frequency_generation_) return;
  auto const value = index ? s.tx_frequency () : s.frequency ();
  auto const current = index ? actual_.tx_frequency () : actual_.frequency ();
  bool const arrangement_matches = (!index || actual_.split () == (value != 0))
    && (s.mode () == UNK || s.rx_mode () == actual_.mode ());
  if (same_operation (request, cached.request)
      && cached.outcome != Outcome::Deferred
      && (cached.outcome != Outcome::Established || (current == value && arrangement_matches && !force)))
    {
      if (cached.outcome == Outcome::Established) frequency_established (path);
      Q_EMIT frequency_result (cached);
      return;
    }
  frequency_generation_ = request.generation;
  if (cached.request && cached.outcome == Outcome::Pending
      && cached.request.path != request.path && !same_operation (cached.request, request))
    Q_EMIT frequency_result (Result {cached.request, Outcome::Deferred, Basis::Retained, current, cached.start_serial});
  Result result {request, Outcome::Pending, Basis::Retained, current, frequency_serial_};
  frequency_results_[index] = result;
  frequency_polls_remaining_[index] = frequency_stabilize_polls ();
  if (request.target != value || (!index && !value))
    {
      result.outcome = Outcome::Rejected;
      frequency_results_[index] = result;
      Q_EMIT frequency_result (result);
      return;
    }
  if (current == value && frequency_basis_[index] != Basis::Retained && arrangement_matches && !force
      && (!frequency_readback_expected (path, value) || frequency_basis_[index] == Basis::Readback))
    {
      result.outcome = Outcome::Established;
      result.basis = frequency_basis_[index];
      frequency_results_[index] = result;
      frequency_established (path);
      Q_EMIT frequency_result (result);
      return;
    }
  Q_EMIT frequency_result (result);
  if (index) polled_split_.reset ();
  auto const previous = active_frequency_[index];
  auto const previous_result = active_frequency_result_[index];
  auto const report_failure = [&] (QString const& reason) {
    active_frequency_[index] = previous;
    active_frequency_result_[index] = previous_result;
    result = {request, Outcome::Failed, Basis::Retained, current, result.start_serial};
    result.failure_reason = reason;
    if (same_operation (frequency_results_[index].request, request)) frequency_results_[index] = result;
    Q_EMIT frequency_result (result);
  };
  active_frequency_[index] = request;
  active_frequency_result_[index] = &result;
  try
    {
      if (index)
        {
          bool const was_simplex = actual_.split_known () && !actual_.split ();
          invoke_tx_frequency (value, s.tx_mode (), force);
          if (result.outcome != Outcome::Deferred) do_post_tx_frequency (value, s.tx_mode ());
          else if (value && was_simplex && actual_.split ())
            {
              // The rig enabled split before it could program the transmit VFO.
              partial_split_ = true;
            }
        }
      else
        {
          invoke_frequency (value, s.mode (), force);
          if (result.outcome != Outcome::Deferred) do_post_frequency (value, s.mode ());
        }
    }
  catch (std::exception const& e)
    {
      report_failure (QString::fromUtf8 (e.what ()));
      throw;
    }
  catch (...)
    {
      report_failure (unexpected);
      throw;
    }
  active_frequency_[index] = previous;
  active_frequency_result_[index] = previous_result;
  if (same_operation (frequency_results_[index].request, request)) frequency_results_[index] = result;
  Q_EMIT frequency_result (result);
}

void TransceiverBase::defer_frequency (RigFrequency::Path path)
{
  auto result = active_frequency_result_[path == RigFrequency::Path::Tx];
  if (result) result->outcome = RigFrequency::Outcome::Deferred;
}

bool TransceiverBase::refuse_frequency (RigFrequency::Path path)
{
  auto result = active_frequency_result_[path == RigFrequency::Path::Tx];
  // A key-down must not go ahead on another frequency than the one requested.
  if (!result || requested_.ptt ()) return false;
  result->outcome = RigFrequency::Outcome::Deferred;
  result->refused = true;
  return true;
}

void TransceiverBase::fail_pending_frequencies ()
{
  for (auto& result : frequency_results_)
    if (result.request && result.outcome == RigFrequency::Outcome::Pending)
      {
        result.outcome = RigFrequency::Outcome::Failed;
        Q_EMIT frequency_result (result);
      }
}

void TransceiverBase::frequency_poll_complete ()
{
  using namespace RigFrequency;
  for (auto path : {Path::Rx, Path::Tx})
    {
      auto const index = path == Path::Tx;
      auto& result = frequency_results_[index];
      if (result.request && result.outcome == Outcome::Pending
          && frequency_readback_expected (path, result.request.target)
          && frequency_polls_remaining_[index] && !--frequency_polls_remaining_[index])
        {
          result.outcome = Outcome::Failed;
          auto const observed = index ? actual_.tx_frequency () : actual_.frequency ();
          bool const fresh_readback = frequency_basis_[index] == Basis::Readback
            && observed != 0
            && (!result.start_serial || frequency_readback_serial_[index] > *result.start_serial);
          if (fresh_readback)
            {
              result.applied = observed;
              result.basis = Basis::Readback;
            }
          else
            {
              result.basis = Basis::Retained;
            }
          if (index) result.observed_split = polled_split_;
          Q_EMIT frequency_result (result);
        }
    }
}

void TransceiverBase::frequency_evidence (RigFrequency::Path path, Frequency value,
                                         RigFrequency::Basis basis)
{
  using namespace RigFrequency;
  auto const index = path == Path::Tx;
  auto const operation = active_frequency_[index];
  if (basis == Basis::Retained)
    basis = (operation || frequency_setter_depth_[index])
      ? Basis::BackendOperation : Basis::Readback;
  frequency_basis_[index] = basis;
  auto& result = active_frequency_result_[index] ? *active_frequency_result_[index] : frequency_results_[index];
  auto const pending = operation ? operation :
    (result.outcome == Outcome::Pending ? result.request : Request {});
  if (pending && basis == Basis::BackendOperation
      && frequency_readback_expected (path, pending.target)) return;
  auto const serial = ++frequency_serial_;
  if (basis == Basis::Readback) frequency_readback_serial_[index] = serial;
  Q_EMIT frequency_observation (Evidence {pending ? pending.generation : frequency_generation_, serial,
    pending ? pending.path : path, value, basis, pending});
  if (pending && same_operation (result.request, pending)
      && within_resolution (value, pending.target, frequency_resolution_))
    {
      result.outcome = Outcome::Established;
      result.basis = basis;
      result.applied = value;
      if (path == Path::Tx) partial_split_ = false;
      frequency_established (path);
      if (!operation) Q_EMIT frequency_result (result);
    }
}

void TransceiverBase::update_rx_frequency (Frequency rx, RigFrequency::Basis basis)
{
  CAT_TRACE ("frequency: " << rx);
  if (rx)
    {
      actual_.frequency (rx);
      if (!active_frequency_[0]) requested_.frequency (rx);
      frequency_evidence (RigFrequency::Path::Rx, rx, basis);
    }
}

void TransceiverBase::update_other_frequency (Frequency tx, RigFrequency::Basis basis)
{
  CAT_TRACE ("frequency: " << tx);
  actual_.tx_frequency (tx);
  frequency_evidence (RigFrequency::Path::Tx, tx, basis);
}

void TransceiverBase::invalidate_frequency_readback (RigFrequency::Path path)
{
  // Keep the displayed dial, but neither a new request nor a replay can rely on it.
  auto const index = path == RigFrequency::Path::Tx;
  frequency_basis_[index] = RigFrequency::Basis::Retained;
  auto& cached = frequency_results_[index];
  if (cached.outcome == RigFrequency::Outcome::Established) cached = {};
}

void TransceiverBase::update_split (bool state)
{
  CAT_TRACE ("state: " << state);
  actual_.split (state);
  if (!active_frequency_[1] && !frequency_setter_depth_[1])
    polled_split_ = state;
  if (!state) partial_split_ = false;
}

void TransceiverBase::update_mode (MODE m)
{
  CAT_TRACE ("mode: " << m);
  actual_.mode (m);
  track_mode (m);
}

// Records a mode the rig reports, so the next command resends only what
// differs. The rig reports the Rx VFO. With an Rx mode of its own that is
// the Rx mode; the Tx VFO's mode is not observed and stays as commanded.
void TransceiverBase::track_mode (MODE observed)
{
  if (commanded_rx_mode_ == UNK)
    {
      requested_.mode (observed);
      requested_.rx_mode (UNK);
    }
  else requested_.rx_mode (observed);
}

void TransceiverBase::observe_mode (MODE m)
{
  update_mode (m);
  if (m == UNK) return;
  mode_observed_ = m;
  mode_observation_sequence_ = last_sequence_number_;
  mode_observation_pending_ = true;
}

void TransceiverBase::confirm_mode_readback (MODE m)
{
  observe_mode (m);
  if (mode_settling_ && !mode_command_active_ && !mode_held_
      && actual_.online () && !actual_.ptt () && m == mode_expected_
      && mode_observation_sequence_ >= mode_sequence_)
    {
      mode_timer_->stop ();
      settle_mode ();
    }
}

void TransceiverBase::begin_mode_command (TransceiverState const& s, unsigned sequence_number)
{
  // The readback comes from the Rx VFO, so that is the mode to wait for.
  bool const same_pending = mode_settling_ && mode_expected_ == s.rx_mode ()
    && mode_frequency_ == s.frequency ();
  // An identical command changes nothing on the rig, so a matching readback
  // already taken also answers it; the settle timer may fire before the next.
  // Not one taken while held: the rig was still on the old frequency.
  bool const still_observed = same_pending && !mode_held_ && mode_observation_pending_
    && mode_observed_ == s.rx_mode ();
  mode_expected_ = s.rx_mode ();
  mode_frequency_ = s.frequency ();
  mode_sequence_ = sequence_number;
  mode_command_active_ = true;
  mode_held_ = false;
  mode_observation_pending_ = still_observed;
  if (still_observed) mode_observation_sequence_ = sequence_number;
  publish_mode_status (mode_expected_, ModeStatusKind::Preparing, sequence_number);
  if (same_pending) return;
  if (!mode_timer_)
    {
      mode_timer_ = new QTimer {this};
      mode_timer_->setSingleShot (true);
      connect (mode_timer_, &QTimer::timeout, this, &TransceiverBase::settle_mode);
    }
  mode_settling_ = true;
  mode_timer_->stop ();
  mode_settling_started_.reset ();
}

void TransceiverBase::hold_mode_command (unsigned sequence_number)
{
  if (!mode_command_active_ || sequence_number != mode_sequence_) return;
  // No mode was sent, so nothing settles. The radio is still on the old
  // frequency, and what it reports says nothing about the mode it will have
  // there, so no observation is published until a mode command runs.
  mode_command_active_ = false;
  mode_held_ = true;
  if (mode_timer_) mode_timer_->stop ();
}

void TransceiverBase::finish_mode_command (unsigned sequence_number)
{
  if (!mode_command_active_ || sequence_number != mode_sequence_) return;
  refresh_mode_observation ();
  mode_command_active_ = false;
  if (!mode_readback_expected ())
    {
      mode_timer_->stop ();
      mode_settling_ = false;
      publish_mode_status (mode_expected_, ModeStatusKind::Applied, mode_sequence_);
    }
  else
    {
      auto const settle_ms = mode_stabilize_ms ();
      if (!mode_settling_started_)
        {
          // CAT writes can block the same thread that must poll for confirmation.
          mode_settling_started_ = mode_now_ ();
          mode_timer_->start (settle_ms);
        }
      if (mode_now_ () - *mode_settling_started_ >= settle_ms)
        settle_mode ();
      else
        publish_mode_observation ();
    }
}

void TransceiverBase::settle_mode ()
{
  if (mode_command_active_ || !mode_settling_) return;
  mode_settling_ = false;
  if (mode_observation_pending_)
    publish_mode_observation ();
  else
    publish_mode_status (UNK, ModeStatusKind::Unavailable, mode_sequence_);
}

void TransceiverBase::publish_mode_observation ()
{
  if (!mode_observation_pending_ || mode_command_active_ || mode_held_) return;
  if (!actual_.online () || actual_.ptt ())
    {
      mode_observation_pending_ = false;
      return;
    }
  if (mode_settling_ && (mode_observed_ != mode_expected_
                          || mode_observation_sequence_ < mode_sequence_)) return;
  publish_mode_status (mode_observed_, ModeStatusKind::Observed, mode_observation_sequence_);
  if (!mode_settling_) mode_observation_pending_ = false;
}

void TransceiverBase::publish_mode_status (MODE mode, ModeStatusKind kind, unsigned sequence_number)
{
  if (kind != ModeStatusKind::Preparing
      && mode_published_ == mode && mode_published_kind_ == kind) return;
  mode_published_ = mode;
  mode_published_kind_ = kind;
  Q_EMIT mode_status ({mode, kind}, sequence_number);
}

void TransceiverBase::update_PTT (bool state)
{
  CAT_TRACE ("state: " << state);
  actual_.ptt (state);
}

void TransceiverBase::update_level (int l)
{
    CAT_TRACE ("level: " << l);
    actual_.level (l);
    //  requested_.level (l);    // track rig changes
}

void TransceiverBase::update_power (unsigned int p)
{
  CAT_TRACE ("power: " << p);
  actual_.power (p);
}

void TransceiverBase::update_swr (unsigned int p)
{
  CAT_TRACE ("swr: " << p);
  actual_.swr (p);
}

void TransceiverBase::update_tuning_ranges (RigFrequency::Ranges const& ranges)
{
  CAT_TRACE ("tuning ranges: " << ranges.size ());
  actual_.tuning_ranges (ranges);
}

void TransceiverBase::update_complete (bool force_signal)
{
  CAT_TRACE ("force signal: " << force_signal) << '\n';
  publish_mode_observation ();
  if ((do_pre_update () && actual_ != last_) || force_signal)
    {
      Q_EMIT update (actual_, last_sequence_number_);
      last_ = actual_;
    }
}

void TransceiverBase::offline (QString const& reason)
{
  CAT_TRACE ("reason: " << reason << '\n');
  if (failure_reported_) return;
  failure_reported_ = true;
  Q_EMIT failure (reason);
  try
    {
      shutdown ();
    }
  catch (...)
    {
      CAT_TRACE ("reason: " << reason);
      // don't care
    }
}
