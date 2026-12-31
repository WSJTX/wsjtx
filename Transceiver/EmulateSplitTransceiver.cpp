#include "EmulateSplitTransceiver.hpp"

#include "moc_EmulateSplitTransceiver.cpp"

EmulateSplitTransceiver::EmulateSplitTransceiver (logger_type * logger,
                                                  std::unique_ptr<Transceiver> wrapped,
                                                  QObject * parent)
  : Transceiver {logger, parent}
  , wrapped_ {std::move (wrapped)}
  , rx_frequency_ {0}
  , tx_frequency_ {0}
  , split_ {false}
{
  // Connect update signal of wrapped Transceiver object instance to ours.
  connect (wrapped_.get (), &Transceiver::update, this, &EmulateSplitTransceiver::handle_update);
  connect (wrapped_.get (), &Transceiver::frequency_result,
           this, &EmulateSplitTransceiver::handle_frequency_result);
  connect (wrapped_.get (), &Transceiver::frequency_observation,
           this, &EmulateSplitTransceiver::handle_frequency_observation);
  connect (wrapped_.get (), &Transceiver::mode_status, this, &Transceiver::mode_status);

  // Connect other signals of wrapped Transceiver object to our
  // parent matching signals.
  connect (wrapped_.get (), &Transceiver::resolution, this, [this] (int code) {
    frequency_resolution_ = RigFrequency::resolution_hz (code);
    Q_EMIT resolution (code);
  });
  connect (wrapped_.get (), &Transceiver::tciframeswritten, this, &Transceiver::tciframeswritten);
  connect (wrapped_.get (), &Transceiver::receiveAudio, this, &Transceiver::receiveAudio);
  connect (wrapped_.get (), &Transceiver::continuousAudioAvailable,
           this, &Transceiver::continuousAudioAvailable);
  connect (wrapped_.get (), &Transceiver::continuousReceptionStopped,
           this, &Transceiver::continuousReceptionStopped);
  connect (wrapped_.get (), &Transceiver::continuousReceiveDrained,
           this, &Transceiver::continuousReceiveDrained);
  connect (wrapped_.get (), &Transceiver::tci_mod_active, this, &Transceiver::tci_mod_active);
  connect (wrapped_.get (), &Transceiver::receiveStatus, this, &Transceiver::receiveStatus);
  connect (wrapped_.get (), &Transceiver::keyDownRefused, this, &Transceiver::keyDownRefused);
  connect (wrapped_.get (), &Transceiver::tunerUnavailable, this, &Transceiver::tunerUnavailable);
  connect (wrapped_.get (), &Transceiver::tunerRefused, this, &Transceiver::tunerRefused);
  connect (wrapped_.get (), &Transceiver::antennasReported, this, &Transceiver::antennasReported);
  connect (wrapped_.get (), &Transceiver::iqSpectrum, this, &Transceiver::iqSpectrum);
  connect (wrapped_.get (), &Transceiver::txSourceCommitted, this, &Transceiver::txSourceCommitted);
  connect (wrapped_.get (), &Transceiver::rawTxPlayoutSnapshot, this, &Transceiver::rawTxPlayoutSnapshot);
  connect (wrapped_.get (), &Transceiver::finished, this, &Transceiver::finished);
  connect (wrapped_.get (), &Transceiver::failure, this, &Transceiver::failure);
}

void EmulateSplitTransceiver::set (TransceiverState const& s, unsigned sequence_number) noexcept
{
#if WSJT_TRACE_CAT
  qDebug () << "EmulateSplitTransceiver::set: state:" << s << "#:" << sequence_number;
#endif
  bool const was_on_tx_dial = ptt_requested_ && split_;
  bool const apply_rx = s.rx_frequency_command ();
  bool const apply_tx = s.tx_frequency_command () || (s.ptt () && !ptt_requested_);
  ptt_requested_ = s.ptt ();
  if (apply_rx || !rx_frequency_) rx_frequency_ = s.frequency ();
  if (apply_tx)
    {
      tx_frequency_ = s.tx_frequency ();
      split_ = s.split ();
    }
  bool const on_tx_dial = ptt_requested_ && split_;
  bool const keep_tx_dial = on_tx_dial && !apply_tx;
  bool const restore_rx_dial = was_on_tx_dial && !on_tx_dial;

  TransceiverState emulated_state {s};
  auto const rx = apply_rx
    ? s.frequency_request (RigFrequency::Path::Rx) : RigFrequency::Request {};
  auto const tx = s.tx_frequency_command ()
    ? s.frequency_request (RigFrequency::Path::Tx) : RigFrequency::Request {};
  if (rx) logical_rx_ = rx;
  else if (apply_rx && logical_rx_.target != rx_frequency_) logical_rx_ = {};
  if (tx) logical_tx_ = tx;
  else if (apply_tx && logical_tx_.target != tx_frequency_) logical_tx_ = {};
  bool send_rx = false;
  if (on_tx_dial)
    {
      // A keyed settings update must leave the physical dial alone even when
      // newer readback has not reached Configuration yet.
      if (!keep_tx_dial) last_tx_dial_ = tx_frequency_;
      emulated_state.frequency (keep_tx_dial ? 0 : tx_frequency_);
      emulated_state.rx_frequency_command (!keep_tx_dial);
      emulated_state.frequency_request (RigFrequency::Path::Rx,
                                       keep_tx_dial ? RigFrequency::Request {} : logical_tx_);
      if (rx)
        Q_EMIT frequency_result ({rx, RigFrequency::Outcome::Deferred,
                                 RigFrequency::Basis::Retained, 0});
    }
  else
    {
      // Backends that suppress frequency polling while keyed never confirm the
      // TX dial during PTT. Treat the physical dial as still on TX until RX
      // readback confirms the restore so a stale TX poll cannot overwrite RX.
      if (restore_rx_dial && last_tx_dial_ && rx_frequency_
          && !RigFrequency::within_resolution (last_tx_dial_, rx_frequency_, frequency_resolution_))
        physical_path_ = RigFrequency::Path::Tx;
      send_rx = apply_rx || (restore_rx_dial && rx_frequency_ != 0);
      emulated_state.frequency (rx_frequency_);
      emulated_state.rx_frequency_command (send_rx);
      emulated_state.frequency_request (RigFrequency::Path::Rx,
                                       send_rx ? logical_rx_ : RigFrequency::Request {});
      if (tx && !RigFrequency::same_operation (tx, emulated_tx_))
        {
          emulated_tx_ = tx;
          Q_EMIT frequency_result ({tx, RigFrequency::Outcome::Established,
                                   RigFrequency::Basis::Emulated, tx.target});
        }
    }
  emulated_state.frequency_request (RigFrequency::Path::Tx, {});
  emulated_state.tx_frequency_command (false);
  if (!keep_tx_dial && (on_tx_dial || send_rx))
    physical_request_ = emulated_state.frequency_request (RigFrequency::Path::Rx);
  emulated_state.split (false);
  emulated_state.tx_frequency (0);
  wrapped_->set (emulated_state, sequence_number);
}

