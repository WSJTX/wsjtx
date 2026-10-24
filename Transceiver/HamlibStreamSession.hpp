#ifndef HAMLIB_STREAM_SESSION_HPP_
#define HAMLIB_STREAM_SESSION_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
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
  class AudioTxBackend
  {
  public:
    virtual ~AudioTxBackend () = default;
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

  // With a fallback rate, prefer a native sample rate among both choices.
  quint64 requestAudioRx (int sampleRate, int channels, int bufferDurationMs,
                         int fallbackSampleRate = 0);
  void suspendAudioRx ();
  void stopAudioRx ();
  void acknowledgeAudioRxPcm (quint64 generation);

  quint64 requestAudioTx (int sampleRate, int channels,
                          int bufferDurationMs = 100);
  // Enqueue one PCM block of at most 20 ms; zero means bounded backpressure.
  qint64 writeAudioTx (quint64 generation, QByteArray const& pcm);
  bool drainAudioTx (quint64 generation);
  // Fence queued audio without waiting for backend close; observe audioTxClosed.
  void requestAudioTxClose (quint64 generation);
  // An explicit generation retains its close result until the next TX request.
  QString closeAudioTx (quint64 generation = 0);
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

  struct OpenResult
  {
    quint64 generation {0};
    int conversions {0};
    QString capability_summary;
    QString error;
  };

  void attach (RIG * rig);
  void detach ();
  QString openAudioTxLocked (int sampleRate, int channels,
                             int bufferDurationMs, int& conversions,
                             QString& capabilitySummary);
  void closeAudioTxLocked ();
  void feedAudioTx (quint64 generation, int sampleRate, int channels,
                    int bufferDurationMs);
  void waitAudioTxUntil (std::unique_lock<std::mutex>&,
                         std::chrono::steady_clock::time_point);
  OpenResult openAudioRxLocked ();
  bool closeAudioRxLocked (QString * error = nullptr,
                           quint64 * generation = nullptr);
  void handleAudioRxFailure (quint64 lifetime, QString const& error);
  void readAudioRx (RIG * rig, rig_stream_t * stream, quint64 lifetime,
                    int sampleRate, int channels, int conversions,
                    QString capabilitySummary);

  std::mutex lifecycle_mutex_;
  RIG * rig_ {nullptr};
  rig_stream_t * audio_rx_stream_ {nullptr};
  quint64 audio_rx_lifetime_ {0};
  std::thread audio_rx_thread_;
  std::atomic_bool stop_audio_rx_ {false};
  std::atomic_bool audio_rx_delivery_requested_ {false};
  std::atomic<quint64> audio_rx_suspend_epoch_ {0};
  bool audio_rx_requested_ {false};
  quint64 next_audio_rx_generation_ {0};
  quint64 requested_audio_rx_generation_ {0};
  std::atomic<quint64> active_audio_rx_generation_ {0};
  int audio_rx_sample_rate_ {48000};
  int audio_rx_fallback_sample_rate_ {0};
  int audio_rx_channels_ {1};
  int audio_rx_buffer_duration_ms_ {1000};
  std::mutex audio_rx_handoff_mutex_;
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
  qint64 audio_tx_pending_bytes_ {0};
  qint64 audio_tx_capacity_bytes_ {0};
  int audio_tx_block_bytes_ {0};
  int audio_tx_frame_bytes_ {0};
};

Q_DECLARE_METATYPE (std::shared_ptr<HamlibStreamSession>);

#endif
