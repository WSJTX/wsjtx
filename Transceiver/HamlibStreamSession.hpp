#ifndef HAMLIB_STREAM_SESSION_HPP_
#define HAMLIB_STREAM_SESSION_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include <QByteArray>
#include <QObject>
#include <QString>

#include "Audio/AudioInputBlockTiming.hpp"
#include "wsjtx_config.h"

typedef struct s_rig RIG;
typedef struct rig_stream rig_stream_t;

class HamlibTransceiver;

class HamlibStreamSession final
  : public QObject
{
  Q_OBJECT

public:
  enum class FailureKind {Backend, Authentication, Watchdog, LocalConfiguration, LocalTx};
  Q_ENUM (FailureKind)

  static FailureKind backendFailureKind (int result);
  static QString backendFailureMessage (int result, QString const& operation);

  class AudioTxBackend
  {
  public:
    virtual ~AudioTxBackend () = default;
    virtual QString configureLead (RIG *, int leadMs)
    {return leadMs ? QObject::tr ("The active Hamlib backend does not support TX audio lead.") : QString {};}
    virtual QString open (RIG *, int sampleRate, int channels,
                          int bufferDurationMs, int& conversions,
                          QString& capabilitySummary) = 0;
    virtual QString write (QByteArray const&, int offset, int timeoutMs,
                           qint64& written) = 0;
    virtual QString drain (int timeoutMs, bool& drained) = 0;
    virtual QString close () = 0;
  };

  explicit HamlibStreamSession (QObject * parent = nullptr);
  explicit HamlibStreamSession (std::unique_ptr<AudioTxBackend>,
                                 QObject * parent = nullptr);
  ~HamlibStreamSession () override;

  void invalidate ();
  bool isValid () const {return !invalid_.load ();}
  void setTransmitting (bool on)
  {
    if (on)
      {
        if (!transmitting_.exchange (true)) resetRxWatchdog ();
      }
    else if (transmitting_.load ())
      {
        {
          std::lock_guard<std::mutex> lock {audio_tx_mutex_};
          resetRxWatchdog ();
          transmitting_ = false;
        }
        audio_tx_condition_.notify_all ();
      }
  }
  bool isTransmitting () const {return transmitting_.load ();}
  void setRecoveryErrorsManaged (bool managed) {recovery_errors_managed_ = managed;}
  bool recoveryErrorsManaged () const {return recovery_errors_managed_.load ();}
  bool hasReceivedPcm () const {return received_pcm_.load ();}
  bool watchdogFailureCurrent () const
  {return rxExpected () && audio_rx_failed_watchdog_epoch_.load () == audio_rx_watchdog_epoch_.load ();}
  qint64 rxProgress () const
  {
    auto const epoch = audio_rx_watchdog_epoch_.load ();
    auto const progress = audio_rx_progress_ms_.load ();
    return epoch == audio_rx_progress_epoch_.load ()
      && epoch == audio_rx_watchdog_epoch_.load () ? progress : 0;
  }
  bool rxExpected () const
  {return isValid () && audio_rx_delivery_requested_.load () && !transmitting_.load ();}
  bool acceptsRecoveryFailure (quint64 generation, quint64 lifetime = 0) const
  {
    return isValid () && (lifetime ? lifetime == audio_rx_lifetime_.load ()
      : !generation || generation == requested_audio_rx_generation_.load ());
  }

  Q_SIGNAL void recoveryFailure (FailureKind, QString operation, int result,
                                 quint64 generation, quint64 lifetime, QString message) const;

  // With a fallback rate, prefer a native sample rate among both choices.
  quint64 requestAudioRx (int sampleRate, int channels, int bufferDurationMs,
                         int fallbackSampleRate = 0);
  void suspendAudioRx ();
  void stopAudioRx ();
  void stopFailedAudioRx (quint64 generation, quint64 lifetime);
  void acknowledgeAudioRxPcm (quint64 generation);

  quint64 requestAudioTx (int sampleRate, int channels,
                          int bufferDurationMs = 100, int leadMs = 0);
  std::chrono::steady_clock::time_point beginAudioTx (quint64 generation);
  // Enqueue one PCM block of at most 20 ms; zero means bounded backpressure.
  qint64 writeAudioTx (quint64 generation, QByteArray const& pcm);
  bool drainAudioTx (quint64 generation);
  // Fence queued audio without waiting for backend close; observe audioTxClosed.
  void requestAudioTxClose (quint64 generation, bool preferUnkey = false);
  // An explicit generation retains its close result until the next TX request.
  QString closeAudioTx (quint64 generation = 0);
  bool audioTxCloseFailed (quint64 generation) const;
  // Application bytes awaiting Hamlib acceptance, excluding its device/radio tail.
  qint64 pendingAudioTxBytes (quint64 generation) const;

  Q_SIGNAL void audioTxOpened (quint64 generation, int sampleRate, int channels,
                               int conversions, QString capabilitySummary) const;
  Q_SIGNAL void audioTxProgress (quint64 generation, qint64 acceptedBytes,
                                 qint64 pendingBytes) const;
  // The local stream has drained; this is not a radio playout acknowledgement.
  Q_SIGNAL void audioTxDrained (quint64 generation) const;
  Q_SIGNAL void audioTxError (quint64 generation, QString message) const;
  Q_SIGNAL void audioTxClosed (quint64 generation) const;

  Q_SIGNAL void audioRxOpened (quint64 generation, int sampleRate, int channels,
                               int conversions,
                               QString capabilitySummary) const;
  Q_SIGNAL void audioRxPcm (quint64 generation, QByteArray pcm,
                            quint32 droppedSamples,
                            quint8 dropFlags,
                            AudioInputBlockTiming timing = {}) const;
  Q_SIGNAL void audioRxStatus (quint64 generation, QString message) const;
  Q_SIGNAL void audioRxError (quint64 generation, QString message) const;
  Q_SIGNAL void audioRxClosed (quint64 generation) const;

private:
  friend class HamlibTransceiver;
  friend class TestHamlibAudioInput;
  friend class TestHamlibAudioOutput;
  friend class TestHamlibStreamSession;
  friend class TestConfigurationRadio;

  struct OpenResult
  {
    quint64 generation {0};
    int conversions {0};
    QString capability_summary;
    QString error;
    FailureKind kind {FailureKind::LocalConfiguration};
    int result {0};
  };

  struct RxWatchdog
  {
    bool update (qint64 now, quint64 currentEpoch, qint64 resetAt,
                 bool expected, bool complete)
    {
      if (!expected) deadline = 0;
      else if (!deadline || epoch != currentEpoch) deadline = resetAt + 8000;
      epoch = currentEpoch;
      if (expected && now >= deadline) return true;
      if (expected && complete) deadline = now + 8000;
      return false;
    }
    qint64 deadline {0};
    quint64 epoch {0};
  };

  static qint64 monotonicMs ()
  {
    return std::chrono::duration_cast<std::chrono::milliseconds> (
      std::chrono::steady_clock::now ().time_since_epoch ()).count ();
  }
  void resetRxWatchdog ()
  {
    audio_rx_progress_ms_ = 0;
    audio_rx_reset_ms_ = monotonicMs ();
    audio_rx_watchdog_epoch_.fetch_add (1);
  }
  void reportAudioRxOpenFailure (OpenResult const&);

  void attach (RIG * rig);
  void detach ();
  QString openAudioTxLocked (int sampleRate, int channels,
                             int bufferDurationMs, int leadMs, int& conversions,
                             QString& capabilitySummary);
  void closeAudioTxLocked ();
  struct AudioTxClock
  {
    using Clock = std::chrono::steady_clock;
    virtual ~AudioTxClock () = default;
    virtual Clock::time_point now () const = 0;
    virtual void waitUntil (Clock::time_point) = 0;
    virtual bool waitForConditionUntil (std::condition_variable&,
                                        std::unique_lock<std::mutex>&,
                                        Clock::time_point,
                                        std::function<bool ()> const&) = 0;
  };
  AudioTxClock::Clock::time_point audioTxNow () const;
  void feedAudioTx (quint64 generation, int sampleRate, int channels,
                    int bufferDurationMs, int leadMs);
  void waitAudioTxUntil (std::unique_lock<std::mutex>&,
                         std::chrono::steady_clock::time_point);
  OpenResult openAudioRxLocked ();
  bool closeAudioRxLocked (QString * error = nullptr,
                           quint64 * generation = nullptr);
  void handleAudioRxFailure (quint64 lifetime, QString const& error,
                             FailureKind = FailureKind::Backend,
                             int result = 0, QString operation = QStringLiteral ("read"));
  void readAudioRx (RIG * rig, rig_stream_t * stream, quint64 lifetime,
                    int sampleRate, int channels, int conversions,
                    QString capabilitySummary);

  std::mutex lifecycle_mutex_;
  std::atomic_bool invalid_ {false};
  std::atomic_bool transmitting_ {false};
  std::atomic_bool recovery_errors_managed_ {false};
  std::atomic_bool received_pcm_ {false};
  std::atomic<qint64> audio_rx_progress_ms_ {0};
  std::atomic<quint64> audio_rx_progress_epoch_ {0};
  std::atomic<qint64> audio_rx_reset_ms_ {0};
  std::atomic<quint64> audio_rx_watchdog_epoch_ {0};
  std::atomic<quint64> audio_rx_failed_watchdog_epoch_ {0};
  RIG * rig_ {nullptr};
  rig_stream_t * audio_rx_stream_ {nullptr};
  quint64 next_audio_rx_lifetime_ {0};
  std::atomic<quint64> audio_rx_lifetime_ {0};
  std::thread audio_rx_thread_;
  std::atomic_bool stop_audio_rx_ {false};
  std::atomic_bool audio_rx_delivery_requested_ {false};
  std::atomic<quint64> audio_rx_suspend_epoch_ {0};
  bool audio_rx_requested_ {false};
  quint64 next_audio_rx_generation_ {0};
  std::atomic<quint64> requested_audio_rx_generation_ {0};
  std::atomic<quint64> active_audio_rx_generation_ {0};
  int audio_rx_sample_rate_ {48000};
  int audio_rx_fallback_sample_rate_ {0};
  int audio_rx_channels_ {1};
  int audio_rx_buffer_duration_ms_ {1000};
  std::mutex audio_rx_handoff_mutex_;
  std::condition_variable audio_rx_handoff_available_;
  quint64 audio_rx_handoff_generation_ {0};
  int audio_rx_pending_blocks_ {0};

  std::unique_ptr<AudioTxBackend> audio_tx_backend_;
  bool injected_audio_tx_backend_ {false};
  std::thread audio_tx_thread_;
  mutable std::mutex audio_tx_mutex_;
  struct AudioTxCloseResult
  {
    quint64 generation {0};
    bool completed {false};
    QString error;
  } audio_tx_close_result_;
  std::condition_variable audio_tx_condition_;
  std::shared_ptr<AudioTxClock> audio_tx_clock_;
#if defined (Q_OS_WIN) && HAVE_HAMLIB_STREAM_API
  struct AudioTxWaitState;
  std::unique_ptr<AudioTxWaitState> audio_tx_wait_;
#endif
  std::chrono::steady_clock::time_point audio_tx_epoch_;
  std::deque<QByteArray> audio_tx_queue_;
  quint64 next_audio_tx_generation_ {0};
  quint64 active_audio_tx_generation_ {0};
  bool stop_audio_tx_ {true};
  bool audio_tx_ready_ {false};
  bool audio_tx_drain_requested_ {false};
  bool audio_tx_close_prefers_unkey_ {false};
  qint64 audio_tx_pending_bytes_ {0};
  qint64 audio_tx_capacity_bytes_ {0};
  int audio_tx_block_bytes_ {0};
  int audio_tx_frame_bytes_ {0};
};

Q_DECLARE_METATYPE (std::shared_ptr<HamlibStreamSession>);
Q_DECLARE_METATYPE (HamlibStreamSession::FailureKind);

#endif
