#include "Transceiver/TCITransceiver.hpp"
#include "Transceiver/TCIProtocol.hpp"

#include <QMetaMethod>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QThread>
#include <qmath.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
#include <QRandomGenerator>
#endif

#include <QString>
#include "widgets/itoneAndicw.h"
#include "Network/NetworkServerLookup.hpp"
#include "moc_TCITransceiver.cpp"

#include <QStandardPaths>
#include <QDir>
#include <QDebug>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QTimer>
#include <QVarLengthArray>
#include <QVector>

#include "DecDataMutex.hpp"

namespace
{
  char const * const TCI_transceiver_1_name {"TCI Client RX1"};
  char const * const TCI_transceiver_2_name {"TCI Client RX2"};
  // Exactly 1 MHz remains within the current band.
  quint64 constexpr band_change_threshold_hz {1000000u};
  // See TCITransceiver::miss_is_fatal.
  int constexpr max_unconfirmed {5};
  qint64 constexpr miss_memory_ms {10000};
  // The range in which a VFO command is sent.
  bool vfo_command_frequency (Radio::Frequency f) {return f > 100000 && f < 250000000000;}

  bool has_required_args (QStringList const& args, int required)
  {
    return args.size () >= required;
  }

  bool decimal_tenths (QString const& value, int * result)
  {
    auto const parts = value.split ('.');
    bool whole_ok {false};
    bool fractional_ok {false};
    int const whole = parts.value (0).toInt (&whole_ok);
    int const fractional = parts.value (1).toInt (&fractional_ok);
    if (!result || parts.size () < 2 || !whole_ok || !fractional_ok)
      {
        return false;
      }

    *result = 10 * whole + fractional;
    return true;
  }

  QString map_mode (Transceiver::MODE mode)
  {
    switch (mode)
      {
      case Transceiver::AM: return "am";
      case Transceiver::CW: return "cw";
      case Transceiver::USB: return "usb";
      case Transceiver::LSB: return "lsb";
      case Transceiver::DIG_L: return "digl";
      case Transceiver::DIG_U: return "digu";
      case Transceiver::FM: return "wfm";
      case Transceiver::DIG_FM:
        return "nfm";
      default: break;
      }
    return "";
  }
  static const QString SmTZ(";");
  static const QString SmDP(":");
  static const QString SmCM(",");
  static const QString SmTrue("true");
  static const QString SmFalse("false");

  // TCI command names
  static const QString CmdDevice("device");
  static const QString CmdReceiveOnly("receive_only");
  static const QString CmdTrxCount("trx_count");
  static const QString CmdChannelCount("channels_count");
  static const QString CmdVfoLimits("vfo_limits");
  static const QString CmdIfLimits("if_limits");
  static const QString CmdModeList("modulations_list");
  static const QString CmdMode("modulation");
  static const QString CmdReady("ready");
  static const QString CmdStop("stop");
  static const QString CmdStart("start");
  static const QString CmdPreamp("preamp");
  static const QString CmdDds("dds");
  static const QString CmdIf("if");
  static const QString CmdTrx("trx");
  static const QString CmdRxEnable("rx_enable");
  static const QString CmdTxEnable("tx_enable");
  static const QString CmdRxChannelEnable("rx_channel_enable");
  static const QString CmdRitEnable("rit_enable");
  static const QString CmdRitOffset("rit_offset");
  static const QString CmdXitEnable("xit_enable");
  static const QString CmdXitOffset("xit_offset");
  static const QString CmdSplitEnable("split_enable");
  static const QString CmdIqSR("iq_samplerate");
  static const QString CmdIqStart("iq_start");
  static const QString CmdIqStop("iq_stop");
  static const QString CmdCWSpeed("cw_macros_speed");
  static const QString CmdCWDelay("cw_macros_delay");
  static const QString CmdSpot("spot");
  static const QString CmdSpotDelete("spot_delete");
  static const QString CmdFilterBand("rx_filter_band");
  static const QString CmdVFO("vfo");
  static const QString CmdVersion("protocol"); //protocol:esdr,1.2;
  static const QString CmdTune("tune");
  static const QString CmdRxMute("rx_mute");
  static const QString CmdSmeter("rx_smeter");
  static const QString CmdPower("tx_power");
  static const QString CmdSWR("tx_swr");
  static const QString CmdECoderRX("ecoder_switch_rx");
  static const QString CmdECoderVFO("ecoder_switch_channel");
  static const QString CmdAudioSR("audio_samplerate");
  static const QString CmdAudioStart("audio_start");
  static const QString CmdAudioStop("audio_stop");
  static const QString CmdAppFocus("app_focus");
  static const QString CmdVolume("volume");
  static const QString CmdSqlEnable("sql_enable");
  static const QString CmdSqlLevel("sql_level");
  static const QString CmdDrive("drive");
  static const QString CmdTuneDrive("tune_drive");
  static const QString CmdMute("mute");
  static const QString CmdRxSensorsEnable("rx_sensors_enable");
  static const QString CmdTxSensorsEnable("tx_sensors_enable");
  static const QString CmdRxSensors("rx_sensors");
  static const QString CmdTxSensors("tx_sensors");
  static const QString CmdAgcMode("agc_mode");
  static const QString CmdAgcGain("agc_gain");
  static const QString CmdLock("lock");
}

extern "C" {
  void   fil4_state_(qint16*, qint32*, qint16*, qint32*, float*);
}
#include "ReceiveAudio.hpp"

namespace
{
  constexpr qint64 d2Capacity = NTMAX * RX_SAMPLE_RATE;
  static_assert (d2Capacity == static_cast<qint64> (sizeof (dec_data_t::d2)
                                                    / sizeof (dec_data_t::d2[0])),
                 "d2 capacity must match dec_data_t::d2");
  constexpr qint32 fil4DownSampleFactor = 4;
}

extern float gran();		// Noise generator (for tests only)

#define RAMP_INCREMENT 64  // MUST be an integral factor of 2^16

#if defined (WSJT_SOFT_KEYING)
# define SOFT_KEYING WSJT_SOFT_KEYING
#else
# define SOFT_KEYING 1
#endif

double constexpr TCITransceiver::m_twoPi;

void TCITransceiver::register_transceivers (logger_type *, TransceiverFactory::Transceivers * registry, unsigned id1, unsigned id2)
{
  (*registry)[TCI_transceiver_1_name] = TransceiverFactory::Capabilities {id1, TransceiverFactory::Capabilities::tci, true};
  (*registry)[TCI_transceiver_2_name] = TransceiverFactory::Capabilities {id2, TransceiverFactory::Capabilities::tci, true};
}

TCITransceiver::TCITransceiver (logger_type * logger, std::unique_ptr<TransceiverBase> wrapped,QString const& rignr,
                               QString const& address, bool use_for_ptt,
                               int poll_interval, QObject * parent, UtcClock utc_clock, double initial_period)
  : PollingTransceiver {logger, poll_interval, parent}
  , wrapped_ {std::move (wrapped)}
  , rx_ {rignr}
  , server_ {address}
  , use_for_ptt_ {use_for_ptt}
  , errortable {tr("ConnectionRefused"),
                tr("RemoteHostClosed"),
                tr("HostNotFound"),
                tr("SocketAccess"),
                tr("SocketResource"),
                tr("SocketTimeout"),
                tr("DatagramTooLarge"),
                tr("Network"),
                tr("AddressInUse"),
                tr("SocketAddressNotAvailable"),
                tr("UnsupportedSocketOperation"),
                tr("UnfinishedSocketOperation"),
                tr("ProxyAuthenticationRequired"),
                tr("SslHandshakeFailed"),
                tr("ProxyConnectionRefused"),
                tr("ProxyConnectionClosed"),
                tr("ProxyConnectionTimeout"),
                tr("ProxyNotFound"),
                tr("ProxyProtocol"),
                tr("Operation"),
                tr("SslInternal"),
                tr("SslInvalidUserData"),
                tr("Temporary"),
                tr("UnknownSocket") }
  , error_ {""}
  , do_snr_ {(poll_interval & do__snr) == do__snr}
  , do_pwr_ {(poll_interval & do__pwr) == do__pwr}
  , rig_power_ {(poll_interval & rig__power) == rig__power}
  , rig_power_off_ {(poll_interval & rig__power_off) == rig__power_off}
  , tci_audio_ {(poll_interval & tci__audio) == tci__audio}
  , commander_ {nullptr}
  , tci_timer1_ {nullptr}
  , tci_loop1_ {nullptr}
  , tci_timer2_ {nullptr}
  , tci_loop2_ {nullptr}
  , tci_timer3_ {nullptr}
  , tci_loop3_ {nullptr}
  , tci_timer4_ {nullptr}
  , tci_loop4_ {nullptr}
  , tci_timer5_ {nullptr}
  , tci_loop5_ {nullptr}
  , tci_timer6_ {nullptr}
  , tci_loop6_ {nullptr}
  , tci_timer7_ {nullptr}
  , tci_loop7_ {nullptr}
  , tci_timer8_ {nullptr}
  , tci_loop8_ {nullptr}
  , m_period {initial_period}
  , m_downSampleFactor {4}
  , m_buffer ((m_downSampleFactor > 1) ?
              new short [max_buffer_size * m_downSampleFactor] : nullptr)
  , m_quickClose {false}
  , m_phi {0.0}
  , m_toneSpacing {0.0}
  , m_fSpread {0.0}
  , m_state {Idle}
  , m_jttyDrainTimer {nullptr}
  , m_jttyDrainGuard {24000}
  , m_tciBackendStartSequence {0}
  , m_tciSuccessfullyWrittenFrames {0}
  , m_tciStartMsecs {0}
  , m_tciLastReportMsecs {0}
  , m_tciFinalSnapshotEmitted {false}
  , m_tuning {false}
  , m_cwLevel {false}
  , m_j0 {-1}
  , m_toneFrequency0 {1500.0}
  , wav_file_ {QDir(QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation)).absoluteFilePath ("tx.wav").toStdString()}
{
  utc_clock_ = std::move (utc_clock);
  m_samplesPerFFT = 6912 / 2;
  tci_Ready = false;
  trxA = 0;
  trxB = 0;
  cntIQ = 0;
  bIQ = false;
  inConnected = false;
  audioSampleRate = 48000u;
  mapCmd_[CmdDevice]       = Cmd_Device;
  mapCmd_[CmdReceiveOnly]  = Cmd_ReceiveOnly;
  mapCmd_[CmdTrxCount]     = Cmd_TrxCount;
  mapCmd_[CmdChannelCount] = Cmd_ChannelCount;
  mapCmd_[CmdVfoLimits]    = Cmd_VfoLimits;
  mapCmd_[CmdIfLimits]     = Cmd_IfLimits;
  mapCmd_[CmdModeList]     = Cmd_ModeList;
  mapCmd_[CmdMode]         = Cmd_Mode;
  mapCmd_[CmdReady]        = Cmd_Ready;
  mapCmd_[CmdStop]         = Cmd_Stop;
  mapCmd_[CmdStart]        = Cmd_Start;
  mapCmd_[CmdPreamp]       = Cmd_Preamp;
  mapCmd_[CmdDds]          = Cmd_Dds;
  mapCmd_[CmdIf]           = Cmd_If;
  mapCmd_[CmdTrx]          = Cmd_Trx;
  mapCmd_[CmdRxEnable]     = Cmd_RxEnable;
  mapCmd_[CmdTxEnable]     = Cmd_TxEnable;
  mapCmd_[CmdRxChannelEnable] = Cmd_RxChannelEnable;
  mapCmd_[CmdRitEnable]    = Cmd_RitEnable;
  mapCmd_[CmdRitOffset]    = Cmd_RitOffset;
  mapCmd_[CmdXitEnable]    = Cmd_XitEnable;
  mapCmd_[CmdXitOffset]    = Cmd_XitOffset;
  mapCmd_[CmdSplitEnable]  = Cmd_SplitEnable;
  mapCmd_[CmdIqSR]         = Cmd_IqSR;
  mapCmd_[CmdIqStart]      = Cmd_IqStart;
  mapCmd_[CmdIqStop]       = Cmd_IqStop;
  mapCmd_[CmdCWSpeed]      = Cmd_CWSpeed;
  mapCmd_[CmdCWDelay]      = Cmd_CWDelay;
  mapCmd_[CmdFilterBand]   = Cmd_FilterBand;
  mapCmd_[CmdVFO]          = Cmd_VFO;
  mapCmd_[CmdVersion]      = Cmd_Version;
  mapCmd_[CmdTune]         = Cmd_Tune;
  mapCmd_[CmdRxMute]       = Cmd_RxMute;
  mapCmd_[CmdSmeter]       = Cmd_Smeter;
  mapCmd_[CmdPower]        = Cmd_Power;
  mapCmd_[CmdSWR]          = Cmd_SWR;
  mapCmd_[CmdECoderRX]     = Cmd_ECoderRX;
  mapCmd_[CmdECoderVFO]    = Cmd_ECoderVFO;
  mapCmd_[CmdAudioSR]      = Cmd_AudioSR;
  mapCmd_[CmdAudioStart]   = Cmd_AudioStart;
  mapCmd_[CmdAudioStop]    = Cmd_AudioStop;
  mapCmd_[CmdAppFocus]     = Cmd_AppFocus;
  mapCmd_[CmdVolume]       = Cmd_Volume;
  mapCmd_[CmdSqlEnable]    = Cmd_SqlEnable;
  mapCmd_[CmdSqlLevel]     = Cmd_SqlLevel;
  mapCmd_[CmdDrive]        = Cmd_Drive;
  mapCmd_[CmdTuneDrive]    = Cmd_TuneDrive;
  mapCmd_[CmdMute]         = Cmd_Mute;
  mapCmd_[CmdRxSensorsEnable] = Cmd_RxSensorsEnable;
  mapCmd_[CmdTxSensorsEnable] = Cmd_TxSensorsEnable;
  mapCmd_[CmdRxSensors]    = Cmd_RxSensors;
  mapCmd_[CmdTxSensors]    = Cmd_TxSensors;
  mapCmd_[CmdAgcMode]      = Cmd_AgcMode;
  mapCmd_[CmdAgcGain]      = Cmd_AgcGain;
  mapCmd_[CmdLock]         = Cmd_Lock;

  m_jttyDrainTimer = new QTimer {this};
  m_jttyDrainTimer->setInterval (25);
  connect (m_jttyDrainTimer, &QTimer::timeout, this, &TCITransceiver::poll_jtty_drain);
}

