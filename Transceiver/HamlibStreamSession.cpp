#include "Transceiver/HamlibStreamSession.hpp"
#include "Transceiver/HamlibRigLock.hpp"
#include "Audio/NetworkAudioTxTiming.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <limits>
#include <utility>

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QStringList>

#include <hamlib/rig.h>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include "moc_HamlibStreamSession.cpp"

namespace
{
  bool contains (int32_t const * values, int count, int value)
  {
    for (int i = 0; i < count && values[i]; ++i)
      {
        if (values[i] == value)
          {
            return true;
          }
      }
    return false;
  }

  QString joinValues (int32_t const * values, int count)
  {
    QStringList result;
    for (int i = 0; i < count && values[i]; ++i)
      {
        result.append (QString::number (values[i]));
      }
    return result.join (',');
  }

  QString dropCauses (quint8 flags)
  {
    QStringList causes;
    if (flags & RIG_STREAM_DROP_GAP) causes.append (QStringLiteral ("network/radio gap"));
    if (flags & RIG_STREAM_DROP_OVERRUN) causes.append (QStringLiteral ("local overrun"));
    if (flags & RIG_STREAM_DROP_LINK) causes.append (QStringLiteral ("rigctld link loss"));
    if (flags & RIG_STREAM_DROP_UNSIZED) causes.append (QStringLiteral ("unknown-size loss"));
    return causes.isEmpty () ? QStringLiteral ("unspecified loss") : causes.join (QStringLiteral (", "));
  }

  bool boundedNetworkPosition (RIG const * rig, quint64 omittedFrames, int sampleRate)
  {
    // Netrigctl clamps timestamp holes to ten seconds before updating its
    // producer index; the public read metadata has no inexact-position flag.
    return rig->caps->rig_model == RIG_MODEL_NETRIGCTL
      && omittedFrames >= quint64 {10} * sampleRate;
  }

  class HamlibAudioTxBackend final : public HamlibStreamSession::AudioTxBackend
  {
  public:
    QString configureLead (RIG * rig, int leadMs) override
    {
      HamlibRigLock lock {rig};
      auto const token = rig_token_lookup (rig, "net_tx_lead_ms");
      if (token == RIG_CONF_END)
        return leadMs ? QObject::tr ("The active Hamlib backend does not support TX audio lead.") : QString {};
      auto const value = QByteArray::number (leadMs);
      auto const rc = rig_set_conf (rig, token, value.constData ());
      return rc == RIG_OK ? QString {} : QObject::tr ("Hamlib could not configure TX audio lead: %1")
        .arg (QString::fromLocal8Bit (rigerror (rc)));
    }

    QString open (RIG * rig, int sampleRate, int channels, int bufferDurationMs,
                  int& conversions, QString& summary) override
    {
      rig_ = rig;
      end_pending_ = false;
      HamlibRigLock lock {rig_};
      auto const count = rig_stream_caps_count (rig_);
      bool supported {false};
      for (int i = 0; i < count; ++i)
        {
          auto const * caps = rig_stream_caps_at (rig_, i);
          if (caps && caps->type == RIG_STREAM_TYPE_AUDIO_TX
              && (caps->formats & RIG_STREAM_FORMAT_PCM_S16)
              && contains (caps->sample_rates, HAMLIB_MAX_STREAM_RATES, sampleRate)
              && contains (caps->channels, HAMLIB_MAX_STREAM_CHANNEL_COUNTS, channels))
            {
              supported = true;
              break;
            }
        }
      if (!supported)
        return QObject::tr ("The active Hamlib rig does not advertise %1 Hz, %2-channel signed 16-bit TX audio.")
          .arg (sampleRate).arg (channels);
      using Config = std::unique_ptr<rig_stream_config, decltype (&rig_stream_config_free)>;
      Config config {rig_stream_config_alloc (), &rig_stream_config_free};
      if (!config) return QObject::tr ("Hamlib could not allocate a TX stream configuration.");
      config->type = RIG_STREAM_TYPE_AUDIO_TX;
      config->format = RIG_STREAM_FORMAT_PCM_S16;
      config->sample_rate = sampleRate;
      config->channels = channels;
      config->require_native = 0;
      config->buffer_duration_ms = static_cast<uint32_t> (bufferDurationMs);
      auto const rc = rig_stream_open (rig_, config.get (), &stream_);
      if (rc != RIG_OK)
        return QObject::tr ("Hamlib could not open the TX audio stream: %1")
          .arg (QString::fromLocal8Bit (rigerror (rc)));
      conversions = rig_stream_get_conversions (stream_);
      summary = QObject::tr ("Hamlib AUDIO_TX: PCM_S16 %1 Hz, %2 channel(s), %3 ms ring.")
        .arg (sampleRate).arg (channels).arg (bufferDurationMs);
      return {};
    }

    QString write (QByteArray const& pcm, int offset, int timeoutMs,
                   qint64& written) override
    {
      size_t accepted {0};
      auto const rc = rig_stream_write (rig_, stream_, pcm.constData () + offset,
        static_cast<size_t> (pcm.size () - offset), &accepted, timeoutMs, nullptr);
      written = static_cast<qint64> (accepted);
      if (accepted && rig_->caps->rig_model == RIG_MODEL_NETRIGCTL) end_pending_ = true;
      if (rc == RIG_OK || rc == -RIG_ETIMEOUT) return {};
      return QObject::tr ("Hamlib TX audio write failed: %1")
        .arg (QString::fromLocal8Bit (rigerror (rc)));
    }

    QString drain (int timeoutMs, bool& drained) override
    {
      // The TCP drain is passive and may overtake UDP audio. End the
      // burst once on the data path, after all partial writes complete.
      if (end_pending_)
        {
          rig_stream_write_info end {};
          end.flags = RIG_STREAM_TIME_FLAG_EOB;
          char const empty {};
          size_t accepted {0};
          auto const result = rig_stream_write (rig_, stream_, &empty, 0, &accepted, timeoutMs, &end);
          if (result != RIG_OK)
            return QObject::tr ("Hamlib could not end the TX audio burst: %1")
              .arg (QString::fromLocal8Bit (rigerror (result)));
          end_pending_ = false;
        }
      auto const rc = rig_stream_drain (rig_, stream_, timeoutMs);
      drained = rc == RIG_OK;
      if (drained || rc == -RIG_ETIMEOUT) return {};
      return QObject::tr ("Hamlib TX audio drain failed: %1")
        .arg (QString::fromLocal8Bit (rigerror (rc)));
    }

