#include "HamlibAudioOutput.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <QDateTime>
#include <QDebug>
#include <QIODevice>
#include <QThread>
#include <QTimer>
#include "Transceiver/HamlibStreamSession.hpp"

#include "moc_HamlibAudioOutput.cpp"

namespace
{
  constexpr int sample_rate = 48000;
  constexpr int block_ms = 20;
  constexpr int block_frames = sample_rate * block_ms / 1000;
  constexpr int block_bytes = block_frames * 2;
  constexpr int queue_ms = 100;
  // The rounded ring holds up to 8192 frames; format conversion can retain
  // another 1024 and the packet assembler 960. At 48 kHz this totals 212 ms.
  constexpr int backend_buffer_ms = 220;
  // Hamlib drain observes the host ring, not the remote DAC. This provisional
  // playout allowance requires independent receiver validation.
  constexpr int remote_tail_ms = 120;
  constexpr int stall_ms = 1000;
}

HamlibAudioOutput::HamlibAudioOutput (QObject * parent)
  : AudioOutputSink {parent}, timer_ {new QTimer {this}}
{
  timer_->setTimerType (Qt::PreciseTimer);
  timer_->setInterval (5);
  connect (timer_, &QTimer::timeout, this, &HamlibAudioOutput::pump);
}

HamlibAudioOutput::~HamlibAudioOutput ()
{
  if (session_ && generation_) session_->closeAudioTx (generation_);
}

void HamlibAudioOutput::setSession (std::shared_ptr<HamlibStreamSession> session)
{
  if (session == session_ && !session_change_pending_) return;
  ++operation_;
  auto displaced = std::move (pending_start_);
  if (generation_)
    {
      pending_session_ = std::move (session);
      session_change_pending_ = true;
      if (preparation_id_) cancelPreparation ();
      else finish ();
      if (displaced)
        Q_EMIT error (TxEvidence::TxOutputError {displaced->context, TxEvidence::TxBackendError::Open,
          tr ("Hamlib TX session changed before the queued transmission could start.")});
      return;
    }
  if (session == session_) return;
  for (auto const& connection : connections_) disconnect (connection);
  connections_.clear ();
  session_ = std::move (session);
  auto const epoch = ++connection_epoch_;
  if (!session_) return;
  connections_ << connect (session_.get (), &HamlibStreamSession::audioTxOpened,
    this, [this, epoch] (quint64 generation, int rate, int channels, int, QString const&) {
      if (epoch == connection_epoch_) opened (generation, rate, channels);
    }, Qt::QueuedConnection);
  connections_ << connect (session_.get (), &HamlibStreamSession::audioTxProgress,
    this, [this, epoch] (quint64 generation, qint64 accepted, qint64 pending) {
      if (epoch == connection_epoch_) progress (generation, accepted, pending);
    }, Qt::QueuedConnection);
  connections_ << connect (session_.get (), &HamlibStreamSession::audioTxDrained,
    this, [this, epoch] (quint64 generation) {
      if (epoch == connection_epoch_) drained (generation);
    }, Qt::QueuedConnection);
  connections_ << connect (session_.get (), &HamlibStreamSession::audioTxError,
    this, [this, epoch] (quint64 generation, QString const& message) {
      if (epoch == connection_epoch_ && matches (generation)) fail (message);
    }, Qt::QueuedConnection);
  connections_ << connect (session_.get (), &HamlibStreamSession::audioTxClosed,
    this, [this, epoch] (quint64 generation) {
      if (epoch == connection_epoch_) closed (generation);
    }, Qt::QueuedConnection);
}

void HamlibAudioOutput::setFormat (AudioDeviceInfo const&, unsigned channels, int)
{
  channels_ = channels;
}

void HamlibAudioOutput::restart (QIODevice * source, TxEvidence::TxPlaybackContext context,
                                 qint64 period_offset_ms)
{
  ++operation_;
  if (generation_)
    {
      pending_start_.reset (new PendingStart {source, context, period_offset_ms});
      finish ();
      return;
    }
  openStream (source, context, 0);
}

void HamlibAudioOutput::prepareNetworkTx (qint64 id)
{
  if (id <= 0 || !isIdle ())
    {
      Q_EMIT networkTxPreparationFailed (id, tr ("Hamlib TX cannot prepare another stream."));
      Q_EMIT networkTxPreparationClosed (id);
      return;
    }
  ++operation_;
  openStream (nullptr, {}, id);
}