void TCITransceiver::onConnected()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  inConnected = true;
  CAT_TRACE ("TCITransceiver entered TCI onConnected and inConnected==true\n");
}

void TCITransceiver::onDisconnected()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  abort_split_wait ();
  inConnected = false;
  receive_discontinuity (JttyReceiveReason::InputError);
  CAT_TRACE ("TCITransceiver entered TCI onDisonnected and inConnected==false\n");
}


void TCITransceiver::onError(QAbstractSocket::SocketError err)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  abort_split_wait ();
  receive_discontinuity (JttyReceiveReason::InputError);
  qDebug() << "WebInThread::onError";
  CAT_TRACE ("TCITransceiver entered TCI onError and ErrorNumber is " + QString::number(err) + '\n');
  auto const error_index = static_cast<int> (err);
  auto const error_name = error_index >= 0 && error_index < errortable.size ()
    ? errortable.at (error_index)
    : tr ("UnknownSocketError");
  error_ = tr ("TCI websocket error: %1").arg (error_name);
}

int TCITransceiver::do_start ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  ++split_session_;
  abort_split_wait ();
  if (tci_audio_) QThread::currentThread()->setPriority(QThread::HighPriority);
  CAT_TRACE ("TCITransceiver entered TCI do_start and tci_Ready is " + QString::number(tci_Ready) + '\n');
  qDebug () << "qDebug says do_start tci_Ready is: " << tci_Ready;
  if (wrapped_) wrapped_->start (0);
  url_.setUrl("ws://" + server_);
  if (url_.host() == "") url_.setHost("localhost");
  if (url_.port() == -1) url_.setPort(40001);

  if (!commander_) {
    commander_ = new QWebSocket {QString {}, QWebSocketProtocol::VersionLatest, this};
    CAT_TRACE ("TCITransceiver entered TCI do_start and commander created\n");
    connect(commander_,SIGNAL(connected()),this,SLOT(onConnected()));
    connect(commander_,SIGNAL(disconnected()),this,SLOT(onDisconnected()));
    connect(commander_,SIGNAL(binaryMessageReceived(QByteArray)),this,SLOT(onBinaryReceived(QByteArray)));
    connect(commander_,SIGNAL(textMessageReceived(QString)),this,SLOT(onMessageReceived(QString)));
    connect(commander_,SIGNAL(error(QAbstractSocket::SocketError)),this,SLOT(onError(QAbstractSocket::SocketError)));
  }
  if (!tci_loop1_) {
    tci_loop1_ = new QEventLoop  {this};
  }
  if (!tci_timer1_) {
    tci_timer1_ = new QTimer {this};
    tci_timer1_ -> setSingleShot(true);
    connect( tci_timer1_, &QTimer::timeout, tci_loop1_, &QEventLoop::quit);
    connect( this, &TCITransceiver::tci_done1, tci_loop1_, &QEventLoop::quit);
  }
  if (!tci_loop2_) {
    tci_loop2_ = new QEventLoop  {this};
  }
  if (!tci_timer2_) {
    tci_timer2_ = new QTimer {this};
    tci_timer2_ -> setSingleShot(true);
    connect( tci_timer2_, &QTimer::timeout, tci_loop2_, &QEventLoop::quit);
    connect( this, &TCITransceiver::tci_done2, tci_loop2_, &QEventLoop::quit);
  }
  if (!tci_loop3_) {
    tci_loop3_ = new QEventLoop  {this};
  }
  if (!tci_timer3_) {
    tci_timer3_ = new QTimer {this};
    tci_timer3_ -> setSingleShot(true);
    connect( tci_timer3_, &QTimer::timeout, tci_loop3_, &QEventLoop::quit);
    connect( this, &TCITransceiver::tci_done3, tci_loop3_, &QEventLoop::quit);
  }
  if (!tci_loop4_) {
    tci_loop4_ = new QEventLoop  {this};
  }
  if (!tci_timer4_) {
    tci_timer4_ = new QTimer {this};
    tci_timer4_ -> setSingleShot(true);
    connect( tci_timer4_, &QTimer::timeout, tci_loop4_, &QEventLoop::quit);
    connect( this, &TCITransceiver::tci_done4, tci_loop4_, &QEventLoop::quit);
  }
  if (!tci_loop5_) {
    tci_loop5_ = new QEventLoop  {this};
  }
  if (!tci_timer5_) {
    tci_timer5_ = new QTimer {this};
    tci_timer5_ -> setSingleShot(true);
    connect (tci_timer5_, &QTimer::timeout, this, [this] {
      split_wait_expired_ = true;
      tci_loop5_->quit ();
    });
    connect( this, &TCITransceiver::tci_done5, tci_loop5_, &QEventLoop::quit);
  }
  if (!split_correction_throttle_) {
    split_correction_throttle_ = new QTimer {this};
    split_correction_throttle_->setSingleShot (true);
  }
  if (!tci_loop6_) {
    tci_loop6_ = new QEventLoop  {this};
  }
  if (!tci_timer6_) {
    tci_timer6_ = new QTimer {this};
    tci_timer6_ -> setSingleShot(true);
    connect( tci_timer6_, &QTimer::timeout, tci_loop6_, &QEventLoop::quit);
    connect( this, &TCITransceiver::tci_done6, tci_loop6_, &QEventLoop::quit);
  }
  if (!tci_loop7_) {
      tci_loop7_ = new QEventLoop  {this};
  }
  if (!tci_timer7_) {
      tci_timer7_ = new QTimer {this};
      tci_timer7_ -> setSingleShot(true);
      connect( tci_timer7_, &QTimer::timeout, tci_loop7_, &QEventLoop::quit);
      connect( this, &TCITransceiver::tci_done7, tci_loop7_, &QEventLoop::quit);
  }
  if (!tci_loop8_) {
      tci_loop8_ = new QEventLoop  {this};
  }
  if (!tci_timer8_) {
      tci_timer8_ = new QTimer {this};
      tci_timer8_ -> setSingleShot(true);
      connect( tci_timer8_, &QTimer::timeout, tci_loop8_, &QEventLoop::quit);
      connect( this, &TCITransceiver::tci_done8, tci_loop8_, &QEventLoop::quit);
  }

  tx_fifo = 0; tx_top_ = true;
  tci_Ready = false;
  ESDR3 = false;
  HPSDR = false;
  stream_channels_supported_ = false;
  band_change = false;
  trxA = 0;
  trxB = 0;
  busy_rx_frequency_ = false;
  busy_mode_ = false;
  busy_other_frequency_ = false;
  tx_unconfirmed_ = 0;
  rx_unconfirmed_ = 0;
  busy_split_ = false;
  busy_drive_ = false;
  busy_PTT_ = false;
  busy_rx2_ = false;
  rx2_ = false;
  requested_rx2_ = false;
  started_rx2_ = false;
  split_ = false;
  requested_split_ = false;
  started_split_ = false;
  PTT_ = false;
  requested_PTT_ = false;
  mode_ = "";
  requested_mode_ = "";
  requested_rx_frequency_ = "";
  rx_frequency_ = "";
  requested_other_frequency_ = "";
  other_frequency_ = "";
  requested_drive_ = "";
  drive_ = "";
  level_ = -54;
  txAtten = 45;
  power_ = 0;
  swr_ = 0;
  m_bufferPos = 0;
  m_downSampleFactor =4;
  m_ns = 999;
  audio_ = false;
  requested_stream_audio_ = false;
  stream_audio_ = false;
  _power_ = false;
  CAT_TRACE ("TCITransceiver entered TCI do_start and url " + url_.toString() + " rig_power:" + QString::number(rig_power_) + " rig_power_off:" + QString::number(rig_power_off_) + " tci_audio:" + QString::number(tci_audio_) + " do_snr:" + QString::number(do_snr_) + " do_pwr:" + QString::number(do_pwr_) + '\n');
  QElapsedTimer startup_elapsed;
  startup_elapsed.start ();
  commander_->open (url_);
  mysleep7(2000);
  busy_split_ = true;
  send_split (false, false);
  busy_split_ = false;
  if (error_.isEmpty()) {
    tci_Ready = true;
    if (!_power_) {
      qint64 power_deadline_ms = 2000;
      if (rig_power_) {
        rig_power(true);
        power_deadline_ms = startup_elapsed.elapsed () + 1000;
      }
      // Readiness can precede power state in a later WebSocket message.
      while (!_power_ && inConnected && error_.isEmpty ()) {
        auto const remaining_ms = power_deadline_ms - startup_elapsed.elapsed ();
        if (remaining_ms <= 0) break;
        mysleep7 (static_cast<int> (remaining_ms));
      }
      if (!inConnected || !error_.isEmpty ()) {
        tci_Ready = false;
        throw error {error_.isEmpty ()
          ? tr ("TCI connection closed during startup") : error_};
      }
      if (!_power_) {
        tci_Ready = false;
        throw error {rig_power_ ? tr ("TCI SDR could not be switched on")
                               : tr ("TCI SDR is not switched on")};
      }
    }
    tci_Ready = true;
    if (rx_ == "1" && !rx2_) {
      rx2_enable (true);
      if (!rx2_) {
        tci_Ready = false;
        throw error {tr ("TCI RX2 could not be enabled")};
      }
    }
    if (tci_audio_) {
      stream_audio (true);
      mysleep7(500);
      if (!stream_audio_) {
        tci_Ready = false;
        throw error {tr ("TCI Audio could not be switched on")};
      }
    }
    if (ESDR3) {
      const QString cmd = CmdRxSensorsEnable + SmDP + (do_snr_ ? "true" : "false") + SmCM + "500" +  SmTZ;
      sendTextMessage(cmd);
    } else if (do_snr_) {
      const QString cmd = CmdSmeter + SmDP + rx_ + SmCM + "0" +  SmTZ;
      sendTextMessage(cmd);
    }
    do_poll ();
    if (ESDR3) {
      const QString cmd = CmdTxSensorsEnable + SmDP + (do_pwr_ ? "true" : "false") + SmCM + "500" +  SmTZ;
      sendTextMessage(cmd);
    }
    if (stream_audio_) do_audio(true);

    CAT_TRACE ("TCITransceiver started\n");
    return 0;
  } else {
    CAT_TRACE("TCITransceiver not started with error " + error_ + '\n');

    if (error_.isEmpty())
      throw error {tr ("TCI could not be opened")};
    else
      throw error {error_};
  }
}