    QString close () override
    {
      if (!stream_) return {};
      HamlibRigLock lock {rig_};
      auto * stream = stream_;
      stream_ = nullptr;
      auto const rc = rig_stream_close (rig_, stream);
      if (rc == RIG_OK) return {};
      return QObject::tr ("Hamlib could not close the TX audio stream: %1")
        .arg (QString::fromLocal8Bit (rigerror (rc)));
    }

  private:
    RIG * rig_ {nullptr};
    rig_stream_t * stream_ {nullptr};
    bool end_pending_ {false};
  };
}

#ifdef Q_OS_WIN
struct HamlibStreamSession::AudioTxWaitState
{
  AudioTxWaitState ()
  {
    // Older Windows versions support waitable timers without high resolution.
    timer = CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                    TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!timer && GetLastError () == ERROR_INVALID_PARAMETER)
      timer = CreateWaitableTimerExW (nullptr, nullptr, 0,
                                      TIMER_MODIFY_STATE | SYNCHRONIZE);
    cancelled = CreateEventW (nullptr, TRUE, FALSE, nullptr);
    reset ();
  }

  ~AudioTxWaitState ()
  {
    if (timer) CloseHandle (timer);
    if (cancelled) CloseHandle (cancelled);
  }

  void reset ()
  {
    enabled = timer && cancelled && ResetEvent (cancelled);
  }

  void cancel ()
  {
    if (cancelled) SetEvent (cancelled);
  }

  HANDLE timer {nullptr};
  HANDLE cancelled {nullptr};
  bool enabled {false};
};
#endif

HamlibStreamSession::HamlibStreamSession (QObject * parent)
  : QObject {parent}
  , audio_tx_backend_ {new HamlibAudioTxBackend}
#ifdef Q_OS_WIN
  , audio_tx_wait_ {new AudioTxWaitState}
#endif
{
  qRegisterMetaType<AudioInputBlockTiming> ();
  qRegisterMetaType<FailureKind> ("FailureKind");
  qRegisterMetaType<FailureKind> ("HamlibStreamSession::FailureKind");
}

HamlibStreamSession::HamlibStreamSession (std::unique_ptr<AudioTxBackend> backend,
                                          QObject * parent)
  : QObject {parent}
  , audio_tx_backend_ {std::move (backend)}
  , injected_audio_tx_backend_ {true}
#ifdef Q_OS_WIN
  , audio_tx_wait_ {new AudioTxWaitState}
#endif
{
  qRegisterMetaType<AudioInputBlockTiming> ();
  qRegisterMetaType<FailureKind> ("FailureKind");
  qRegisterMetaType<FailureKind> ("HamlibStreamSession::FailureKind");
}

HamlibStreamSession::~HamlibStreamSession ()
{
  detach ();
}

void HamlibStreamSession::invalidate ()
{
  {
    std::lock_guard<std::mutex> handoff {audio_rx_handoff_mutex_};
    invalid_ = true;
    stop_audio_rx_ = true;
    audio_rx_delivery_requested_ = false;
    active_audio_rx_generation_ = 0;
  }
  audio_rx_handoff_available_.notify_all ();
  resetRxWatchdog ();
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    stop_audio_tx_ = true;
    audio_tx_ready_ = false;
    audio_tx_queue_.clear ();
    audio_tx_pending_bytes_ = 0;
#ifdef Q_OS_WIN
    audio_tx_wait_->cancel ();
#endif
  }
  audio_tx_condition_.notify_all ();
}

void HamlibStreamSession::reportAudioRxOpenFailure (OpenResult const& result)
{
  if (result.error.isEmpty () || !isValid ()) return;
  Q_EMIT recoveryFailure (result.kind, QStringLiteral ("open"), result.result,
                          result.generation, 0, result.error);
  Q_EMIT audioRxError (result.generation, result.error);
}

quint64 HamlibStreamSession::requestAudioRx (int sampleRate, int channels,
                                             int bufferDurationMs,
                                             int fallbackSampleRate)
{
  OpenResult result;
  quint64 generation {0};
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    if (!isValid ()) return 0;
    audio_rx_requested_ = true;
    requested_audio_rx_generation_ = ++next_audio_rx_generation_;
    generation = requested_audio_rx_generation_;
    {
      std::lock_guard<std::mutex> handoff {audio_rx_handoff_mutex_};
      audio_rx_handoff_generation_ = generation;
      audio_rx_pending_blocks_ = 0;
    }
    audio_rx_handoff_available_.notify_all ();
    audio_rx_sample_rate_ = sampleRate;
    audio_rx_fallback_sample_rate_ = fallbackSampleRate;
    audio_rx_channels_ = channels;
    audio_rx_buffer_duration_ms_ = bufferDurationMs;
    resetRxWatchdog ();
    audio_rx_delivery_requested_ = isValid ();
    if (rig_ && !audio_rx_stream_)
      {
        result = openAudioRxLocked ();
      }
    else if (audio_rx_stream_)
      {
        active_audio_rx_generation_ = requested_audio_rx_generation_.load ();
      }
  }

  reportAudioRxOpenFailure (result);
  return isValid () ? generation : 0;
}

void HamlibStreamSession::suspendAudioRx ()
{
  {
    std::lock_guard<std::mutex> handoff {audio_rx_handoff_mutex_};
    audio_rx_delivery_requested_ = false;
    audio_rx_suspend_epoch_.fetch_add (1);
  }
  audio_rx_handoff_available_.notify_all ();
  resetRxWatchdog ();
}

void HamlibStreamSession::acknowledgeAudioRxPcm (quint64 generation)
{
  {
    std::lock_guard<std::mutex> lock {audio_rx_handoff_mutex_};
    if (generation != audio_rx_handoff_generation_ || !audio_rx_pending_blocks_) return;
    --audio_rx_pending_blocks_;
  }
  audio_rx_handoff_available_.notify_one ();
}

void HamlibStreamSession::stopAudioRx ()
{
  QString error;
  bool closed {false};
  quint64 generation {0};
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    audio_rx_requested_ = false;
    closed = closeAudioRxLocked (&error, &generation);
  }
  if (!error.isEmpty ()) Q_EMIT audioRxError (generation, error);
  if (closed) Q_EMIT audioRxClosed (generation);
}

void HamlibStreamSession::stopFailedAudioRx (quint64 generation, quint64 lifetime)
{
  bool closed;
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    if (!acceptsRecoveryFailure (generation, lifetime)) return;
    closed = closeAudioRxLocked (nullptr, &generation);
  }
  if (closed) Q_EMIT audioRxClosed (generation);
}

