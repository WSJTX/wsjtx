#ifndef TCI_TRANSCEIVER_HPP__
#define TCI_TRANSCEIVER_HPP__

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <functional>

#include "TransceiverFactory.hpp"
#include "PollingTransceiver.hpp"
#include "TCIStream.hpp"
#include "commons.h"
#include "Audio/TxAudioQueue.hpp"

#include <QtWebSockets/QWebSocket>
#include <QTimer>
#include <QEventLoop>
#include <QVector>
#include <mutex>

typedef float REAL;

class QWebSocket;
class QByteArray;
class QString;
class TCITransceiver final
  : public PollingTransceiver
{
  Q_OBJECT;

public:
  // UTC milliseconds, called on the transceiver thread for audio timing.
  // An empty provider retains the system-clock behavior.
  using UtcClock = std::function<qint64 ()>;
  static void register_transceivers (logger_type *, TransceiverFactory::Transceivers *, unsigned id1, unsigned id2);

  // Takes ownership of the wrapped transceiver.
  explicit TCITransceiver (logger_type * logger, std::unique_ptr<TransceiverBase> wrapped, QString const& rignr,
                                           QString const& address, bool use_for_ptt,
                                           int poll_interval, QObject * parent = nullptr,
                                           UtcClock utc_clock = {}, double initial_period = 15.0);

enum Tci_Cmd {
Cmd_Unknown,
Cmd_Device,
Cmd_ReceiveOnly,
Cmd_TrxCount,
Cmd_ChannelCount,
Cmd_VfoLimits,
Cmd_IfLimits,
Cmd_ModeList,
Cmd_Mode,
Cmd_Ready,
Cmd_Stop,
Cmd_Start,
Cmd_Preamp,
Cmd_Dds,
Cmd_If,
Cmd_Trx,
Cmd_RxEnable,
Cmd_TxEnable,
Cmd_RxChannelEnable,
Cmd_RitEnable,
Cmd_RitOffset,
Cmd_XitEnable,
Cmd_XitOffset,
Cmd_SplitEnable,
Cmd_IqSR,
Cmd_IqStart,
Cmd_IqStop,
Cmd_CWSpeed,
Cmd_CWDelay,
Cmd_Spot,
Cmd_SpotDelete,
Cmd_FilterBand,
Cmd_VFO,
Cmd_Version,
Cmd_Tune,
Cmd_RxMute,
Cmd_Smeter,
Cmd_Power,
Cmd_SWR,
Cmd_ECoderRX,
Cmd_ECoderVFO,
Cmd_AudioSR,
Cmd_AudioStart,
Cmd_AudioStop,
Cmd_AppFocus,
Cmd_Volume,
Cmd_SqlEnable,
Cmd_SqlLevel,
Cmd_Drive,
Cmd_TuneDrive,
Cmd_Mute,
Cmd_RxSensorsEnable,
Cmd_TxSensorsEnable,
Cmd_RxSensors,
Cmd_TxSensors,
Cmd_AgcMode,
Cmd_AgcGain,
Cmd_Lock
};
Q_ENUM (Tci_Cmd);

qreal rxAtten;
qreal txAtten;

public slots:
  void sendTextMessage(const QString &message);
  void enqueue_jtty_pcm (QByteArray const& samples, TxAudioQueueEpoch epoch,
                         qint64 enqueueId) noexcept override;
  void clear_jtty_pcm (TxAudioQueueEpoch epoch) noexcept override;

private slots:
  void onBinaryReceived(const QByteArray &data);
  void onMessageReceived(const QString &str);
  void onError(QAbstractSocket::SocketError err);
  void onConnected();
  void onDisconnected();
  void poll_jtty_drain ();

signals:
  void sendIqData(int, quint32, float*, bool);
  void sendAudioData(int, quint32, float*);
  void receiveIQ(bool,int);
  void txAudioChrono(quint32);
  void txChronoDiagnostic (QString const& stage, qint64 bytes, qint64 expectedBytes);
  void tci_done1();
  void tci_done2();
  void tci_done3();
  void tci_done4();
  void tci_done5();
  void tci_done6();
  void tci_done7();
  void tci_done8();

protected:
  int do_start () override;
  void do_stop () override;
  void do_frequency (Frequency, MODE, bool no_ignore) override;
  void do_tx_frequency (Frequency, MODE, bool no_ignore) override;
  void do_mode (MODE) override;
  void do_ptt (bool on) override;
  void do_cancel_key_down () override;
  bool ptt_on_must_wait (TransceiverState const& keying) const override;
  bool frequency_wait_active () const override {return tx_wait_active_;}
  bool ptt_acknowledgement_pending () const override;
  void frequency_established (RigFrequency::Path) override;

  void do_poll () override;
  void do_audio (bool on) override;
  void do_tune (bool on) override;
  void do_period(double period) override;
  void do_receive_policy (ReceivePolicy) override;
  void do_receive_context (quint64) override;
  void receive_discontinuity (JttyReceiveReason) override;
  void receive_stop_reason (JttyReceiveReason reason) override { m_inputStopReason = reason; }
  void requestContinuousReceiveDrain (quint64 requestId) override
  { Q_EMIT continuousReceiveDrained (requestId, m_jttyPublisher.mailbox ()); }
  void do_blocksize(qint32 blocksize) override;
  void do_spread(double spread) override {m_fSpread=spread;}
  void do_nsym(int nsym) override {m_symbolsLength=nsym;}
  void do_trfrequency(double newfrequency) override {m_trfrequency = newfrequency;}
  void do_volume (qreal volume) override;
  void do_txvolume (qreal txvolume) override;
  void do_modulator_start (TxEvidence::TxRequest const&) override;
  void do_modulator_stop(bool quick = false) override;
  
  void rx2_enable (bool on);
  enum class SplitWait {Observed, Timeout, Reentered, PoweredOff, Aborted, Interrupted};
  SplitWait rig_split ();
  bool tx_miss_is_fatal (bool no_ignore);
  bool rx_miss_is_fatal ();
  bool miss_is_fatal (int& count, QString& target, qint64& time,
                      QString const& current, bool fatal_now, bool fatal_while_keyed);
  static qint64 monotonic_ms ();
  void rig_power (bool on);
  void stream_audio (bool on);
  static qint16 tci_audio_sample_to_int16 (float sample)
  {
    static constexpr float K = 0x7FFF;
    if (!std::isfinite (sample)) {
      return 0;
    }
    sample = std::max (-1.0f, std::min (sample, 1.0f));
    return static_cast<qint16> (K * sample);
  }

  void store (char const * source, size_t numFrames, qint16 * dest,
              double gain)
  {
    for (size_t i {0}; i < numFrames; ++i) {
      dest[i] = tci_audio_sample_to_int16 (gain * TciStream::read_float (source + i * 2 * sizeof (float)));
    }
  }

  float * load (qint16 sample, quint32 channels, float * dest)
  
  {
    static constexpr float K1 = 0.999/0x7FFF;
    static constexpr float K2 = 0.499/0x7FFF;
    float value;
    if (tx_top_)  value = K1*static_cast<float>(sample);
    else  value = K2*static_cast<float>(sample);
    return TciStream::write_channel_frame (value, channels, dest);
  }
  enum ModulatorState {Synchronizing, Active, Idle};

private:
  friend class TestTciTransceiverCharacterization;
  SplitWait wait_for_split (bool, quint64, quint64);
  void send_split (bool, bool indexed = true);
  void abort_split_wait ();
  bool split_preparation_required () const;

  MODE get_mode (bool requested = false);
  QString frequency_to_string (Frequency) const;
  Frequency string_to_frequency (QString const&) const;
  void mysleep1 (int ms = 1);
  void mysleep2 (int ms = 1);
  void mysleep3 (int ms = 1);
  void mysleep4 (int ms = 1);
  void mysleep6 (int ms = 1);
  void mysleep7 (int ms = 1);
  void mysleep8 (int ms = 1);
  // Every mysleepN runs a nested event loop on the rig thread; the callers
  // above it still use this object and its wrappers, so none of them may be
  // deleted from inside it.
  int wait_exec (QEventLoop *);
  QString mode_to_command (QString) const;
  std::unique_ptr<TransceiverBase> wrapped_; // may be null
  QString const rx_;
  QString server_;
  bool use_for_ptt_;
  QStringList errortable;
  QString error_;
  bool do_snr_;
  bool do_pwr_;
  bool rig_power_;
  bool rig_power_off_;
  bool tci_audio_;
  bool _power_;
  // The socket, poll timer, and protocol state belong to the transceiver thread.
  // Nested acknowledgement waits dispatch callbacks on that same thread.
  QWebSocket * commander_;
  QTimer * tci_timer1_;
  QEventLoop * tci_loop1_;
  QTimer * tci_timer2_;
  QEventLoop * tci_loop2_;
  QTimer * tci_timer3_;
  QEventLoop * tci_loop3_;
  QTimer * tci_timer4_;
  QEventLoop * tci_loop4_;
  QTimer * tci_timer5_;
  QEventLoop * tci_loop5_;
  QTimer * split_correction_throttle_ {nullptr};
  std::optional<bool> last_sent_split_;
  quint64 split_report_serial_ {0};
  quint64 split_lifecycle_ {0};
  std::optional<quint64> powered_off_split_lifecycle_;
  quint64 split_session_ {0};
  bool split_wait_expired_ {false};
  bool split_wait_active_ {false};
  bool tx_wait_active_ {false};   // inside do_tx_frequency (settle sleep, split wait, VFO B wait, split-off sleep)
  QTimer * tci_timer6_;
  QEventLoop * tci_loop6_;
  QTimer * tci_timer7_;
  QEventLoop * tci_loop7_;
  QTimer * tci_timer8_;
  QEventLoop * tci_loop8_;
  bool inConnected;
  bool tci_Ready;
  bool ESDR3;
  bool HPSDR;
  bool stream_channels_supported_ = false;
  bool tx_top_;
  bool band_change;
  bool band_change2;
  bool other_band_change;
  QUrl url_;
  quint32 audioSampleRate;
  QByteArray t_iqData;
  int trxA;
  int trxB;
  int cntIQ;
  bool bIQ;

  // Rig state
  QString requested_mode_;
  QString mode_;
  QString requested_rx_frequency_;
  QString rx_frequency_;
  QString requested_other_frequency_;
  QString other_frequency_;
  QString requested_drive_;
  QString drive_;
  
  bool requested_stream_audio_;
  bool stream_audio_;
  bool audio_;
  bool tx_audio_;
  bool requested_PTT_;
  bool PTT_;
  bool requested_split_;
  bool split_;
  bool started_split_;
  bool requested_rx2_;
  bool rx2_;
  bool started_rx2_;
  unsigned int power_;
  unsigned int swr_;
  int level_;
  bool busy_rx_frequency_;
  bool busy_mode_;  
  bool busy_other_frequency_;
  int tx_unconfirmed_ {0};
  QString tx_miss_target_;
  qint64 tx_miss_time_ {0};
  int rx_unconfirmed_ {0};
  QString rx_miss_target_;
  qint64 rx_miss_time_ {0};
  int rx_confirm_timeout_ms_ {2000};  // Rx VFO confirmation wait; tests shorten it
  int tx_confirm_timeout_ms_ {1000};  // Tx VFO confirmation wait; tests shorten it
  int split_confirm_timeout_ms_ {500};
  bool busy_split_;
  bool busy_drive_;
  bool busy_PTT_; 
  bool busy_rx2_;  
  QHash<QString,Tci_Cmd> mapCmd_;
  // Receive audio buffering
    void clear ();                // discard buffer contents

  double m_period;
  qint64 utc_msecs () const;
  UtcClock utc_clock_;
  ReceiveAudioProducer m_receiveAudioProducer;
  ReceivePolicy m_receivePolicy = ReceivePolicy::Timed;
  quint64 m_receiveContext = 0;
  JttyReceiveReason m_inputStopReason = JttyReceiveReason::MonitorStopped;
  JttyReceivePublisher m_jttyPublisher;
  std::array<short, 7 * 512> m_jttyOutput {};
  std::array<float, 49> m_downsampleState {};
  unsigned m_lastPeriodOffsetMs = 999999;
  unsigned m_downSampleFactor;
  qint32 m_samplesPerFFT;       // after any down sampling
  qint32 m_ns;
  // m_samplesPerFFT must not exceed this post-downsampling limit; m_buffer
  // scales it to hold one complete block at the input sample rate.
  static size_t const max_buffer_size {7 * 512};
  QScopedArrayPointer<short> m_buffer; // de-interleaved sample buffer
  unsigned m_bufferPos;
  quint32 writeAudioData (char const * data, qint32 maxSize);
  static size_t const rxChannels = 2;
  // Transmit audio generation
  quint16 readAudioData (float * data, qint32 maxSize, quint32 channels, qreal txVolume);
  quint16 readJttyAudioData (float * data, qint32 maxSize, quint32 channels, qreal txVolume);
  qint16 postProcessSample (qint16 sample) const;
  qint64 bounded_source_frames (bool tuning) const;
  void emit_tci_playout_snapshot (bool start_event, bool force);
  bool m_quickClose = false;

  unsigned m_symbolsLength;

  static double constexpr m_twoPi = 2.0 * 3.141592653589793238462;
  unsigned m_nspd = 2048 + 512; // CW ID WPM factor = 22.5 WPM

  double m_phi;
  double m_dphi;
  double m_amp;
  double m_nsps;
  double  m_trfrequency;
  double m_frequency0;
  double m_snr;
  double m_fac;
  double m_toneSpacing;
  double m_fSpread;
  double m_TRperiod;

  qint64 m_silentFrames;
  QString m_txMode;
  qint16 m_ramp;
  ModulatorState m_state;
  TxAudioQueue m_txAudioQueue;
  QTimer * m_jttyDrainTimer;
  qint64 m_jttyDrainGuard;
  TxAudioQueueProgress m_jttyLastProgress;
  TxEvidence::TxStartSnapshot m_txStartSnapshot;
  qint64 m_tciBackendStartSequence;
  qint64 m_tciSuccessfullyWrittenFrames;
  qint64 m_tciStartMsecs;
  qint64 m_tciLastReportMsecs;
  bool m_tciFinalSnapshotEmitted;

  bool m_tuning;
  bool m_silent {false};       // footswitch TX: keep timing, send no audio
  bool m_addNoise;
  bool m_bFastMode;

  bool m_cwLevel;
  QVector<int> m_cwId;
  qint64 m_ic;
  unsigned m_isym0;
  qint64 m_j0;
  double m_toneFrequency0;
  
  QByteArray m_tx1[8];
  int tx_fifo, tx_fifo2;
  std::string debug_file_;
  std::string wav_file_;
  std::mutex mtx_;
};

#endif