void TCITransceiver::do_stop ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  abort_split_wait ();
  auto const session = split_session_;
  if (m_state != Idle) do_modulator_stop (true);
  bool const endingContinuous = m_receivePolicy == ReceivePolicy::ContinuousJtty;
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty) audio_ = false;
  receive_discontinuity (JttyReceiveReason::SourceChanged);
  m_receivePolicy = ReceivePolicy::Timed;
  m_receiveContext = 0;
  m_jttyPublisher.setContext (0);
  if (endingContinuous) Q_EMIT continuousReceptionStopped (m_jttyPublisher.mailbox ());
  CAT_TRACE ("TCITransceiver TCI close\n");
  if (!commander_) return;
  // A failure can close the connection with the radio keyed, or with a key-down that the server has
  // not carried out yet; nothing can unkey it afterwards.
  if (PTT_ || requested_PTT_) sendTextMessage (CmdTrx + SmDP + rx_ + SmCM + "false" + SmTZ);
  if (stream_audio_ && tci_Ready && inConnected && _power_) {
    stream_audio (false);
    mysleep7(500);
    CAT_TRACE ("TCI audio closed\n");
  }
  if (tci_Ready && inConnected && _power_) {
    requested_other_frequency_ = "";
    requested_split_ = false;
    for (bool indexed : {false, true}) {
      auto const lifecycle = split_lifecycle_;
      auto const report = split_report_serial_;
      send_split (false, indexed);
      sendTextMessage (CmdSplitEnable + SmDP + rx_ + SmTZ);
      wait_for_split (false, report, lifecycle);
      if (session != split_session_) return;
    }
    if (!started_rx2_ && rx2_) {
      rx2_enable (false);
    }
  }
  if (_power_ && rig_power_off_ && tci_Ready && inConnected) {
    rig_power(false);
    mysleep1(500);
    CAT_TRACE ("TCI power down\n");
  }
  tci_Ready = false;
  if (commander_)
  {
    if (inConnected) commander_->close(QWebSocketProtocol::CloseCodeNormal,"end");
    inConnected = false;
    delete commander_, commander_ = nullptr;
    CAT_TRACE ("deleted commander & closed websocket & deleted:");
  }
  // The wait helpers are parent-owned and reused when the adapter restarts.
  if (tci_timer1_)
  {
    if (tci_timer1_->isActive()) tci_timer1_->stop();
    CAT_TRACE ("timer1 ");
  }
  if (tci_loop1_)
  {
    tci_loop1_->quit();
    CAT_TRACE ("loop1 ");
  }
  if (tci_timer2_)
  {
    if (tci_timer2_->isActive()) tci_timer2_->stop();
    CAT_TRACE ("timer2 ");
  }
  if (tci_loop2_)
  {
    tci_loop2_->quit();
    CAT_TRACE ("loop2 ");
  }
  if (tci_timer3_)
  {
    if (tci_timer3_->isActive()) tci_timer3_->stop();
    CAT_TRACE ("timer3 ");
  }
  if (tci_loop3_)
  {
    tci_loop3_->quit();
    CAT_TRACE ("loop3 ");
  }
  if (tci_timer4_)
  {
    if (tci_timer4_->isActive()) tci_timer4_->stop();
    CAT_TRACE ("timer4 ");
  }
  if (tci_loop4_)
  {
    tci_loop4_->quit();
    CAT_TRACE ("loop4 ");
  }
  if (tci_timer5_)
  {
    if (tci_timer5_->isActive()) tci_timer5_->stop();
    CAT_TRACE ("timer5 ");
  }
  if (tci_loop5_)
  {
    tci_loop5_->quit();
    CAT_TRACE ("loop5 ");
  }
  if (tci_timer6_)
  {
    if (tci_timer6_->isActive()) tci_timer6_->stop();
    CAT_TRACE ("timer6 ");
  }
  if (tci_loop6_)
  {
    tci_loop6_->quit();
    CAT_TRACE ("loop6 ");
  }
  if (tci_timer7_)
  {
      if (tci_timer7_->isActive()) tci_timer7_->stop();
      CAT_TRACE ("timer7 ");
  }
  if (tci_loop7_)
  {
      tci_loop7_->quit();
      CAT_TRACE ("loop7 ");
  }
  if (tci_timer8_)
  {
      if (tci_timer8_->isActive()) tci_timer8_->stop();
      CAT_TRACE ("timer8 ");
  }
  if (tci_loop8_)
  {
      tci_loop8_->quit();
      CAT_TRACE ("loop8 ");
  }

  if (wrapped_) wrapped_->stop ();
  CAT_TRACE ("& closed TCITransceiver\n");
}