void HamlibStreamSession::attach (RIG * rig)
{
  OpenResult result;
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    if (!isValid ()) return;
    if (rig_ == rig)
      {
        return;
      }
    closeAudioTxLocked ();
    closeAudioRxLocked ();
    if (!isValid ()) return;
    rig_ = rig;
    if (rig_ && audio_rx_requested_)
      {
        result = openAudioRxLocked ();
      }
  }

  reportAudioRxOpenFailure (result);
}

void HamlibStreamSession::detach ()
{
  QString error;
  bool closed {false};
  quint64 generation {0};
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    closeAudioTxLocked ();
    closed = closeAudioRxLocked (&error, &generation);
    rig_ = nullptr;
  }
  if (!error.isEmpty ()) Q_EMIT audioRxError (generation, error);
  if (closed) Q_EMIT audioRxClosed (generation);
}

quint64 HamlibStreamSession::requestAudioTx (int sampleRate, int channels,
                                             int bufferDurationMs, int leadMs)
{
  std::lock_guard<std::mutex> lifecycle {lifecycle_mutex_};
  if (!isValid ()) return 0;
  closeAudioTxLocked ();
  if (!isValid ()) return 0;
  quint64 generation;
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    generation = active_audio_tx_generation_ = ++next_audio_tx_generation_;
    audio_tx_close_result_ = {generation, false, {}};
    stop_audio_tx_ = false;
#ifdef Q_OS_WIN
    audio_tx_wait_->reset ();
#endif
    audio_tx_epoch_ = {};
    audio_tx_drain_requested_ = false;
    audio_tx_close_prefers_unkey_ = false;
    auto const validFormat = sampleRate >= 8000 && sampleRate <= 192000
      && !(sampleRate % 50) && channels >= 1 && channels <= 2;
    audio_tx_frame_bytes_ = validFormat ? channels * static_cast<int> (sizeof (qint16)) : 0;
    audio_tx_block_bytes_ = validFormat ? (sampleRate / 50) * audio_tx_frame_bytes_ : 0;
    audio_tx_capacity_bytes_ = (NetworkAudioTxTiming::validLead (leadMs) && leadMs
      ? leadMs / 20 + 1 : 5) * qint64 {audio_tx_block_bytes_};
  }
  audio_tx_thread_ = std::thread {&HamlibStreamSession::feedAudioTx, this,
    generation, sampleRate, channels, std::max (20, std::min (100, bufferDurationMs)), leadMs};
  return isValid () ? generation : 0;
}

std::chrono::steady_clock::time_point HamlibStreamSession::beginAudioTx (quint64 generation)
{
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  if (!isValid () || generation != active_audio_tx_generation_ || !audio_tx_ready_
      || stop_audio_tx_ || !audio_tx_queue_.empty ()) return {};
  if (audio_tx_epoch_ == std::chrono::steady_clock::time_point {})
    audio_tx_epoch_ = audioTxNow ();
  audio_tx_condition_.notify_one ();
  return audio_tx_epoch_;
}

qint64 HamlibStreamSession::writeAudioTx (quint64 generation,
                                          QByteArray const& pcm)
{
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  if (!isValid () || !generation || generation != active_audio_tx_generation_
      || stop_audio_tx_ || !audio_tx_ready_ || audio_tx_drain_requested_)
    return -1;
  if (pcm.size () > audio_tx_block_bytes_
      || pcm.size () % audio_tx_frame_bytes_) return -1;
  if (audio_tx_pending_bytes_ + pcm.size () > audio_tx_capacity_bytes_) return 0;
  if (pcm.isEmpty ()) return 0;
  audio_tx_queue_.push_back (pcm);
  audio_tx_pending_bytes_ += pcm.size ();
  audio_tx_condition_.notify_one ();
  return pcm.size ();
}

bool HamlibStreamSession::drainAudioTx (quint64 generation)
{
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  if (!isValid () || !generation || generation != active_audio_tx_generation_
      || stop_audio_tx_ || !audio_tx_ready_) return false;
  audio_tx_drain_requested_ = true;
  audio_tx_condition_.notify_one ();
  return true;
}

qint64 HamlibStreamSession::pendingAudioTxBytes (quint64 generation) const
{
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  return generation == active_audio_tx_generation_ ? audio_tx_pending_bytes_ : 0;
}

QString HamlibStreamSession::closeAudioTx (quint64 generation)
{
  std::lock_guard<std::mutex> lifecycle {lifecycle_mutex_};
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    if (generation && generation != active_audio_tx_generation_)
      return audio_tx_close_result_.generation == generation
        && audio_tx_close_result_.completed ? audio_tx_close_result_.error : QString {};
    generation = active_audio_tx_generation_;
  }
  closeAudioTxLocked ();
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  return generation && audio_tx_close_result_.generation == generation
    && audio_tx_close_result_.completed ? audio_tx_close_result_.error : QString {};
}

bool HamlibStreamSession::audioTxCloseFailed (quint64 generation) const
{
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  return generation && audio_tx_close_result_.generation == generation
    && audio_tx_close_result_.completed && !audio_tx_close_result_.error.isEmpty ();
}

void HamlibStreamSession::requestAudioTxClose (quint64 generation, bool preferUnkey)
{
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    if (!generation || generation != active_audio_tx_generation_) return;
    stop_audio_tx_ = true;
    audio_tx_close_prefers_unkey_ |= preferUnkey;
#ifdef Q_OS_WIN
    audio_tx_wait_->cancel ();
#endif
    audio_tx_ready_ = false;
    audio_tx_queue_.clear ();
    audio_tx_pending_bytes_ = 0;
  }
  audio_tx_condition_.notify_all ();
}

void HamlibStreamSession::closeAudioTxLocked ()
{
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    stop_audio_tx_ = true;
    audio_tx_close_prefers_unkey_ = false;
#ifdef Q_OS_WIN
    audio_tx_wait_->cancel ();
#endif
    audio_tx_ready_ = false;
    audio_tx_queue_.clear ();
    audio_tx_pending_bytes_ = 0;
  }
  audio_tx_condition_.notify_all ();
  if (audio_tx_thread_.joinable ()) audio_tx_thread_.join ();
  std::lock_guard<std::mutex> lock {audio_tx_mutex_};
  active_audio_tx_generation_ = 0;
}