void EmulateSplitTransceiver::handle_frequency_result (RigFrequency::Result const& result)
{
  if (RigFrequency::same_operation (result.request, physical_request_))
    {
      if (result.outcome == RigFrequency::Outcome::Established
          && result.basis != RigFrequency::Basis::Emulated)
        physical_path_ = result.request.path;
      else if (result.refused)
        // A refused QSY can supersede the RX restore after key-up. No tagged
        // confirmation will follow, so let fresh dial readback resolve the path.
        physical_request_ = {};
    }
  Q_EMIT frequency_result (result);
}

void EmulateSplitTransceiver::handle_frequency_observation (RigFrequency::Evidence const& report)
{
  // Fake It never uses physical VFO B; ignore unsolicited wrapped Tx reports.
  if (!report.operation && report.path == RigFrequency::Path::Tx) return;
  auto logical = report;
  if (!logical.operation && logical.path == RigFrequency::Path::Rx)
    {
      bool const on_tx_dial = ptt_requested_ && split_;
      if (!physical_request_ && report.value)
        {
          if (on_tx_dial && report.basis != RigFrequency::Basis::Retained
              && RigFrequency::within_resolution (report.value, tx_frequency_, frequency_resolution_))
            physical_path_ = RigFrequency::Path::Tx;
          // A manual retune can replace the restored dial before the first
          // fresh poll. Only the previous TX dial is ambiguous after key-up.
          else if (!on_tx_dial && report.basis == RigFrequency::Basis::Readback
                   && (RigFrequency::within_resolution (report.value, rx_frequency_, frequency_resolution_)
                       || !RigFrequency::within_resolution (report.value, last_tx_dial_, frequency_resolution_)))
            physical_path_ = RigFrequency::Path::Rx;
        }
      logical.path = physical_path_;
      if (on_tx_dial && logical.path == RigFrequency::Path::Tx
          && logical.basis == RigFrequency::Basis::Readback)
        tx_frequency_ = logical.value;
      else if (!on_tx_dial && logical.path == RigFrequency::Path::Rx
               && logical.basis == RigFrequency::Basis::Readback && logical.value)
        {
          rx_frequency_ = logical.value;
          // A tagged restore requires exact equality even on a rounded dial.
          if (logical_rx_.target != rx_frequency_) logical_rx_ = {};
        }
    }
  Q_EMIT frequency_observation (logical);
}

void EmulateSplitTransceiver::handle_update (TransceiverState const& state,
                                             unsigned sequence_number)
{
#if WSJT_TRACE_CAT
  qDebug () << "EmulateSplitTransceiver::handle_update: from wrapped:" << state;
#endif

  if (state.split ())
    {
      Q_EMIT failure (tr ("Emulated split mode requires rig to be in simplex mode"));
    }
  else
    {
      TransceiverState new_state {state};
      // Fake split QSYs the rig to the TX dial before the PTT echo may
      // arrive. Keep that transient from being adopted as the RX dial.
      if (state.ptt () || (split_ && tx_frequency_
                           && state.frequency () == tx_frequency_
                           && state.frequency () != rx_frequency_))
        {
          new_state.frequency (rx_frequency_);
        }

      // These are always what was requested in prior set state operation
      new_state.tx_frequency (tx_frequency_);
      new_state.split (split_);

#if WSJT_TRACE_CAT
      qDebug () << "EmulateSplitTransceiver::handle_update: signalling:" << state;
#endif

      // signal emulated state
      Q_EMIT update (new_state, sequence_number);
    }
}