void TCITransceiver::onMessageReceived(const QString &str)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  qDebug() << "From WEB" << str;
  for (auto const& command : TciProtocol::parse_frame (str)) {
    auto const& args = command.args;
    Tci_Cmd const idCmd = mapCmd_.value (command.name, Cmd_Unknown);
    if (idCmd != Cmd_Power && idCmd != Cmd_SWR && idCmd != Cmd_Smeter && idCmd != Cmd_AppFocus && idCmd != Cmd_RxSensors && idCmd != Cmd_TxSensors) { printf("%s TCI message received:|%s| ",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),str.toStdString().c_str()); printf("idCmd : %d args : %s\n",idCmd,args.join("|").toStdString().c_str());}
    qDebug() << command.name << idCmd;
    if (idCmd <=0) continue;

    switch (idCmd) {
      case Cmd_Smeter:
        if (!has_required_args (args, 3)) break;
        if(args.at(0)==rx_ && args.at(1) == "0") level_ = args.at(2).toInt() + 73;
        break;
      case Cmd_RxSensors:
        if (!has_required_args (args, 2)) break;
        if(args.at(0)==rx_) level_ = args.at(1).split(".")[0].toInt() + 73;
        printf("Smeter=%d\n",level_);
        break;
      case Cmd_TxSensors:
        if (!has_required_args (args, 5)) break;
        if(args.at(0)==rx_) {
          int power;
          int swr;
          if (!decimal_tenths (args.at (3), &power) ||
              !decimal_tenths (args.at (4), &swr)) break;
          power_ = power;
          swr_ = swr;
          printf("Power=%d SWR=%d\n",power_,swr_);
        }
        break;
      case Cmd_SWR:
        if (!has_required_args (args, 1)) break;
        printf("%s Cmd_SWR : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        {
          int swr;
          if (!decimal_tenths (args.at (0), &swr)) break;
          swr_ = swr;
        }
        break;
      case Cmd_Power:
        if (!has_required_args (args, 1)) break;
        {
          int power;
          if (!decimal_tenths (args.at (0), &power)) break;
          power_ = power;
        }
        printf("%s Cmd_Power : %s %d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str(),power_);
        break;
      case Cmd_VFO:
      {
        printf("%s Cmd_VFO : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        printf("band_change:%d busy_other_frequency_:%d timer1_remaining:%d timer2_remaining:%d",band_change,busy_other_frequency_,tci_timer7_->remainingTime(),tci_timer2_->remainingTime());
        if (!has_required_args (args, 1) || args.at (0) != rx_) break;
        if (!has_required_args (args, 3)
            || (args.at (1) != "0" && args.at (1) != "1"))
          {
            error_ = tr ("TCI sent an invalid VFO frequency");
            CAT_TRACE (error_);
            break;
          }
        Frequency received_frequency;
        if (!TciProtocol::parse_frequency (args.at (2), &received_frequency))
          {
            error_ = tr ("TCI sent an invalid VFO frequency");
            CAT_TRACE (error_ + ": " + args.at (2));
            break;
          }
        auto const received_frequency_text = QString::number (received_frequency);
        if(args.at(1) == "0") {
          rx_frequency_ = received_frequency_text;
          update_rx_frequency (received_frequency, RigFrequency::Basis::Readback);
          CAT_TRACE("Rx VFO Frequency from SDR is :");
          CAT_TRACE(rx_frequency_);
          if (!tci_Ready && requested_rx_frequency_.isEmpty()) requested_rx_frequency_ = rx_frequency_;
          if (busy_rx_frequency_ && rx_frequency_ == requested_rx_frequency_) {
            printf (" cmdvfo0 done1");
            tci_done7();
          } else if (!tci_timer2_->isActive() && split_) {
            printf (" cmdvfo0 timer2 start 210");
            tci_timer2_->start(210);
          }
        }
        else {
          other_frequency_ = received_frequency_text;
          if (split_ || busy_other_frequency_)
            update_other_frequency (received_frequency, RigFrequency::Basis::Readback);
          CAT_TRACE("Tx VFO (other) Frequency from SDR is :");
          CAT_TRACE(other_frequency_);
          if (!tci_Ready && requested_other_frequency_.isEmpty()) requested_other_frequency_ = other_frequency_;
          if (band_change && tci_timer7_->isActive()) {
            printf (" cmdvfo1 done1");
            band_change = false;
            tci_timer2_->start(210);
          } else if (busy_other_frequency_ && other_frequency_ == requested_other_frequency_) {
            printf (" cmdvfo1 done2");
            tci_done2();
          } else if (tci_timer2_->isActive() && !busy_other_frequency_) {
            printf (" cmdvfo1 timer2 reset 210");
            tci_timer2_->start(210);
          } else if (other_frequency_ != requested_other_frequency_ && tci_Ready && split_
                     && !busy_other_frequency_ && !tci_timer2_->isActive()) {
            printf (" cmdvfo1 timer2 start 210");
            tci_timer2_->start(210);
          }
        }
        break;
      }
      case Cmd_Mode:
        printf("%s Cmd_Mode : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 2)) break;
        if(args.at(0)==rx_) {
          if ((ESDR3 || HPSDR) && args.at(1) == "0") {
            if (!has_required_args (args, 3)) break;
            mode_ = TciProtocol::to_ascii_lower (args.at(2));
          } else {
            mode_ = TciProtocol::to_ascii_lower (args.at(1));
          }
          observe_mode (get_mode ());
          if (busy_mode_ && (requested_mode_.isEmpty() || requested_mode_ == mode_)) {
            tci_done8();
          }
        }
        break;
      case Cmd_SplitEnable:
        printf("%s Cmd_SplitEnable : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 2)) break;
        if(args.at(0)==rx_) {
          bool enabled {false};
          if (!TciProtocol::parse_bool (args.at(1), &enabled)) break;
          split_ = enabled;
          ++split_report_serial_;
          if (!tci_Ready) {started_split_ = split_;}
          else if (busy_split_) {
            if (requested_split_ == split_) tci_done5();
          }
          else if (requested_split_ != split_ && !split_correction_throttle_->isActive()) {
            split_correction_throttle_->start(210);
            send_split (requested_split_);
          }
        }
        break;
      case Cmd_Drive:
        printf("%s Cmd_Drive : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if ((!ESDR3 && !HPSDR && !has_required_args (args, 1)) || ((ESDR3 || HPSDR) && !has_required_args (args, 2))) break;
        if((!ESDR3 && !HPSDR) || args.at(0)==rx_) {
          if (ESDR3 || HPSDR) drive_ = args.at(1); else drive_ = args.at(0);
          if (requested_drive_.isEmpty()) requested_drive_ = drive_;
          busy_drive_ = false;
        }
        break;
      case Cmd_Volume:
        break;
      case Cmd_Trx:
        printf("%s Cmd_Trx : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 2)) break;
        if(args.at(0)==rx_) {
          bool active {false};
          if (!TciProtocol::parse_bool (args.at(1), &active)) break;
          PTT_ = active;
          if (tci_Ready && requested_PTT_ == PTT_) tci_done3();
          else if (tci_Ready && !PTT_) {
            requested_PTT_ = PTT_;
            update_PTT(PTT_);
            power_ = 0; if (do_pwr_) update_power (0);
            swr_ = 0; if (do_pwr_) update_swr (0);
          }
        }
        break;
      case Cmd_AudioStart:
        printf("%s Cmd_AudioStart : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 1)) break;
        if(args.at(0)==rx_) {
          stream_audio_ = true;
          if (tci_Ready) {
            printf ("cmdaudiostart done1\n");
            tci_done7();
          }
        }
        break;
      case Cmd_RxEnable:
        printf("%s Cmd_RxEnable : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 2)) break;
        if(args.at(0)=="1") {
          bool enabled {false};
          if (!TciProtocol::parse_bool (args.at(1), &enabled)) break;
          rx2_ = enabled;
          if(!tci_Ready) {requested_rx2_ = rx2_; started_rx2_ = rx2_;}
          else if (tci_Ready && busy_rx2_ && requested_rx2_ == rx2_) {
            tci_done4();
          }
        }
        break;
      case Cmd_AudioStop:
        printf("%s CmdAudioStop : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 1)) break;
        if(args.at(0)==rx_) {
          stream_audio_ = false;
          if (tci_Ready) {
            printf ("cmdaudiostop done1\n");
            tci_done7();
          }
        }
        break;
      case Cmd_Start:
        printf("%s CmdStart : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        _power_ = true;
        printf ("cmdstart done1\n");
        if (tci_Ready) {
          tci_done7();
        }
        break;
      case Cmd_Stop:
        printf("%s CmdStop : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (split_wait_active_ && busy_split_) {
          powered_off_split_lifecycle_ = split_lifecycle_;
          abort_split_wait ();
        }
        if (tci_Ready && PTT_) {
          PTT_ = false;
          requested_PTT_ = PTT_;
          update_PTT(PTT_);
          power_ = 0; if (do_pwr_) update_power (0);
          swr_ = 0; if (do_pwr_) update_swr (0);
          m_state = Idle;
          if (m_jttyDrainTimer && m_jttyDrainTimer->isActive ()) m_jttyDrainTimer->stop ();
          Q_EMIT tci_mod_active(m_state != Idle);
        }
        _power_ = false;
        if (tci_timer1_->isActive()) {
          printf ("cmdstop done1\n");
          tci_done1();
        } else {
          tci_Ready = false;
        }
        break;
      case Cmd_Version:
        printf("%s CmdVersion : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 1)) break;
        if (TciProtocol::equals_ascii_case_insensitive (args.at (0), QLatin1String {"ExpertSDR3"})) {
          ESDR3 = true;
          tx_top_ = true;
        }
        else if (TciProtocol::equals_ascii_case_insensitive (args.at (0), QLatin1String {"Thetis"})) {
          HPSDR = true;
        }
        stream_channels_supported_ = has_required_args (args, 2)
          && TciStream::protocol_has_channels (args.at (1));
        break;
      case Cmd_Device:
        printf("%s CmdDevice : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        if (!has_required_args (args, 1)) break;
        if ((TciProtocol::equals_ascii_case_insensitive (args.at (0), QLatin1String {"SunSDR2DX"})
             || TciProtocol::equals_ascii_case_insensitive (args.at (0), QLatin1String {"SunSDR2PRO"}))
            && !ESDR3) tx_top_ = false;
        printf ("tx_top_:%d\n",tx_top_);
        break;
      case Cmd_Ready:
        printf("%s CmdReady : %s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),args.join("|").toStdString().c_str());
        tci_done7();
        break;

      default:
        break;
    }
  }
}

void TCITransceiver::sendTextMessage(const QString &message)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  if (inConnected) {
    commander_->sendTextMessage(message);
    CAT_TRACE ("TCI Command Sent: " + message + '\n');
  }
}

void TCITransceiver::onBinaryReceived(const QByteArray &data)
{
  Q_ASSERT (QThread::currentThread () == thread ());
  auto const pStream = TciStream::read_header (data);
  if (!pStream) {
    return;
  }

  if (pStream->type == TciStream::IqStream){
    if (!TciStream::has_complete_float_payload (data, pStream->length)) {
      return;
    }
    bool tx = false;
    if (pStream->receiver == 0){
      tx = trxA == 0;
      trxA = 1;
    }
    if (pStream->receiver == 1) {
      tx = trxB == 0;
      trxB = 1;
    }
    printf("sendIqData\n");
    static auto const iqSignal = QMetaMethod::fromSignal (&TCITransceiver::sendIqData);
    if (isSignalConnected (iqSignal)) {
      QVarLengthArray<float> samples (pStream->length);
      std::memcpy (samples.data (), data.constData () + TciStream::HeaderSize,
                   pStream->length * sizeof (float));
      emit sendIqData (pStream->receiver, pStream->length, samples.data (), tx);
    }
    qDebug() << "IQ" << data.size() << pStream->length;
  } else if (pStream->type == TciStream::RxAudioStream && audio_  && pStream->receiver == rx_.toUInt()) {
    if (!TciStream::has_complete_float_payload (data, pStream->length)) {
      receive_discontinuity (JttyReceiveReason::InputError);
      return;
    }
    writeAudioData (data.constData () + TciStream::HeaderSize, pStream->length);
  } else if (pStream->type == TciStream::TxChrono) {
    Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver received request"),
                               data.size (), TciStream::HeaderSize);
    if (pStream->receiver != rx_.toUInt()) {
      Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver rejected receiver %1 (expected %2)")
                                 .arg (pStream->receiver).arg (rx_.toUInt ()),
                                 data.size (), TciStream::HeaderSize);
      return;
    }
    quint32 channels;
    if (!TciStream::valid_tx_chrono (*pStream, stream_channels_supported_,
                                     audioSampleRate, &channels)) {
      Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver rejected request header "
                                                "(rate=%1/%2 format=%3 codec=%4 length=%5 channels=%6 channelField=%7)")
                                 .arg (pStream->sampleRate).arg (audioSampleRate).arg (pStream->format)
                                 .arg (pStream->codec).arg (pStream->length).arg (pStream->channels)
                                 .arg (stream_channels_supported_),
                                 data.size (), TciStream::HeaderSize);
      return;
    }
    Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver validated request"),
                               data.size (), TciStream::HeaderSize);

    qint64 generatedScalars {0};
    {
      std::unique_lock<std::mutex> lock {mtx_};
      tx_fifo += 1; tx_fifo &= 7;
      if (!TciStream::prepare_tx_audio_frame (&m_tx1[tx_fifo], *pStream, channels)) {
        lock.unlock ();
        Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver could not frame reply"), 0,
                                   TciStream::HeaderSize + pStream->length * sizeof (float));
        return;
      }

      auto * response = TciStream::header (&m_tx1[tx_fifo]);
      auto * payload = TciStream::float_payload (&m_tx1[tx_fifo]);
      auto generated = readAudioData (payload, response->length, channels, txAtten);
      generatedScalars = generated;
      if (generated < response->length) {
        generatedScalars += readAudioData (payload + generated,
                                           response->length - generated,
                                           channels, txAtten);
      }
      tx_fifo2 = tx_fifo;
    }

    auto const& reply = m_tx1[tx_fifo2];
    auto const reply_size = reply.size ();
    if (!inConnected) {
      Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver disconnected before reply"),
                                 0, reply_size);
      return;
    }
    auto const sent = commander_->sendBinaryMessage (reply);
    Q_EMIT txChronoDiagnostic (QStringLiteral ("transceiver reply send"), sent, reply_size);
    if (sent != reply_size) {
      return;
    }

    // A generated source frame is committed only when its containing WebSocket
    // response is sent completely; protocol padding past the source extent is
    // not evidence that omitted source audio reached the radio.
    qint64 const frames = TxEvidence::interleavedFrameCount (generatedScalars,
                                                             int (channels));
    m_tciSuccessfullyWrittenFrames += frames;
    emit_tci_playout_snapshot (false, m_state == Idle);
  }
}

void TCITransceiver::enqueue_jtty_pcm (QByteArray const& samples,
                                       TxAudioQueueEpoch epoch,
                                       qint64 enqueueId) noexcept
{
  if (samples.isEmpty () || samples.size () % int (sizeof (qint16)))
    {
      Q_EMIT jtty_enqueue_failed (
        epoch, enqueueId, TxAudioQueueEnqueueFailure::Capacity);
      return;
    }

  qint64 const count = samples.size () / int (sizeof (qint16));
  qint16 const * pcm = reinterpret_cast<qint16 const *> (samples.constData ());
  auto const result = m_txAudioQueue.enqueue (pcm, count, epoch);
  if (!result.accepted)
    {
      if (epoch == result.progress.epoch)
        {
          CAT_WARNING ("JTTY TCI transmit FIFO overflow; rejecting PCM enqueue\n");
        }
      else
        {
          CAT_DEBUG ("JTTY TCI transmit queue epoch changed; rejecting stale PCM enqueue\n");
        }
      Q_EMIT jtty_enqueue_failed (epoch, enqueueId, result.failure);
      return;
    }
  Q_EMIT jtty_enqueue_accepted (enqueueId, count, result.progress);
}

void TCITransceiver::clear_jtty_pcm (TxAudioQueueEpoch epoch) noexcept
{
  m_txAudioQueue.clear (epoch);
  // PCM enqueue and TxChrono consumption both run on this rig thread.
  m_txAudioQueue.applyPendingReset ();
}

void TCITransceiver::poll_jtty_drain ()
{
  // TCI audio is pulled while responding to TxChrono packets. Emitting the
  // completion signal here keeps Qt work out of that packet/audio path.
  if (m_state == Idle || m_tuning || m_txMode != "JTTY") return;
  auto const current = m_txAudioQueue.progress ();
  if (current.epoch.isValid ()
      && (current.epoch != m_jttyLastProgress.epoch
          || current.served_samples != m_jttyLastProgress.served_samples
          || current.total_samples != m_jttyLastProgress.total_samples))
    {
      m_jttyLastProgress = current;
      Q_EMIT jtty_progress (current);
    }
  auto const drain = m_txAudioQueue.takeDrainReady ();
  if (drain.ready)
    {
      Q_EMIT jtty_drained (drain);
    }
}

void TCITransceiver::clear ()
{
  m_receiveAudioProducer.reset (m_period);
  m_bufferPos = 0;
}

quint32 TCITransceiver::writeAudioData (char const * data, qint32 maxSize)
{
  if (dec_data_input_blocked ())
    {
      receive_discontinuity (JttyReceiveReason::Replay);
      return maxSize;
    }

  QVector<qint64> frame_counts;
  QVector<ReceiveAudio> audio;
  bool continuousNotify = false;
  bool const continuous = m_receivePolicy == ReceivePolicy::ContinuousJtty;
  qint64 const now = utc_msecs ();
  qint64 const packetFrames = maxSize / static_cast<qint32> (rxChannels);
  qint64 const packetDurationMs = audioSampleRate
    ? qRound64 (1000.0 * packetFrames / audioSampleRate) : 0;
  qint64 const packetStartUtc = now - packetDurationMs;
  qint64 ms0 = now % 86400000;
  unsigned mstr = continuous ? 0 : ms0 % int(1000.0*m_period);

  if(data == NULL) {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return maxSize;
    if(!continuous && mstr < m_lastPeriodOffsetMs/2) { //When mstr has wrapped around to 0, restart the buffer
      clear ();
    }
    m_lastPeriodOffsetMs=mstr;
    return maxSize;    // we drop any data past the end of the buffer on
    // the floor until the next period starts
  }

  double const receiveGain = std::pow (10.0, 0.05 * rxAtten);

  {
    QMutexLocker lock {&dec_data_mutex ()};
    auto& producer = m_receiveAudioProducer.data ();
    if (dec_data_input_blocked ()) {
      receive_discontinuity (JttyReceiveReason::Replay);
      return maxSize;
    }

    if(!continuous && mstr < m_lastPeriodOffsetMs/2) { //When mstr has wrapped around to 0, restart the buffer
      clear ();
    }
    m_lastPeriodOffsetMs=mstr;
    if (continuous) continuousNotify = m_jttyPublisher.begin (packetStartUtc);

    // no torn frames
    if (maxSize < 0) return 0;
    Q_ASSERT (!(maxSize % static_cast<qint32> (rxChannels)));

    // these are in terms of input frames (not down sampled)
    auto const initialFrames = m_receiveAudioProducer.frames ();
    qint64 const remainingD2Frames = (initialFrames >= 0 && initialFrames < d2Capacity)
      ? d2Capacity - initialFrames : 0;
    size_t const inputFrames = static_cast<size_t> (maxSize / static_cast<qint32> (rxChannels));
    size_t const framesAcceptable (continuous
      ? inputFrames
      : static_cast<size_t> (remainingD2Frames) * m_downSampleFactor);
    size_t const framesAccepted (qMin (inputFrames, framesAcceptable));

    if (framesAccepted < inputFrames) {
      qDebug () << "dropped " << inputFrames - framesAccepted
               << " frames of data on the floor!"
               << m_receiveAudioProducer.frames () << mstr;
    }

    for (size_t remaining = framesAccepted; remaining; ) {
      if (!continuous
          && (m_receiveAudioProducer.frames () < 0
              || m_receiveAudioProducer.frames () >= d2Capacity)) {
        break;
      }
      size_t const numFramesProcessed (qMin (
        static_cast<size_t> (m_samplesPerFFT) * m_downSampleFactor - m_bufferPos, remaining));

      if(m_downSampleFactor > 1) {
        store (data + (framesAccepted - remaining) * rxChannels * sizeof (float),
              numFramesProcessed, &m_buffer[m_bufferPos], receiveGain);
        m_bufferPos += numFramesProcessed;

        if(m_bufferPos == static_cast<unsigned> (m_samplesPerFFT) * m_downSampleFactor) {
          qint32 framesToProcess (m_samplesPerFFT * m_downSampleFactor);
          qint32 framesAfterDownSample (m_samplesPerFFT);
          if (continuous) {
            fil4_state_ (m_buffer.data (), &framesToProcess, m_jttyOutput.data (),
                         &framesAfterDownSample, m_downsampleState.data ());
            continuousNotify = m_jttyPublisher.append (m_jttyOutput.data (), framesAfterDownSample)
              || continuousNotify;
          } else {
            auto const currentFrames = m_receiveAudioProducer.frames ();
            qint64 const remainingCapacity = (currentFrames >= 0 && currentFrames < d2Capacity)
              ? d2Capacity - currentFrames : 0;
            qint32 const maxInputFrames = static_cast<qint32> (std::min<qint64> (
              framesToProcess,
              remainingCapacity * std::min<qint64> (m_downSampleFactor, fil4DownSampleFactor)));
            framesToProcess = maxInputFrames - maxInputFrames % fil4DownSampleFactor;
            if (framesToProcess > 0) {
              framesAfterDownSample = framesToProcess / fil4DownSampleFactor;
              fil4_state_(&m_buffer[0], &framesToProcess,
                    &producer.d2[currentFrames],
                    &framesAfterDownSample, m_downsampleState.data ());
              m_receiveAudioProducer.setFrames (currentFrames + framesAfterDownSample);
            } else {
              qDebug() << "framesToProcess     = " << framesToProcess;
              qDebug() << "receive audio frames = " << m_receiveAudioProducer.frames ();
              qDebug() << "framesAfterDownSample" << framesAfterDownSample;
            }
          }
          if (!continuous
              && m_receiveAudioProducer.frames () > m_receiveAudioProducer.capturedEnd ()) {
            frame_counts << m_receiveAudioProducer.frames ();
            audio << m_receiveAudioProducer.capture (m_receiveAudioProducer.frames (), m_period);
          }
          m_bufferPos = 0;
        }

      } else if (continuous) {
        store (data + (framesAccepted - remaining) * rxChannels * sizeof (float),
              numFramesProcessed, m_jttyOutput.data () + m_bufferPos, receiveGain);
        m_bufferPos += numFramesProcessed;
        if (m_bufferPos == static_cast<unsigned> (m_samplesPerFFT)) {
          continuousNotify = m_jttyPublisher.append (m_jttyOutput.data (), m_bufferPos)
            || continuousNotify;
          m_bufferPos = 0;
        }
      } else {
        auto const currentFrames = m_receiveAudioProducer.frames ();
        size_t const availableFrames = (currentFrames >= 0 && currentFrames < d2Capacity)
          ? static_cast<size_t> (d2Capacity - currentFrames) : size_t {0};
        size_t const framesToStore = std::min (numFramesProcessed, availableFrames);
        if (framesToStore > 0) {
          store (data + (framesAccepted - remaining) * rxChannels * sizeof (float),
                framesToStore, &producer.d2[currentFrames], receiveGain);
          m_receiveAudioProducer.setFrames (currentFrames + static_cast<int> (framesToStore));
          m_bufferPos += framesToStore;
          if (m_bufferPos == static_cast<unsigned> (m_samplesPerFFT)) {
            if (m_receiveAudioProducer.frames () > m_receiveAudioProducer.capturedEnd ()) {
              frame_counts << m_receiveAudioProducer.frames ();
              audio << m_receiveAudioProducer.capture (m_receiveAudioProducer.frames (), m_period);
            }
            m_bufferPos = 0;
          }
        }
      }
      remaining -= numFramesProcessed;
    }
  }

  for (auto frames : frame_counts) {
    Q_EMIT tciframeswritten (frames);
  }
  for (auto const& block : audio) Q_EMIT receiveAudio (block);
  if (continuousNotify) Q_EMIT continuousAudioAvailable (m_jttyPublisher.mailbox ());

  return maxSize;    // we drop any data past the end of the buffer on
  // the floor until the next period starts
}

void TCITransceiver::rx2_enable (bool on)
{
  printf("%s TCI rx2_enable:%d->%d busy:%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),rx2_,on,busy_rx2_);
  if (busy_rx2_) return;
  requested_rx2_ = on;
  busy_rx2_ = true;
  const QString cmd = CmdRxEnable + SmDP + "1" + SmCM + (requested_rx2_ ? "true" : "false") + SmTZ;
  sendTextMessage(cmd);
  mysleep4(1000);
  busy_rx2_ = false;
}

void TCITransceiver::send_split (bool enabled, bool indexed)
{
  if (inConnected) last_sent_split_ = enabled;
  sendTextMessage (CmdSplitEnable + SmDP + (indexed ? rx_ + SmCM : QString {})
                   + (enabled ? "true" : "false") + SmTZ);
}

bool TCITransceiver::split_preparation_required () const
{
  // A matching report can precede our own outstanding opposite-state command.
  return requested_split_ != split_
    || (last_sent_split_ && *last_sent_split_ != requested_split_);
}

void TCITransceiver::abort_split_wait ()
{
  ++split_lifecycle_;
  last_sent_split_.reset ();
  busy_split_ = false;
  if (split_correction_throttle_) split_correction_throttle_->stop ();
  if (tci_timer5_) tci_timer5_->stop ();
  if (tci_loop5_) tci_loop5_->quit ();
}

TCITransceiver::SplitWait TCITransceiver::wait_for_split (bool desired, quint64 report, quint64 lifecycle)
{
  if (lifecycle != split_lifecycle_) return SplitWait::Aborted;
  if (!inConnected || !tci_Ready || !error_.isEmpty ()) return SplitWait::Aborted;
  if (split_wait_active_) return SplitWait::Reentered;
  split_wait_active_ = true;
  busy_split_ = true;
  split_wait_expired_ = false;
  tci_timer5_->start (split_confirm_timeout_ms_);
  SplitWait result;
  for (;;) {
    if (lifecycle != split_lifecycle_) {
      split_wait_active_ = false;
      // Teardown can invalidate the lifecycle again before this wait returns.
      return powered_off_split_lifecycle_ == lifecycle ? SplitWait::PoweredOff : SplitWait::Aborted;
    }
    if (!inConnected || !tci_Ready || !error_.isEmpty ()) {
      tci_timer5_->stop ();
      busy_split_ = false;
      split_wait_active_ = false;
      return SplitWait::Aborted;
    }
    if (split_report_serial_ > report && split_ == desired) {result = SplitWait::Observed; break;}
    if (split_wait_expired_) {result = SplitWait::Timeout; break;}
    // After thread quit, exec() refuses entry and the confirmation timer cannot fire.
    if (wait_exec (tci_loop5_) == -1 && lifecycle == split_lifecycle_) {
      result = SplitWait::Interrupted;
      break;
    }
  }
  tci_timer5_->stop ();
  busy_split_ = false;
  split_wait_active_ = false;
  return result;
}

qint64 TCITransceiver::monotonic_ms ()
{
  return std::chrono::duration_cast<std::chrono::milliseconds> (
    std::chrono::steady_clock::now ().time_since_epoch ()).count ();
}

// A missed VFO A, VFO B or split confirmation for the current request. While
// receiving it is retried; it is fatal when the miss matters for transmitting
// (fatal_now: about to transmit, fatal_while_keyed: already transmitting),
// after a lost connection or a transceiver error, and after repeated misses
// for the same target. A new target, or a miss long after the last one, starts
// a new count; a confirmation (including a late readback, or a request that
// is established because the radio is already there), turning split off, a
// fatal miss or a reconnect resets it.
bool TCITransceiver::miss_is_fatal (int& count, QString& target, qint64& time,
                                    QString const& current, bool fatal_now,
                                    bool fatal_while_keyed)
{
  auto const now = monotonic_ms ();
  if (target != current || now - time > miss_memory_ms)
    {
      target = current;
      count = 0;
    }
  time = now;
  if (fatal_now || (fatal_while_keyed && (PTT_ || state ().ptt ()))
      || !inConnected || !error_.isEmpty () || ++count >= max_unconfirmed)
    {
      count = 0;
      return true;
    }
  return false;
}

bool TCITransceiver::tx_miss_is_fatal (bool no_ignore)
{
  return miss_is_fatal (tx_unconfirmed_, tx_miss_target_, tx_miss_time_,
                        requested_other_frequency_, no_ignore && ptt_request_pending (), true);
}

// VFO A carries the transmission only when split is off: the radio's split
// state, or the keying command's while a PTT-on is requested.
bool TCITransceiver::rx_miss_is_fatal ()
{
  bool const transmits_on_vfo_a = ptt_request_pending () ? key_tx_frequency () == 0 : !split_;
  return miss_is_fatal (rx_unconfirmed_, rx_miss_target_, rx_miss_time_,
                        requested_rx_frequency_,
                        transmits_on_vfo_a && ptt_request_pending (), transmits_on_vfo_a);
}

TCITransceiver::SplitWait TCITransceiver::rig_split ()
{
  if (busy_split_ || split_wait_active_) return SplitWait::Reentered;
  auto const lifecycle = split_lifecycle_;
  auto const report = split_report_serial_;
  auto const desired = requested_split_;
  send_split (desired);
  sendTextMessage (CmdSplitEnable + SmDP + rx_ + SmTZ);
  auto const result = wait_for_split (desired, report, lifecycle);
  if (result == SplitWait::Interrupted)
    throw error {desired ? tr ("TCI failed to enable split") : tr ("TCI failed to disable split")};
  if (result == SplitWait::Observed) update_split (split_);
  return result;
}

void TCITransceiver::rig_power (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  printf("%s TCI rig_power:%d _power_:%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),on,_power_);
  if (on != _power_) {
    if (on) {
      const QString cmd = CmdStart + SmTZ;
      sendTextMessage(cmd);
    } else {
      const QString cmd = CmdStop + SmTZ;
      sendTextMessage(cmd);
    }
  }
}

void TCITransceiver::stream_audio (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  if (on != stream_audio_ && tci_Ready) {
    requested_stream_audio_ = on;
    if (on) {
      const QString cmd = CmdAudioStart + SmDP + rx_ + SmTZ;
      sendTextMessage(cmd);
    } else {
      const QString cmd = CmdAudioStop + SmDP + rx_ + SmTZ;
      sendTextMessage(cmd);
    }
  }
}

void TCITransceiver::do_audio (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  receive_discontinuity (on ? JttyReceiveReason::SourceChanged : m_inputStopReason);
  if (on) {
    QMutexLocker lock {&dec_data_mutex ()};
    m_bufferPos = 0;
    if (!dec_data_input_blocked ()) clear ();
  }
  audio_ = on;
  if (!on)
    {
      m_inputStopReason = JttyReceiveReason::MonitorStopped;
      if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
        Q_EMIT continuousReceptionStopped (m_jttyPublisher.mailbox ());
    }
}

void TCITransceiver::do_period (double period)
{
  TRACE_CAT ("TCITransceiver", period << state ());
  if (m_period != period)
    {
      QMutexLocker lock {&dec_data_mutex ()};
      m_period = period;
      if (m_receivePolicy == ReceivePolicy::Timed && !dec_data_input_blocked ()) clear ();
    }
}

void TCITransceiver::do_receive_policy (ReceivePolicy policy)
{
  if (policy == m_receivePolicy) return;
  bool const endingContinuous = m_receivePolicy == ReceivePolicy::ContinuousJtty;
  receive_discontinuity (JttyReceiveReason::ModeChanged);
  m_receivePolicy = policy;
  m_downsampleState.fill (0);
  QMutexLocker lock {&dec_data_mutex ()};
  clear ();
  if (endingContinuous) Q_EMIT continuousReceptionStopped (m_jttyPublisher.mailbox ());
}

void TCITransceiver::do_receive_context (quint64 context)
{
  if (context == m_receiveContext) return;
  receive_discontinuity (JttyReceiveReason::SourceChanged);
  m_receiveContext = context;
  m_jttyPublisher.setContext (context);
}

void TCITransceiver::receive_discontinuity (JttyReceiveReason reason)
{
  if (m_receivePolicy != ReceivePolicy::ContinuousJtty) return;
  bool notify = false;
  if (m_jttyPublisher.active () && m_bufferPos)
    {
      qint32 inputFrames = m_bufferPos - m_bufferPos % m_downSampleFactor;
      qint32 outputFrames = inputFrames / m_downSampleFactor;
      if (m_downSampleFactor > 1 && inputFrames)
        fil4_state_ (m_buffer.data (), &inputFrames, m_jttyOutput.data (),
                     &outputFrames, m_downsampleState.data ());
      notify = m_jttyPublisher.append (m_jttyOutput.data (), outputFrames);
    }
  notify = m_jttyPublisher.end (reason) || notify;
  m_bufferPos = 0;
  m_downsampleState.fill (0);
  if (notify) Q_EMIT continuousAudioAvailable (m_jttyPublisher.mailbox ());
}

void TCITransceiver::do_volume (qreal volume)
{
  rxAtten = volume;
}


void TCITransceiver::do_txvolume (qreal txvolume)
{
  txAtten = txvolume;
}

void TCITransceiver::do_blocksize (qint32 blocksize)
{
  TRACE_CAT ("TCITransceiver", blocksize << state ());
  if (blocksize <= 0 || size_t (blocksize) > max_buffer_size
      || blocksize == m_samplesPerFFT) return;
  // Finish partial continuous audio before changing the block's write boundary.
  receive_discontinuity (JttyReceiveReason::SourceChanged);
  m_bufferPos = 0;
  m_samplesPerFFT = blocksize;
}

// True during the Tx frequency operation (settle sleep, split wait, VFO B wait
// and the band-change sleep of a split-off request), during a VFO A wait
// without split (VFO A carries the transmission, by the radio's split state or
// by the keying command being simplex), and while a key-down or key-up command
// waits for its acknowledgement. A PTT-on that arrives in one of them is held
// until the set that is waiting returns, so the pre-key check runs on an idle
// rig and a PTT-on that follows a cancelled one is not lost.
bool TCITransceiver::ptt_on_must_wait (TransceiverState const& keying) const
{
  return tx_wait_active_ || split_wait_active_ || busy_PTT_
    || (busy_rx_frequency_ && (!split_ || keying.tx_frequency () == 0));
}

// A key-down or key-up command is waiting for its acknowledgement.
bool TCITransceiver::ptt_acknowledgement_pending () const
{
  return busy_PTT_;
}

// An established operation ends the run of misses for its path, however it
// was established.
void TCITransceiver::frequency_established (RigFrequency::Path path)
{
  if (path == RigFrequency::Path::Tx) tx_unconfirmed_ = 0;
  else rx_unconfirmed_ = 0;
}

void TCITransceiver::do_cancel_key_down ()
{
  // The server may be about to key the radio. Split is turned off next, which would put that
  // transmission on VFO A. While busy_PTT_ is set, do_ptt (false) sends nothing even if the
  // confirmation has just come in.
  if (commander_ && requested_PTT_ && (!PTT_ || busy_PTT_))
    sendTextMessage (CmdTrx + SmDP + rx_ + SmCM + "false" + SmTZ);
}

void TCITransceiver::do_ptt (bool on)
{
  TRACE_CAT ("TCITransceiver", on << state ());
  if (use_for_ptt_) {
    // Keying must not go out with an arrangement other than the one the
    // keying command asks for: confirm it first, or fail the rig before any
    // trx is sent. With a Tx frequency that is split on and VFO B at that
    // frequency; without one it is split off and VFO A at the key Rx
    // frequency. A split command of the opposite state that is still
    // outstanding counts as unconfirmed. A PTT-off arriving during a wait
    // cancels the keying, and the PTT-on request and the arrangement are both
    // checked again after the waits.
    auto const split_unverified = [this] (bool want) {
      return split_ != want || (last_sent_split_ && *last_sent_split_ != want);
    };
    auto const vfo_a_unverified = [this] {
      auto const key_rx = key_rx_frequency ();
      return vfo_command_frequency (key_rx) && string_to_frequency (rx_frequency_) != key_rx;
    };
    auto const unverified = [this, &split_unverified, &vfo_a_unverified] {
      auto const key_tx = key_tx_frequency ();
      if (key_tx == 0) return split_unverified (false) || vfo_a_unverified ();
      return vfo_command_frequency (key_tx)
        && (split_unverified (true) || string_to_frequency (other_frequency_) != key_tx);
    };
    if (on && on != PTT_ && tci_Ready && _power_ && unverified ())
      {
        // A state that arrives during a wait can accept a newer target, so
        // reconcile again, a few times at most.
        for (int round = 0; round < 3 && unverified (); ++round)
          {
            if (!ptt_request_pending ()) return;
            try {
              if (key_tx_frequency () != 0)
                invoke_tx_frequency (key_tx_frequency (), UNK, true);
              else
                {
                  if (split_unverified (false)) invoke_tx_frequency (0, UNK, true);
                  if (ptt_request_pending () && key_tx_frequency () == 0 && vfo_a_unverified ())
                    invoke_frequency (key_rx_frequency (), UNK, true);
                }
            } catch (error const&) {
              if (!ptt_request_pending () && inConnected && error_.isEmpty ()) return;
              throw;
            }
          }
        if (!ptt_request_pending ()) return;
        if (unverified ())
          {
            QString what;
            if (key_tx_frequency () == 0)
              what = split_unverified (false) ? tr ("TCI failed to disable split")
                                              : tr ("TCI failed set rxfreq");
            else
              what = split_unverified (true) ? tr ("TCI failed to enable split")
                                             : tr ("TCI failed set txfreq");
            CAT_TRACE("TCI keying not confirmed");
            throw error {what};
          }
      }
    if (on != PTT_) {
      if (!inConnected && !error_.isEmpty()) throw error {error_};
      else if (busy_PTT_ || !tci_Ready || !_power_) return;
      // The server can select the microphone if the requested stream has stopped.
      if (on && tci_audio_ && !stream_audio_)
        throw error {tr ("TCI audio stream is not active")};
      busy_PTT_ = true;
      requested_PTT_ = on;
      auto cmd = CmdTrx + SmDP + rx_ + SmCM + (on ? "true" : "false");
      if (on && tci_audio_) cmd += SmCM + "tci";
      sendTextMessage (cmd + SmTZ);
      mysleep3(1000);
      busy_PTT_ = false;
      if (requested_PTT_ == PTT_) {
        update_PTT(PTT_);
        if (PTT_ && do_snr_) {
          update_level (-54);
        } else {
          power_ = 0;
          if (do_pwr_) update_power (0);
          swr_ = 0;
          if (do_pwr_) update_swr (0);
        }
      } else {
        printf("%s TCI failed set ptt %d->%d\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),PTT_,requested_PTT_);
        error_ = tr ("TCI failed to set ptt");
        tci_Ready = false;
        throw error {tr ("TCI failed to set ptt")};
      }
    } else update_PTT(on);
  }
  else
  {
    TRACE_CAT ("TCITransceiver", "TCI should use PTT via CAT");
    throw error {tr ("TCI should use PTT via CAT")};
  }
}

void TCITransceiver::do_frequency (Frequency f, MODE m, bool no_ignore)
{
  qDebug() << no_ignore;
  TRACE_CAT ("TCITransceiver", f << state ());
  auto f_string = frequency_to_string (f);
  if (busy_rx_frequency_) {
    defer_frequency (RigFrequency::Path::Rx);
    return;
  } else {
    requested_rx_frequency_ = f_string;
    if (m != UNK) requested_mode_ = map_mode (m);
  }
  if (tci_Ready && _power_) {
    if ((rx_frequency_ != requested_rx_frequency_)) {
      busy_rx_frequency_ = true;
      band_change = TciProtocol::frequency_difference_exceeds (
        string_to_frequency (rx_frequency_), f, band_change_threshold_hz);
      const QString cmd = CmdVFO + SmDP + rx_ + SmCM + "0" + SmCM + requested_rx_frequency_ + SmTZ;
      if (vfo_command_frequency (f)) sendTextMessage(cmd);
      QElapsedTimer deadline;
      deadline.start ();
      while (string_to_frequency (rx_frequency_) != f && inConnected
             && error_.isEmpty ()) {
        auto const remaining = rx_confirm_timeout_ms_ - deadline.elapsed ();
        if (remaining <= 0) break;
        mysleep7 (static_cast<int> (remaining));
      }
      band_change2 = string_to_frequency (rx_frequency_) != f;
      if (!band_change2) {
        rx_unconfirmed_ = 0;
        update_rx_frequency (f, RigFrequency::Basis::Readback);
      } else {
        busy_rx_frequency_ = false;
        // The radio may not follow VFO A while it is being tuned.
        if (rx_miss_is_fatal ())
          {
            printf("%s TCI failed set rxfreq:%s->%s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),rx_frequency_.toStdString().c_str(),requested_rx_frequency_.toStdString().c_str());
            error_ = tr ("TCI failed set rxfreq");
            CAT_TRACE("TCI failed set rxfreq.  Rx freq is:");
            CAT_TRACE(rx_frequency_);
            CAT_TRACE("TCI failed set rxfreq.  Requested Rx freq is:");
            CAT_TRACE(requested_rx_frequency_);
            printf("rx_frequency is %s and requested_rx_frequency is %s\n",rx_frequency_.toStdString().c_str(),requested_rx_frequency_.toStdString().c_str());
            tci_Ready = false;
            throw error {tr ("TCI failed set rxfreq")};
          }
        defer_frequency (RigFrequency::Path::Rx);
        return;
      }
      busy_rx_frequency_ = false;
    } else {
      rx_unconfirmed_ = 0;
      update_rx_frequency (string_to_frequency (rx_frequency_), RigFrequency::Basis::Readback);
    }

    if (m != UNK && !requested_mode_.isEmpty() && requested_mode_ != mode_ && !busy_mode_) {
      busy_mode_ = true;
      sendTextMessage(mode_to_command(requested_mode_));
      mysleep8(1000);
      if (requested_mode_.isEmpty() || requested_mode_ == mode_) update_mode (m);
      else {
        printf("%s TCI failed set mode %s->%s",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),mode_.toStdString().c_str(),requested_mode_.toStdString().c_str());
        CAT_WARNING ("mode preparation did not reach " << requested_mode_);
      }
      busy_mode_ = false;
    }
  } else {
    defer_frequency (RigFrequency::Path::Rx);
  }
}

void TCITransceiver::do_tx_frequency (Frequency tx, MODE mode, bool no_ignore)
{
  TRACE_CAT ("%s TCITransceiver", tx << state ());
  auto f_string = frequency_to_string (tx);
  if (tci_Ready && busy_other_frequency_ && no_ignore) {
      CAT_TRACE("TCI do_txfrequency critical no_ignore set tx vfo will be missed\n");
    printf("%s TCI do_txfrequency critical no_ignore set tx vfo will be missed\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
  }
  // A request arriving inside the Tx VFO wait or the sleeps before it (a Halt Tx
  // carrying the deferred target) must not enter them again. This covers all of
  // do_tx_frequency, including the band-change sleep. A flag, because
  // QEventLoop::isRunning () is false between quit () and the return of exec ().
  if (busy_other_frequency_ || busy_split_ || tx_wait_active_)
    { defer_frequency (RigFrequency::Path::Tx); return; }
  QScopedValueRollback<bool> tx_wait {tx_wait_active_, true};
  requested_other_frequency_ = f_string;
  if (mode != UNK) requested_mode_ = map_mode (mode);
  if (tx) {
    requested_split_ = true;
    if (tci_Ready && _power_) {
      if (band_change && !tci_timer2_->isActive()) {
        if (!HPSDR) {
          mysleep2(210);
        } else {
          mysleep2(2000);
        }
      } else {
        if (tci_timer2_->isActive()) mysleep2(0);
      }
      // A radio that clears split itself on a band change can take longer than
      // one wait to accept it again.
      auto const defer_split = [&] {
        if (tx_miss_is_fatal (no_ignore))
          {
            CAT_TRACE("TCI failed to enable split");
            throw error {tr ("TCI failed to enable split")};
          }
        defer_frequency (RigFrequency::Path::Tx);
      };
      if (split_preparation_required ()) {
        auto const session = split_session_;
        auto const result = rig_split ();
        if (session != split_session_) return;
        if (result == SplitWait::Aborted) {
          if (!error_.isEmpty ()) throw error {error_};
          if (tci_Ready && !inConnected) throw error {tr ("TCI connection closed")};
          return;
        }
        if (result == SplitWait::Reentered || result == SplitWait::PoweredOff) {
          defer_frequency (RigFrequency::Path::Tx);
          return;
        }
        if (result == SplitWait::Timeout) {defer_split (); return;}
      }
      else update_split (split_);
      if (!split_) throw error {tr ("TCI failed to enable split")};
      if (other_frequency_ != requested_other_frequency_) {
        busy_other_frequency_ = true;
        printf("%s TCI VFO1 command sent\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
        const QString cmd = CmdVFO + SmDP + rx_ + SmCM + "1" + SmCM + requested_other_frequency_ + SmTZ;
        if (vfo_command_frequency (tx)) sendTextMessage(cmd);
        QElapsedTimer deadline;
        deadline.start ();
        while (string_to_frequency (other_frequency_) != tx && inConnected
               && error_.isEmpty ()) {
          auto const remaining = tx_confirm_timeout_ms_ - deadline.elapsed ();
          if (remaining <= 0) break;
          mysleep2 (static_cast<int> (remaining));
        }
        other_band_change = string_to_frequency (other_frequency_) != tx;
        if (!other_band_change) {
          tx_unconfirmed_ = 0;
          update_other_frequency (tx, RigFrequency::Basis::Readback);
        } else {
          busy_other_frequency_ = false;
          // The radio may not follow VFO B while its VFO A is being tuned.
          if (tx_miss_is_fatal (no_ignore))
            {
              printf("%s TCI failed set txfreq:%s->%s\n",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),other_frequency_.toStdString().c_str(),requested_other_frequency_.toStdString().c_str());
              CAT_TRACE("TCI failed set txfreq");
              throw error {tr ("TCI failed set txfreq")};
            }
          defer_frequency (RigFrequency::Path::Tx);
          return;
        }
        busy_other_frequency_ = false;
      } else {
        tx_unconfirmed_ = 0;
        update_other_frequency (string_to_frequency (other_frequency_), RigFrequency::Basis::Readback);
      }

    } else {
      defer_frequency (RigFrequency::Path::Tx);
    }
  }
  else {
    requested_split_ = false;
    requested_other_frequency_ = "";
    tx_unconfirmed_ = 0;
    if (tci_Ready && _power_) {
      if (band_change) {
        mysleep2(2000);
        if (!HPSDR) mysleep2(200);
      }
      if (tci_timer2_->isActive()) mysleep2(0);
      if (split_preparation_required ()) {
        auto const session = split_session_;
        auto const result = rig_split ();
        if (session != split_session_) return;
        if (result == SplitWait::Aborted) {
          if (!error_.isEmpty ()) throw error {error_};
          if (tci_Ready && !inConnected) throw error {tr ("TCI connection closed")};
          return;
        }
        if (result == SplitWait::Reentered || result == SplitWait::PoweredOff) {
          defer_frequency (RigFrequency::Path::Tx);
          return;
        }
        if (result == SplitWait::Timeout) throw error {tr ("TCI failed to disable split")};
      }
      else update_split (split_);
      if (split_) throw error {tr ("TCI failed to disable split")};
      update_other_frequency (tx);
    } else {
      defer_frequency (RigFrequency::Path::Tx);
    }
  }
}

void TCITransceiver::do_mode (MODE m)
{
  TRACE_CAT ("TCITransceiver", m << state ());
  if (m == UNK) return;
  auto m_string = map_mode (m);
  if (requested_mode_ != m_string) requested_mode_ = m_string;
  if (!requested_mode_.isEmpty() && mode_ != requested_mode_ && !busy_mode_) {
    busy_mode_ = true;
    sendTextMessage(mode_to_command(requested_mode_));
        mysleep8(1000);
    if (requested_mode_ == mode_) update_mode (m);
    else {
      printf("%s TCI failed set mode %s->%s",QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),mode_.toStdString().c_str(),requested_mode_.toStdString().c_str());
      CAT_WARNING ("mode preparation did not reach " << requested_mode_);
    }
    busy_mode_ = false;
  }
}

void TCITransceiver::do_poll ()
{
  Q_ASSERT (QThread::currentThread () == thread ());
  if (!error_.isEmpty()) {tci_Ready = false; throw error {error_};}
  else if (!tci_Ready) throw error {tr ("TCI could not be opened")};
  update_split(split_);
  observe_mode (get_mode());
  if (do_pwr_ && PTT_) {update_power (power_ * 100); update_swr (swr_*10);}
  if (do_snr_ && !PTT_) {
    update_level (level_);
    if(!ESDR3) {
      const QString cmd = CmdSmeter + SmDP + rx_ + SmCM + "0" +  SmTZ;
      sendTextMessage(cmd);
    }
  }
}

auto TCITransceiver::get_mode (bool requested) -> MODE
{
  auto const& mode = requested ? requested_mode_ : mode_;
  if ("am" == mode) return AM;
  if ("cw" == mode) return CW;
  if ("wfm" == mode) return FM;
  if ("nfm" == mode) return DIG_FM;
  if ("lsb" == mode) return LSB;
  if ("usb" == mode) return USB;
  if ("digl" == mode) return DIG_L;
  if ("digu" == mode) return DIG_U;
  return UNK;
}

QString TCITransceiver::mode_to_command (QString m_string) const
{
  const QString cmd = CmdMode + SmDP + rx_ + SmCM + m_string + SmTZ;
  return cmd;
}

QString TCITransceiver::frequency_to_string (Frequency f) const
{
  // Frequency is an integer number of hertz, so decimal conversion is locale-independent.
  auto f_string = QString {}.setNum(f);
  printf ("frequency_to_string3 |%s|\n",f_string.toStdString().c_str());
  return f_string;
}

auto TCITransceiver::string_to_frequency (QString const& s) const -> Frequency
{
  Frequency frequency;
  if (!TciProtocol::parse_frequency (s, &frequency))
    {
      throw error {tr ("TCI sent an invalid VFO frequency")};
    }
  return frequency;
}

int TCITransceiver::wait_exec (QEventLoop * loop)
{
  DeferredDeleteHold hold;
  return loop->exec ();
}

void TCITransceiver::mysleep1 (int ms)
{
  if (ms) tci_timer1_->start(ms);
  wait_exec (tci_loop1_);
  if (tci_timer1_->isActive() && tci_Ready) tci_timer1_->stop();
}
void TCITransceiver::mysleep2 (int ms)
{
  if (ms) tci_timer2_->start(ms);
  wait_exec (tci_loop2_);
  if (tci_timer2_->isActive()) tci_timer2_->stop();
}
void TCITransceiver::mysleep3 (int ms)
{
  if (ms) tci_timer3_->start(ms);
  wait_exec (tci_loop3_);
  if (tci_timer3_->isActive()) tci_timer3_->stop();
}
void TCITransceiver::mysleep4 (int ms)
{
  if (ms) tci_timer4_->start(ms);
  wait_exec (tci_loop4_);
  if (tci_timer4_->isActive()) tci_timer4_->stop();
}
void TCITransceiver::mysleep6 (int ms)
{
  if (ms) tci_timer6_->start(ms);
  wait_exec (tci_loop6_);
  if (tci_timer6_->isActive()) tci_timer6_->stop();
}
void TCITransceiver::mysleep7 (int ms)
{
    if (ms) tci_timer7_->start(ms);
    wait_exec (tci_loop7_);
    if (tci_timer7_->isActive()) tci_timer7_->stop();
}
void TCITransceiver::mysleep8 (int ms)
{
    if (ms) tci_timer8_->start(ms);
    wait_exec (tci_loop8_);
    if (tci_timer8_->isActive()) tci_timer8_->stop();
}
// Modulator part

void TCITransceiver::do_modulator_start (TxEvidence::TxRequest const& request)
{
  qDebug() << "ModStart" << QDateTime::QDateTime::currentDateTimeUtc().toString("hh:mm:ss.sss");
  if (m_state != Idle) {
    throw error {tr ("TCI modulator not Idle")};
  }
  bool const timed = !request.tuning && request.mode != QStringLiteral ("JTTY");
  auto const period_ms = 1000.0 * request.tr_period_s;
  if (timed && !(period_ms >= 1.0 && period_ms <= std::numeric_limits<int>::max ()))
    throw error {tr ("Invalid TCI transmit period")};
  m_quickClose = false;
  m_txMode = request.mode;
  m_jttyLastProgress = {};
  m_symbolsLength = request.symbols_length;
  m_isym0 = std::numeric_limits<unsigned>::max (); // big number
  m_frequency0 = 0.;
  m_phi = 0.;
  m_addNoise = request.snr_db < 0.;
  m_nsps = request.frames_per_symbol;
  m_trfrequency = request.frequency_hz;
  m_amp = std::numeric_limits<qint16>::max ();
  m_toneSpacing = request.tone_spacing;
  m_bFastMode=request.fast_mode;
  m_TRperiod=request.tr_period_s;
  m_tuning=request.tuning;
  m_silent=request.silent;
  m_cwId=request.cw_id;
  unsigned delay_ms=1000;

  if((request.mode=="FT8" and m_nsps==1920) or (request.mode=="FST4" and m_nsps==720)) delay_ms=500;  //FT8, FST4-15
  if((request.mode=="FT8" and m_nsps==1024)) delay_ms=400;            //SuperFox Qary Polar Code transmission
  if(request.mode=="Q65" and m_nsps<=3600) delay_ms=500;              //Q65-15 and Q65-30
  if(request.mode=="FT4") delay_ms=300;                               //FT4

  // noise generator parameters
  if (m_addNoise) {
    m_snr = qPow (10.0, 0.05 * (request.snr_db - 6.0));
    m_fac = 3000.0;
    if (m_snr > 1.0) m_fac = 3000.0 / m_snr;
  }

  m_ic = 0;
  m_silentFrames = 0;
  m_state = Active;
  if (timed)
    {
      qint64 const ms0 = utc_msecs () % 86400000;
      unsigned const mstr = ms0 % int (period_ms);
      if (mstr > delay_ms)
        m_ic = qint64 (mstr - delay_ms) * (audioSampleRate / 1000);
      if (m_ic == 0 && request.synchronize)
        m_silentFrames = audioSampleRate / (1000 / delay_ms) - (mstr * (audioSampleRate / 1000));
      if (m_silentFrames) m_state = Synchronizing;
    }
  m_txStartSnapshot.session_id = request.session_id;
  m_txStartSnapshot.generation = request.generation;
  m_txStartSnapshot.mode = m_txMode;
  m_txStartSnapshot.sample_rate_hz = int (audioSampleRate);
  m_txStartSnapshot.committed_end_sample = bounded_source_frames (request.tuning);
  m_txStartSnapshot.target_known = m_txStartSnapshot.committed_end_sample >= 0;
  m_txStartSnapshot.diagnostic = tr ("TCI source commitment; playout evidence is protocol-send dead reckoning, not DAC confirmation");
  ++m_tciBackendStartSequence;
  m_tciSuccessfullyWrittenFrames = 0;
  m_tciStartMsecs = utc_msecs ();
  m_tciLastReportMsecs = m_tciStartMsecs;
  m_tciFinalSnapshotEmitted = false;
  printf ("%s TCI modulator mode=%s period=%.3f startdelay_ms=%u ASR=%u m_ic=%lld s_Frames=%lld synchronize=%d m_tuning=%d State=%d\n",
          QDateTime::fromMSecsSinceEpoch (m_tciStartMsecs, Qt::UTC).toString ("hh:mm:ss.zzz").toStdString ().c_str (),
          m_txMode.toStdString ().c_str (), m_TRperiod, delay_ms, audioSampleRate,
          static_cast<long long> (m_ic), static_cast<long long> (m_silentFrames),
          request.synchronize, m_tuning, m_state);
  if (m_txMode == "JTTY" && !m_tuning && !m_jttyDrainTimer->isActive ()) m_jttyDrainTimer->start ();
  Q_EMIT tci_mod_active(m_state != Idle);
  Q_EMIT txSourceCommitted (m_txStartSnapshot);
  emit_tci_playout_snapshot (true, true);
}

void TCITransceiver::do_tune (bool newState)
{
  if (!newState) do_modulator_stop (true);
  m_tuning = newState;
}

void TCITransceiver::do_modulator_stop (bool quick)
{
  m_quickClose = quick;
  if(m_state != Idle) {
    m_state = Idle;
    Q_EMIT tci_mod_active(m_state != Idle);
  }
  if (m_jttyDrainTimer->isActive ()) m_jttyDrainTimer->stop ();
  emit_tci_playout_snapshot (false, true);
  tx_audio_ = false;
}

qint64 TCITransceiver::bounded_source_frames (bool tuning) const
{
  if (tuning || m_txMode == "JTTY" || m_txMode == "CW" || !m_cwId.isEmpty ()) return -1;

  qint64 i1 = qint64 (m_symbolsLength * 4.0 * m_nsps);
  if (m_bFastMode)
    {
      i1 = qint64 (m_TRperiod * 48000.0 - 24000.0);
    }
  return TxEvidence::boundedCommittedEndSample (m_silentFrames, m_ic, i1);
}

qint64 TCITransceiver::utc_msecs () const
{
  return utc_clock_ ? utc_clock_ () : QDateTime::currentMSecsSinceEpoch ();
}

void TCITransceiver::emit_tci_playout_snapshot (bool start_event, bool force)
{
  qint64 const now = utc_msecs ();
  bool const final = m_state == Idle;
  if (!start_event && !force && now - m_tciLastReportMsecs < 1000) return;
  if (final && m_tciFinalSnapshotEmitted) return;

  TxEvidence::TxRawPlayoutSnapshot snapshot;
  snapshot.context = {m_txStartSnapshot.session_id, m_txStartSnapshot.generation};
  snapshot.tier = TxEvidence::TxPlayoutTier::DeadReckoning;
  snapshot.backend_start_sequence = m_tciBackendStartSequence;
  snapshot.start_event = start_event;
  snapshot.available = inConnected;
  snapshot.state = final ? TxEvidence::TxBackendState::Idle : TxEvidence::TxBackendState::Active;
  snapshot.elapsed_usecs = (now - m_tciStartMsecs) * 1000;
  snapshot.successfully_written_frames = m_tciSuccessfullyWrittenFrames;
  snapshot.sample_rate_hz = int (audioSampleRate);
  snapshot.report_interval_ms = int (now - m_tciLastReportMsecs);
  snapshot.diagnostic = tr ("TCI WebSocket send progress; no radio DAC or RF playback confirmation");
  if (m_txMode == "JTTY" && !m_tuning)
    {
      auto const progress = m_txAudioQueue.progress ();
      snapshot.source_served_frames = progress.served_samples;
      snapshot.source_total_frames = progress.total_samples;
    }
  Q_EMIT rawTxPlayoutSnapshot (snapshot);
  m_tciLastReportMsecs = now;
  if (final) m_tciFinalSnapshotEmitted = true;
}

quint16 TCITransceiver::readAudioData (float * data, qint32 maxSize, quint32 channels, qreal txAtten)
{
  Q_ASSERT (channels == 1u || channels == 2u);
  Q_ASSERT (maxSize >= 0 && !(static_cast<quint32> (maxSize) % channels));

  double toneFrequency=1500.0;
  if(m_nsps==6) {
    toneFrequency=1000.0;
    m_trfrequency=1000.0;
    m_frequency0=1000.0;
  }
  if(maxSize==0) return 0;

  qreal newVolume = pow(2.22222 * (45 - txAtten) * 0.01,2);

  qint64 numFrames (maxSize/channels);
  float * samples (reinterpret_cast<float *> (data));
  float * end (samples + numFrames * channels);
  qint64 framesGenerated (0);

  switch (m_state)
  {
    case Synchronizing:
    {
      if (m_silentFrames)	{  // send silence up to first second
        framesGenerated = qMin (m_silentFrames, numFrames);
        for ( ; samples != end; samples = load (0, channels, samples)) { // silence
        }
        m_silentFrames -= framesGenerated;
        return framesGenerated * channels;
      }
      m_state = Active;
      Q_EMIT tci_mod_active(m_state != Idle);
      m_cwLevel = false;
      m_ramp = 0;		// prepare for CW wave shaping
    }
      // fall through

    case Active:
    {
      if (m_txMode == "JTTY" && !m_tuning)
        {
          return readJttyAudioData (data, maxSize, channels, txAtten);
        }

      unsigned int isym=0;
      qint16 sample=0;
      if(!m_tuning) isym=m_ic/(4.0*m_nsps);          // Actual fsample=48000
      bool slowCwId=(!m_tuning && (isym >= m_symbolsLength) && !m_cwId.isEmpty ());
      m_nspd=2560;                 // 22.5 WPM

      if(m_TRperiod > 16.0 && slowCwId) {     // Transmit CW ID?
        m_dphi = m_twoPi*m_trfrequency/audioSampleRate;
        qint64 const ic0 = m_symbolsLength * 4 * m_nsps;
        qint64 j(0);

        while (samples != end) {
          j = (m_ic - ic0)/m_nspd + 1; // symbol of this sample
          if (j <= 0 || j > m_cwId.size ())
            {
              m_state = Idle;
              Q_EMIT tci_mod_active(m_state != Idle);
              return framesGenerated * channels;
            }
          bool level {bool (m_cwId.at (int (j - 1)))};
          m_phi += m_dphi;
          if (m_phi > m_twoPi) m_phi -= m_twoPi;
          sample=0;
          float amp=32767.0;
          float x=0.0;
          if(m_ramp!=0) {
            x=qSin(float(m_phi));
            if(SOFT_KEYING) {
              amp=qAbs(qint32(m_ramp));
              if(amp>32767.0) amp=32767.0;
            }
            sample=round(newVolume * amp * x);
          }
          samples = load (postProcessSample (sample), channels, samples);
          ++framesGenerated;
          ++m_ic;

          // adjust ramp
          if ((m_ramp != 0 && m_ramp != std::numeric_limits<qint16>::min ()) || level != m_cwLevel) {
            // either ramp has terminated at max/min or direction has changed
            m_ramp += RAMP_INCREMENT; // ramp
          }
          m_cwLevel = level;
        }
        return framesGenerated * channels;
      } //End of code for CW ID

      double const baud (12000.0 / m_nsps);
      // fade out parameters (no fade out for tuning)
      unsigned int i0=0,i1=0;
      if(!m_tuning) {
        i0=(m_symbolsLength - 0.017) * 4.0 * m_nsps;
        i1= m_symbolsLength * 4.0 * m_nsps;
      }
      if(m_bFastMode and !m_tuning) {
        i1=m_TRperiod*48000.0 - 24000.0;
        i0=i1-816;
      }

      sample=0;
      for (unsigned i = 0; i < numFrames && (m_tuning || m_ic <= i1); ++i) {
        isym=0;
        if(!m_tuning and m_TRperiod!=3.0) isym=m_ic/(4.0*m_nsps);   //Actual fsample=48000
        if(m_bFastMode && !m_tuning) isym=isym%m_symbolsLength;
        if (isym != m_isym0 || m_trfrequency != m_frequency0) {
          if(itone[0]>=100) {
            m_toneFrequency0=itone[0];
          } else {
            if(m_toneSpacing==0.0) {
              m_toneFrequency0=m_trfrequency + itone[isym]*baud;
            } else {
              m_toneFrequency0=m_trfrequency + itone[isym]*m_toneSpacing;
            }
          }
          m_dphi = m_twoPi * m_toneFrequency0 / audioSampleRate;
          m_isym0 = isym;
          m_frequency0 = m_trfrequency;         //???
        }

        qint64 const j=m_ic/480;
        if(m_fSpread>0.0 and j!=m_j0) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
          float x1=QRandomGenerator::global ()->generateDouble ();
          float x2=QRandomGenerator::global ()->generateDouble ();
#else
          float x1=(float)qrand()/RAND_MAX;
          float x2=(float)qrand()/RAND_MAX;
#endif
          toneFrequency = m_toneFrequency0 + 0.5*m_fSpread*(x1+x2-1.0);
          m_dphi = m_twoPi * toneFrequency / audioSampleRate;
          m_j0=j;
        }

        m_phi += m_dphi;
        if (m_phi > m_twoPi) m_phi -= m_twoPi;
        //ramp for first tone
        if (m_ic==0) m_amp = m_amp * 0.008144735;
        if (m_ic > 0 and  m_ic < 191) m_amp = m_amp / 0.975;
        //ramp for last tone
        if (!m_tuning && m_ic > i0) m_amp = 0.99 * m_amp;
        if (!m_tuning && m_ic > i1) m_amp = 0.0;
        sample=qRound(newVolume * m_amp*qSin(m_phi));

        //transmit from a precomputed FT8 wave[] array:
        if(!m_tuning and (m_toneSpacing < 0.0)) {
          m_amp=32767.0;
          sample=qRound(newVolume * m_amp*foxcom_.wave[m_ic]);
        }
        samples = load (postProcessSample (sample), channels, samples);
        ++framesGenerated;
        ++m_ic;
      }

      if (!m_tuning && m_amp == 0.0) { // TODO G4WJS: compare double with zero might not be wise
        if (m_cwId.isEmpty ()) {
          // no CW ID to send
          m_state = Idle;
          Q_EMIT tci_mod_active(m_state != Idle);
          return framesGenerated * channels;
        }
        m_phi = 0.0;
      }

      m_frequency0 = m_trfrequency;
      // done for this chunk - continue on next call
      if (samples != end && framesGenerated) {
      }
      while (samples != end) { // pad block with silence
        samples = load (0, channels, samples);
        ++framesGenerated;
      }
      return framesGenerated * channels;
    }
      // fall through

    case Idle:
      while (samples != end) samples = load (0, channels, samples);
  }

  Q_ASSERT (Idle == m_state);
  return 0;
}

quint16 TCITransceiver::readJttyAudioData (float * data, qint32 maxSize, quint32 channels, qreal txAtten)
{
  Q_ASSERT (channels == 1u || channels == 2u);
  Q_ASSERT (maxSize >= 0 && !(static_cast<quint32> (maxSize) % channels));

  if(maxSize==0) return 0;

  qreal const newVolume = pow(2.22222 * (45 - txAtten) * 0.01,2);
  qint64 const numFrames (maxSize/channels);
  float * samples (reinterpret_cast<float *> (data));
  qint64 framesGenerated (0);

  // JTTY is pre-rendered mono PCM shared with the soundcard path. When the FIFO
  // runs dry we keep sending silence until the drain guard proves the last real
  // sample has cleared the backend.
  for (qint64 i = 0; i < numFrames; ++i)
    {
      qint32 sample = qRound (newVolume * m_txAudioQueue.pullSample (m_jttyDrainGuard));
      if (sample > std::numeric_limits<qint16>::max ()) sample = std::numeric_limits<qint16>::max ();
      if (sample < std::numeric_limits<qint16>::min ()) sample = std::numeric_limits<qint16>::min ();
      samples = load (postProcessSample (qint16 (sample)), channels, samples);
      ++framesGenerated;
    }

  return framesGenerated * channels;
}

qint16 TCITransceiver::postProcessSample (qint16 sample) const
{
  if (m_silent) return 0;       // footswitch TX: operator supplies the modulation
  if (m_addNoise) {  // Test frame, we'll add noise
    qint32 s = m_fac * (gran () + sample * m_snr / 32768.0);
    if (s > std::numeric_limits<qint16>::max ()) {
      s = std::numeric_limits<qint16>::max ();
    }
    if (s < std::numeric_limits<qint16>::min ()) {
      s = std::numeric_limits<qint16>::min ();
    }
    sample = s;
  }
  return sample;
}