HamlibStreamSession::AudioTxClock::Clock::time_point HamlibStreamSession::audioTxNow () const
{
  return audio_tx_clock_ ? audio_tx_clock_->now () : std::chrono::steady_clock::now ();
}

void HamlibStreamSession::waitAudioTxUntil (
  std::unique_lock<std::mutex>& lock, std::chrono::steady_clock::time_point deadline)
{
  if (audio_tx_clock_)
    {
      if (!stop_audio_tx_ && isValid ()) audio_tx_clock_->waitUntil (deadline);
      return;
    }
  while (!stop_audio_tx_ && isValid () && audioTxNow () < deadline)
    {
#ifdef Q_OS_WIN
      if (audio_tx_wait_->enabled)
        {
          using TimerTicks = std::chrono::duration<qint64, std::ratio<1, 10000000>>;
          auto const remaining = deadline - audioTxNow ();
          if (remaining <= std::chrono::steady_clock::duration::zero ()) return;
          LARGE_INTEGER due;
          due.QuadPart = -std::chrono::ceil<TimerTicks> (remaining).count ();
          if (SetWaitableTimer (audio_tx_wait_->timer, &due, 0, nullptr, nullptr, FALSE))
            {
              HANDLE const handles[] {audio_tx_wait_->cancelled, audio_tx_wait_->timer};
              lock.unlock ();
              // The watchdog also bounds cancellation if signaling the event fails.
              auto const result = WaitForMultipleObjects (2, handles, FALSE, 20);
              lock.lock ();
              if (result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1
                  || result == WAIT_TIMEOUT) continue;
            }
          audio_tx_wait_->enabled = false;
        }
#endif
      audio_tx_condition_.wait_until (lock, deadline, [&] {return stop_audio_tx_ || !isValid ();});
    }
}

QString HamlibStreamSession::openAudioTxLocked (int sampleRate, int channels,
                                                int bufferDurationMs, int leadMs,
                                                int& conversions,
                                                QString& capabilitySummary)
{
  if (sampleRate < 8000 || sampleRate > 192000 || sampleRate % 50
      || channels < 1 || channels > 2)
    return tr ("Unsupported Hamlib TX PCM format.");
  if ((!rig_ && !injected_audio_tx_backend_) || !audio_tx_backend_)
    return tr ("Hamlib network TX audio requires an active rig session.");
  if (!NetworkAudioTxTiming::validLead (leadMs))
    return tr ("Hamlib TX audio lead must be 0, 100 or 200 ms.");
  auto const configurationError = audio_tx_backend_->configureLead (rig_, leadMs);
  if (!configurationError.isEmpty ()) return configurationError;
  return audio_tx_backend_->open (rig_, sampleRate, channels, bufferDurationMs,
                                  conversions, capabilitySummary);
}