void HamlibAudioOutput::cancelNetworkTx (qint64 id)
{
  if (id && id == preparation_id_) finish ();
}

void HamlibAudioOutput::cancelPreparation ()
{
  if (preparation_id_ && state_ != State::Closing)
    fail (tr ("Hamlib TX route or session changed during preparation."));
}

bool HamlibAudioOutput::hasPreparedNetworkTx (qint64 id) const
{
  return id && id == preparation_id_ && state_ == State::Prepared
    && session_ && session_->isValid () && channels_ == 1;
}

bool HamlibAudioOutput::activateNetworkTx (
  qint64 id, QIODevice * source, TxEvidence::TxPlaybackContext context)
{
  if (!hasPreparedNetworkTx (id) || !source || !source->isReadable ()
      || source->thread () != thread ()) return false;
  ++operation_;
  preparation_id_ = 0;
  source_ = source;
  context_ = context;
  ++attempt_;
  clock_.start ();
  timer_->start ();
  beginFeeding ();
  return true;
}

void HamlibAudioOutput::openStream (QIODevice * source, TxEvidence::TxPlaybackContext context,
                                     qint64 preparationId)
{
  preparation_id_ = preparationId;
  context_ = context;
  error_ = TxEvidence::TxBackendError::None;
  close_failed_ = false;
  close_error_.clear ();
  if (!preparation_id_) ++attempt_;
  clock_.start ();
  source_ = source;
  accepted_bytes_ = submitted_bytes_ = served_frames_ = backend_pending_bytes_ = 0;
  lead_ms_ = 0;
  tx_epoch_ = {};
  stop_requested_ = false;
  state_ = State::Preparing;
  auto const leadSetting = qgetenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS");
  if (!leadSetting.isEmpty () && leadSetting != "0" && leadSetting != "100" && leadSetting != "200")
    {
      fail (tr ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS must be 0, 100 or 200."));
      return;
    }
  lead_ms_ = leadSetting.toInt ();
  if (!session_ || channels_ != 1
      || (!preparation_id_ && (!source_ || !source_->isReadable () || source_->thread () != thread ())))
    {
      fail (tr ("Hamlib network TX requires an available session and a valid audio source."));
      return;
    }
  generation_ = session_->requestAudioTx (sample_rate, 1, queue_ms, lead_ms_);
  if (!generation_)
    {
      fail (tr ("The Hamlib session is no longer available for TX audio."));
      return;
    }
  deadline_ms_ = 5000;
  timer_->start ();
  publish (true);
}

bool HamlibAudioOutput::matches (quint64 generation) const
{
  return generation && generation == generation_;
}

void HamlibAudioOutput::opened (quint64 generation, int rate, int channels)
{
  if (!matches (generation) || state_ != State::Preparing
      || !session_ || !session_->isValid ()) return;
  if (rate != sample_rate || channels != 1)
    {
      fail (tr ("Hamlib TX negotiated an unsupported PCM format."));
      return;
    }
  if (preparation_id_)
    {
      timer_->stop ();
      state_ = State::Prepared;
      Q_EMIT networkTxPrepared (preparation_id_);
      return;
    }
  beginFeeding ();
}

void HamlibAudioOutput::beginFeeding ()
{
  auto const generation = generation_;
  bool const prepared = state_ == State::Prepared;
  state_ = State::Feeding;
  next_block_ns_ = clock_.nsecsElapsed ();
  if (lead_ms_)
    {
      tx_epoch_ = session_->beginAudioTx (generation);
      if (tx_epoch_ == NetworkAudioTxTiming::Clock::time_point {})
        {
          fail (tr ("Hamlib TX could not start its buffered audio timeline."));
          return;
        }
    }
  deadline_ms_ = clock_.elapsed () + stall_ms;
  if (prepared)
    {
      publish (true);
      if (!matches (generation) || state_ != State::Feeding) return;
    }
  Q_EMIT audioOutputActive ();
  if (!matches (generation) || state_ != State::Feeding) return;
  Q_EMIT status (tr ("Sending"));
  publish ();
  pump ();
}

void HamlibAudioOutput::progress (quint64 generation, qint64 accepted, qint64 pending)
{
  if (!matches (generation) || state_ == State::Closing) return;
  if (accepted < accepted_bytes_ || accepted > submitted_bytes_ || pending < 0)
    {
      fail (tr ("Invalid Hamlib TX progress counters."));
      return;
    }
  accepted_bytes_ = accepted;
  backend_pending_bytes_ = pending;
  publish ();
}

void HamlibAudioOutput::pump ()
{
  auto const passes = lead_ms_ && state_ == State::Feeding ? lead_ms_ / block_ms + 1 : 1;
  for (int pass = 0; pass < passes; ++pass)
    {
      auto const before = submitted_bytes_;
      auto const generation = generation_;
      QPointer<HamlibAudioOutput> guard {this};
      pumpBlock ();
      if (!guard) return;
      if (!matches (generation) || state_ != State::Feeding || submitted_bytes_ == before) break;
    }
}

void HamlibAudioOutput::pumpBlock ()
{
  auto const now = clock_.elapsed ();
  if (state_ == State::Tail)
    {
      if (now >= deadline_ms_) finish ();
      return;
    }
  if (isIdle () || state_ == State::Closing || state_ == State::Prepared) return;
  if (now >= deadline_ms_)
    {
      fail (tr ("Hamlib TX timed out while preparing, feeding, or draining audio."));
      return;
    }
  auto const nowNs = clock_.nsecsElapsed ();
  if (state_ != State::Feeding) return;
  auto const leadNow = NetworkAudioTxTiming::Clock::now ();
  if (lead_ms_)
    {
      auto const nextEnd = tx_epoch_ + NetworkAudioTxTiming::duration (
        submitted_bytes_ / 2 + block_frames, sample_rate);
      if (pending_.isEmpty () && nextEnd > leadNow + std::chrono::milliseconds {lead_ms_}) return;
    }
  else if (nowNs < next_block_ns_) return;
  auto const missed = lead_ms_
    ? leadNow >= NetworkAudioTxTiming::deadline (tx_epoch_, submitted_bytes_ / 2, sample_rate, lead_ms_)
    : nowNs - next_block_ns_ > 40000000;
  if (missed)
    {
      fail (lead_ms_ ? tr ("Estimated network TX audio delivery budget expired.")
                    : tr ("Hamlib TX audio missed its playback deadline."));
      return;
    }
  if (!source_ && !stop_requested_)
    {
      fail (tr ("Hamlib TX audio source disappeared."));
      return;
    }
  if (pending_.isEmpty () && !stop_requested_)
    {
      QByteArray input (block_bytes * int (channels_), Qt::Uninitialized);
      auto const generation = generation_;
      auto const count = source_->read (input.data (), input.size ());
      if (!matches (generation) || state_ != State::Feeding) return;
      if (count < 0 || count % (2 * channels_))
        {
          fail (tr ("Hamlib TX source returned invalid PCM."));
          return;
        }
      if (!count) stop_requested_ = true;
      else
        {
          auto const frames = int (count / (2 * channels_));
          served_frames_ += frames;
          pending_.resize (frames * 2);
          for (int frame = 0; frame < frames; ++frame)
            {
              qint16 left;
              std::memcpy (&left, input.constData () + frame * 2 * channels_, 2);
              auto value = double (left);
              auto const sample = qint16 (std::lround (value * gain_));
              std::memcpy (pending_.data () + frame * 2, &sample, 2);
            }
        }
    }
  if (!pending_.isEmpty ())
    {
      auto const written = session_->writeAudioTx (generation_, pending_);
      if (written < 0 || written > pending_.size () || written % 2)
        {
          fail (tr ("Hamlib TX rejected an audio block."));
          return;
        }
      if (written)
        {
          if (!submitted_bytes_)
            qInfo () << "First Hamlib TX PCM queued" << "session" << context_.session_id.value ()
                     << "generation" << context_.generation.value ()
                     << "utc_ms" << QDateTime::currentMSecsSinceEpoch () << "elapsed_ms" << now;
          submitted_bytes_ += written;
          pending_.remove (0, int (written));
          deadline_ms_ = now + stall_ms;
          next_block_ns_ += written * 1000000000 / (sample_rate * 2);
        }
    }
  if (pending_.isEmpty () && stop_requested_)
    {
      state_ = State::Draining;
      deadline_ms_ = now + NetworkAudioTxTiming::finish_timeout_ms - tailMs ();
      if (!session_->drainAudioTx (generation_))
        fail (tr ("Hamlib TX could not start its drain."));
    }
}

void HamlibAudioOutput::drained (quint64 generation)
{
  if (!matches (generation) || state_ != State::Draining) return;
  state_ = State::Tail;
  backend_pending_bytes_ = 0;
  deadline_ms_ = clock_.elapsed () + tailMs ();
  publish ();
}

void HamlibAudioOutput::finish (State terminal, bool preferUnkey)
{
  if (state_ == State::Closing)
    {
      if (terminal == State::Failed) close_terminal_ = terminal;
      if (preferUnkey) session_->requestAudioTxClose (generation_, true);
      return;
    }
  close_terminal_ = terminal;
  timer_->stop ();
  pending_.clear ();
  backend_pending_bytes_ = 0;
  source_.clear ();
  if (session_ && generation_)
    {
      state_ = State::Closing;
      session_->requestAudioTxClose (generation_, preferUnkey);
      publish ();
      return;
    }
  if (state_ != State::Stopped && state_ != State::Failed) completeClose ();
}

void HamlibAudioOutput::closed (quint64 generation)
{
  if (!matches (generation)) return;
  if (state_ != State::Closing)
    {
      close_terminal_ = State::Failed;
      close_failed_ = true;
      error_ = TxEvidence::TxBackendError::Io;
      close_error_ = tr ("Hamlib TX stream closed unexpectedly.");
      timer_->stop ();
      pending_.clear ();
      backend_pending_bytes_ = 0;
      source_.clear ();
    }
  else if (session_ && session_->audioTxCloseFailed (generation))
    {
      close_failed_ = true;
    }
  completeClose ();
}

void HamlibAudioOutput::completeClose ()
{
  generation_ = 0;
  state_ = close_terminal_;
  auto const operation = operation_;
  auto const context = context_;
  auto const backendError = error_;
  auto const message = close_error_;
  auto const failed = state_ == State::Failed;
  auto const closeFailed = close_failed_;
  close_failed_ = false;
  auto start = std::move (pending_start_);
  auto session = std::move (pending_session_);
  auto const changeSession = session_change_pending_;
  session_change_pending_ = false;
  QPointer<HamlibAudioOutput> alive {this};
  if (auto const id = std::exchange (preparation_id_, 0))
    {
      // A prepared stream has no playback context. An unqualified Idle would
      // complete a replacement Modulator that is waiting for this close.
      if (changeSession) setSession (std::move (session));
      auto const replacementOperation = operation_;
      if (failed) Q_EMIT networkTxPreparationFailed (id, message);
      if (!alive) return;
      Q_EMIT networkTxPreparationClosed (id);
      if (!alive || !start || operation_ != replacementOperation) return;
      if (closeFailed)
        {
          Q_EMIT error (TxEvidence::TxOutputError {start->context, TxEvidence::TxBackendError::Open,
            tr ("Hamlib TX could not start because preparation failed to close: %1").arg (message)});
          if (alive && operation_ == replacementOperation) Q_EMIT audioOutputIdle ();
          return;
        }
      restart (start->source, start->context, start->period_offset_ms);
      return;
    }
  publish ();
  if (!alive) return;
  if (failed)
    {
      Q_EMIT error (TxEvidence::TxOutputError {context, backendError, message});
      if (!alive || operation_ != operation) return;
      if (start && !closeFailed)
        {
          // Previous playback failed before close, but the stream itself closed cleanly.
          if (changeSession) setSession (std::move (session));
          restart (start->source, start->context, start->period_offset_ms);
          return;
        }
      // The replacement owns PTT and ignores faults from the previous playback.
      if (start && start->context != context)
        {
          Q_EMIT error (TxEvidence::TxOutputError {start->context, TxEvidence::TxBackendError::Open,
            tr ("Hamlib TX audio could not restart because the previous stream failed to close: %1").arg (message)});
          if (!alive || operation_ != operation) return;
        }
      Q_EMIT audioOutputIdle ();
      if (!alive || operation_ != operation) return;
      if (changeSession) setSession (std::move (session));
      return;
    }
  if (operation_ != operation) return;
  if (start)
    {
      // Idle is unqualified and would complete the replacement Modulator attempt.
      if (changeSession) setSession (std::move (session));
      restart (start->source, start->context, start->period_offset_ms);
      return;
    }
  Q_EMIT status (tr ("Idle"));
  if (!alive || operation_ != operation) return;
  Q_EMIT audioOutputIdle ();
  if (!alive || operation_ != operation) return;
  if (changeSession) setSession (std::move (session));
}

void HamlibAudioOutput::reset () {reset (false);}

void HamlibAudioOutput::abortTransmit () {reset (true);}

void HamlibAudioOutput::reset (bool preferUnkey)
{
  ++operation_;
  pending_start_.reset ();
  finish (state_ == State::Failed ? State::Failed : State::Stopped, preferUnkey);
}

void HamlibAudioOutput::stop ()
{
  pending_start_.reset ();
  if (preparation_id_) finish ();
  else if (state_ == State::Preparing || state_ == State::Feeding) stop_requested_ = true;
}

void HamlibAudioOutput::suspend () {reset ();}
void HamlibAudioOutput::resume () {}

void HamlibAudioOutput::fail (QString const& message)
{
  if (close_error_.isEmpty ())
    {
      close_error_ = message;
      error_ = state_ == State::Preparing ? TxEvidence::TxBackendError::Open
        : TxEvidence::TxBackendError::Io;
    }
  else if (close_error_ != message) close_error_ += QLatin1Char ('\n') + message;
  finish (State::Failed);
}

void HamlibAudioOutput::setAttenuation (qreal attenuation)
{
  gain_ = std::pow (10., -qBound (0., double (attenuation), 999.) / 20.);
}
void HamlibAudioOutput::resetAttenuation () {gain_ = 1.;}

int HamlibAudioOutput::tailMs () const
{
  // A host drain can precede playback by the deliberate lead plus receiver
  // latency. The buffered-mode allowance remains a hardware calibration assumption.
  return lead_ms_ ? lead_ms_ + 200 : remote_tail_ms;
}

int HamlibAudioOutput::bufferSize () const
{
  return ((lead_ms_ ? lead_ms_ + block_ms : queue_ms) + backend_buffer_ms + block_ms + tailMs ())
    * sample_rate / 1000 * 2 * channels_;
}

int HamlibAudioOutput::unplayedBufferBytes () const
{
  if (preparation_id_ || isIdle () || state_ == State::Closing) return 0;
  auto const tail = state_ == State::Tail
    ? std::clamp<qint64> (deadline_ms_ - clock_.elapsed (), 0, tailMs ())
    : tailMs ();
  auto const pending = qMax (backend_pending_bytes_, submitted_bytes_ - accepted_bytes_);
  auto const ring = state_ == State::Tail ? 0 : backend_buffer_ms * sample_rate / 1000 * 2;
  return int (qMin<qint64> (bufferSize (),
    (pending_.size () + pending + ring + tail * sample_rate / 1000 * 2) * channels_));
}

void HamlibAudioOutput::publish (bool startEvent) const
{
  if (preparation_id_) return;
  TxEvidence::TxRawPlayoutSnapshot snapshot;
  snapshot.context = context_;
  snapshot.tier = state_ == State::Failed ? TxEvidence::TxPlayoutTier::Unavailable
    : TxEvidence::TxPlayoutTier::DeadReckoning;
  snapshot.backend_start_sequence = attempt_;
  snapshot.start_event = startEvent;
  snapshot.available = state_ != State::Failed;
  snapshot.state = state_ == State::Failed ? TxEvidence::TxBackendState::Unavailable
    : state_ == State::Stopped ? TxEvidence::TxBackendState::Idle
    : TxEvidence::TxBackendState::Active;
  snapshot.error = state_ == State::Failed ? error_
    : TxEvidence::TxBackendError::None;
  snapshot.capacity_bytes = bufferSize ();
  snapshot.buffered_bytes = unplayedBufferBytes ();
  snapshot.available_bytes = snapshot.capacity_bytes - snapshot.buffered_bytes;
  snapshot.elapsed_usecs = clock_.isValid () ? clock_.nsecsElapsed () / 1000 : 0;
  snapshot.successfully_written_frames = accepted_bytes_ / 2;
  snapshot.source_served_frames = served_frames_;
  snapshot.channel_count = channels_;
  snapshot.bytes_per_frame = 2 * channels_;
  snapshot.sample_rate_hz = sample_rate;
  snapshot.report_interval_ms = block_ms;
  snapshot.diagnostic = state_ == State::Failed
    ? tr ("Hamlib TX failed; accepted samples do not establish radio playback.")
    : tr ("Host acceptance with %1 ms lead and provisional %2 ms remote tail; no radio playback clock or measured RF completion.")
        .arg (lead_ms_).arg (tailMs ());
  Q_EMIT rawTxPlayoutSnapshot (snapshot);
}