void HamlibStreamSession::feedAudioTx (quint64 generation, int sampleRate,
                                       int channels, int bufferDurationMs, int leadMs)
{
  using Clock = std::chrono::steady_clock;
  using Milliseconds = std::chrono::milliseconds;
  int conversions {0};
  QString summary;
  auto failure = isValid ()
    ? openAudioTxLocked (sampleRate, channels, bufferDurationMs, leadMs, conversions, summary)
    : QString {};
  auto stopped = [&] {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    return stop_audio_tx_ || !isValid ();
  };
  if (failure.isEmpty () && !stopped ())
    {
      {
        std::lock_guard<std::mutex> lock {audio_tx_mutex_};
        audio_tx_ready_ = true;
      }
      Q_EMIT audioTxOpened (generation, sampleRate, channels, conversions, summary);
    }
  qint64 accepted {0};
  qint64 scheduledFrames {0};
  bool feedingStarted {false};
  bool drained {false};
  while (failure.isEmpty () && !stopped ())
    {
      QByteArray block;
      bool drain {false};
      {
        std::unique_lock<std::mutex> lock {audio_tx_mutex_};
        auto const ready = [&] {
          return stop_audio_tx_ || !isValid () || !audio_tx_queue_.empty () || audio_tx_drain_requested_;
        };
        while (!ready ())
          {
            if (leadMs && audio_tx_epoch_ != Clock::time_point {})
              {
                auto const deadline = NetworkAudioTxTiming::deadline (
                  audio_tx_epoch_, scheduledFrames, sampleRate, leadMs);
                auto const readyBeforeDeadline = audio_tx_clock_
                  ? audio_tx_clock_->waitForConditionUntil (
                      audio_tx_condition_, lock, deadline, ready)
                  : audio_tx_condition_.wait_until (lock, deadline, ready);
                if (!readyBeforeDeadline)
                  {
                    failure = tr ("Estimated network TX audio delivery budget expired while waiting for source audio.");
                    break;
                  }
              }
            else audio_tx_condition_.wait (lock);
          }
        if (!failure.isEmpty ()) break;
        if (stop_audio_tx_ || !isValid ()) break;
        if (!audio_tx_queue_.empty ())
          {
            block = std::move (audio_tx_queue_.front ());
            audio_tx_queue_.pop_front ();
          }
        else drain = audio_tx_drain_requested_;
      }
      if (drain)
        {
          auto deadline = audioTxNow () + Milliseconds {NetworkAudioTxTiming::finish_timeout_ms};
          bool firstAttempt {true};
          while (!stopped () && !drained && failure.isEmpty ())
            {
              {
                HamlibRigLock const lock {rig_};
                if (stopped ()) break;
                auto const now = audioTxNow ();
                if (firstAttempt)
                  {
                    deadline = std::min (deadline, now + Milliseconds {2000});
                    firstAttempt = false;
                  }
                auto const remaining = std::chrono::ceil<Milliseconds> (deadline - now).count ();
                if (remaining > 0)
                  failure = audio_tx_backend_->drain (static_cast<int> (std::min<qint64> (20, remaining)), drained);
              }
              if (!drained && failure.isEmpty () && audioTxNow () >= deadline)
                failure = tr ("Hamlib TX audio drain timed out.");
              if (!drained && failure.isEmpty ())
                {
                  std::unique_lock<std::mutex> lock {audio_tx_mutex_};
                  waitAudioTxUntil (lock, audioTxNow () + Milliseconds {2});
                }
            }
          break;
        }
      Clock::time_point nextBlock;
      {
        std::unique_lock<std::mutex> lock {audio_tx_mutex_};
        if (!feedingStarted)
          {
            if (!leadMs || audio_tx_epoch_ == Clock::time_point {})
              audio_tx_epoch_ = audioTxNow ();
            feedingStarted = true;
          }
        // Bounded catch-up preserves the PCM timeline after a late wakeup.
        nextBlock = audio_tx_epoch_ + std::chrono::seconds {scheduledFrames / sampleRate}
          + std::chrono::nanoseconds {1000000000LL * (scheduledFrames % sampleRate) / sampleRate};
        if (!leadMs) waitAudioTxUntil (lock, nextBlock);
        if (stop_audio_tx_ || !isValid ()) break;
      }
      auto const deadline = leadMs
        ? NetworkAudioTxTiming::deadline (audio_tx_epoch_, scheduledFrames, sampleRate, leadMs)
        : nextBlock + Milliseconds {40};
      if (audioTxNow () >= deadline)
        {
          failure = leadMs ? tr ("Estimated network TX audio delivery budget expired before a PCM write.")
                           : tr ("Hamlib TX audio missed its PCM pacing deadline.");
          break;
        }
      scheduledFrames += block.size () / (channels * static_cast<int> (sizeof (qint16)));
      int offset {0};
      while (offset < block.size () && failure.isEmpty () && !stopped ())
        {
          auto const remaining = std::chrono::duration_cast<Milliseconds> (
            deadline - audioTxNow ()).count ();
          if (remaining <= 0)
            {
              failure = tr ("Hamlib TX audio write stalled under backpressure.");
              break;
            }
          qint64 written {0};
          failure = audio_tx_backend_->write (block, offset,
            static_cast<int> (std::min<qint64> (20, remaining)), written);
          if (written < 0 || written > block.size () - offset
              || written % (channels * sizeof (qint16)))
            {
              failure = tr ("Hamlib TX audio returned an invalid PCM write count.");
              break;
            }
          if (written)
            {
              offset += static_cast<int> (written);
              accepted += written;
              qint64 pending;
              {
                std::lock_guard<std::mutex> lock {audio_tx_mutex_};
                if (stop_audio_tx_) break;
                audio_tx_pending_bytes_ -= written;
                pending = audio_tx_pending_bytes_;
              }
              Q_EMIT audioTxProgress (generation, accepted, pending);
            }
          // A complete final write has no following block to detect a delayed
          // completion; accepted bytes still do not establish radio arrival.
          if (leadMs && failure.isEmpty () && audioTxNow () >= deadline)
            failure = tr ("Estimated network TX audio delivery budget expired after a PCM write.");
          if (offset < block.size () && failure.isEmpty ())
            {
              if (audioTxNow () >= deadline)
                failure = tr ("Hamlib TX audio write stalled under backpressure.");
              else if (!written)
                {
                  std::unique_lock<std::mutex> lock {audio_tx_mutex_};
                  waitAudioTxUntil (lock, audioTxNow () + Milliseconds {2});
                }
            }
        }
    }

  if (drained && failure.isEmpty () && !stopped ())
    {
      {
        std::lock_guard<std::mutex> lock {audio_tx_mutex_};
        audio_tx_ready_ = false;
      }
      Q_EMIT audioTxDrained (generation);
      std::unique_lock<std::mutex> lock {audio_tx_mutex_};
      audio_tx_condition_.wait (lock, [&] {return stop_audio_tx_ || !isValid ();});
    }
  bool aborted;
  {
    std::unique_lock<std::mutex> lock {audio_tx_mutex_};
    aborted = stop_audio_tx_ || !isValid ();
    audio_tx_ready_ = false;
    audio_tx_queue_.clear ();
    audio_tx_pending_bytes_ = 0;
    stop_audio_tx_ = true;
    // Halt schedules PTT-off separately. Give it the control connection
    // before closing the stream, with a bound if the rig cannot unkey.
    auto const mayClose = [&] {
      return !audio_tx_close_prefers_unkey_ || !isValid () || !isTransmitting ();
    };
    if (!mayClose ())
      {
        auto const deadline = audioTxNow () + Milliseconds {500};
        if (audio_tx_clock_)
          audio_tx_clock_->waitForConditionUntil (audio_tx_condition_, lock, deadline, mayClose);
        else
          audio_tx_condition_.wait_until (lock, deadline, mayClose);
      }
  }
  auto const closeError = audio_tx_backend_ ? audio_tx_backend_->close () : QString {};
  {
    std::lock_guard<std::mutex> lock {audio_tx_mutex_};
    audio_tx_close_result_ = {generation, true, closeError};
  }
  if (!closeError.isEmpty ()) Q_EMIT audioTxError (generation, closeError);
  else if (!failure.isEmpty () && !aborted) Q_EMIT audioTxError (generation, failure);
  Q_EMIT audioTxClosed (generation);
}

HamlibStreamSession::OpenResult HamlibStreamSession::openAudioRxLocked ()
{
  OpenResult result;
  result.generation = requested_audio_rx_generation_;
  if (!isValid () || !rig_ || audio_rx_stream_)
    {
      return result;
    }

  HamlibRigLock const rig_lock {rig_};
  struct rig_stream_caps const * selected {nullptr};
  auto const count = rig_stream_caps_count (rig_);
  if (count < 0)
    {
      result.error = backendFailureMessage (count, tr ("enumerating RX stream capabilities"));
      result.result = count;
      result.kind = backendFailureKind (count);
      return result;
    }
  int selectedRate {0};
  for (bool nativeOnly : {true, false})
    {
      if (nativeOnly && !audio_rx_fallback_sample_rate_) continue;
      for (int rate : {audio_rx_sample_rate_, audio_rx_fallback_sample_rate_})
        {
          if (!rate) continue;
          for (int i = 0; i < count; ++i)
            {
              auto const * capability = rig_stream_caps_at (rig_, i);
              if (capability && RIG_STREAM_TYPE_AUDIO_RX == capability->type
                  && (capability->formats & RIG_STREAM_FORMAT_PCM_S16)
                  && contains (capability->sample_rates, HAMLIB_MAX_STREAM_RATES, rate)
                  && contains (capability->native_channels,
                               HAMLIB_MAX_STREAM_CHANNEL_COUNTS, audio_rx_channels_)
                  && (!nativeOnly || contains (capability->native_sample_rates,
                                               HAMLIB_MAX_STREAM_RATES, rate)))
                {
                  selected = capability;
                  selectedRate = rate;
                  break;
                }
            }
          if (selected) break;
        }
      if (selected) break;
    }

  if (!selected)
    {
      auto const requestedRates = audio_rx_fallback_sample_rate_
        ? tr ("%1 or %2").arg (audio_rx_sample_rate_).arg (audio_rx_fallback_sample_rate_)
        : QString::number (audio_rx_sample_rate_);
      result.error = tr ("The active Hamlib rig does not advertise %1 Hz signed 16-bit RX audio with %2 native channel(s).")
        .arg (requestedRates).arg (audio_rx_channels_);
      return result;
    }

  result.capability_summary = tr ("Hamlib AUDIO_RX capabilities: formats=0x%1, rates=%2 Hz, channels=%3; selected PCM_S16 %4 Hz, %5 channel(s).")
    .arg (QString::number (selected->formats, 16),
          joinValues (selected->sample_rates, HAMLIB_MAX_STREAM_RATES),
          joinValues (selected->channels, HAMLIB_MAX_STREAM_CHANNEL_COUNTS))
    .arg (selectedRate).arg (audio_rx_channels_);

  using ConfigPointer = std::unique_ptr<rig_stream_config,
                                        decltype (&rig_stream_config_free)>;
  ConfigPointer config {rig_stream_config_alloc (), &rig_stream_config_free};
  if (!config)
    {
      result.error = tr ("Hamlib could not allocate an RX stream configuration.");
      return result;
    }
  config->type = RIG_STREAM_TYPE_AUDIO_RX;
  config->format = RIG_STREAM_FORMAT_PCM_S16;
  config->sample_rate = selectedRate;
  config->channels = audio_rx_channels_;
  // Receiver selection belongs to the backend; stereo may contain independent receivers.
  config->require_native = RIG_STREAM_CONV_CHANNELS;
  config->buffer_duration_ms = static_cast<uint32_t> (
    std::max (100, audio_rx_buffer_duration_ms_));

  rig_stream_t * stream {nullptr};
  auto const rc = rig_stream_open (rig_, config.get (), &stream);
  if (RIG_OK != rc)
    {
      result.error = backendFailureMessage (rc, tr ("opening the RX audio stream"));
      result.result = rc;
      result.kind = backendFailureKind (rc);
      return result;
    }

  if (!isValid ())
    {
      rig_stream_close (rig_, stream);
      return result;
    }

  audio_rx_stream_ = stream;
  audio_rx_lifetime_ = ++next_audio_rx_lifetime_;
  active_audio_rx_generation_ = requested_audio_rx_generation_.load ();
  stop_audio_rx_ = false;
  resetRxWatchdog ();
  result.conversions = rig_stream_get_conversions (stream);
  audio_rx_thread_ = std::thread {
    &HamlibStreamSession::readAudioRx, this, rig_, stream, audio_rx_lifetime_.load (),
    selectedRate, audio_rx_channels_, result.conversions,
    result.capability_summary};
  return result;
}

bool HamlibStreamSession::closeAudioRxLocked (QString * error,
                                              quint64 * generation)
{
  if (!audio_rx_stream_ && !audio_rx_thread_.joinable ())
    {
      return false;
    }

  {
    std::lock_guard<std::mutex> handoff {audio_rx_handoff_mutex_};
    stop_audio_rx_ = true;
    audio_rx_delivery_requested_ = false;
  }
  audio_rx_handoff_available_.notify_all ();
  audio_rx_lifetime_ = 0;
  resetRxWatchdog ();
  if (generation) *generation = active_audio_rx_generation_.load ();
  if (audio_rx_thread_.joinable ()) audio_rx_thread_.join ();
  auto * stream = audio_rx_stream_;
  audio_rx_stream_ = nullptr;
  if (stream && rig_)
    {
      HamlibRigLock const rig_lock {rig_};
      auto const rc = rig_stream_close (rig_, stream);
      if (RIG_OK != rc)
        {
          auto const message = tr ("Hamlib could not close the RX audio stream cleanly: %1")
            .arg (QString::fromLocal8Bit (rigerror (rc)));
          qWarning ().noquote () << message;
          if (error) *error = message;
        }
    }
  active_audio_rx_generation_ = 0;
  return true;
}

void HamlibStreamSession::handleAudioRxFailure (quint64 lifetime,
                                                QString const& failure,
                                                FailureKind kind, int result,
                                                QString operation)
{
  if (recoveryErrorsManaged ())
    {
      if (!isValid () || !lifetime || lifetime != audio_rx_lifetime_.load ()) return;
      Q_EMIT recoveryFailure (kind, operation, result,
                              requested_audio_rx_generation_.load (), lifetime, failure);
      return;
    }
  QString close_error;
  bool closed {false};
  quint64 generation {0};
  {
    std::lock_guard<std::mutex> lock {lifecycle_mutex_};
    // Stream addresses can be reused before a queued failure is handled.
    if (!isValid () || !audio_rx_stream_ || lifetime != audio_rx_lifetime_) return;
    closed = closeAudioRxLocked (&close_error, &generation);
  }
  Q_EMIT recoveryFailure (kind, operation, result, generation, lifetime, failure);
  Q_EMIT audioRxError (generation, failure);
  if (!close_error.isEmpty ()) Q_EMIT audioRxError (generation, close_error);
  if (closed) Q_EMIT audioRxClosed (generation);
}

void HamlibStreamSession::readAudioRx (RIG * rig, rig_stream_t * stream,
                                       quint64 lifetime, int sampleRate,
                                       int channels, int conversions,
                                       QString capabilitySummary)
{
  auto const bytes_per_frame = channels * static_cast<int> (sizeof (qint16));
  auto const read_frames = std::max (1, sampleRate / 50);
  QByteArray buffer (read_frames * bytes_per_frame, Qt::Uninitialized);
  quint64 total_timeouts {0};
  quint64 consecutive_timeouts {0};
  quint64 announced_generation {0};
  quint64 observed_suspend_epoch {0};
  QString failure;
  FailureKind failure_kind {FailureKind::Backend};
  int failure_result {0};
  QString failure_operation {QStringLiteral ("read")};
  RxWatchdog watchdog;
  quint64 reported_watchdog_epoch {0};
  auto reportWatchdog = [&] (quint64 epoch) {
    if (reported_watchdog_epoch == epoch) return;
    reported_watchdog_epoch = epoch;
    QMetaObject::invokeMethod (this, [this, lifetime, epoch] {
      if (epoch != audio_rx_watchdog_epoch_.load () || !rxExpected ()) return;
      audio_rx_failed_watchdog_epoch_ = epoch;
      handleAudioRxFailure (lifetime,
        tr ("Hamlib RX audio delivered no complete PCM frames for eight seconds."),
        FailureKind::Watchdog, -RIG_ETIMEOUT, QStringLiteral ("watchdog"));
    }, Qt::QueuedConnection);
  };
  quint64 handoff_generation {0};
  quint32 handoff_dropped_frames {0};
  quint32 handoff_local_frames {0};
  quint64 handoff_omitted_frames {0};
  bool handoff_unplaceable {false};
  bool handoff_delivery_interrupted {false};
  quint8 handoff_drop_flags {0};
  quint64 next_backend_frame {0};
  bool have_backend_position {false};
  quint64 consumed_backend_end {0};
  bool have_consumed_backend_end {true};
  bool pending_read_timeout {false};
  bool pending_clock_step {false};
  QElapsedTimer observation_clock;
  observation_clock.start ();
  auto observation_epoch_utc_ms = QDateTime::currentMSecsSinceEpoch ();
  qint64 observation_epoch_ns {0};
  auto clearHandoffLoss = [&] {
    handoff_dropped_frames = handoff_local_frames = 0;
    handoff_omitted_frames = 0;
    handoff_unplaceable = false;
    handoff_delivery_interrupted = false;
    handoff_drop_flags = 0;
  };
  auto addHandoffLoss = [&] (quint32& count, quint64 frames) {
    auto const sum = quint64 {count} + frames;
    auto const limit = std::numeric_limits<quint32>::max ();
    count = static_cast<quint32> (std::min (sum, quint64 {limit}));
    if (sum > limit) handoff_drop_flags |= RIG_STREAM_DROP_UNSIZED;
  };
  auto addOmittedFrames = [&] (quint64 frames) {
    auto const limit = std::numeric_limits<quint64>::max ();
    if (frames > limit - handoff_omitted_frames)
      {
        handoff_omitted_frames = limit;
        handoff_unplaceable = true;
      }
    else handoff_omitted_frames += frames;
  };

  auto publishOpened = [&] {
    auto const suspend_epoch = audio_rx_suspend_epoch_.load ();
    if (!isValid () || !audio_rx_delivery_requested_
        || suspend_epoch != observed_suspend_epoch) return quint64 {0};
    auto const generation = active_audio_rx_generation_.load ();
    if (!isValid () || !audio_rx_delivery_requested_
        || suspend_epoch != audio_rx_suspend_epoch_.load ()
        || generation != active_audio_rx_generation_.load ()) return quint64 {0};
    if (generation != announced_generation)
      {
        Q_EMIT audioRxOpened (generation, sampleRate, channels, conversions,
                              capabilitySummary);
        announced_generation = generation;
      }
    return generation;
  };

  while (!stop_audio_rx_ && isValid ())
    {
      auto const watchdog_epoch = audio_rx_watchdog_epoch_.load ();
      if (watchdog.update (monotonicMs (), watchdog_epoch,
                           audio_rx_reset_ms_.load (), rxExpected (), false))
        reportWatchdog (watchdog_epoch);
      publishOpened ();
      auto const read_suspend_epoch = audio_rx_suspend_epoch_.load ();
      auto const read_generation = active_audio_rx_generation_.load ();
      if (read_generation != handoff_generation)
        {
          clearHandoffLoss ();
          pending_read_timeout = pending_clock_step = false;
          handoff_generation = read_generation;
        }
      auto const read_delivery_requested = audio_rx_delivery_requested_.load ();
      size_t bytes_read {0};
      rig_stream_read_info info {};
      // The generic PCM reader and producer getter share the same ring-index
      // domain. An empty frontend ring says nothing about upstream freshness.
      bool const ring_was_empty = !rig->caps->stream_read && have_consumed_backend_end
        && rig_stream_get_samples_written (stream) == consumed_backend_end;
      auto rc = rig_stream_read (
        rig, stream, buffer.data (), static_cast<size_t> (buffer.size ()),
        &bytes_read, 500, &info);
      auto const observation_ns = observation_clock.nsecsElapsed ();
      auto arrival_utc_ms = observation_epoch_utc_ms
        + (observation_ns - observation_epoch_ns) / 1000000;
      auto const wall_utc_ms = QDateTime::currentMSecsSinceEpoch ();
      // A large host-clock step invalidates the UTC association, independently
      // of source freshness. Ordinary observations use monotonic elapsed time.
      if (qAbs (wall_utc_ms - arrival_utc_ms) > 250)
        {
          observation_epoch_utc_ms = arrival_utc_ms = wall_utc_ms;
          observation_epoch_ns = observation_ns;
          pending_clock_step = true;
        }
      if (stop_audio_rx_ || !isValid ()) break;

      if (RIG_OK != rc && -RIG_ETIMEOUT != rc)
        {
          failure = backendFailureMessage (rc, tr ("reading RX audio"));
          failure_result = rc;
          failure_kind = backendFailureKind (rc);
          break;
        }
      if (RIG_OK == rc
          && bytes_read % static_cast<size_t> (bytes_per_frame))
        {
          failure = tr ("Hamlib RX audio returned %1 bytes, which is not a complete PCM frame.")
            .arg (bytes_read);
          failure_kind = FailureKind::LocalConfiguration;
          failure_result = -RIG_EINVAL;
          break;
        }
      auto const complete = RIG_OK == rc && bytes_read;
      auto const current_watchdog_epoch = audio_rx_watchdog_epoch_.load ();
      auto const expected = rxExpected ();
      auto const complete_current = complete && current_watchdog_epoch == watchdog_epoch;
      auto const now = monotonicMs ();
      if (watchdog.update (now, current_watchdog_epoch, audio_rx_reset_ms_.load (),
                           expected, complete_current))
        reportWatchdog (current_watchdog_epoch);
      if (expected && complete_current)
        {
          audio_rx_progress_ms_ = now;
          audio_rx_progress_epoch_ = watchdog_epoch;
          received_pcm_ = true;
        }
      AudioInputBlockTiming timing;
      if (RIG_OK == rc && bytes_read)
        {
          auto const frames = bytes_read / static_cast<size_t> (bytes_per_frame);
          timing.firstFrame = info.sample_index;
          timing.omittedFrames = info.dropped_samples;
          timing.arrivalUtcMs = arrival_utc_ms;
          timing.arrivalMonotonicNs = observation_ns + 1;
          timing.locallyDrained = ring_was_empty || pending_read_timeout;
          timing.deliveryInterrupted = pending_read_timeout;
          timing.unplaceable = pending_clock_step
            || (info.drop_flags & RIG_STREAM_DROP_UNSIZED);
          pending_read_timeout = pending_clock_step = false;
          timing.timeValid = info.time_valid && info.seconds >= 0
            && info.seconds <= (std::numeric_limits<qint64>::max () - 999) / 1000
            && info.picoseconds < quint64 {1000000000000};
          timing.sampleReferenced = timing.timeValid
            && (info.time_flags & RIG_STREAM_TIME_FLAG_SAMPLE_REFERENCED);
          if (timing.timeValid)
            timing.captureUtcMs = info.seconds * 1000
              + info.picoseconds / 1000000000;
          timing.sourcePositionValid = frames
            <= std::numeric_limits<quint64>::max () - info.sample_index;
          have_consumed_backend_end = timing.sourcePositionValid;
          consumed_backend_end = have_consumed_backend_end ? info.sample_index + frames : 0;
          if (have_backend_position)
            {
              if (info.sample_index < next_backend_frame)
                timing.sourcePositionValid = false;
              else
                {
                  timing.omittedFrames = info.sample_index - next_backend_frame;
                  if (std::min (timing.omittedFrames,
                                quint64 {std::numeric_limits<quint32>::max ()})
                      != info.dropped_samples)
                    timing.sourcePositionValid = false;
                }
            }
          else if (info.sample_index < info.dropped_samples
                   || info.dropped_samples == std::numeric_limits<quint32>::max ())
            {
              // A first saturated count has no preceding read position.
              timing.sourcePositionValid = false;
            }
          if (!timing.sourcePositionValid) timing.unplaceable = true;
          next_backend_frame = timing.sourcePositionValid
            ? info.sample_index + frames : 0;
          have_backend_position = timing.sourcePositionValid;
          if (boundedNetworkPosition (rig, timing.omittedFrames, sampleRate))
            timing.unplaceable = true;
        }
      auto const suspend_epoch = audio_rx_suspend_epoch_.load ();
      // A read crossing suspension may still contain pre-resume PCM.
      if (suspend_epoch != observed_suspend_epoch
          || suspend_epoch != read_suspend_epoch)
        {
          observed_suspend_epoch = suspend_epoch;
          consecutive_timeouts = 0;
          pending_read_timeout = pending_clock_step = false;
          clearHandoffLoss ();
          continue;
        }
      if (!read_delivery_requested
          || !audio_rx_delivery_requested_
          || read_generation != active_audio_rx_generation_.load ())
        {
          consecutive_timeouts = 0;
          pending_read_timeout = pending_clock_step = false;
          clearHandoffLoss ();
          continue;
        }
      auto const generation = publishOpened ();
      if (!generation || generation != read_generation) continue;
      if (-RIG_ETIMEOUT == rc)
        {
          pending_read_timeout = true;
          ++total_timeouts;
          ++consecutive_timeouts;
          if (1 == consecutive_timeouts || !(consecutive_timeouts % 10))
            {
              Q_EMIT audioRxStatus (generation,
                tr ("Hamlib RX audio timed out (%1 consecutive, %2 total); the stream may be underrunning.")
                  .arg (consecutive_timeouts).arg (total_timeouts));
            }
          continue;
        }
      consecutive_timeouts = 0;
      if (!bytes_read) continue;
      {
        std::unique_lock<std::mutex> handoff {audio_rx_handoff_mutex_};
        // A catch-up burst can fill the queued handoff before the consumer runs.
        // Keep its memory bound while allowing acknowledgements to make room.
        audio_rx_handoff_available_.wait_for (handoff, std::chrono::milliseconds {100}, [&] {
          return stop_audio_rx_ || !isValid () || !audio_rx_delivery_requested_
            || generation != audio_rx_handoff_generation_ || audio_rx_pending_blocks_ < 5;
        });
        if (stop_audio_rx_ || !isValid () || !audio_rx_delivery_requested_
            || generation != audio_rx_handoff_generation_) continue;
        if (audio_rx_pending_blocks_ >= 5)
          {
            auto const frames = bytes_read / static_cast<size_t> (bytes_per_frame);
            handoff_drop_flags |= info.drop_flags | RIG_STREAM_DROP_OVERRUN;
            addHandoffLoss (handoff_local_frames, frames);
            addHandoffLoss (handoff_dropped_frames, frames + quint64 {info.dropped_samples});
            handoff_unplaceable |= timing.unplaceable;
            handoff_delivery_interrupted |= timing.deliveryInterrupted;
            addOmittedFrames (timing.omittedFrames);
            addOmittedFrames (frames);
            continue;
          }
        ++audio_rx_pending_blocks_;
      }
      auto const local_dropped_frames = handoff_local_frames;
      if (handoff_drop_flags || handoff_dropped_frames || handoff_omitted_frames
          || handoff_unplaceable)
        {
          addHandoffLoss (handoff_dropped_frames, info.dropped_samples);
          info.dropped_samples = handoff_dropped_frames;
          info.drop_flags |= handoff_drop_flags;
          addOmittedFrames (timing.omittedFrames);
          timing.omittedFrames = handoff_omitted_frames;
          timing.unplaceable |= handoff_unplaceable;
          timing.deliveryInterrupted |= handoff_delivery_interrupted;
          clearHandoffLoss ();
        }
      if (info.drop_flags || info.dropped_samples)
        {
          auto const causes = dropCauses (timing.unplaceable ? info.drop_flags
            : quint8 (info.drop_flags & ~RIG_STREAM_DROP_UNSIZED));
          Q_EMIT audioRxStatus (generation,
            local_dropped_frames
              ? tr ("Hamlib RX audio discontinuity: %1 dropped frame(s), %2; WSJT-X RX handoff queue discarded %3 frame(s).")
                  .arg (timing.omittedFrames).arg (causes).arg (local_dropped_frames)
              : tr ("Hamlib RX backend discontinuity: %1 dropped frame(s), %2.")
                  .arg (timing.omittedFrames).arg (causes));
        }
      Q_EMIT audioRxPcm (generation,
        QByteArray {buffer.constData (), static_cast<int> (bytes_read)},
        info.dropped_samples, info.drop_flags, timing);
    }

  if (!failure.isEmpty ())
    {
      QMetaObject::invokeMethod (
        this, [this, lifetime, failure, failure_kind, failure_result, failure_operation] {
          handleAudioRxFailure (lifetime, failure, failure_kind,
                                 failure_result, failure_operation);
        }, Qt::QueuedConnection);
    }
}
