//---------------------------------------------------------- MainWindow
#include "mainwindow.h"
#include "Call3.hpp"
#include "Theme.hpp"
#include "CentralLayout.hpp"
#include "DockWorkspace.hpp"
#include "ModeSpectrumProfile.hpp"
#include "RoundRobinSelection.hpp"
#include "FastDecode.hpp"

#include <array>
#include <QAudio>
#include "widgets/AlertSound.hpp"
#include "widgets/UdpWindowNotification.hpp"
#include <QCoreApplication>
#include <QThread>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <iostream>
#include <limits>
#include <functional>
#include <algorithm>
#include <fftw3.h>
#include <QApplication>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#if QT_CONFIG(permissions)
#include <QPermissions>
#endif
#endif
#include <QStringListModel>
#include <QSettings>
#include <QKeyEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QProcessEnvironment>
#include <QSharedMemory>
#include <QSet>
#include <QFileDialog>
#include <QTextBlock>
#include <QProgressBar>
#include <QStyle>
#include <QStyleHints>
#include <QLineEdit>
#include <QFocusEvent>
#include <QFocusFrame>
#include <QFrame>
#include <QWidget>
#include <QTabBar>
#include <QRegularExpressionValidator>
#include <QRegularExpression>
#include <QDesktopServices>
#include <QNetworkAccessManager> // TCI
#include <QNetworkRequest> // TCI
#include <QNetworkReply> // TCI
#include <QUrl>
#include <QStandardPaths>
#include "ApplicationPaths.hpp"
#include "GuiTestTrace.hpp"
#include <QDir>
#include <QDebug>
#include <QtConcurrent/QtConcurrentRun>
#include <QHostInfo>
#include <QMutexLocker>
#include <QVector>
#include <QCursor>
#include <QToolTip>
#include <QToolButton>
#include <QAction>
#include <QButtonGroup>
#include <QActionGroup>
#include <QDialogButtonBox>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimeZone>
#include <QScopedValueRollback>
#include <QMetaMethod>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSplashScreen>
#include <QUdpSocket>
#include <QAbstractItemView>
#include <QInputDialog>
#include <QtMath> // TCI
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
#include <QEventLoop>
#include <QMessageBox>
#include "Audio/FixtureSoundOutput.hpp"
#endif
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
#include <QRandomGenerator>
#endif

#include <memory>
#include <vector>

#include "itoneAndicw.h" // TCI

#include "helper_functions.h"
#include "PerformanceTrace.hpp"
#include "revision_utils.hpp"
#include "qt_helpers.hpp"
#include "CompactButtonSize.hpp"
#include "MainWindowHelp.hpp"
#include "FormColumnAlignment.hpp"
#include "Network/NetworkAccessManager.hpp"
#include "Network/DecodedTime.hpp"
#include "Audio/soundout.h"
#include "Audio/soundin.h"
#include "Audio/AudioInputSource.hpp"
#include "Audio/RxAudioBufferPolicy.hpp"
#include "Audio/AudioSourceRouter.hpp"
#include "Audio/SoundOutputRouter.hpp"
#include "Audio/HamlibAudioOutput.hpp"
#include "Audio/NetworkAudioTxTiming.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "Modulator/Modulator.hpp"
#include "Detector/Detector.hpp"
#include "DecDataMutex.hpp"
#include "ShmemDecoderBackend.hpp"
#include "qmap/qmap_ipc.h"
#include "qmap/qmap_decode_record.h"
#include "qmap/qmap_click_policy.h"
#include "TxStartPolicy.hpp"
#include "WaitFeaturePolicy.hpp"
#include "ActiveStationList.hpp"
#include "widgets/SpecOpLabel.h"
#include "plotter.h"
#include "echograph.h"
#include "fastplot.h"
#include "fastgraph.h"
#include "otpgenerator.h"
#include "about.h"
#include "UpdateBanner.hpp"
#include "UpdateDialog.hpp"
#include "messageaveraging.h"
#include "activeStations.h"
#include "colorhighlighting.h"
#include "widegraph.h"
#include "IqWaterfall.hpp"
#include "Audio/IqMultiChannelHub.hpp"
#include "Audio/IqStreamRate.hpp"
#include "Audio/IqMultiChannelRx.hpp"
#include "Audio/IqMultiDecoder.hpp"
#include "Audio/IqDecodeText.hpp"
#include "Audio/IqHuntScheduler.hpp"
#include "Audio/IqCenter.hpp"
#include "Audio/IqHuntSlots.hpp"
#include "Audio/IqTxAntenna.hpp"
#include "Audio/Q65Submode.hpp"
#include "IqHuntPanel.hpp"
#include "logqso.h"
#include "Decoder/decodedtext.h"
#include "Radio.hpp"
#include "models/Bands.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "models/StationList.hpp"
#include "validators/LiveFrequencyValidator.hpp"
#include "Network/MessageClient.hpp"
#include "Network/FoxVerifier.hpp"
#include "Network/wsprnet.h"
#include "signalmeter.h"
#include "HelpTextWindow.hpp"
#include "SampleDownloader.hpp"
#include "MultiSettings.hpp"
#include "validators/MaidenheadLocatorValidator.hpp"
#include "validators/CallsignValidator.hpp"
#include "validators/LiveCQCallsign.hpp"
#include "EqualizationToolsDialog.hpp"
#include "Network/LotWUsers.hpp"
#include "logbook/AD1CCty.hpp"
#include "models/FoxLog.hpp"
#include "models/CabrilloLog.hpp"
#include "FoxLogWindow.hpp"
#include "CabrilloLogWindow.hpp"
#include "ExportCabrillo.h"
#include "SettingsBackup.hpp"
#include "SettingsBackupDialog.h"
#include "EmeCabrilloDialog.hpp"
#include "SunNoiseDialog.hpp"
#include "DecodeMarginDialog.hpp"
#include "SettingsGroup.hpp"
#include "DockWidget.h"
#include "FloatingDockContainer.h"
#include "FloatingDragPreview.h"
#include "WindowGeometryGuard.hpp"
#include "DockAreaWidget.h"
#include "DockManager.h"
#include "HamlibLibraryFiles.hpp"
#include "Network/Cloudlog.hpp"
#include "ui_mainwindow.h"
#include "qmap/decode_ipc.h"
#include "qmap/shared_memory_key.h"
#include "moc_mainwindow.cpp"
#include "MessageFilter.hpp"
#include "MessageFilterLogic.hpp"
#include "JttyMessages.hpp"
#include "JttyReceiveLine.hpp"
#include "PrefixSuffix.hpp"
#include "HelpText.hpp"
#include "DecodeRules.hpp"
#include "DecodeRuleSettings.hpp"
#include "DecodeContextBuilder.hpp"
#include "Rr73Policy.hpp"
#include "Audio/WavInputLoader.hpp"
#include "Audio/WavFile.hpp"
#include "WSJTXLogging.hpp"
#include "Logger.hpp"
#include "FoxGuardBands.hpp"
#include "FoxOperatorActions.hpp"
#include "DecodedMessageReaction.hpp"
#include "DecodeOutputPlan.hpp"
#include "TxLog.hpp"
#include "SuperFoxTxPlanner.h"
#include "widgets/QSYMessage.h"
#include "widgets/QSYMessageCreator.h"
#include "widgets/QSYMessageParser.h"
#include "widgets/qsymonitor.h"
#include "Network/eqsl.h"

#define FCL fortran_charlen_t

extern "C" {
  void sfox_pack_(char* line, char* ckey, bool* more_cqs, bool* send_msg,
                  char* free_text_msg, qint8 xin[], int* pack_error,
                  FCL line_len, FCL ckey_len, FCL free_text_msg_len);
}

namespace {
  int const ReferenceSpectrumMeasureSeconds = 7;
  // Bit 7 is unused by the legacy nexp_decode contest packing.
  int constexpr q65PileupDecodeFlag = 1 << 7;

  class RecoveryStatusLabel final : public QLabel
  {
  public:
    using QLabel::QLabel;

  protected:
    void paintEvent (QPaintEvent *) override
    {
      QPainter painter {this};
      auto const bounds = contentsRect ();
      style ()->drawItemText (&painter, bounds, alignment () | Qt::TextSingleLine,
                              palette (), isEnabled (),
                              fontMetrics ().elidedText (text (), Qt::ElideRight, bounds.width ()),
                              foregroundRole ());
    }
  };

  using State = Theme::State;

  QRegularExpression const four_digit_regexp {"\\d\\d\\d\\d"};
  QRegularExpression const cq_or_qrz_message_regexp {"^(CQ|QRZ) "};
  QRegularExpression const leading_r_report_regexp {"^R(?!R73|RR)"};
  QRegularExpression const roger_ack_regexp {"^RR(?:R|73)$"};
  QRegularExpression const reply_cq_or_qrz_regexp {R"(^(CQ |CQDX |QRZ ))"};

  void clearFoxTxMessages()
  {
    foxcom_.nslots = 0;
    std::memset(foxcom_.i3bit, 0, sizeof foxcom_.i3bit);
    std::memset(foxcom_.cmsg, 0, sizeof foxcom_.cmsg);
  }

  struct SuperFoxTxMessage
  {
    int slot;
    QString text;
  };

  QVector<SuperFoxTxMessage> superFoxTxMessages()
  {
    int constexpr maxFoxTxMessages = 5;
    int constexpr foxTxMessageChars = 37;
    // C index 38 is Fortran cmsg(n)(39:39), the SuperFox free-text flag.
    int constexpr superFoxFreeTextFlagIndex = 38;
    // foxgen_() appends SuperFox free text as an extra slot by mutating nslots.
    int const nslots = qBound(0, foxcom_.nslots, maxFoxTxMessages);
    QVector<SuperFoxTxMessage> messages;
    messages.reserve(nslots);

    for(int i = 0; i < nslots; i++) {
      char const * const row=foxcom_.cmsg[i];
      bool const freeTextRow = foxcom_.bSendMsg && i == nslots - 1 &&
          row[superFoxFreeTextFlagIndex] == '1';
      if(freeTextRow) continue;

      QString const text = QString::fromLatin1(row, foxTxMessageChars)
          .trimmed();
      if(text.isEmpty()) continue;
      messages.push_back({i + 1, text});
    }

    return messages;
  }

  int const SuperFoxReportMin = -18;
  int const SuperFoxReportMax = 12;
  int const SuperFoxHoundCallMax = 6;

  // Must match the SFOX_PACK_* parameters in lib/superfox/sfox_pack.f90.
  enum SuperFoxPackError {
    SuperFoxPackOk = 0,
    SuperFoxPackBadToken = 1,
    SuperFoxPackBadOtp = 2,
    SuperFoxPackBadCq = 3,
    SuperFoxPackBadCall = 4,
    SuperFoxPackBadReport = 5,
    SuperFoxPackBadFreeText = 6,
  };

  QString superFoxTxReport(QString report)
  {
    bool ok {false};
    int value = report.toInt(&ok);
    if(ok) {
      report=QString::number(qBound(SuperFoxReportMin,value,
                                    SuperFoxReportMax));
    }
    if(report.mid(0,1) != "-" and report.mid(0,1) != "+") report="+" + report;
    if(report.length()==2) report=report.mid(0,1) + "0" + report.mid(1,1);
    return report;
  }

  int superFoxPackError(QString const& message)
  {
    QByteArray line = message.left(120).leftJustified(120, ' ').toLatin1();
    QByteArray ckey = QByteArray {"0000000000"};
    QByteArray freeTextMsg(26, ' ');
    std::array<qint8, 50> xin {};
    bool moreCqs {false};
    bool sendMsg {false};
    int packError {0};

    sfox_pack_(line.data(), ckey.data(), &moreCqs, &sendMsg,
               freeTextMsg.data(), xin.data(), &packError,
               (FCL)line.size(), (FCL)ckey.size(), (FCL)freeTextMsg.size());
    return packError;
  }

  bool superFoxQueueableHound(QString const& foxBaseCall,
                              QString const& houndCall,
                              QString const& report)
  {
    // SuperFox Fox replies are staged through foxgen2/sfox_assemble, which
    // transmits the Hound as a 6-character base call in a c28 slot.
    QString const houndBaseCall = Radio::base_callsign(houndCall);
    if(houndBaseCall.length() > SuperFoxHoundCallMax) return false;
    QString const message = QString {"%1 %2 %3"}.arg(foxBaseCall,
        houndBaseCall, superFoxTxReport(report));
    return superFoxPackError(message) == SuperFoxPackOk;
  }
}

extern "C" {
  //----------------------------------------------------- C and Fortran routines

  bool stdmsg_(char const * msg, fortran_charlen_t);

  void symspec_silence_(struct dec_data *, int *, int *, int *);
  void symspec_(struct dec_data *, int* k, int* nsps, int* ingain,
                bool* bLowSidelobes, int* minw, float* px, float s[], float* df3,
                int* nhsym, int* npts8, float *m_pxmax, int* npct);

  void hspec_(short int d2[], int* k, int* nutc0, int* ntrperiod, int* nrxfreq, int* ntol,
              bool* bmsk144, bool* btrain, double const pcoeffs[], int* ingain,
              char const * mycall, char const * hiscall, bool* bshmsg, bool* bswl,
              char const * ddir, float green[],
              float s[], int* jh, float *pxmax, float *rmsNoGain, char line[],
              fortran_charlen_t, fortran_charlen_t, fortran_charlen_t, fortran_charlen_t);

  void gen_echocall_(char* basecall, int itone[], fortran_charlen_t);

  void genft8_(char* msg, int* i3, int* n3, char* msgsent, char ft8msgbits[],
               int itone[], fortran_charlen_t, fortran_charlen_t);

  void genft4_(char* msg, int* ichk, char* msgsent, char ft4msgbits[], int itone[],
               fortran_charlen_t, fortran_charlen_t);

  void genfst4_(char* msg, int* ichk, char* msgsent, char fst4msgbits[],
                 int itone[], int* iwspr, fortran_charlen_t, fortran_charlen_t);

  void gen_ft8wave_(int itone[], int* nsym, int* nsps, float* bt, float* fsample, float* f0,
                    float xjunk[], float wave[], int* icmplx, int* nwave);

  void gen_ft4wave_(int itone[], int* nsym, int* nsps, float* fsample, float* f0,
                    float xjunk[], float wave[], int* icmplx, int* nwave);

  void gen_fst4wave_(int itone[], int* nsym, int* nsps, int* nwave, float* fsample,
                       int* hmod, float* f0, int* icmplx, float xjunk[], float wave[]);

  void genwave_(int itone[], int* nsym, int* nsps, int* nwave, float* fsample,
                double* toneSpacing, float* f0, int* icmplx, float xjunk[], float wave[]);

  void gen4_(char* msg, int* ichk, char* msgsent, int itone[],
               int* itext, fortran_charlen_t, fortran_charlen_t);

  void gen9_(char* msg, int* ichk, char* msgsent, int itone[],
               int* itext, fortran_charlen_t, fortran_charlen_t);

  void genmsk_128_90_(char* msg, int* ichk, char* msgsent, int itone[], int* itype,
                      fortran_charlen_t, fortran_charlen_t);

  void gen65(char* msg, int* ichk, char msgsent[], int itone[], int* itext);

  void gen_cw_wave_(char const * msg, int* ifreq, float wave[], fortran_charlen_t);

  void genq65_(char* msg, int* ichk, char* msgsent, int itone[],
              int* i3, int* n3, int* iflag, fortran_charlen_t, fortran_charlen_t);

  void genwspr_(char* msg, char* msgsent, int itone[], fortran_charlen_t, fortran_charlen_t);

  void azdist_(char* MyGrid, char* HisGrid, double* utch, int* nAz, int* nEl,
               int* nDmiles, int* nDkm, int* nHotAz, int* nHotABetter,
               fortran_charlen_t, fortran_charlen_t);

  void morse_(char* msg, int* icw, int* ncw, fortran_charlen_t);

  void wspr_downsample_(short int d2[], int* k);
  void wspr_downsample_silence_(int* k);

  void save_echo_params_(int* ndoptotal, int* ndop, int* nfrit, float* f1, float* fspread,
                         int* toneSpacing, volatile int itone[], short id2[], int* idir);

  void avecho_( short id2[], int* dop, int* nfrit, int* nauto, int* navg,
                int* nqual, float* f1, float* level, float* sigdb, float* snr, float* dfreq,
                float* width, bool* bDiskData, bool* bEchoCall, char const * txcall,
                char rxcall[], FCL len1, FCL len2);

  void degrade_snr_(short d2[], int* n, float* db, float* bandwidth);

  void refspectrum_(short int d2[], int* ninput, bool* bclearrefspec,
                    bool* brefspec, bool* buseref, const char* c_fname, fortran_charlen_t);

  void freqcal_(short d2[], int* k, int* nkhz,int* noffset, int* ntol,
                char line[], fortran_charlen_t);

  void calibrate_(char const * data_dir, int* iz, double* a, double* b, double* rms,
                  double* sigmaa, double* sigmab, int* irc, fortran_charlen_t);

  void foxgen_(bool* bSuperFox, char const * fname, FCL len);

  void sfox_wave_gfsk_();

  void sftx_sub_(char const * otp_key, int* pack_error, FCL len1);

  void plotsave_(float swide[], int* m_w , int* m_h1, int* irow);

  void chk_samples_(int* m_ihsym,int* k, int* m_hsymStop);

  void get_q3list_(char* fname, bool* bDiskData, int* capacity, int* nlist, char* list, FCL len1, FCL len2);

  void rm_q3list_(char* fname, char* callsign, FCL len1, FCL len2);

  void jpl_setup_(char* fname, FCL len);
}
int volatile itone[MAX_NUM_SYMBOLS];   //Audio tones for all Tx symbols
int volatile itone0[MAX_NUM_SYMBOLS];  //Dummy array, data not actually used
int volatile icw[NUM_CW_SYMBOLS];      //Dits for CW ID
dec_data_t& dec_data = *new dec_data_t{};

int outBufSize;
int rc;
qint32  g_iptt {0};
wchar_t buffer[256];
float fast_green[703];
float fast_green2[703];
float fast_s[44992];                                    //44992=64*703
float fast_s2[44992];
int   fast_jh {0};
int   fast_jhpeak {0};
int   fast_jh2 {0};
int narg[15];
QVector<QColor> g_ColorTbl;

using SpecOp = Configuration::SpecialOperatingActivity;

bool blocked = false;
bool m_displayBand = false;
bool wait_and_call = false;
bool no_wait_and_call = false;
bool no_a7_decodes = false;

bool keep_msk144_frequency = false;
bool msk144qsy = false;
bool keep_last_tx_label = false;
int m_Nslots0 {1};
int m_TxFreqFox {300};
bool not_erase = false;
bool first_Fox_alert = true;
bool second_Fox_alert = true;
bool no_Fox_alert = false;
bool pounce = false;
bool filtered = false;
bool keepTx5 = false;
bool no_logging = false;
bool BlankLineInserted = false;
bool m_txing;
bool HoldTxFreqStatus;
bool m_band_changed = false;
bool m_muted = false;
bool no_decodes_to_UDP = false;
bool rigFailed = false;
bool programStart = true;
int m_msk144_tr {30};
int m_msk144_tr2 {30};
int m_msk144_tr6 {15};
QString ALLCALL7 = "";
QString m_hisCall0 = "";
QSet<QString> earlyDecodeKeys;

struct MainWindow::HiddenDecodePresentation
{
  DecodeRules::HiddenStationEntry entry;
  bool hidden {false};
  bool muteAlerts {false};
  bool caller {false};
  bool revealCaller {false};
  bool suppress {false};
};

namespace
{
  TxLog txLog;

  auto recentLookup (QDate todayUtc, bool includeYesterday, bool example = false)
  {
    return [todayUtc, includeYesterday, example] (QString const& call) {
      return !example && txLog.workedRecently (call, todayUtc, includeYesterday);
    };
  }

  bool keepCallerVisible (DecodeRules::BuiltinRuleSettings const& settings, DecodedText const& message,
                          QString const& operator_call, SpecialOperatingActivity activity, bool playback,
                          bool bypass, QString const& filter)
  {
    if (!settings.enabled (QStringLiteral ("KeepCallersVisible")) || playback || activity != SpecOp::NONE
        || !DecodeRules::addressed_to_operator (message, operator_call)) return false;
    return bypass || settings.enabled (QStringLiteral ("FiltersForWaitAndPounceOnly"))
      || (filter != QLatin1String ("Blacklisted") && filter != QLatin1String ("Whitelisted"));
  }

  bool suppressCustomDecodeAlert (bool playback, bool muted)
  {
    return playback || muted;
  }

  QString msk144AdditionalFilterRule (QString const& call, bool bypass,
                                       bool hideToday, bool includeYesterday)
  {
    if (bypass) return {};
    if (hideToday && txLog.workedRecently (call, QDateTime::currentDateTimeUtc ().date (), includeYesterday))
      return QStringLiteral ("HideToday");
    return {};
  }
}

QSharedMemory mem_qmap;                     //Memory segment to be shared (optionally) with QMAP
QMapDecodeBlock qmapcom {};
QMapSharedMemory * ipc_qmap {nullptr};
bool qmap_decoder_region_available {false};
bool qmap_click_mailbox_available {false};

namespace
{
  Radio::Frequency constexpr default_frequency {14074000};
  auto quint32_max = std::numeric_limits<quint32>::max ();
  constexpr int standard_messages_tab_index {0};
  constexpr int fox_queue_tab_index {1};
  constexpr int default_tx_audio_buffer_frames {-1}; // lets Qt decide
  // Type 5 EU VHF messages carry an 11-bit serial number.
  constexpr int eu_vhf_type5_serial_max {2047};
  constexpr int default_serial_number_max {4095};

  bool message_is_73 (int type, QStringList const& msg_parts)
  {
    return type >= 0
      && (((type < 6 || 7 == type)
           && (msg_parts.contains ("73") || msg_parts.contains ("RR73")))
          || (type == 6 && !msg_parts.filter ("73").isEmpty ()));
  }

  int ms_minute_error ()
  {
    auto const& now = QDateTime::currentDateTimeUtc ();
    auto const& time = now.time ();
    auto second = time.second ();
    return now.msecsTo (now.addSecs (second > 30 ? 60 - second : -second)) - time.msec ();
  }
}

QRegularExpression const MainWindow::message_alphabet {
  QRegularExpression::anchoredPattern ("[- @A-Za-z0-9+./?#<>;$]*")};
QRegularExpression const MainWindow::grid_regexp {Radio::decoded_grid_pattern()};
QRegularExpression const MainWindow::non_r_db_regexp {"\\A[-+]{1}[0-9]{1,2}\\z"};
constexpr int MainWindow::MaxActiveStationRows;
constexpr int MainWindow::MaxQ65PileupCallers;

//--------------------------------------------------- MainWindow constructor
MainWindow::MainWindow(QDir const& temp_directory,
                       MultiSettings * multi_settings, DecoderIpc::Session& decoderSession,
                       unsigned downSampleFactor,
                       QSplashScreen * splash, QProcessEnvironment const& env,
                       bool automated_test,
                       HamlibUpdateState& hamlib_update, Theme& theme,
                       std::unique_ptr<AudioInputSource> audio_input_source,
                       std::unique_ptr<AudioOutputSink> sound_output,
                       QString decoder_data_path,
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
                       std::unique_ptr<DecoderBackend> decoder_backend,
#endif
                       QWidget *parent) :
  MultiGeometryWidget {parent},
  m_startup_trace_run {PerformanceTrace::current_run ()},
  m_env {env},
  m_network_manager {this},
  m_valid {true},
  m_splash {splash},
  m_revision {revision ()},
  m_automated_test {automated_test},
  m_multi_settings {multi_settings},
  m_configurations_button {0},
  m_settings {multi_settings->settings ()},
  m_theme {theme},
  ui(new Ui::MainWindow),
  m_config {&m_network_manager, temp_directory, m_settings, this, nullptr, &hamlib_update,
            RX_SAMPLE_RATE * downSampleFactor, &ServiceBrowser::createSystemBrowser},
  m_astroController {m_settings, {[this] { return m_config.azel_directory (); }, m_config.data_dir ()}},
  m_decoderDataDir {decoder_data_path.isEmpty ()
                    ? m_config.data_dir () : QDir {decoder_data_path}},
  m_logBook {&m_config.history_settings (), m_config.bands (),
             [this] {
               return FoxLog::StationIdentity {m_config.my_callsign (), m_config.my_grid (), m_config.opCall ()};
             }},
  m_cloudlog {&m_config, &m_network_manager},
  m_WSPR_band_hopping {m_settings, &m_config, this},
  m_rigErrorMessageBox {MessageBox::Critical, tr ("Rig Control Error")
      , MessageBox::Cancel | MessageBox::Ok | MessageBox::Retry, this},
  m_logDlg (new LogQSO (program_title (), m_settings, m_config.data_directories (),
                        m_config.bands (), &m_config.logging_preferences (), &m_logBook, this)),
  m_callRosterModel {std::make_unique<CallRosterModel> ()},
  m_dialFreqRxWSPR {0},
  m_detector {new Detector {RX_SAMPLE_RATE, double(NTMAX), downSampleFactor}},
  m_FFTSize {6192 / 2},         // conservative value to avoid buffer overruns
  m_soundInput {audio_input_source
                ? audio_input_source.release ()
                : static_cast<AudioInputSource *> (new AudioSourceRouter)},
  m_audioRouter {qobject_cast<AudioSourceRouter *> (m_soundInput)},
  m_modulator {new Modulator {TX_SAMPLE_RATE, NTMAX}},
  m_jttyTxQueue {new TxAudioQueue},
  m_jttyTxStream {new JttyTxStream {*m_jttyTxQueue}},
  m_soundOutput {sound_output ? sound_output.release () : new SoundOutputRouter},
  m_outputRouter {qobject_cast<SoundOutputRouter *> (m_soundOutput)},
  m_tx_audio_buffer_frames {0},
  m_msErase {0},
  m_secBandChanged {0},
  m_msDecStarted {0}, //ft8md
  m_operatingFrequency {default_frequency},
  m_freqNominalPeriod {0},
  m_mslastTX {0},	  //ft8md
  m_nlasttx {0},		//ft8md
  m_lapmyc {0},		  //ft8md
  m_reverse_Doppler {"1" == env.value ("WSJT_REVERSE_DOPPLER", "0")},
  m_tRemaining {0.},
  m_TRperiod {60.0},
  m_DTtol {3.0},
  m_waterfallAvg {1},
  m_ntx {1},
  m_gen_message_is_cq {false},
  m_send_RR73 {false},
  m_ncandthin {100}, 	//ft8md
  m_nFT8Cycles {3},     //ft8md
  m_nFT8RXfSens {3}   , //ft8md
  m_ft8threads {0},     //ft8md
  m_ft8Sensitivity {3}, //ft8md
  m_ft8DecoderStart {3}, //ft8md
  m_nsecBandChanged {0},//ft8md
  m_nFT4depth {3},		//ft8md
  m_sec0 {-1},
  m_RxLog {1},      //Write Date and Time to RxLog
  m_nutc0 {999999},
  m_tx {0},
  m_mslastMon {0},
  m_delay {0},
  m_inGain {0},
  m_secID {0},
  m_idleMinutes {0},
  m_nSubMode {0},
  m_nclearave {1},
  m_nWSPRdecodes {0},
  m_k0 {9999999},
  m_nPick {0},
  m_frequency_list_fcal_iter {m_config.frequencies ()->begin ()},
  m_nTx73 {0},
  m_btxok {false},
  m_diskData {false},
  m_loopall {false},
  m_txFirst {false},
  m_auto {false},
  m_restart {false},
  m_generated_message_error {false},
  m_startAnother {false},
  m_skipTx1 {false}, //ft8md
  m_filter {false}, //ft8md
  m_agcc {false}, //ft8md
  m_hint {true}, //ft8md
  m_multithreadFT8 (false), //ft8md
  m_houndMode {false},		//ft8md
  m_commonFT8b {true},		//ft8md
  m_manualDecode (false), //ft8md
  m_modeChanged {false},  //ft8md
  m_multInst {false}, //ft8md
  m_saveDecoded {false},
  m_saveAll {false},
  m_widebandDecode {false},
  m_dataAvailable {false},
  m_bDecoded {false},
  m_sentFirst73 {false},
  m_tci_mod_active {false},  // TCI
  m_tci {false},  // TCI
  m_tci_audio {false},  // TCI
  m_iq_audio {false},
  m_currentMessageType {-1},
  m_lastMessageType {-1},
  m_bShMsgs {false},
  m_bSWL {false},
  m_grid6 {false},
  m_bTxTime {false},
  m_bSimplex {false},
  m_bEchoTxOK {false},
  m_bFast9 {false},
  m_bFastDecodeCalled {false},
  m_bDoubleClickAfterCQnnn {false},
  m_bRefSpec {false},
  m_bClearRefSpec {false},
  m_bTrain {false},
  m_bAutoReply {false},
  m_lastloggedcall {""},
  m_QSOProgress {CALLING},
  m_ihsym {0},
  m_nzap {0},
  m_px {0.0},
  m_iptt0 {0},
  m_btxok0 {false},
  m_nsendingsh {0},
  m_onAirFreq0 {0.0},
  m_first_error {true},
  tx_status_label {tr ("Receiving")},
  wsprNet {new WSPRNet {this}},
  Eqsl {new EQSL {this}},
  m_baseCall {Radio::base_callsign (m_config.my_callsign ())},
  m_appDir {QApplication::applicationDirPath ()},
  m_cqStr {""},
  m_palette {"Linrad"},
  m_mode {"FT8"},
  m_rpt {"-15"},
  m_pfx {Radio::PrefixSuffix::type1Prefixes()},
  m_sfx {Radio::PrefixSuffix::type1Suffixes()},
  m_decoderBackend {
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
    decoder_backend ? std::move (decoder_backend) :
#endif
    std::make_unique<ShmemDecoderBackend> (decoderSession, dec_data, dec_data_mutex ())},
  m_downSampleFactor (downSampleFactor),
  m_audioThreadPriority (QThread::HighPriority),
  m_splitMode {false},
  m_monitoring {false},
  m_tx_when_ready {false},
  m_transmitting {false},
  m_tune {false},
  m_tx_watchdog {false},
  m_jttyTxRequestId {0},
  m_jttyEnqueueId {0},
  m_block_pwr_tooltip {false},
  m_PwrBandSetOK {true},
  m_toneSpacing {0.},
  m_messageClient {new MessageClient {QApplication::applicationName (),
        version (), revision (),
        m_config.udp_server_name (), m_config.udp_server_port (),
        m_config.udp_interface_names (), m_config.udp_TTL (),
        this}},
  m_psk_Reporter {PSKReporter::Options {
      m_config.psk_reporter_tcpip (),
      m_config.data_dir ().absoluteFilePath ("eclipse.txt"),
      QString {"WSJT-X v" + version() + " " + m_revision}.simplified ()}},
  m_manual {&m_network_manager},
  m_block_udp_status_updates {false}
{
  PerformanceTrace::milestone (m_startup_trace_run, "mainwindow.members_ready");
  PerformanceTrace::Phase ui_initialize {m_startup_trace_run, "mainwindow.ui_initialize"};
  programStart = true;
  ui->setupUi(this);
  // The online guide describes the latest published release, not the betas.
  ui->actionOnline_User_Guide->setEnabled (QLatin1String {WSJT_RELEASE_CHANNEL} != QLatin1String {"BETA"});
  ui->lh_decodes_widget->setRole (DecodePane::Role::BandActivity);
  ui->rh_decodes_widget->setRole (DecodePane::Role::RxFrequency);
  m_centralLayout = std::make_unique<CentralLayout> (*ui->centralWidget,
                                                     *ui->lh_decodes_widget, *ui->rh_decodes_widget,
                                                     *ui->decode_options_widget, *ui->lower_panel_widget);
  m_dockWorkspace = std::make_unique<DockWorkspace> (*this);
  m_wideGraph = new WideGraph {m_settings, this};
  m_wideGraphDock = m_wideGraph->addToWorkspace (*m_dockWorkspace);
  m_fastGraph = new FastGraph {m_settings, this};
  m_fastGraphDock = m_fastGraph->addToWorkspace (*m_dockWorkspace);
  m_echoGraph = new EchoGraph {m_settings, this};
  m_echoGraphDock = m_echoGraph->addToWorkspace (*m_dockWorkspace);
  registerCompanionPanels ();
  if (m_theme.hasExternalStyleSheet ()) m_config.set_interface_theme_custom_stylesheet_notice ();
  ui->pbBestSP->setStatusTip (ui->pbBestSP->accessibleDescription ());
  updateJttySendButton ();
  // Rich text so Qt word-wraps it; a plain tooltip this long is one line.
  ui->Tx_Message->setToolTip (tr ("<html><body><p>Ctrl+K sends now (one-shot). Alt+J starts a live session that keeps sending as you type, until Alt+K signs off. Ctrl+Shift+K clears the box. Ctrl+H inserts a chat opener. Ctrl+Up and Ctrl+Down recall earlier overs. Ctrl+= and Ctrl+- change the font size; Ctrl+0 restores it.</p></body></html>"));
  ui->Tx_Message->installEventFilter (this);
  configureModeControlsLayout ();
  // The style buttons live in mainwindow.ui; each names its macro set in the
  // "macroSet" property, so another button needs no code.
  connect (ui->buttonGroupJttyStyle,
           qOverload<QAbstractButton *> (&QButtonGroup::buttonClicked), this,
           [this] (QAbstractButton * button) {
    // Refresh even when nothing matched, so the checked button follows the
    // library rather than the click.
    macroLibrary ().selectByName (button->property ("macroSet").toString ());
    refreshJttyMacroControls ();
  });
  connect (ui->Tx_Message, &QPlainTextEdit::textChanged, this,
           &MainWindow::guardJttyLiveEntryLock);
  connect (ui->Tx_Message, &QPlainTextEdit::textChanged, this,
           &MainWindow::autoAdvanceJttyLiveEntry);
  connect (ui->Tx_Message, &QPlainTextEdit::textChanged, this,
           &MainWindow::updateJttyLiveEntryFrameLabel);
  connect (ui->Tx_Message, &QPlainTextEdit::textChanged, this, [this] {
    if (!m_jttyRecalling) m_jttyTxHistory.endRecall ();
  });
  m_jttyAutoAdvanceIdleTimer.setSingleShot (true);
  connect (&m_jttyAutoAdvanceIdleTimer, &QTimer::timeout, this,
           &MainWindow::idleFlushJttyLiveEntry);
  // Acceptance leaves the span in m_jttyLiveEntryPending; only jttyTextCompleted (below) removes it.
  connect (this, &MainWindow::jttyTextCompleted, this, [this] (qint64 requestId) {
    for (int i = 0; i < m_jttyLiveEntryPending.size (); ++i) {
      if (m_jttyLiveEntryPending[i].requestId == requestId) {
        m_jttyLiveEntryUnitsSent += m_jttyLiveEntryPending[i].totalUnits;
        // The log records a report only once it has actually gone out.
        if (!m_jttyLiveEntryPending[i].cwReport.isEmpty ())
          m_cwReportSent = m_jttyLiveEntryPending[i].cwReport;
        m_jttyLiveEntryPending.remove (i);
        m_guardingJttyLiveEntryLock = true;
        applyJttyLiveEntryFormatting ();
        m_guardingJttyLiveEntryLock = false;
        updateJttyLiveEntryFrameLabel ();
        break;
      }
    }
  });
  connect (this, &MainWindow::jttyTextRejected, this,
            [this] (qint64 requestId, JttyTxRejectReason) {
    for (int i = 0; i < m_jttyLiveEntryPending.size (); ++i) {
      if (m_jttyLiveEntryPending[i].requestId != requestId) continue;
      auto const entry = m_jttyLiveEntryPending[i];
      bool const heardOnAir = m_jttyRequestsOnAir.contains (requestId);
      m_jttyLiveEntryPending.remove (i);
      // Audio already played: leave it committed, or the next over repeats it.
      if (heardOnAir) break;
      // Only the most recently committed span can be cleanly reopened for editing.
      if (entry.end == m_jttyLiveEntryCommitted) {
        m_guardingJttyLiveEntryLock = true;
        m_jttyLiveEntryCommitted = entry.start;
        applyJttyLiveEntryFormatting ();
        m_guardingJttyLiveEntryLock = false;
      }
      break;
    }
  });
  m_tx_message_button_group = new QButtonGroup {this};
  m_tx_message_button_group->addButton (ui->txrb1, 1);
  m_tx_message_button_group->addButton (ui->txrb2, 2);
  m_tx_message_button_group->addButton (ui->txrb3, 3);
  m_tx_message_button_group->addButton (ui->txrb4, 4);
  m_tx_message_button_group->addButton (ui->txrb5, 5);
  m_tx_message_button_group->addButton (ui->txrb6, 6);
  m_main_window_focus_frame = new QFocusFrame {this};
  m_main_window_focus_frame->hide ();
  m_message_selector_focus_frame = new QFrame {ui->tabWidget->tabBar ()};
  m_message_selector_focus_frame->setAttribute (Qt::WA_TransparentForMouseEvents);
  m_message_selector_focus_frame->setObjectName ("messageSelectorFocusFrame");
  m_message_selector_focus_frame->setGeometry (ui->tabWidget->tabBar ()->rect ());
  m_message_selector_focus_frame->hide ();
  createStatusBar();
  updateMainWindowAccessibility();
  registerMainWindowFocusControls();
  m_event_filter_ready = true;
  add_child_to_event_filter (this);
  ui->dxGridEntry->setValidator (new MaidenheadLocatorValidator {this});
  ui->dxCallEntry->setValidator (new CallsignValidator {this});
  connect (ui->addButton, &QPushButton::clicked, this, &MainWindow::addCallToDatabase);
  ui->jttyCallEntry->setValidator (new CallsignValidator {this});
  ui->jttyNextCallEntry->setValidator (new CallsignValidator {this});
  connect (ui->jttyCallEntry, &QLineEdit::textEdited, ui->dxCallEntry, &QLineEdit::setText);
  connect (ui->jttyReceivedEntry, &QLineEdit::textChanged, this, [this] (QString const& text) {
    m_xRcvd = text.simplified ().toUpper ();
  });
  connect (ui->sbSerialNumber_2, QOverload<int>::of (&QSpinBox::valueChanged),
           this, &MainWindow::updateJttySentExchange);
  ui->leEchoMessage->setValidator (new CallsignValidator {this, false});
  ui->sbTR->values ({5, 10, 15, 30, 60, 120, 300, 900, 1800});
  ui->sbTR_FST4W->values ({120, 300, 900, 1800});
  bandActivityDisplay ()->set_configuration (&m_config, true);
  rxFrequencyDisplay ()->set_configuration (&m_config);

  //Attach or create a memory segment to be shared with QMAP.
  auto const memSize=static_cast<int>(QMapSharedMemorySize);
  mem_qmap.setKey (qmap_decode_ipc::shared_memory_key ());
  if(!mem_qmap.attach()) mem_qmap.create(memSize);
  auto const mappedSize = mem_qmap.isAttached ()
    ? static_cast<std::size_t> (mem_qmap.size ()) : 0u;
  qmap_decoder_region_available = qmapDecoderRegionAvailable (mappedSize);
  qmap_click_mailbox_available = qmapClickMailboxAvailable (mappedSize);
  ipc_qmap = qmap_decoder_region_available
    ? static_cast<QMapSharedMemory *> (mem_qmap.data ()) : nullptr;
  if (ipc_qmap && mem_qmap.lock ()) {
    clearQMapSharedMemory (ipc_qmap, mappedSize);
    mem_qmap.unlock ();
  }

  // Closedown.
  connect (ui->actionExit, &QAction::triggered, this, &QMainWindow::close);

  // parts of the rig error message box that are fixed
  m_rigErrorMessageBox.setInformativeText (tr ("Do you want to reconfigure the radio interface?"));
  m_rigErrorMessageBox.setDefaultButton (MessageBox::Ok);

  // start audio thread and hook up slots & signals for shutdown management
  // these objects need to be in the audio thread so that invoking
  // their slots is done in a thread safe way
  Q_ASSERT (!m_soundInput->parent ());
  m_soundOutput->moveToThread (&m_audioThread);
  m_modulator->moveToThread (&m_audioThread);
  m_jttyTxStream->moveToThread (&m_audioThread);
  m_soundInput->moveToThread (&m_audioThread);
  m_detector->moveToThread (&m_audioThread);
  bool ok;
  auto buffer_size = env.value ("WSJT_RX_AUDIO_BUFFER_FRAMES", "0").toInt (&ok);
  m_rx_audio_buffer_frames_override = ok ? buffer_size : 0;
  buffer_size = env.value ("WSJT_TX_AUDIO_BUFFER_FRAMES", "0").toInt (&ok);
  m_tx_audio_buffer_frames = ok && buffer_size ? buffer_size : default_tx_audio_buffer_frames;

  connectAudioOutput ();

  // hook up Modulator slots and disposal
  connect (this, &MainWindow::transmitFrequency, m_modulator, &Modulator::setFrequency);
  connect (this, &MainWindow::endTransmitMessage, m_modulator, &Modulator::stop);
  connect (this, &MainWindow::tune, m_modulator, &Modulator::tune);
  connect (this, &MainWindow::sendMessage, m_modulator, &Modulator::start,
           Qt::QueuedConnection);
  connect (m_modulator, &Modulator::txSourceCommitted,
           this, &MainWindow::recordTxSourceCommit, Qt::QueuedConnection);
  connect (m_modulator, &Modulator::startDeferred, this,
           [this] (qint64 session, qint64 generation) {
             if (session != m_txEvidenceSession.value ()
                 || session != m_txEvidenceSourceSession.value ()
                 || generation != m_txEvidenceGeneration.value ()) return;
             m_tx_when_ready = false;
             ptt1Timer.stop ();
             m_restart = false;
             noteTxStopReason (TxEvidence::TxStopReason::Error);
             stopTx ();
             showStatusMessage (tr ("Skipping network TX because audio missed the start window."));
           }, Qt::QueuedConnection);
  connect (m_modulator, &Modulator::startFailed, this,
           [this] (qint64 session, qint64 generation, QString const& message) {
             showSoundOutError ({{TxEvidence::TxSessionId {session},
                                  TxEvidence::TxGeneration {generation}},
                                 TxEvidence::TxBackendError::Open, message});
           }, Qt::QueuedConnection);
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  connect (m_modulator, &Modulator::constrainedStartDecided,
           this, [this] (qint64 sessionId, qint64 generation,
                         qint64 windowOpenMs,
                         bool accepted, qint64 actualStartMs) {
             if (sessionId != m_liveAudioTestFt8StartSessionId
                 || generation != m_liveAudioTestFt8StartGeneration)
               {
                 return;
               }
             m_liveAudioTestFt8StartSessionId = -1;
             m_liveAudioTestFt8StartGeneration = -1;
             if (!accepted)
               {
                 m_tx_when_ready = false;
                 ptt1Timer.stop ();
                 stopTx ();
               }
             Q_EMIT liveAudioTestFt8TransmitStartDecided (
               sessionId, generation, windowOpenMs, accepted, actualStartMs);
           }, Qt::QueuedConnection);
#endif
  connect (&m_audioThread, &QThread::finished, m_modulator, &QObject::deleteLater);

  // hook up the JTTY async transmit stream slots and disposal
  connect (this, &MainWindow::startJttyStream, m_jttyTxStream, &JttyTxStream::start,
           Qt::QueuedConnection);
  connect (m_jttyTxStream, &JttyTxStream::txSourceCommitted,
           this, &MainWindow::recordTxSourceCommit, Qt::QueuedConnection);
  connect (this, &MainWindow::endJttyStream, m_jttyTxStream, &JttyTxStream::stop);
  connect (this, &MainWindow::clearJttyStream, m_jttyTxStream,
           &JttyTxStream::clearQueue, Qt::QueuedConnection);
  connect (this, &MainWindow::enqueueJttyStream, m_jttyTxStream,
           &JttyTxStream::queuePcm, Qt::DirectConnection);
  connect (m_jttyTxStream, &JttyTxStream::enqueueAccepted, this,
           &MainWindow::onJttyBackendEnqueueAccepted, Qt::QueuedConnection);
  connect (m_jttyTxStream, &JttyTxStream::enqueueFailed, this,
           &MainWindow::onJttyBackendEnqueueFailed, Qt::QueuedConnection);
  connect (m_jttyTxStream, &JttyTxStream::drained, this, &MainWindow::onJttyBackendDrained);
  connect (m_jttyTxStream, &JttyTxStream::progress, this, &MainWindow::onJttyBackendProgress);
  connect (&m_audioThread, &QThread::finished, m_jttyTxStream, &QObject::deleteLater);

  // hook up the audio input stream signals, slots and disposal
  connect (this, &MainWindow::startAudioInputStream, m_soundInput, &AudioInputSource::start);
  connect (this, &MainWindow::suspendAudioInputStream, m_soundInput, &AudioInputSource::suspend);
  connect (this, &MainWindow::resumeAudioInputStream, m_soundInput, &AudioInputSource::resume);
  connect (this, &MainWindow::stopAudioInputStream, m_soundInput, &AudioInputSource::stop);
  connect (this, &MainWindow::reset_audio_input_stream, m_soundInput, &AudioInputSource::reset);
  connect (this, &MainWindow::finished, m_soundInput, &AudioInputSource::stop);
  connect (m_soundInput, &AudioInputSource::streamDescriptorChanged,
           m_detector, &Detector::setStreamDescriptor);
  connect (m_soundInput, &AudioInputSource::streamDescriptorChanged, this,
           [this] (AudioStreamDescriptor const&) {
             if (!m_startup_audio_reported)
               {
                 m_startup_audio_reported = true;
                 PerformanceTrace::milestone (m_startup_trace_run, "audio.input_ready");
               }
           });
  connect (m_soundInput, &AudioInputSource::deviceUnavailable, this, [this] {
    bool const local = !rxFromRadio () && !m_config.hamlib_audio_rx ();
    if (local) m_localInputFailureGeneration = m_config.frequency_generation ();
    requestTxStop (TxEvidence::TxStopReason::Error);
    if (local && m_monitoring) monitor (false);
  });
  if (!m_automated_test)
    {
      connect(m_soundInput, &AudioInputSource::error, this, &MainWindow::showSoundInError);
    }
  if (m_audioRouter)
    {
      // Only the sound card's errors mean the configured device is gone. A
      // network source's error is a network fault and must not clear the
      // sound-card selection the operator would fall back to.
      connect (m_audioRouter, &AudioSourceRouter::deviceError,
               &m_config, &Configuration::invalidate_audio_input_device);
      connect (&m_config, &Configuration::hamlib_stream_session_changed,
               m_audioRouter, &AudioSourceRouter::setHamlibSession);
      connect (&m_config, &Configuration::hamlib_audio_rx_attenuation_changed,
               m_audioRouter, &AudioSourceRouter::setHamlibAttenuationDb);
      m_audioRouter->setHamlibSession (m_config.hamlib_stream_session ());
      m_audioRouter->setHamlibAttenuationDb (m_config.hamlib_audio_rx_attenuation_db ());
    }
  else
    {
      connect(m_soundInput, &AudioInputSource::error, &m_config, &Configuration::invalidate_audio_input_device);
    }
  // connect(m_soundInput, &AudioInputSource::status, this, &MainWindow::showStatusMessage);
  connect (&m_audioThread, &QThread::finished, m_soundInput, &QObject::deleteLater);
  connect (m_detector, &Detector::receiveTimingStatus,
           this, &MainWindow::showStatusMessage);

  connect (this, &MainWindow::finished, this, &MainWindow::close);

  // hook up the detector signals, slots and disposal
  connect (this, &MainWindow::FFTSize, m_detector, &Detector::setBlockSize);
  connect (m_detector, &Detector::audioBlock, this,
           [this] (ReceiveAudio audio) {
             if (!rxFromRadio ()) handleReceiveAudio (std::move (audio));
           });
  connect (&m_audioThread, &QThread::finished, m_detector, &QObject::deleteLater);
  connect(m_detector, &Detector::continuousAudioAvailable, this,
          [this](JttyReceiveMailboxPtr mailbox) {
            consumeJttyAudio(std::move(mailbox));
          });

  // setup the waterfall
  connect (m_wideGraph, &WideGraph::freezeDecode2, this, &MainWindow::freezeDecode);
  connect (m_wideGraph, &WideGraph::f11f12, this, &MainWindow::bumpFqso);
  connect (m_wideGraph, &WideGraph::setXIT2, this, [this] (int n) { setXIT (n); });
  connect (m_wideGraph, &WideGraph::jttyDecodeAgainAtSample,
           this, &MainWindow::jttyDecodeAgainAtSample);
  installJttyWideGraphKeyFilter ();
  m_wideGraph->setReferenceSpectrumAvailable(
        QFile::exists(m_config.writeable_data_dir ().absoluteFilePath ("refspec.dat")));

  connect (m_fastGraph.data (), &FastGraph::fastPick, this, &MainWindow::fastPick);

  connect (this, &MainWindow::finished, this, [this] {
    m_dockWorkspace->hideFloatingWindows ();
  });

  // setup the log QSO dialog
  connect (m_logDlg.data (), &LogQSO::acceptQSO, this, &MainWindow::acceptQSO);
  connect (this, &MainWindow::finished, m_logDlg.data (), &LogQSO::close);

  // hook up the log book
  m_config.set_log_rescan_available (true);
  m_config.set_country_abbreviated_names_provider ([this] (std::optional<bool> includeWae) {
    if (!m_logBook.countries ()) return QStringList {};
    bool const useWae = includeWae.value_or (m_config.include_WAE_entities ());
    return m_logBook.countries ()->abbreviated_names (
      useWae ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC);
  });
  m_config.set_known_dxcc_prefix_resolver ([this] (QString const& token, std::optional<bool> includeWae) {
    return isKnownDxccPrefix (token, includeWae);
  });
  connect (&m_config, &Configuration::rescan_log_requested, &m_logBook, [this] {
      m_logBook.rescan ();
      m_config.set_CTY_DAT_version (m_logBook.cty_version ());
    });
  auto update_history_status = [this] {
    m_config.set_worked_before_status (m_logBook.load_status (), m_logBook.load_errors ());
  };
  connect (&m_logBook, &LogBook::adif_status, this, [this] (QString const& message, QString const& details) {
      if (details.isEmpty ()) statusBar ()->showMessage (message, 20000);
      else MessageBox::warning_message (this, tr ("Check saved QSOs"), message, details);
    }, Qt::QueuedConnection);
  connect (&m_logBook, &LogBook::loading_started, this, update_history_status);
  update_history_status ();
  connect (&m_logBook, &LogBook::finished_loading, [this] (int record_count, QString cty_version, QString const& error) {
      if (!m_startup_logbook_reported)
        {
          m_startup_logbook_reported = true;
          PerformanceTrace::milestone (
            m_startup_trace_run, "logbook.ready",
            QString {"status=%1 unique_entries=%2"}
              .arg (error.isEmpty () ? "ok" : "error").arg (record_count));
        }
      m_config.set_CTY_DAT_version (cty_version);
      m_config.set_worked_before_status (m_logBook.load_status (), error);
      showStatusMessage (m_logBook.load_status ());
      showQ65QsoCount ();
      m_callRosterHistoryComplete = error.isEmpty ();
      refreshCallRosterPresentation ();
    });

  // Network message handlers
  m_messageClient->enable (m_config.accept_udp_requests ());
  connect (m_messageClient, &MessageClient::tx_inhibit_command,
           &m_config, &Configuration::tx_inhibit_command);
  connect (m_messageClient, &MessageClient::tx_inhibit_invalid,
           &m_config, &Configuration::tx_inhibit_invalid);
  connect (m_messageClient, &MessageClient::clear_decodes, [this] (quint8 window) {
      ++window;
      if (window & 1)
        {
          bandActivityDisplay ()->erase ();
        }
      if (window & 2)
        {
          rxFrequencyDisplay ()->erase ();
        }
    });
  connect (m_messageClient, &MessageClient::reply, this, &MainWindow::replyToCQ);
  connect (m_messageClient, &MessageClient::close, this, &MainWindow::close);
  connect (m_messageClient, &MessageClient::replay, this, &MainWindow::replayDecodes);
  connect (m_messageClient, &MessageClient::location, this, &MainWindow::locationChange);
  connect (m_messageClient, &MessageClient::halt_tx, [this] (bool auto_only) {
      if (auto_only) {
        if (ui->autoButton->isChecked ()) {
          ui->autoButton->click();
        }
      } else {
        ui->stopTxButton->click();
      }
    });
  connect (m_messageClient, &MessageClient::error, this, &MainWindow::networkError);
  connect (m_messageClient, &MessageClient::free_text, [this] (QString const& text, bool send) {
      if (!MainWindow::message_alphabet.match (text).hasMatch ()) {
        qWarning () << "Ignoring UDP FreeText request with invalid message characters";
        return;
      }
      tx_watchdog (false);
      // send + non-empty text means set and send the free text
      // message, !send + non-empty text means set the current free
      // text message, send + empty text means send the current free
      // text message without change, !send + empty text means clear
      // the current free text message
      if (standard_messages_tab_index == ui->tabWidget->currentIndex ()) {
        if (!text.isEmpty ()) {
          ui->tx5->setCurrentText (text);
        }
        if (send) {
          if (text.isEmpty () && !ui->txb5->isEnabled ()) return;
          ui->txb5->click ();
        } else if (text.isEmpty ()) {
          ui->tx5->setCurrentText (text);
        }
        notifyAcceptedUdpRequest ();
      }
    });

  connect (m_messageClient, &MessageClient::highlight_callsign, bandActivityDisplay (),
           qOverload<QString const&, QColor const&, QColor const&, bool> (&DisplayText::highlight_callsign));
  connect (m_messageClient, &MessageClient::switch_configuration, m_multi_settings, &MultiSettings::select_configuration);
  connect (m_messageClient, &MessageClient::configure, this, &MainWindow::remote_configure);
  connect (m_messageClient, &MessageClient::annotation_info, this, &MainWindow::annotate_callsign);

  // Hook up WSPR band hopping
  connect (ui->band_hopping_schedule_push_button, &QPushButton::clicked
           , &m_WSPR_band_hopping, &WSPRBandHopping::show_dialog);
  connect (ui->sbTxPercent, static_cast<void (QSpinBox::*) (int)> (&QSpinBox::valueChanged)
           , &m_WSPR_band_hopping, &WSPRBandHopping::set_tx_percent);

  on_EraseButton_clicked ();

  QActionGroup* modeGroup = new QActionGroup(this);
  ui->actionFST4->setActionGroup(modeGroup);
  ui->actionFST4W->setActionGroup(modeGroup);
  ui->actionFT4->setActionGroup(modeGroup);
  ui->actionFT8->setActionGroup(modeGroup);
  ui->actionJT9->setActionGroup(modeGroup);
  ui->actionJT65->setActionGroup(modeGroup);
  ui->actionJT4->setActionGroup(modeGroup);
  ui->actionWSPR->setActionGroup(modeGroup);
  ui->actionEcho->setActionGroup(modeGroup);
  ui->actionJTTY->setActionGroup(modeGroup);
  ui->actionCW->setActionGroup(modeGroup);
  ui->actionMSK144->setActionGroup(modeGroup);
  ui->actionQ65->setActionGroup(modeGroup);
  ui->actionFreqCal->setActionGroup(modeGroup);

  QActionGroup* saveGroup = new QActionGroup(this);
  ui->actionNone->setActionGroup(saveGroup);
  ui->actionSave_decoded->setActionGroup(saveGroup);
  ui->actionSave_all->setActionGroup(saveGroup);

  QActionGroup* alltxtGroup = new QActionGroup(this);
  ui->actionDon_t_split_ALL_TXT->setActionGroup(alltxtGroup);
  ui->actionSplit_ALL_TXT_yearly->setActionGroup(alltxtGroup);
  ui->actionSplit_ALL_TXT_monthly->setActionGroup(alltxtGroup);
  ui->actionDisable_writing_of_ALL_TXT->setActionGroup(alltxtGroup);

  QActionGroup* EventLoggingGroup = new QActionGroup(this);
  ui->actionDefault_event_logging->setActionGroup(EventLoggingGroup);
  ui->actionDiagnostic_mode->setActionGroup(EventLoggingGroup);
  ui->actionDisable_event_logging->setActionGroup(EventLoggingGroup);

  QActionGroup* DepthGroup = new QActionGroup(this);
  ui->actionQuickDecode->setActionGroup(DepthGroup);
  ui->actionMediumDecode->setActionGroup(DepthGroup);
  ui->actionDeepestDecode->setActionGroup(DepthGroup);

  QActionGroup* FT8CyclesGroup = new QActionGroup(this);
  ui->actionDecFT8cycles1->setActionGroup(FT8CyclesGroup);
  ui->actionDecFT8cycles2->setActionGroup(FT8CyclesGroup);
  ui->actionDecFT8cycles3->setActionGroup(FT8CyclesGroup);

  QActionGroup* FT8RXfreqSensitivityGroup = new QActionGroup(this);
  ui->actionRXfLow->setActionGroup(FT8RXfreqSensitivityGroup);
  ui->actionRXfMedium->setActionGroup(FT8RXfreqSensitivityGroup);
  ui->actionRXfHigh->setActionGroup(FT8RXfreqSensitivityGroup);

  QActionGroup* FT8DecoderSensitivityGroup = new QActionGroup(this);
  ui->actionFT8SensMin->setActionGroup(FT8DecoderSensitivityGroup);
  ui->actionlowFT8thresholds->setActionGroup(FT8DecoderSensitivityGroup);
  ui->actionFT8subpass->setActionGroup(FT8DecoderSensitivityGroup);

  QActionGroup* FT8DecoderStartGroup = new QActionGroup(this);
  ui->actionStartTwoStage->setActionGroup(FT8DecoderStartGroup);
  ui->actionStartThreeStage->setActionGroup(FT8DecoderStartGroup);
  ui->actionStartEarly->setActionGroup(FT8DecoderStartGroup);
  ui->actionStartNormal->setActionGroup(FT8DecoderStartGroup);
  ui->actionStartLate->setActionGroup(FT8DecoderStartGroup);

  QActionGroup* FT8threadsGroup = new QActionGroup(this);
  ui->actionMTAuto->setActionGroup(FT8threadsGroup);
  ui->actionMT1->setActionGroup(FT8threadsGroup);
  ui->actionMT2->setActionGroup(FT8threadsGroup);
  ui->actionMT3->setActionGroup(FT8threadsGroup);
  ui->actionMT4->setActionGroup(FT8threadsGroup);
  ui->actionMT5->setActionGroup(FT8threadsGroup);
  ui->actionMT6->setActionGroup(FT8threadsGroup);
  ui->actionMT7->setActionGroup(FT8threadsGroup);
  ui->actionMT8->setActionGroup(FT8threadsGroup);
  ui->actionMT9->setActionGroup(FT8threadsGroup);
  ui->actionMT10->setActionGroup(FT8threadsGroup);
  ui->actionMT11->setActionGroup(FT8threadsGroup);
  ui->actionMT12->setActionGroup(FT8threadsGroup);

  auto resetFt8Backpressure = [this] (QAction *) {
      cancelPendingFt8Decode ("decoder setting changed");
    };
  connect (DepthGroup, &QActionGroup::triggered, this, resetFt8Backpressure);
  connect (FT8CyclesGroup, &QActionGroup::triggered, this, resetFt8Backpressure);
  connect (FT8RXfreqSensitivityGroup, &QActionGroup::triggered,
           this, resetFt8Backpressure);
  connect (FT8DecoderSensitivityGroup, &QActionGroup::triggered,
           this, resetFt8Backpressure);
  connect (FT8DecoderStartGroup, &QActionGroup::triggered,
           this, resetFt8Backpressure);
  connect (FT8threadsGroup, &QActionGroup::triggered,
           this, resetFt8Backpressure);
  connect (ui->actionUse_multithreaded_FT8_decoder, &QAction::toggled,
           this, [this] {cancelPendingFt8Decode ("FT8 decoder changed");});
  connect (ui->actionFT8WidebandDXCallSearch, &QAction::toggled,
           this, [this] {cancelPendingFt8Decode ("FT8 decoder changed");});
  connect (ui->actionHide_FT8_dupe_messages, &QAction::toggled,
           this, [this] {cancelPendingFt8Decode ("FT8 decoder changed");});
  connect (ui->actionEnable_AP_FT8, &QAction::toggled,
           this, [this] {cancelPendingFt8Decode ("FT8 decoder changed");});

  connect (ui->download_samples_action, &QAction::triggered, [this] () {
      if (!m_sampleDownloader)
        {
          m_sampleDownloader.reset (new SampleDownloader {m_settings, [this] { return m_config.save_directory (); },
                                                          &m_network_manager, this});
        }
      m_sampleDownloader->show ();
    });

  connect (ui->view_phase_response_action, &QAction::triggered, [this] () {
      if (!m_equalizationToolsDialog)
        {
          m_equalizationToolsDialog.reset (new EqualizationToolsDialog {m_settings, m_config.writeable_data_dir (), m_phaseEqCoefficients, this});
          connect (m_equalizationToolsDialog.data (), &EqualizationToolsDialog::phase_equalization_changed,
                   [this] (QVector<double> const& coeffs) {
                     m_phaseEqCoefficients = coeffs;
                   });
        }
      m_equalizationToolsDialog->show ();
    });

  connect (&m_config.lotw_users (), &LotWUsers::load_finished, this, &MainWindow::refreshCallRosterPresentation);
  connect (&m_config.lotw_users (), &LotWUsers::LotW_users_error, this, [this] (QString const& reason) {
      MessageBox::warning_message (this, tr ("Error Loading LotW Users Data"), reason);
    }, Qt::QueuedConnection);

  set_dateTimeQSO(-1);
  connect (m_tx_message_button_group, QOverload<QAbstractButton *>::of (&QButtonGroup::buttonClicked),
           this, [this] (QAbstractButton *button) {
             int const n = m_tx_message_button_group->id(button);
             cancelAutomaticSelectionForTxMessage (n);
             set_ntx(n);
           });
  connect (bandActivityDisplay (), &DisplayText::selectCallsign, this, &MainWindow::doubleClickOnCall2);
  connect (rxFrequencyDisplay (), &DisplayText::selectCallsign, this, &MainWindow::doubleClickOnCall);
  for (auto * display : {bandActivityDisplay (), rxFrequencyDisplay ()})
    connect (display, &DisplayText::selectStationWithoutTx, this, &MainWindow::selectStationWithoutTx);
  connect (ui->dxCallEntry, &QLineEdit::textEdited, this, [this] {
    cancelAutomaticCQSelection ();
    setBestSPArmed (false);
  });
  connect (ui->houndQueueTextBrowser, &DisplayText::selectCallsign, this, &MainWindow::doubleClickOnFoxQueue);
  connect (ui->foxTxListTextBrowser, &DisplayText::selectCallsign, this, &MainWindow::doubleClickOnFoxInProgress);
  connect (bandActivityDisplay (), &DisplayText::erased, this, &MainWindow::band_activity_cleared);
  connect (rxFrequencyDisplay (), &DisplayText::erased, this, &MainWindow::rx_frequency_activity_cleared);
  m_config.set_decode_rule_samples ([this] {return decodeRuleSamples ();});
  m_config.set_builtin_decode_rule_preview ([this] (auto const& draft, auto const& sample) {
    return previewBuiltinDecodeRules (draft, sample);
  });
  auto * first_filter_action = ui->menuFilters->actions ().value (0);
  auto * edit_rules = new QAction {tr ("Edit Filters, Colors && Alerts…"), ui->menuFilters};
  edit_rules->setObjectName (QStringLiteral ("actionEditDecodeRules"));
  ui->menuFilters->insertAction (first_filter_action, edit_rules);
  m_activeFiltersAction = new QAction {tr ("Active Filters…"), ui->menuFilters};
  m_activeFiltersAction->setObjectName (QStringLiteral ("actionActiveFilters"));
  ui->menuFilters->insertAction (first_filter_action, m_activeFiltersAction);
  m_hiddenStationsAction = new QAction {tr ("Hidden Stations…"), ui->menuFilters};
  m_hiddenStationsAction->setObjectName (QStringLiteral ("actionHiddenStations"));
  ui->menuFilters->insertAction (first_filter_action, m_hiddenStationsAction);
  auto * bypass_filters = new QAction {tr ("Bypass Filters (BP)"), ui->menuFilters};
  bypass_filters->setCheckable (true);
  ui->menuFilters->insertAction (first_filter_action, bypass_filters);
  ui->menuFilters->insertSeparator (first_filter_action);
  connect (bypass_filters, &QAction::toggled, ui->cbBypass, &QCheckBox::setChecked);
  connect (ui->cbBypass, &QCheckBox::toggled, bypass_filters, &QAction::setChecked);
  connect (edit_rules, &QAction::triggered, this, &MainWindow::openDecodeRulesEditor);
  connect (m_activeFiltersAction, &QAction::triggered, this, &MainWindow::showFilterStatusPopup);
  connect (m_hiddenStationsAction, &QAction::triggered, this, [this] {
    if (!m_config.unified_decode_rules_available ())
      {
        m_config.select_decode_rules_page ();
        on_actionSettings_triggered ();
      }
    else if (m_config.edit_hidden_stations (this))
      {
        cancelBestSPForCQSelection ();
        check_button_color ();
      }
  });
  for (auto * pane : {bandActivityDisplay (), rxFrequencyDisplay ()})
    {
      pane->setHiddenStationQuery ([this] (QString const& call) { return isStationHidden (call); });
      pane->setHiddenPortableQuery ([this] (QString const& base) { return isStationHiddenPortable (base); });
      pane->setKnownPrefixResolver ([this] (QString const& token) { return isKnownDxccPrefix (token); });
      connect (pane, &DisplayText::hideStationRequested, this, &MainWindow::hideStation);
      connect (pane, &DisplayText::unhideStationRequested, this, &MainWindow::unhideStation);
      connect (pane, &DisplayText::manageFiltersRequested, this, &MainWindow::openDecodeRulesEditor);
    }
  connect (&m_config, &Configuration::decode_rules_changed, this, &MainWindow::updateDecodeRuleActions);
  connect (&m_config, &Configuration::decode_highlighting_changed, this, &MainWindow::refreshCallRosterPresentation);
  connect (ui->cbBypass, &QCheckBox::toggled, this, [this] {
    refreshHiddenStationPresentation ();
    refreshCallRosterPresentation ();
    updateFilterStatusButton ();
  });
  connect (ui->cbCQonly, &QCheckBox::toggled, this, [this] {
    refreshCallRosterPresentation ();
    updateFilterStatusButton ();
  });
  for (auto const& effect : decodeRuleActions ())
    connect (effect.second, &QAction::triggered, this, [this, key = QString::fromLatin1 (effect.first), action = effect.second] (bool checked) {
      if (m_config.decode_rule_editor_active ())
        {
          action->setChecked (m_config.builtin_decode_rules ().enabled (key));
          m_config.raise_active_decode_rule_editor ();
          return;
        }
      bool saved {false};
      if (key == QLatin1String ("HideB4"))
        saved = m_config.set_worked_filter_mode (QStringLiteral ("HideB4"), QStringLiteral ("IgnoreB4"), checked, false);
      else if (checked && key == QLatin1String ("IgnoreB4"))
        saved = m_config.set_worked_filter_mode (QStringLiteral ("HideB4"), QStringLiteral ("IgnoreB4"), false, true);
      else if (key == QLatin1String ("HideToday"))
        saved = m_config.set_worked_filter_mode (QStringLiteral ("HideToday"), QStringLiteral ("IgnoreToday"), checked, false);
      else if (checked && key == QLatin1String ("IgnoreToday"))
        saved = m_config.set_worked_filter_mode (QStringLiteral ("HideToday"), QStringLiteral ("IgnoreToday"), false, true);
      else
        saved = m_config.set_decode_rule_menu_switch (key, checked);
      if (!saved)
        {
          action->setChecked (m_config.builtin_decode_rules ().enabled (key));
          MessageBox::warning_message (this, tr ("Could not save filter setting"),
                                       tr ("The filter setting could not be written to this profile."));
        }
      check_button_color ();
    });

  m_config.set_ui_language_preference (m_multi_settings->common_value ("UiLanguage").toString ());
  connect (&m_config, &Configuration::ui_language_preference_changed, this, [this] (QString const& language) {
      m_multi_settings->set_common_value ("UiLanguage", language);
      m_settings->sync ();
    });

#if WSJT_ENABLE_UPDATE_CHECK
  initializeUpdateChecker ();
#else
  ui->actionCheck_for_Updates->setVisible (false);
#endif

  // Native menu fonts require a refresh after main window construction.
  QTimer::singleShot (0, this, SLOT (initialize_fonts ()));
  connect (&m_config, &Configuration::text_font_changed, [this] (QFont const& font) {
      set_application_font (font);
    });
  auto const update_interface_theme = [this] {set_application_font (m_config.text_font ());};
  connect (&m_config, &Configuration::interface_theme_changed, this, update_interface_theme);
  connect (&m_theme, &Theme::systemAppearanceChanged, this, update_interface_theme);
  connect (&m_config, &Configuration::decoded_text_font_changed, [this] (QFont const&) {
      setDecodedTextFont (jttyDisplayFont ());
    });

  setWindowTitle (branded_program_title ());

  connect(m_decoderBackend.get (), &DecoderBackend::processStarted, this, [this] {
      if (!m_startup_decoder_reported)
        {
          m_startup_decoder_reported = true;
          PerformanceTrace::milestone (m_startup_trace_run, "decoder.process_started");
        }
    });
  connect(m_decoderBackend.get (), &DecoderBackend::outputAvailable, this, &MainWindow::readFromStdout);
  connect(m_decoderBackend.get (), &DecoderBackend::launched, this, [this] {
      m_activeJt9Decode = {};
      updateDecodeControls ();
    });
  if (ApplicationPaths::managed ())
    connect (m_decoderBackend.get (), &DecoderBackend::processStarted, this, [] {GuiTestTrace::phase ("decoder.started");});
  connect(m_decoderBackend.get (), &DecoderBackend::becameReady, this, [this] {
    GuiTestTrace::phase ("decoder.ready");
      m_decoderCompletedSinceStart = false;
      updateDecodeControls ();
      Q_EMIT decoderBackendStarted ();
      QTimer::singleShot (0, this, [this] {
          auto const pendingResult = publishPendingFt8Decode ();
          if (DecodePublishResult::Failed == pendingResult)
            requestDecoderRestart ("pending FT8 decode publication failed after restart");
        });
    });
  connect(m_decoderBackend.get (), &DecoderBackend::restartInitiated, this, [this] {
      abortJt9Transaction ();
      updateDecodeControls ();
    });
  connect(m_decoderBackend.get (), &DecoderBackend::failed, this, &MainWindow::handleDecoderFailure);
  connect(&p1, &QProcess::started, [this] () {
                                     showStatusMessage (QString {"Started: %1 \"%2\""}.arg (p1.program ()).arg (p1.arguments ().join ("\" \"")));
                                   });
  connect(&p1, &QProcess::readyReadStandardOutput, this, &MainWindow::p1ReadFromStdout);
#if QT_VERSION < QT_VERSION_CHECK (5, 6, 0)
  connect(&p1, static_cast<void (QProcess::*) (QProcess::ProcessError)> (&QProcess::error),
          [this] (QProcess::ProcessError error) {
            subProcessError (&p1, error);
          });
#else
  connect(&p1, &QProcess::errorOccurred, [this] (QProcess::ProcessError error) {
                                           subProcessError (&p1, error);
                                         });
#endif
  connect(&p1, static_cast<void (QProcess::*) (int, QProcess::ExitStatus)> (&QProcess::finished),
          [this] (int exitCode, QProcess::ExitStatus status) {
            if (subProcessFailed (&p1, exitCode, status))
              {
                m_valid = false;          // ensures exit if still
                                          // constructing
                QTimer::singleShot (0, this, SLOT (close ()));
              }
          });

#if QT_VERSION < QT_VERSION_CHECK (5, 6, 0)
  connect(&p3, static_cast<void (QProcess::*) (QProcess::ProcessError)> (&QProcess::error),
          [this] (QProcess::ProcessError error) {
#else
  connect(&p3, &QProcess::errorOccurred, [this] (QProcess::ProcessError error) {
#endif
#if !defined(Q_OS_WIN)
                                           if (QProcess::FailedToStart != error)
#else
                                           if (QProcess::Crashed != error)
#endif
                                             {
                                               subProcessError (&p3, error);
                                             }
                                         });
  connect(&p3, &QProcess::started, [this] () {
                                     showStatusMessage (QString {"Started: %1 \"%2\""}.arg (p3.program ()).arg (p3.arguments ().join ("\" \"")));
                                   });
  connect(&p3, static_cast<void (QProcess::*) (int, QProcess::ExitStatus)> (&QProcess::finished),
          [this] (int exitCode, QProcess::ExitStatus status) {
#if defined(Q_OS_WIN)
            // We forgo detecting user_hardware failures with exit
            // code 1 on Windows. This is because we use CMD.EXE to
            // run the executable. CMD.EXE returns exit code 1 when it
            // can't find the target executable.
            if (exitCode != 1)  // CMD.EXE couldn't find file to execute
#else
            // We forgo detecting user_hardware failures with exit
            // code 127 non-Windows. This is because we use /bin/sh to
            // run the executable. /bin/sh returns exit code 127 when it
            // can't find the target executable.
            if (exitCode != 127)  // /bin/sh couldn't find file to execute
#endif
              {
                subProcessFailed (&p3, exitCode, status);
              }
          });

  // Hook up working frequencies.
  ui->bandComboBox->setModel (m_config.frequencies ());
  ui->bandComboBox->setModelColumn (FrequencyList_v2_101::frequency_mhz_column);
  auto const refresh_band_editor = [this] {updateBandEditor (true);};
  connect (m_config.frequencies (), &QAbstractItemModel::dataChanged, this, refresh_band_editor);
  connect (m_config.frequencies (), &QAbstractItemModel::modelReset, this, refresh_band_editor);
  connect (m_config.frequencies (), &QAbstractItemModel::layoutChanged, this, refresh_band_editor);

  // Enable live band combo box entry validation and action.
  auto band_validator = new LiveFrequencyValidator {ui->bandComboBox
                                                    , m_config.bands ()
                                                    , m_config.frequencies ()
                                                    , &m_operatingFrequency.rx ()
                                                    , m_config.kHz_without_k ()
                                                    , this};
  ui->bandComboBox->setValidator (band_validator);

  // Hook up signals.
  connect (band_validator, &LiveFrequencyValidator::valid, this, [this] (Frequency frequency) {
    requestBandChange (frequency, FrequencyRequestOrigin::User);
  });
  connect (band_validator, &LiveFrequencyValidator::unresolvedSubmission, this,
           [this] {updateBandEditor (true);});

  // hook up configuration signals
  connect (&m_config, &Configuration::leavingSettings, this, &MainWindow::handle_leavingSettings);
  auto * wavelog_radio_timer = new QTimer {this};
  connect (wavelog_radio_timer, &QTimer::timeout, this, [this] {
    Cloudlog::RadioState state;
    if (m_config.is_transceiver_online ())
      {
        state.txFrequency = m_operatingFrequency.tx ();
        state.rxFrequency = m_operatingFrequency.rx ();
        state.mode = m_mode;
      }
    m_cloudlog.updateRadio (state);
  });
  wavelog_radio_timer->start (1000);
  connect (&m_cloudlog, &Cloudlog::radio_status_finished, this, [this] (Cloudlog::UploadResult const& result) {
    if (result.status != Cloudlog::UploadStatus::Success)
      {
        showStatusMessage (result.message);
      }
  });
  connect (&m_config, &Configuration::transceiver_update, this, &MainWindow::handle_transceiver_update);
  connect (&m_config, &Configuration::radio_mode_control_changed,
           this, &MainWindow::handleRadioModeControl);
  m_config.set_frequency_activity_provider ([this] { return rigFrequencyActivity (); });
  connect (&m_config, &Configuration::frequency_result, this,
           [this] (RigFrequency::Result const& result) {
             m_operatingFrequency.setConnectionGeneration (m_config.frequency_generation ());
             auto const rx = m_operatingFrequency.outstandingRxRequest ();
             auto const change = m_operatingFrequency.handleResult (result);
             // An RX request retained for retry still owns its queued step.
             if (m_queuedDialStep && !RigFrequency::same_operation (
                   m_operatingFrequency.outstandingRxRequest (), m_queuedDialStep->pending))
               {
                 auto const step = *m_queuedDialStep;
                 m_queuedDialStep.reset ();
                 if (result.outcome == RigFrequency::Outcome::Established
                     && RigFrequency::same_operation (rx, step.pending)
                     && RigFrequency::same_operation (result.request, step.pending)
                     && !change.after.recoveryRequired && step.target != change.after.rx
                     && nominalFrequencyChangeAllowed (FrequencyRequestOrigin::Automatic))
                   applyDialStep (step.target, step.intent);
               }
             synchronizeOperatingBandState ();
             if (result.outcome == RigFrequency::Outcome::Established)
               {
                 if (result.request.path == RigFrequency::Path::Tx)
                   setXIT (ui->TxFreqSpinBox->value ());
                 reapplyCurrentRigFrequencyCorrection ();
               }
             // The transmit request that went with a refused dial can be replaced only now that its
             // own result is in. The dial has gone back already.
             if (result.refused && result.request.path == RigFrequency::Path::Tx)
               setXIT (ui->TxFreqSpinBox->value ());
             if (auto const dial = m_operatingFrequency.dialAfterRefusal (result))
               {
                 auto const refused = change.after.rx;
                 if (requestBandChange (dial, FrequencyRequestOrigin::User))
                   {
                     setXIT (ui->TxFreqSpinBox->value ());
                     auto message = tr ("The radio does not accept %1 MHz")
                       .arg (Radio::frequency_MHz_string (refused, 6));
                     if (auto const offset = m_config.stations ()->offset (refused))
                       message += tr (" (%1 MHz with the station offset)")
                         .arg (Radio::frequency_MHz_string (refused + offset, 6));
                     showStatusWarning (message);
                   }
               }
             resendHeldDial ();
             // The refused request is retried until the operator acts, so a dial step does not wait for it.
             if (result.refused && m_queuedDialStep && !m_operatingFrequency.snapshot ().pendingRx)
               {
                 auto const step = *m_queuedDialStep;
                 m_queuedDialStep.reset ();
                 if (nominalFrequencyChangeAllowed (FrequencyRequestOrigin::Automatic))
                   applyDialStep (step.target, step.intent);
               }
             if (!m_config.refused_rx_frequency ()) m_refusalShown = {};
             // No other dial was requested: the radio stays where it is, which is not where the dial
             // and the station offset say.
             else if (result.refused && result.request.path == RigFrequency::Path::Rx
                      && !m_operatingFrequency.snapshot ().pendingRx)
               noteUnresolvedRefusal (change.after.rx);
             resumeModeRetune ();
           });
  connect (&m_config, &Configuration::frequency_observation, this,
           [this] (RigFrequency::Evidence const& report) {
             m_operatingFrequency.setConnectionGeneration (m_config.frequency_generation ());
             auto const transition = m_operatingFrequency.observe (report, operatingFrequencyContext ());
             synchronizeOperatingBandState ();
             if (transition.before.rx != transition.after.rx)
               setXIT (ui->TxFreqSpinBox->value ());
             // Until the rig's first online update (which carries its ranges) the
             // dial is still being discovered, which is not an operator change.
             if (m_config.rig_ranges_pending ())
               m_pendingModeRetune.follow (transition.after.rx);
             resumeModeRetune ();
           });
  connect (&m_config, &Configuration::frequency_failure, this,
           [this] (QString const& reason) {
             m_operatingFrequency.requireRecovery ();
             m_first_error = false;
             stop_transmit_on_rig_failure (reason);
             rigFailure (reason, true);
           });
  connect (&m_config, &Configuration::transceiverReceiveAudio, this,
           [this] (ReceiveAudio audio) {
             if (rxFromRadio ()) handleReceiveAudio (std::move (audio));
           });
  connect (&m_config, &Configuration::transceiverReceiveStatus, this,
           [this] (QString const& message) {
             showStatusWarning (message);
           });
  connect (&m_config, &Configuration::transceiverKeyDownRefused, this,
           [this] {
             if (m_tune || m_transmitting || g_iptt == 1 || m_tx_when_ready
                 || ptt1Timer.isActive ())
               requestTxStop (TxEvidence::TxStopReason::Error);
           });
  connect (&m_config, &Configuration::transceiverTunerUnavailable, this,
           [this] {
             cancelRigTune ();
             showStatusWarning (tr ("Hamlib has no tuner command for this radio"));
           });
  connect (&m_config, &Configuration::transceiverTunerRefused, this,
           [this] {
             cancelRigTune ();
             showStatusWarning (tr ("The radio refused to start its tuner"));
           });
  connect (&m_config, &Configuration::transceiver_TCImodActive, this, &MainWindow::tci_mod_active);
  connect(&m_config, &Configuration::continuousAudioAvailable, this,
          [this](JttyReceiveMailboxPtr mailbox) {
            consumeJttyAudio(std::move(mailbox));
          });
  connect (&m_config, &Configuration::txSourceCommitted,
           this, &MainWindow::recordTxSourceCommit, Qt::QueuedConnection);
  connect (&m_config, &Configuration::rawTxPlayoutSnapshot,
           this, &MainWindow::recordRawTxPlayout, Qt::QueuedConnection);
  connect (&m_config, &Configuration::transceiver_jtty_drained, this, &MainWindow::onJttyBackendDrained);
  connect (&m_config, &Configuration::transceiver_jtty_progress, this, &MainWindow::onJttyBackendProgress);
  connect (&m_config, &Configuration::transceiver_jtty_enqueue_accepted, this, &MainWindow::onJttyBackendEnqueueAccepted);
  connect (&m_config, &Configuration::transceiver_jtty_enqueue_failed, this, &MainWindow::onJttyBackendEnqueueFailed);
  connect (&m_config, &Configuration::transceiver_closing, this, &MainWindow::handle_transceiver_closing);
  connect (&m_config, &Configuration::transceiver_failure, this, &MainWindow::handle_transceiver_failure);
  connect (&m_config, &Configuration::radio_connection_lost, this, [this] (QString const& reason) {
      // The rig is opened again by Configuration; what this application had is sent again once the
      // new connection is online.
      stop_transmit_on_rig_failure (reason);
      statusBar ()->showMessage (tr ("Connection to the radio lost (%1); reconnecting").arg (reason), 20000);
      if (m_iq_audio) beginRigRestore ();    // not for a rig that only Test CAT opened
    });
  m_resumeMonitorTimer.setSingleShot (true);
  connect (&m_resumeMonitorTimer, &QTimer::timeout, this, &MainWindow::resumeMonitorAfterRigRestart);
  connect (&m_config, &Configuration::recovery_started,
           this, &MainWindow::stop_transmit_on_rig_failure);
  // The recovery opens the rig again, which gives a radio IQ rig a new slice at the radio's defaults.
  // Only when the receive audio comes from the radio: the restore ends by turning Monitor back on.
  connect (&m_config, &Configuration::radio_closed_for_recovery, this, [this] {
      if (m_iq_audio) beginRigRestore ();
    });
  // A rig change in Settings: what is scheduled is stopped and the dial saved while it is still the
  // operator's. Monitor is left to the restore and to on_actionSettings_triggered.
  connect (&m_config, &Configuration::radio_iq_rig_replaced, this, [this] {
      if (!m_iq_audio) return;
      stop_transmit_on_rig_failure (tr ("The radio is being reopened"));
      beginRigRestore (false);
    });
  // Closing the rig unkeys the radio. A message ends with its period, but Tune has no end of its own.
  connect (&m_config, &Configuration::rig_replaced, this, [this] {
      if (m_tune && !m_iq_audio) stop_tuning ();
    });
  connect (&m_config, &Configuration::hamlib_audio_error, this, &MainWindow::showSoundInError);
  connect (&m_config, &Configuration::recovery_failed, this, [this] (QString const& reason) {
    stop_transmit_on_rig_failure (reason);
    // Retry opens the rig on a new slice: what was in use before the failure waits for it. A radio
    // without IQ accepted in Settings ends the wait.
    if (m_iq_audio) beginRigRestore ();
    else abandonRigRestore ();
    m_first_error = false;
    rigFailure (reason, true);
  });
  auto * bar = statusBar ();
  auto * recovery_label = new RecoveryStatusLabel {bar};
  recovery_label->setObjectName (QStringLiteral ("rigRecoveryStatus"));
  recovery_label->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Preferred);
  recovery_label->setMinimumWidth (1); // allow elision below QLabel's minimum text width
  recovery_label->setTextFormat (Qt::PlainText);
  recovery_label->hide ();
  auto recovery_button = [bar] (QString const& name, QString const& text, QString const& description) {
    auto * button = new QToolButton {bar};
    button->setObjectName (name);
    button->setText (text);
    button->setToolButtonStyle (Qt::ToolButtonTextOnly);
    button->setFocusPolicy (Qt::StrongFocus);
    button->setAccessibleDescription (description);
    button->hide ();
    return button;
  };
  auto * stop_recovery = recovery_button (QStringLiteral ("stopRigRecovery"), tr ("Stop trying"),
                                          tr ("Stop automatic radio connection attempts."));
  auto * retry_recovery = recovery_button (QStringLiteral ("retryRigRecovery"), tr ("Retry"),
                                           tr ("Retry the radio connection."));
  connect (retry_recovery, &QToolButton::clicked, &m_config, &Configuration::retry_recovery);
  connect (stop_recovery, &QToolButton::clicked, &m_config, &Configuration::stop_recovery);
  // QStatusBar includes registered hidden widgets when it calculates its minimum height.
  auto set_present = [bar] (QWidget * widget, bool present) {
    if (present && widget->isHidden ())
      {
        bar->addPermanentWidget (widget);
        widget->show ();
      }
    else if (!present && !widget->isHidden ()) bar->removeWidget (widget);
  };
  auto const last_tx_width = last_tx_label.minimumWidth ();
  connect (&m_config, &Configuration::recovery_status, this,
    [this, recovery_label, stop_recovery, retry_recovery, set_present, last_tx_width]
    (QString const& text, Configuration::RecoveryStatus status) {
      using Status = Configuration::RecoveryStatus;
      // Let the recovery message use the space normally reserved for the last transmission.
      bool const idle = status == Status::Inactive;
      last_tx_label.setMinimumWidth (idle ? last_tx_width : 1);
      recovery_label->setText (text);
      recovery_label->setToolTip (text);
      recovery_label->setAccessibleName (text);
      set_present (recovery_label, !idle);
      set_present (stop_recovery, status == Status::Recovering || status == Status::Paused);
      set_present (retry_recovery, status == Status::Stopped);
    });
  connect (&m_config, &Configuration::udp_server_changed, m_messageClient, &MessageClient::set_server);
  connect (&m_config, &Configuration::udp_server_port_changed, m_messageClient, &MessageClient::set_server_port);
  connect (&m_config, &Configuration::udp_TTL_changed, m_messageClient, &MessageClient::set_TTL);
  connect (&m_config, &Configuration::accept_udp_requests_changed, m_messageClient, &MessageClient::enable);
  connect (&m_config, &Configuration::enumerating_audio_devices, [this] () {
                                                                   showStatusMessage (tr ("Enumerating audio devices"));
                                                                 });

  // set up configurations menu
  connect (m_multi_settings, &MultiSettings::configurationNameChanged, this, [this] (QString const& name) {
      m_callRosterModel->clearAll ();
      if ("Default" != name) {
        config_label.setText (name);
        config_label.show ();
      }
      else {
        config_label.hide ();
      }
      if (!programStart) {    // set programStart to true for 2 seconds when changing Configurations
        programStart = true;
        QTimer::singleShot (2000, this, [=] {programStart=false;});
      }
      statusUpdate ();
#if defined(Q_OS_WIN)
      QTimer::singleShot (250, this, [=] {
        // Re-sending the application's own frequency is not an operator change:
        // a pending calibration start survives it.
        if (m_closing || rigFailed || !m_config.is_transceiver_online ()) return;
        // The HRD resend must not replace a discovered dial or a newer selection.
        auto const dial = m_operatingFrequency.rx ();
        if (dial != m_operatingFrequency.remembered () && (dial || m_rigState.online () || m_monitoring)) return;
        auto const pending_retune = m_pendingModeRetune;
        // Echo is restored (or left following the radio) by the restore policy
        // in OperatingFrequency::reconcile, not by copying the saved dial here.
        if (m_mode != "Echo" && requestNominalFrequencyChange (
              m_operatingFrequency.remembered (), FrequencyRequestOrigin::Automatic))
          {
            m_msk144basefreq = m_operatingFrequency.remembered ();  // This is needed for Hamradio Deluxe
            m_pendingModeRetune = pending_retune;
            m_pendingModeRetune.follow (m_operatingFrequency.snapshot ().rx);
          }
      });
#endif
    });
  m_multi_settings->create_menu_actions (this, ui->menuConfig);
  connect (ui->menuConfig, &QMenu::aboutToShow, this, [this] {
    m_configurationsMenuOpen = true;
  });
  connect (ui->menuConfig, &QMenu::aboutToHide, this, [this] {
    m_configurationsMenuOpen = false;
    scheduleDeferredRigFailureFlush ();
  });
  m_configurations_button = m_rigErrorMessageBox.addButton (tr ("Configurations...")
                                                            , QMessageBox::ActionRole);

  // set up message text validators
  ui->tx1->setValidator (new QRegularExpressionValidator {MainWindow::message_alphabet, this});
  ui->tx2->setValidator (new QRegularExpressionValidator {MainWindow::message_alphabet, this});
  ui->tx3->setValidator (new QRegularExpressionValidator {MainWindow::message_alphabet, this});
  ui->tx4->setValidator (new QRegularExpressionValidator {MainWindow::message_alphabet, this});
  ui->tx5->setValidator (new QRegularExpressionValidator {MainWindow::message_alphabet, this});
  ui->tx6->setValidator (new QRegularExpressionValidator {MainWindow::message_alphabet, this});

  // Free text macros model to widget hook up.
  ui->tx5->setModel (m_config.macros ());
  connect (ui->tx5->lineEdit(), &QLineEdit::editingFinished,
           [this] () {on_tx5_currentTextChanged (ui->tx5->lineEdit()->text());});
  connect(&m_guiTimer, &QTimer::timeout, this, &MainWindow::guiUpdate);
  m_guiTimer.start(100);   //### Don't change the 100 ms! ###

  stopWRTimer.setSingleShot(true);
  connect(&stopWRTimer, &QTimer::timeout, this, &MainWindow::stopWRTimeout);

  stopWCTimer.setSingleShot(true);
  connect(&stopWCTimer, &QTimer::timeout, this, &MainWindow::stopWCTimeout);

  m_pounceSelectionTimer.setSingleShot (true);
  connect (&m_pounceSelectionTimer, &QTimer::timeout, this, [] {pounce = false;});

  ptt0Timer.setSingleShot(true);
  connect(&ptt0Timer, &QTimer::timeout, this, &MainWindow::stopTx2);

  ptt1Timer.setSingleShot(true);
  connect(&ptt1Timer, &QTimer::timeout, this, &MainWindow::startTx2);

  m_jttyTxWatchdog.setSingleShot(true);
  connect(&m_jttyTxWatchdog, &QTimer::timeout, this, &MainWindow::handleJttyTxWatchdog);
  m_jttyEnqueueWatchdog.setSingleShot (true);
  connect (&m_jttyEnqueueWatchdog, &QTimer::timeout,
           this, &MainWindow::handleJttyEnqueueTimeout);
#ifdef WIN32
  m_mmttyHandoffWatchdog.setSingleShot (true);
  connect (&m_mmttyHandoffWatchdog, &QTimer::timeout,
           this, &MainWindow::handleMmttyHandoffTimeout);
#endif

  m_refSpecTimer.setInterval(1000);
  connect(&m_refSpecTimer, &QTimer::timeout, this, &MainWindow::updateReferenceSpectrumCountdown);

  p1Timer.setSingleShot(true);
  connect(&p1Timer, &QTimer::timeout, this, &MainWindow::startP1);

  logQSOTimer.setSingleShot(true);
  connect (&logQSOTimer, &QTimer::timeout, this, &MainWindow::processLogRequests);
  m_repeatDeadline.setSingleShot (true);
  m_repeatDeadline.setTimerType (Qt::PreciseTimer);
  connect (&m_repeatDeadline, &QTimer::timeout, this, [this] {
    endQsoRepeat (QsoRepeatEnd::Deadline);
  });
  connect (m_logDlg.data (), &QDialog::finished, this, [this] (int result) {
    if (m_openLogQso) {
      if (result != QDialog::Accepted
          && m_openLogQso->context->logState == QsoCompletion::LogState::Pending)
        m_openLogQso->context->logState = m_openLogQso->context->confirmedAt.isValid ()
          ? QsoCompletion::LogState::Declined : QsoCompletion::LogState::None;
      m_openLogQso.reset ();
    }
    logQSOTimer.start (0);
  });

  tuneButtonTimer.setSingleShot(true);
  connect(&tuneButtonTimer, &QTimer::timeout, this, &MainWindow::end_tuning);

  rigTuneTimer.setSingleShot (true);
  connect (&rigTuneTimer, &QTimer::timeout, this, [this] {
      m_pendingRigTune = false;
      m_config.transceiver_tune (false);
      ui->tuneButton->setChecked (false);
      ui->tuneButton->setText ("Tune");
    });

  tuneATU_Timer.setSingleShot(true);
  connect(&tuneATU_Timer, &QTimer::timeout, this, &MainWindow::stopTuneATU);

  // Checked before every open of the footswitch port, including reconnects:
  // on Linux a /dev/serial/by-id/... name only resolves once its adapter is
  // plugged in, so a clash can appear after the check in Settings.
  m_footswitch.setPortGuard ([this] (QString const&) {
      return m_config.footswitch_port_clash ()
        ? tr ("it is also the CAT or PTT port") : QString {};
    });
  connect (&m_footswitch, &FootswitchInput::pressed, this, &MainWindow::footswitchPressed);
  connect (&m_footswitch, &FootswitchInput::released, this, &MainWindow::footswitchReleased);
  connect (&m_footswitch, &FootswitchInput::error, this, [this] (QString const& reason) {
      statusBar ()->showMessage (reason); // stays until the next message
    });
  connect (&m_footswitch, &FootswitchInput::waitingForRelease, this, [this] {
      statusBar ()->showMessage (tr ("Footswitch is closed: release it to arm it"));
    });
  connect (&m_footswitch, &FootswitchInput::readyAfterRelease, this, [this] {
      showStatusMessage (tr ("Footswitch released: ready"));
    });
  m_footswitchLimitTimer.setSingleShot (true);
  m_footswitchLimitTimer.setInterval (footswitch_tx_limit_ms);
  connect (&m_footswitchLimitTimer, &QTimer::timeout, this, [this] {
      if (m_footswitchTune && m_tune)
        {
          stopFootswitchTx ();
          m_footswitchLimitReached = true;
          statusBar ()->showMessage (tr ("Footswitch transmission stopped after 3 minutes: "
                                         "release and press again to transmit"));
        }
    });
  connect (&m_footswitch, &FootswitchInput::restored, this, [this] (QString const& port) {
      showStatusMessage (tr ("Footswitch active again on %1").arg (port));
    });
  // Settings is about to open CAT or PTT (e.g. Test CAT) on the port the
  // running footswitch holds: let go of it first. It is started again
  // when Settings closes (applyFootswitchSettings refuses a clashing port).
  connect (&m_config, &Configuration::footswitch_port_needed, this, [this] {
      if (!(m_footswitch.isActive () || m_footswitch.isRetrying ())) return;
      stopFootswitchTx ();
      m_footswitch.stop ();
      m_footswitchPortReleased = true;
      statusBar ()->showMessage (tr ("Footswitch released: its port is needed for CAT or PTT"));
    });
  applyFootswitchSettings ();

  killFileTimer.setSingleShot(true);
  connect(&killFileTimer, &QTimer::timeout, this, &MainWindow::killWaveFile);

  uploadTimer.setSingleShot(true);
  connect(&uploadTimer, &QTimer::timeout, [this] () {uploadWSPRSpots ("FST4W" == m_mode);});

  TxAgainTimer.setSingleShot(true);
  connect(&TxAgainTimer, SIGNAL(timeout()), this, SLOT(TxAgain()));

  connect (m_wideGraph, &WideGraph::setFreq3, this, &MainWindow::setFreq4);
  // A double-click on a callsign label (FT8, FT4) does what a double-click on the
  // decode line it came from does: it starts the QSO.
  connect (m_wideGraph, &WideGraph::callDoubleClicked, this,
           [this] (QString const& line, Qt::KeyboardModifiers modifiers) {
             if (m_mode != "FT8" && m_mode != "FT4") return;
             doubleClickOnCall2 (line, QString {}, modifiers, QString {});
           });
  // A click on a callsign label on the waterfall: the Rx frequency goes to that
  // signal (the plotter does that). In JTTY it also sets DX Call, and the Tx
  // frequency if the Wide Graph box "Tx on call" asks for it. That box is a
  // JTTY option; in FT8 and FT4 a click does not touch DX Call or Tx.
  connect (m_wideGraph, &WideGraph::callClicked, this,
           [this] (QString const& call, int frequency, bool setTx) {
             if (m_mode != "JTTY") return;
             ui->dxCallEntry->setText (call);
             if (setTx && ui->TxFreqSpinBox->isEnabled ()) ui->TxFreqSpinBox->setValue (frequency);
           });

  updateDecodeControls ();

  m_msg[0][0]=0;

  char const * const power[] = {"1 mW","2 mW","5 mW","10 mW","20 mW","50 mW","100 mW","200 mW","500 mW",
                  "1 W","2 W","5 W","10 W","20 W","50 W","100 W","200 W","500 W","1 kW"};
  for(auto i = 0u; i < sizeof power / sizeof power[0]; ++i)  { //Initialize dBm values
    auto dBm = int ((10. * i / 3.) + .5);
    ui->TxPowerComboBox->addItem (QString {"%1 dBm  %2"}.arg (dBm).arg (power[i]), dBm);
  }
  ui->respondComboBox->addItem(tr ("CQ: None"), static_cast<int> (AutoRespondPolicy::None));
  ui->respondComboBox->addItem(tr ("CQ: First"), static_cast<int> (AutoRespondPolicy::First));
  ui->respondComboBox->addItem(tr ("CQ: Max Dist"), static_cast<int> (AutoRespondPolicy::MaxDistance));
  ui->respondComboBox->addItem(tr ("CQ: Max dB"), static_cast<int> (AutoRespondPolicy::MaxSignal));
  ui->respondComboBox->addItem(tr ("CQ: Min dB"), static_cast<int> (AutoRespondPolicy::MinSignal));

  RoundRobinSelection::initialize (*ui->RoundRobin, tr ("Random"));

  m_dateTimeRcvdRR73=QDateTime::currentDateTimeUtc();
  m_dateTimeSentTx3=QDateTime::currentDateTimeUtc();

  ui->labAz->setText("");
  auto t = "UTC   dB   DT Freq    " + tr ("Message");
  setDecodeHeadings(t, t);
  ui_initialize.finish ();
  PerformanceTrace::Phase settings_restore {m_startup_trace_run, "mainwindow.settings_restore"};
  readSettings();            //Restore user's setup parameters
  connect (&m_astroController, &AstroController::tracking_update,
           this, &MainWindow::resetAstroRigCorrection);
  updateDecodeRuleActions ();
  settings_restore.finish ();
  PerformanceTrace::Phase runtime_initialize {m_startup_trace_run, "mainwindow.runtime_initialize"};
  connect (ui->respondComboBox, QOverload<int>::of (&QComboBox::currentIndexChanged), this,
           [this] (int) {
             if (AutoRespondPolicy::None == autoRespondPolicy()) {
               m_autoRespondPeriodState.disarm();
             }
             check_button_color();
             cancelBestSPForCQSelection ();
           });
  m_audioThread.start (m_audioThreadPriority);

  {
    //delete any .quit file that might have been left lying around
    //since its presence will cause jt9 to exit a soon as we start it
    //and decodes will hang
    QFile quitFile {m_config.temp_dir ().absoluteFilePath (".quit")};
    while (quitFile.exists ())
      {
        if (!quitFile.remove ())
          {
            if (m_automated_test)
              {
                GuiTestTrace::phase ("decoder.quit-file-failed");
                QTimer::singleShot (0, this, [] {QCoreApplication::exit (EXIT_FAILURE);});
                break;
              }
            MessageBox::query_message (this, tr ("Error removing \"%1\"").arg (quitFile.fileName ())
                                       , tr ("Click OK to retry"));
          }
      }
  }

  {
    PerformanceTrace::Phase decoder_start {m_startup_trace_run, "decoder.start_request"};
    DecoderBackend::LaunchSettings launch;
    launch.programDirectory = m_appDir;
    launch.writeableDataDirectory = m_config.writeable_data_dir ().absolutePath ();
    launch.temporaryDirectory = m_config.temp_dir ().absolutePath ();
    launch.dataDirectory = m_decoderDataDir.absolutePath ();
    launch.environment = m_env;
    m_decoderBackend->start (launch);
  }

  {
    PerformanceTrace::Phase wisdom_import {m_startup_trace_run, "fft_wisdom.import"};
    auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir ().absoluteFilePath ("wsjtx_wisdom.dat"))};
    fftwf_import_wisdom_from_filename (fname.toLocal8Bit ());
  }

  m_ntx = 6;
  ui->txrb6->setChecked(true);

  connect (&m_wav_load_coordinator, &WavLoadCoordinator::loadingChanged,
           this, [this] (bool) {
             updateDecodeControls ();
           });
  connect (&m_wav_load_coordinator, &WavLoadCoordinator::resultReady,
           this, &MainWindow::wav_file_loaded);

  connect (&watcher3, &QFutureWatcher<FastDecodeResult>::finished, this, [this] {
    auto const result = watcher3.result ();
    std::copy (result.arguments.begin (), result.arguments.end (), narg);
    std::memcpy (m_msg, result.messages.data (), sizeof m_msg);
    m_fastDecodePending = false;
    fast_decode_done ();
  });
  
  m_tci = m_config.is_tci();
  m_tci_audio = (m_config.tci_audio() && m_config.is_tci());
  m_iq_audio = m_config.iq_audio ();

  {
    PerformanceTrace::Phase audio_start {m_startup_trace_run, "audio.start_request"};
    if (!m_tci_audio) {
      applyAudioSourceSelection ();
      if (!rxFromRadio ()) startSoundcardInputStream ();
      if (m_config.hamlib_audio_tx () || !m_config.audio_output_device ().isNull ())
        {
          Q_EMIT initializeAudioOutputStream (m_config.audio_output_device ()
                                              , AudioDevice::Mono == m_config.audio_output_channel () ? 1 : 2
                                              , m_tx_audio_buffer_frames);
        }
      Q_EMIT transmitFrequency (ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ());
    }
  }
  // Connected only after the initial start so restoring the saved Full
  // Duplex state in readSettings () does not restart the stream.
  connect (ui->actionFull_Duplex_Mode, &QAction::toggled, this,
           [this] (bool) {applyRxAudioBufferSize ();});

  {
    PerformanceTrace::Phase logbook_initialize {m_startup_trace_run, "logbook.initialize_request"};
    enable_DXCC_entity (m_config.DXCC ());  // sets text window proportions and (re)inits the logbook
  }

  // this must be done before initializing the mode as some modes need
  // to turn off split on the rig e.g. WSPR
  {
    PerformanceTrace::Phase rig_start {m_startup_trace_run, "rig.start_request"};
    // the rig opens the IQ stream at this rate, before the IQ window exists to say it
    IqStreamRate::requested () = IqStreamRate::validOrDefault (
        m_settings->value ("IqWaterfall/StreamRate", IqStreamRate::default_hz).toInt ());
    m_config.transceiver_online ();
  }
  bool vhf {m_config.enable_VHF_features ()};

  ui->txFirstCheckBox->setChecked(m_txFirst);
  morse_(const_cast<char *> (m_config.my_callsign ().toLatin1().constData()),
         const_cast<int *> (icw), &m_ncw, (FCL)m_config.my_callsign().length());
  // The radio IQ spectrum window; hidden until chosen from the View menu, and
  // kept only while radio IQ is the receive source.
  m_iqWaterfall = new IqWaterfall {m_settings, this};
  m_actionIqSpectrum = ui->menuView->addAction (tr ("Radio IQ Spectrum"));
  m_actionIqSpectrum->setEnabled (m_iq_audio);
  connect (m_actionIqSpectrum, &QAction::triggered, this, [this] {
      m_iqWaterfall->show ();
      m_iqWaterfall->raise ();
    });
  connect (&m_config, &Configuration::transceiverIqSpectrum, this,
           [this] (IqSpectrumRow const& row) {
             if (!m_iq_audio) return;
             m_iqRestart.spectrumRow (row.bin_hz, row.db.size (), guiUtcNow ().toMSecsSinceEpoch ());
             m_iqWaterfall->addRow (row, static_cast<double> (m_operatingFrequency.rx ()));
           });
  // A click in the IQ window acts as in the Wide Graph (left: Rx, Shift or
  // right: Tx, Ctrl: both) when it lies from 200 to 5000 Hz above the dial. Only a
  // click outside that range changes the radio frequency (the window sends it after
  // the double-click interval): if the dial stays in the band in use, it moves so
  // the clicked frequency falls at 1500 Hz, the audio frequencies chosen by the
  // click are put there, and an armed Enable Tx is switched off.
  connect (m_iqWaterfall, &IqWaterfall::frequencyClicked, this, [this] (double rf, IqWaterfall::Target target) {
      constexpr int decode_low = 200, decode_high = 5000, retune_audio = 1500;
      auto const dial = m_operatingFrequency.rx ();
      if (!dial) return;
      auto const apply = [this, target] (int audio) {
          int const rx = ui->RxFreqSpinBox->value (), tx = ui->TxFreqSpinBox->value ();
          switch (target)
            {
            case IqWaterfall::Target::Rx: setFreq4 (audio, tx); break;
            case IqWaterfall::Target::Tx: setFreq4 (rx, audio); break;
            case IqWaterfall::Target::Both: setFreq4 (audio, audio); break;
            }
        };
      double const offset = rf - static_cast<double> (dial);
      if (offset >= decode_low && offset <= decode_high)
        apply (static_cast<int> (std::lround (offset)));
      else if (iqMoveDial (rf - retune_audio))
        apply (retune_audio);
    });
  // a double click on a call label sets up a QSO (DX call, grid, messages) but never enables Tx
  connect (m_iqWaterfall, &IqWaterfall::callDoubleClicked, this,
           [this] (QString const line, Qt::KeyboardModifiers modifiers) {     // a copy: the labels can be cleared meanwhile
             auto const hunt = m_iqHuntLines.constFind (line);
             if (hunt != m_iqHuntLines.constEnd ())
               {
                 iqHuntLineClicked (line, *hunt, modifiers);
                 return;
               }
             if (m_mode != "FT8" && m_mode != "FT4" && m_mode != "JT65" && m_mode != "Q65") return;
             auto const wide = m_iqWideLines.constFind (line);
             if (wide != m_iqWideLines.constEnd ())
               {
                 if (m_iqWideMode != m_mode) return;      // heard in another mode
                 // decoded outside the band the decoder reads: move the dial just far enough to bring it
                 // inside, then set up the QSO from the line as for a main label, never enabling Tx; the
                 // line's audio column is relative to the old dial, so Rx and Tx are put on the signal afterwards
                 auto const dial = m_operatingFrequency.rx ();
                 double const rf = wide.value ();
                 if (iqRefusedBySpecialOp (line)) return;
                 double range_low, range_high;
                 iqLabelRange (range_low, range_high, m_mode);
                 auto const target = IqHuntSlots::wideDial (rf, static_cast<double> (dial), range_low, range_high);
                 if (!dial) return;
                 if (!target.ok)
                   {
                     statusBar ()->showMessage (tr ("The main decoder reads no audio range in this mode, so that signal cannot be placed."), 8000);
                     return;
                   }
                 if (!iqLabelRetuneStaysInBand (target.dial_hz)) return;
                 if (requestNominalFrequencyChange (static_cast<Frequency> (std::llround (target.dial_hz)),
                                                    FrequencyRequestOrigin::User))
                   {
                     {
                       QScopedValueRollback<bool> no_tx {m_suppressTxEnable, true};
                       doubleClickOnCall2 (line, QString {}, modifiers, QString {});
                     }
                     iqPlaceOnSignal (target.audio_hz, modifiers);
                     if (m_auto && m_operatingFrequency.rx () != dial) auto_tx_mode (false);
                   }
                 return;
               }
             QScopedValueRollback<bool> no_tx {m_suppressTxEnable, true};
             doubleClickOnCall2 (line, QString {}, modifiers, QString {});
           });
  connect (m_iqWaterfall, &IqWaterfall::decodeAgainRequested, this, [this] {freezeDecode (2);});
  // wheel over the window: up or down the band in use, an eighth of the view a notch
  connect (m_iqWaterfall, &IqWaterfall::tuneRequested, this, [this] (double delta_hz) {
      if (auto const dial = m_operatingFrequency.rx ()) iqMoveDial (static_cast<double> (dial) + delta_hz);
    });
  // the Rx and Tx audio frequencies as bars, as in the Wide Graph
  auto const iq_marks = [this] {
      auto const bars = m_wideGraph->audioBars ();     // the Wide Graph's own modes and widths
      m_iqWaterfall->setAudioMarks (ui->RxFreqSpinBox->value (), ui->TxFreqSpinBox->value (),
                                    bars.rx ? bars.rx_bandwidth : -1.0, bars.tx ? bars.tx_bandwidth : -1.0,
                                    bars.tx_offset);
    };
  connect (ui->RxFreqSpinBox, QOverload<int>::of (&QSpinBox::valueChanged), m_iqWaterfall, iq_marks);
  connect (ui->TxFreqSpinBox, QOverload<int>::of (&QSpinBox::valueChanged), m_iqWaterfall, iq_marks);
  connect (&m_config, &Configuration::transceiverIqSpectrum, m_iqWaterfall, iq_marks);
  iq_marks ();
  // The receive antenna is remembered for each band. Nothing is sent to the radio until an antenna
  // has been chosen in the window; a stored RxAntenna of 1 or more (written whether or not one
  // was chosen) counts as chosen. The answer is stored, so it is decided once.
  m_iqAntennaChosen = m_settings->value ("IqWaterfall/AntennaChosen",
                                         m_settings->value ("IqWaterfall/RxAntenna", 0).toInt () > 0).toBool ();
  m_settings->setValue ("IqWaterfall/AntennaChosen", m_iqAntennaChosen);
  // The stream is opened at the rate chosen in the window (saved with it), and reopened when it changes.
  IqStreamRate::requested () = m_iqWaterfall->streamRateHz ();
  connect (m_iqWaterfall, &IqWaterfall::streamRateChanged, this, [this] (int rate_hz) {
      if (rate_hz != IqStreamRate::requested ().load ())
        {
          m_iqRestart.restarted (guiUtcNow ().toMSecsSinceEpoch ());
        }
      IqStreamRate::requested () = rate_hz;
    });
  connect (m_iqWaterfall, &IqWaterfall::centerRequested, this, [this] (double hz) {iqCenterRequested (hz);});
  connect (m_iqWaterfall, &IqWaterfall::rxAntennaChosen, this, [this] (int antenna) {
      m_iqAntennaChosen = true;
      m_settings->setValue ("IqWaterfall/AntennaChosen", true);
      iqBandWatch ();                        // a band change not yet noticed comes first
      m_iqWaterfall->setRxAntenna (antenna); // it may have shown the new band's antenna meanwhile
      m_iqBandAntenna = antenna;
      if (!m_iqBand.isEmpty ()) m_settings->setValue (iqAntennaKey (m_iqBand), antenna);
      sendIqAntenna (antenna);
    });
  connect (m_iqWaterfall, &IqWaterfall::txAntennaChosen, this, [this] (int port) {
      if (iqTxKeyed ())
        {
          iqTxAntennaCheck ();               // the box goes back to what is true
          MessageBox::warning_message (this, tr ("Transmit antenna"),
                                       tr ("The transmit antenna is not changed during a transmission."));
          return;
        }
      iqBandWatch ();
      if (!m_iqBand.isEmpty ()) m_settings->setValue (iqTxAntennaKey (m_iqBand), port);
      m_iqTxResent = true;                   // this send is the operator's choice
      iqSendTxAntenna (port);
      iqTxAntennaCheck ();
    });
  connect (&m_config, &Configuration::transceiverAntennas, this, [this] (int, int tx) {
      m_iqTxReported = tx;
      iqTxAntennaCheck ();
    });
  // FT8, JT65 and Q65 decoded over the whole displayed span: the extra channels of the
  // IQ stream are decoded by jt9 processes of their own, and what they hear
  // outside the band of the main decoder is listed in Band Activity and marked
  // in the IQ window.
  // The decoder works on a thread of its own: Windows sometimes takes seconds to start a
  // process, and that must not stop the window.
  m_iqMultiThread = new QThread {this};
  m_iqMulti = new IqMultiDecoder;
  m_iqMulti->moveToThread (m_iqMultiThread);
  connect (m_iqMultiThread, &QThread::finished, m_iqMulti, &QObject::deleteLater);
  connect (m_iqMulti, &IqMultiDecoder::periodSkipped, this,
           [this, noted = std::make_shared<QElapsedTimer> ()] {
             if (noted->isValid () && !noted->hasExpired (60000)) return;
             noted->start ();
             showStatusWarning (tr ("Wide decode could not keep up: a period was skipped"));
           });
  connect (m_iqMulti, &IqMultiDecoder::decodersFailed, this,
           [this, noted = std::make_shared<QElapsedTimer> ()] (int failed, int total) {
             if (m_closing || (noted->isValid () && !noted->hasExpired (60000))) return;
             noted->start ();
             showStatusWarning (tr ("Wide decode: %1 of %2 decoders failed in the last period").arg (failed).arg (total));
           });
  m_iqMultiThread->start ();
  m_iqWideTimer = new QTimer {this};
  m_iqWideTimer->setInterval (2000);
  connect (m_iqWideTimer, &QTimer::timeout, this, &MainWindow::updateIqWide);
  m_iqWideTimer->start ();
  m_iqBandTimer = new QTimer {this};
  m_iqBandTimer->setInterval (500);
  connect (m_iqBandTimer, &QTimer::timeout, this, &MainWindow::iqBandWatch);
  m_iqBandTimer->start ();
  connect (m_iqWaterfall, &IqWaterfall::wideDecodeChanged, this, &MainWindow::updateIqWide);
  // Like Wide decode, the slots' decoder processes are started from a thread of their own.
  m_iqHuntThread = new QThread {this};
  m_iqHunt = new IqHuntScheduler;
  m_iqHunt->moveToThread (m_iqHuntThread);
  connect (m_iqHuntThread, &QThread::finished, m_iqHunt, &QObject::deleteLater);
  m_iqHuntThread->start ();
  m_iqHuntPanel = new IqHuntPanel {m_settings, m_iqWaterfall};
  m_iqWaterfall->setBottomPanel (m_iqHuntPanel);
  connect (m_iqWideTimer, &QTimer::timeout, this, &MainWindow::updateIqHunt);
  connect (m_iqHuntPanel, &IqHuntPanel::settingsChanged, this, &MainWindow::updateIqHunt);
  connect (m_iqHuntPanel, &IqHuntPanel::resetCountsRequested, this, [this] {
      // the scheduler lives on its own thread and may be busy starting decoders: do not wait for it,
      // it refreshes the rows itself once the counts are zero
      QMetaObject::invokeMethod (m_iqHunt, [this, d = m_iqHunt] {
          d->resetDropped ();
          QMetaObject::invokeMethod (this, [this] {updateIqHunt ();}, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    });
  connect (m_iqHunt, &IqHuntScheduler::decoded, this,
           [this] (QList<IqHuntScheduler::Result> const& list, qint64 period_start) {
             if (m_closing) return;
             if (period_start < m_iqWideBandChangeUtc) return;     // heard on the band left
             QList<IqHuntScheduler::Result> visible_results;
             visible_results.reserve (list.size ());
             // call labels on the waterfall, as for Wide decode
             for (auto const& x : list)
               {
                 // the job's own setting: the slot may have been changed since it was submitted
                 auto const& what = x.what;
                 double const table_hz = x.table_hz;
                 bool const valid_slot = table_hz > 0.0 && table_hz == m_iqHuntTable[x.slot];
                 // labels are held for twice the period plus 5 s, but at least as long as an FT8 label
                 // (an FT4 station transmits only every other period)
                 if (x.mode == IqHuntRun::Mode::WSPR)
                   {
                     if (!x.call.isEmpty () && isStationHidden (x.call)
                         && !isActiveQsoPartner (x.call) && !ui->cbBypass->isChecked ())
                       continue;
                     visible_results.append (x);
                     // a WSPR spot is a transmitter announcing itself, so it is labelled as a CQ; the
                     // key identifies the spot (a double click on it does nothing)
                     if (!valid_slot || x.call.isEmpty ()) continue;
                     QString const line = QString {"WSPR %1 %2 %3 %4 %5"}.arg (x.utc, x.call, x.grid)
                       .arg (x.power_dbm).arg (x.frequency_hz, 0, 'f', 1);
                     m_iqHuntLines.insert (line, {what, x.frequency_hz, table_hz});
                     m_iqWaterfall->callUpdate (QString {}, x.call, true, x.frequency_hz, 0.0,
                                                std::max (15.0, IqHuntRun::periodSeconds (what)), m_config.my_callsign (), line, 6.0);
                     continue;
                   }
                 QString const name = x.mode == IqHuntRun::Mode::FT8 ? "FT8" : x.mode == IqHuntRun::Mode::FT4 ? "FT4"
                   : x.mode == IqHuntRun::Mode::JT65 ? "JT65" : "Q65";
                 QString const line = IqHuntScheduler::decodeLine (x);
                 DecodedText const text {line, name};
                 auto const& fields = text.fields ();
                 if (hiddenDecodePresentation (text, fields.sender, m_config.my_callsign ()).suppress) continue;
                 visible_results.append (x);
                 if (!valid_slot) continue;
                 m_iqHuntLines.insert (line, {what, x.frequency_hz, table_hz});
                 m_iqWaterfall->callUpdate (fields.destination, fields.sender, fields.cq, x.frequency_hz, 0.0,
                                            std::max (15.0, IqHuntRun::periodSeconds (what)), m_config.my_callsign (), line,
                                            CPlotter::signalBandwidth (name, std::max (0, what.submode - 'A'), what.period_s, 6912));
               }
             if (!visible_results.isEmpty ()) m_iqHuntPanel->addResults (visible_results);
             if (m_iqHuntLines.size () > 2000)
               {
                 m_iqWaterfall->clearCallsWhere ([this] (QString const& l) {return m_iqHuntLines.contains (l);});
                 m_iqHuntLines.clear ();
               }
           });
  // a double click on a result row does what one on its label does
  connect (m_iqHuntPanel, &IqHuntPanel::resultActivated, this,
           [this] (IqHuntRun::Slot what, double rf, double table_hz, QString const& line) {
             iqHuntLineClicked (line, {what, rf, table_hz}, QGuiApplication::keyboardModifiers ());
           });
  connect (m_iqMulti, &IqMultiDecoder::decoded, this,
           [this] (QList<IqMultiDecoder::Decode> const& list, qint64 period_start) {
             if (m_closing) return;
             if (period_start < m_iqWideBandChangeUtc) return;     // heard on the band left
             if (!m_iqWaterfall->wideDecode ()) return;           // switched off while a period was decoding
             double const dial = m_iqPeriodDial.value (period_start,
                                                       static_cast<double> (m_operatingFrequency.rx ()));
             for (auto it = m_iqPeriodDial.begin (); it != m_iqPeriodDial.end ();)
               it = it.key () <= period_start ? m_iqPeriodDial.erase (it) : std::next (it);
             for (auto const& d : list)
               {
                 double const rf = d.offset_hz;                     // the channels are given in radio frequency
                 double const rel = rf - dial;
                 if (std::abs (rel) > 100000.0) continue;           // heard on another band
                 // what the main decoder reads is shown by the main decoder
                 double main_low = 0.0, main_high = 0.0;
                 iqMainDecodeRange (main_low, main_high, m_mode);
                 if (rel >= main_low && rel <= main_high) continue;
                 if (d.mode != m_mode) continue;                    // the mode was changed meanwhile
                 if (!IqMultiDecoder::plausible (d.message)) continue;
                 int const audio = std::max (0, std::min (9999, static_cast<int> (std::lround (rel))));
                 // jt9's own column layout, which DecodedText reads by position
                 QString const marker = m_mode == "FT8" ? "~" : m_mode == "JT65" ? "#" : ":";
                 QString const line = QString {"%1%2%3%4 %5  %6"}.arg (d.utc).arg (d.snr, 4)
                   .arg (d.dt, 5, 'f', 1).arg (audio, 5).arg (marker).arg (d.message);
                 DecodedText const text {line, m_mode};
                 auto const& fields = text.fields ();
                 auto const hidden = hiddenDecodePresentation (text, fields.sender, m_config.my_callsign ());
                 if (hidden.suppress)
                   {
                     recordHiddenDecode (text, nominalRxBand (), m_mode,
                                         hiddenStationReason (hidden.entry), true, hidden.caller);
                     continue;
                   }
                 m_iqWideLines.insert (line, rf);
                 m_iqWideMode = m_mode;
                 bandActivityDisplay ()->insertText (QString {"%1   (%2)"}
                                                       .arg (IqDecodeText::wideLine (IqDecodeText::mainTime (d.utc, d.mode), d.snr, d.dt, rel, d.message),
                                                             tr ("Wide decode")));
                 if (hidden.hidden)
                   bandActivityDisplay ()->highlight_callsign (fields.sender, Theme::Text::Blocked, true);
                 m_iqWaterfall->callUpdate (fields.destination, fields.sender, fields.cq, rf, 0.0,
                                            m_TRperiod, m_config.my_callsign (), line,
                                            m_wideGraph->signalBandwidth ());
               }
             if (m_iqWideLines.size () > 2000)
               {
                 // the labels would no longer find their lines
                 m_iqWaterfall->clearCallsWhere ([this] (QString const& l) {return m_iqWideLines.contains (l);});
                 m_iqWideLines.clear ();
               }
           });
  updateIqWide ();
  if (m_iq_audio)
    {
      // the antenna chosen in the window (for the band in use, if the band check above found one)
      if (m_iqAntennaChosen) m_config.transceiver_rx_antenna (m_iqWaterfall->rxAntenna ());
      iqTxAntennaCheck ();
      if (m_settings->value ("IqWaterfallVisible", false).toBool ())
        QTimer::singleShot (0, this, [this] {m_iqWaterfall->show ();});
    }
  PerformanceTrace::Phase mode_initialize {m_startup_trace_run, "mode.initialize"};
  ui->cbShMsgs->setChecked(m_bShMsgs);
  ui->cbSWL->setChecked(m_bSWL);

  // The mode is the one that was running, so the dial stays where it was;
  // Working would snap a restored 10489.500 to the band's table entry. FreqCal
  // keeps starting on its working frequency. A saved mode that cannot be set
  // up falls back to FT8, also keeping the dial.
  auto const savedMode = m_mode;
  auto const previousModeEntry = m_modeEntries.acceptedIdentity ();
  set_mode (savedMode, savedMode == "FreqCal" ? ModeEntry::RetunePolicy::Working
                                              : ModeEntry::RetunePolicy::Preserve);
  if (m_modeEntries.acceptedIdentity () == previousModeEntry)
    {
      set_mode (QStringLiteral ("FT8"), ModeEntry::RetunePolicy::Preserve);
      QTimer::singleShot (0, this, [this, savedMode] {
        statusBar ()->showMessage (tr ("Saved mode \"%1\" is unavailable. Started in FT8.").arg (savedMode), 10000);
      });
    }
  ui->sbSubmode->setValue (vhf || m_mode == "Q65" ? m_nSubMode : 0);

  if(m_mode=="MSK144") {
    if (m_tci_audio) {
      QTimer::singleShot (5000, this, [=] {
        if (m_transmitting || m_tune) return;
        Q_EMIT m_config.transceiver_trfrequency(1000.0);
      });
    } else {
      Q_EMIT transmitFrequency (1000.0);
    }
  } else {
    if (m_tci_audio) {
      QTimer::singleShot (5000, this, [=] {
        if (m_transmitting || m_tune) return;
        Q_EMIT m_config.transceiver_trfrequency(ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ());
      });
    } else {
      Q_EMIT transmitFrequency (ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ());
    }
  }

  if(m_tci_audio)
  {
    QTimer::singleShot (5000, this, [=] {
      sync_tci_tx_volume (true);
      Q_EMIT m_config.transceiver_volume(m_config.volume());
    });
  }

  m_saveDecoded=ui->actionSave_decoded->isChecked();
  m_saveAll=ui->actionSave_all->isChecked();
  ui->TxPowerComboBox->setCurrentIndex(int(.3 * m_dBm + .2));
  ui->cbUploadWSPR_Spots->setChecked(m_uploadWSPRSpots);
  if((m_ndepth&7)==1) ui->actionQuickDecode->setChecked(true);
  if((m_ndepth&7)==2) ui->actionMediumDecode->setChecked(true);
  if((m_ndepth&7)==3) ui->actionDeepestDecode->setChecked(true);
  ui->actionInclude_averaging->setChecked(m_ndepth&16);
  ui->actionInclude_correlation->setChecked(m_ndepth&32);
  ui->actionEnable_AP_DXcall->setChecked(m_ndepth&64);
  ui->actionAuto_Clear_Avg->setChecked(m_ndepth&128);

  m_UTCdisk=-1;
  m_UTCdiskDateTime=QDateTime{}; // UTCDateTime of file being read from disk.
  m_fCPUmskrtd=0.0;
  m_bFastDone=false;
  m_bAltV=false;
  m_bNoMoreFiles=false;
  m_bDoubleClicked=false;
  m_bCallingCQ=false;
  m_contestModeHintShown=false;
  m_bDisplayedOnce=false;
  m_wait=0;
  m_isort=-3;
  m_max_dB=70;
  m_CQtype="CQ";
  fixStop();
  VHF_features_enabled(m_config.enable_VHF_features());
  m_wideGraph->setVHF(m_config.enable_VHF_features());

  connect( wsprNet, SIGNAL(uploadStatus(QString)), this, SLOT(uploadResponse(QString)));

  statusChanged();

  m_fastGraph->setMode(m_mode);
  m_wideGraph->setMode(m_mode);
  mode_initialize.finish ();

  connect (&minuteTimer, &QTimer::timeout, this, &MainWindow::bandHoppingTimer);
  connect (&minuteTimer, &QTimer::timeout, this, &MainWindow::on_the_minute);
  connect (&minuteTimer, &QTimer::timeout, this, &MainWindow::invalidate_frequencies_filter);

  minuteTimer.setSingleShot (true);
  minuteTimer.start (ms_minute_error () + 60 * 1000);

  connect (&splashTimer, &QTimer::timeout, this, &MainWindow::splash_done);
  splashTimer.setSingleShot (true);
  splashTimer.start (20 * 1000);

  m_bMyCallStd=stdCall(m_config.my_callsign ()); //ft8md
  m_bHisCallStd=stdCall(m_hisCall); //ft8md

  m_specOp=m_config.special_op_id();

  // Starting in FT8 Hound mode needs this initialization
  if (m_specOp==SpecOp::HOUND) {
      on_ft8Button_clicked();
      QTimer::singleShot (50, this, [=] {ui->houndButton->click();});
  }

  auto const activityLabel = specOpLabel();
  ui->labDXped->setText(activityLabel);
  ui->labDXped->setVisible(!activityLabel.isEmpty());
  updateHoundVerificationStyle ();
  ui->pbBestSP->setVisible(m_mode=="FT4");

  update_foxLogWindow_rate(); // update the rate on the window
  check_button_color();
  {
    PerformanceTrace::Phase tx_log_load {m_startup_trace_run, "tx_log.load"};
    read_txLog();
  }
  {
    PerformanceTrace::Phase allcall_load {m_startup_trace_run, "allcall.load"};
    read_ALLCALL7();
  }
  if (ui->actionRemove_after_30days->isChecked ()) {
    PerformanceTrace::Phase saved_audio_cleanup {m_startup_trace_run, "saved_audio.cleanup"};
    remove_old_files(m_config.save_directory().absolutePath(), 30); // remove saved audio files after 30 days
  }

  {
    PerformanceTrace::Phase ephemeris_initialize {m_startup_trace_run, "jpl_ephemeris.initialize"};
    QString jpleph = m_config.data_dir().absoluteFilePath("JPLEPH");
    jpl_setup_(const_cast<char *>(jpleph.toLocal8Bit().constData()),256);
  }

#ifdef WIN32
  if (m_config.hamlib_updates_supported ())
    {
      HamlibLibraryFiles const files {hamlib_update.directory ()};
      switch (files.ensure_backup ())
        {
        case HamlibLibraryFiles::Backup::Created:
          {
            SettingsGroup g {m_settings, "Configuration"};
            if (hamlib_update.installed_library (files) == HamlibUpdateState::Installed::Current)
              {
                m_settings->setValue ("HamlibBackedUp", Configuration::hamlib_version_string ());
              }
            else m_settings->remove ("HamlibBackedUp");
          }
          break;
        case HamlibLibraryFiles::Backup::Failed:
          LOG_WARN ("Could not back up libhamlib-4.dll");
          break;
        case HamlibLibraryFiles::Backup::Present:
          break;
        }
    }
#endif
  ui->sbToneSpacing->values({10, 15, 20, 25, 30});
  QTimer::singleShot (4000, this, [=] {programStart=false;});

// this must be the last statement of constructor
  runtime_initialize.finish ();
  if (!m_valid) throw std::runtime_error {"Fatal initialization exception"};
}

void MainWindow::connectAudioOutput ()
{
  // hook up sound output stream slots & signals and disposal
  connect (this, &MainWindow::initializeAudioOutputStream, m_soundOutput, &AudioOutputSink::setFormat);
  auto * sink = m_soundOutput;
  SoundOutputRouter::connectOutputFaults (
    sink, this,
    [this] (TxEvidence::TxOutputError const& fault) {invalidateSoundOutDevice (fault);},
    [this] (TxEvidence::TxOutputError const& fault) {showSoundOutError (fault);});
  if (auto * network = m_outputRouter ? m_outputRouter->hamlib () : nullptr)
    {
      connect (m_outputRouter, &SoundOutputRouter::networkTxPrepared, this, [this] (qint64 id) {
        if (!m_networkHandoff.prepared (id)) return;
        qInfo () << "Network TX stream ready" << id << "elapsed ms" << m_networkStartClock.elapsed ();
        queueNetworkTxUpdate ();
      });
      connect (m_outputRouter, &SoundOutputRouter::networkTxPreparationBusy, this, [this] (qint64 id) {
        if (m_closing || id != m_networkHandoff.id ()) return;
        auto const reason = tr ("Skipping network TX because the audio output is still busy.");
        cancelNetworkPreparation (reason);
        showStatusMessage (reason);
      });
      connect (m_outputRouter, &SoundOutputRouter::networkTxPreparationClosed, this, [this] (qint64 id) {
        if (m_closingPreparation == id)
          {
            m_closingPreparation = 0;
            qInfo () << "Network TX preparation closed" << id;
          }
        else if (!m_closing && (m_networkHandoff.id () == id || m_keyedPreparation == id))
          {
            // The audio thread closed the stream independently of the GUI.
            m_networkHandoff.take ();
            m_keyedPreparation = 0;
            requestTxStop (TxEvidence::TxStopReason::Error);
            showSoundOutMessage (tr ("Hamlib closed the prepared TX stream."));
          }
      });
      connect (m_outputRouter, &SoundOutputRouter::networkTxPreparationFailed, this,
               [this] (qint64 id, QString const& message) {
        if (m_closing) return;
        if (id == m_closingPreparation)
          {
            qWarning () << "Network TX preparation cleanup" << id << message;
            return;
          }
        if (id != m_networkHandoff.id () && id != m_keyedPreparation) return;
        requestTxStop (TxEvidence::TxStopReason::Error);
        showSoundOutMessage (message);
      });
      connect (&m_config, &Configuration::hamlib_stream_session_changed,
               network, &HamlibAudioOutput::setSession);
      auto session = m_config.hamlib_stream_session ();
      QMetaObject::invokeMethod (network, [network, session] { network->setSession (session); }, Qt::QueuedConnection);
    }
  // connect (m_soundOutput, &AudioOutputSink::status, this, &MainWindow::showStatusMessage);
  connect (this, &MainWindow::outAttenuationChanged, m_soundOutput, &AudioOutputSink::setAttenuation);
  connect (&m_audioThread, &QThread::finished, m_soundOutput, &QObject::deleteLater);

  connect (m_soundOutput, &AudioOutputSink::rawTxPlayoutSnapshot,
           this, &MainWindow::recordRawTxPlayout, Qt::QueuedConnection);
}

void MainWindow::handle_leavingSettings ()
{
  inSettings = false;
}

void MainWindow::initialize_fonts ()
{
  set_application_font (m_config.text_font ());
  setDecodedTextFont (jttyDisplayFont ());
}

void MainWindow::splash_done ()
{
  m_splash && m_splash->close ();
}

void MainWindow::invalidate_frequencies_filter ()
{
  // every interval, invalidate the frequency filter, so that if any
  // working frequency goes in/out of scope, we pick it up.
  m_config.frequencies ()->filter_refresh ();
  ui->bandComboBox->update ();
}

void MainWindow::on_the_minute ()
{
  if (minuteTimer.isSingleShot ())
    {
      minuteTimer.setSingleShot (false);
      minuteTimer.start (60 * 1000); // run free
    }
  else
    {
        auto const& ms_error = ms_minute_error ();
        if (qAbs (ms_error) > 1000) // keep drift within +-1s
        {
          minuteTimer.setSingleShot (true);
          minuteTimer.start (ms_error + 60 * 1000);
        }
    }

  if (m_config.watchdog () && m_mode!="WSPR" && m_mode!="FST4W") {
    if (m_idleMinutes < m_config.watchdog ()) ++m_idleMinutes;
    update_watchdog_label ();
  } else {
    tx_watchdog (false);
  }
  update_foxLogWindow_rate(); // update the rate on the window
  updateHoundVerificationStyle ();
  m_houndVerified = false;
  if(!m_transmitting && m_mode=="FT8" && (QDateTime::currentMSecsSinceEpoch()-m_mslastTX) > 120000) m_lapmyc=0;
}



//--------------------------------------------------- MainWindow destructor
MainWindow::~MainWindow()
{
  m_footswitch.disconnect (this);
  m_footswitch.stop ();
  m_config.set_frequency_activity_provider ({});
  PerformanceTrace::Phase destructor {"mainwindow.destructor_body"};
  // the decoders end their processes on their own threads, then are deleted there
  // the hub's sinks hold a pointer to this window: none may stay installed
  IqMultiChannelHub::instance ().setPlan ({}, 60.0, {});
  for (int g = 1; g <= IqHuntPanel::slot_count; ++g) IqMultiChannelHub::instance ().setGroupPlan (g, {}, 60.0, {});
  if (m_iqMultiThread)
    {
      m_iqMultiThread->quit ();
      m_iqMultiThread->wait ();
      m_iqMulti = nullptr;
    }
  if (m_iqHuntThread)
    {
      m_iqHuntThread->quit ();
      m_iqHuntThread->wait ();
      m_iqHunt = nullptr;
    }
  // wav12 shares FFT state that main() releases after this window is destroyed.
  {
    PerformanceTrace::Phase wav_load_wait {"wav_load.shutdown_wait"};
    m_wav_load_coordinator.waitForFinished ();
  }
  if(m_decodeMarginDialog) m_decodeMarginDialog.reset ();
  if(m_QSYMessageCreatorWidget) m_QSYMessageCreatorWidget.reset ();
  if(m_QSYMessageWidget) m_QSYMessageWidget.reset ();
  if(m_qsymonitorWidget) m_qsymonitorWidget.reset ();
  if(m_heardByWindow) m_heardByWindow.reset ();
  if(m_liveCQViewWindow) m_liveCQViewWindow.reset ();
  {
    PerformanceTrace::Phase wisdom_export {"fft_wisdom.export"};
    auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir ().absoluteFilePath ("wsjtx_wisdom.dat"))};
    fftwf_export_wisdom_to_filename (fname.toLocal8Bit ());
  }
  {
    PerformanceTrace::Phase audio_shutdown {"audio_thread.shutdown"};
    m_audioThread.quit ();
    m_audioThread.wait ();
  }
  {
    PerformanceTrace::Phase wav_save_wait {"wav_save.shutdown_wait"};
    m_saveWAVSynchronizer.waitForFinished ();
  }
  m_saveWAVSynchronizer.clearFutures ();
  if (m_wsprRecording) {
    // The writer may have finished after the GUI stopped delivering callbacks.
    m_wsprRecording->finish (m_wsprWaveSave.result ().isEmpty () ? WsprRecording::Result::NoDecodes
                                                                : WsprRecording::Result::WriteFailed);
  }
  remove_child_from_event_filter (this);
  if (ipc_qmap && mem_qmap.isAttached () && mem_qmap.lock ()) {
    clearQMapSharedMemory (ipc_qmap,
                           static_cast<std::size_t> (mem_qmap.size ()));
    mem_qmap.unlock ();
  }
  if (m_automated_test && mem_qmap.isAttached ())
    {
      ipc_qmap = nullptr;
      mem_qmap.detach ();
    }
// Force linking of Fortran function stdmsg().
  QString t="1234567890123456789012345678901234567";
  if(stdmsg_(const_cast <char *> (t.toLatin1().constData()),(FCL)37)) return;
}

void MainWindow::configureModeControlsLayout()
{
  ui->horizontalLayout_6->setStretch (0, 0);
  ui->horizontalLayout_6->setStretch (1, 1);
  ui->tabWidget->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);

  QPushButton * compactButtons[] = {
    ui->lookupButton, ui->addButton, ui->ignoreButton,
    ui->txb1, ui->txb2, ui->txb3, ui->txb4, ui->txb5, ui->txb6
  };
  for (auto * button : compactButtons) update_dynamic_property (button, "wsjtxCompact", true);

  // A designer minimum of 32 overrides the font/style minimumSizeHint and
  // clips FT8/JT65 at larger fonts. Let the layout use the real label hints.
  for (auto * button : {ui->houndButton, ui->ft8Button, ui->ft4Button,
                        ui->msk144Button, ui->q65Button, ui->jt65Button})
    button->setMinimumWidth (0);

  ui->horizontalLayout_2->setSpacing (2);
  ui->gridLayout_5->removeWidget (ui->label);
  ui->gridLayout_5->removeWidget (ui->outAttenuation);
  auto * driveLayout = new QVBoxLayout;
  driveLayout->setContentsMargins (0, 0, 0, 0);
  driveLayout->addWidget (ui->label, 0, Qt::AlignHCenter);
  driveLayout->addWidget (ui->outAttenuation, 1);
  ui->gridLayout_5->addLayout (driveLayout, 0, 7, 3, 1);
  for (auto * widget : {static_cast<QWidget *> (ui->logQSOButton),
                        static_cast<QWidget *> (ui->stopButton),
                        static_cast<QWidget *> (ui->monitorButton),
                        static_cast<QWidget *> (ui->EraseButton),
                        static_cast<QWidget *> (ui->ClrAvgButton),
                        static_cast<QWidget *> (ui->sbEchoAvg),
                        static_cast<QWidget *> (ui->DecodeButton),
                        static_cast<QWidget *> (ui->autoButton),
                        static_cast<QWidget *> (ui->stopTxButton),
                        static_cast<QWidget *> (ui->tuneButton),
                        static_cast<QWidget *> (ui->cbMenus)})
    {
      ui->horizontalLayout_2->setAlignment (widget, Qt::AlignVCenter);
    }

  ui->gridLayout_3->removeItem (ui->verticalLayout_14);
  ui->gridLayout_3->removeItem (ui->verticalLayout_13);

  ui->verticalLayout_14->removeWidget (ui->txFirstCheckBox);
  ui->verticalLayout_14->removeWidget (ui->TxFreqSpinBox);
  ui->verticalLayout_14->removeItem (ui->horizontalLayout_4);
  ui->verticalLayout_14->removeWidget (ui->RxFreqSpinBox);
  ui->verticalLayout_14->removeWidget (ui->rptSpinBox);
  ui->verticalLayout_14->removeWidget (ui->sbTR);

  ui->verticalLayout_13->removeItem (ui->submode_gridLayout);
  ui->verticalLayout_13->removeWidget (ui->cbHoldTxFreq);
  ui->verticalLayout_13->removeWidget (ui->opt_controls_stack);
  ui->verticalLayout_13->removeWidget (ui->sbSubmode);
  ui->verticalLayout_13->removeWidget (ui->syncSpinBox);
  ui->verticalLayout_13->removeWidget (ui->sbMaxDrift);

  auto * panel = new QWidget {ui->QSO_controls_widget};
  panel->setObjectName (QStringLiteral ("modeParameterPanel"));
  panel->setSizePolicy (QSizePolicy::Minimum, QSizePolicy::Preferred);
  auto * panelLayout = new QVBoxLayout {panel};
  panelLayout->setContentsMargins (0, 0, 0, 0);

  auto * checkboxRow = m_modeCheckboxRow = new QHBoxLayout;
  checkboxRow->setContentsMargins (0, 0, 0, 0);
  checkboxRow->setSpacing (12);
  checkboxRow->addWidget (ui->txFirstCheckBox);
  checkboxRow->addWidget (ui->cbHoldTxFreq);
  checkboxRow->addStretch (1);

  auto * formPanel = new QWidget {panel};
  formPanel->setSizePolicy (QSizePolicy::Maximum, QSizePolicy::Preferred);
  auto * form = new QGridLayout {formPanel};
  form->setContentsMargins (0, 0, 0, 0);
  auto makeLabel = [panel] (QString const& text, QWidget * buddy, char const * objectName)
    {
      auto * label = new QLabel {text, panel};
      label->setObjectName (QString::fromLatin1 (objectName));
      label->setAlignment (Qt::AlignLeft | Qt::AlignVCenter);
      label->setBuddy (buddy);
      return label;
    };

  m_txFrequencyLabel = makeLabel (
    tr ("Tx  ").trimmed (), ui->TxFreqSpinBox, "txFrequencyLabel");
  m_frequencyToleranceLabel = makeLabel (
    tr ("F Tol  ").trimmed (), ui->sbFtol, "frequencyToleranceLabel");
  m_rxFrequencyLabel = makeLabel (
    tr ("Rx  ").trimmed (), ui->RxFreqSpinBox, "rxFrequencyLabel");
  m_reportLabel = makeLabel (
    tr (" Report ").trimmed (), ui->rptSpinBox, "reportLabel");
  m_trPeriodLabel = makeLabel (
    tr ("T/R  ").trimmed (), ui->sbTR, "trPeriodLabel");
  m_submodeLabel = makeLabel (
    tr ("Submode ").trimmed (), ui->sbSubmode, "submodeLabel");
  m_maxDriftLabel = makeLabel (
    tr ("Max Drift  ").trimmed (), ui->sbMaxDrift, "maxDriftLabel");

  auto makeControlRow = [] (QWidget * label, QWidget * control)
    {
      auto * row = new QHBoxLayout;
      row->setContentsMargins (0, 0, 0, 0);
      row->setSpacing (4);
      row->addWidget (label);
      row->addWidget (control);
      return row;
    };

  m_frequencyToleranceRow = new QHBoxLayout;
  m_frequencyToleranceRow->setContentsMargins (0, 0, 0, 0);
  m_frequencyToleranceRow->setSpacing (4);
  ui->horizontalLayout_4->removeWidget (ui->sbFtol);
  m_frequencyToleranceRow->addLayout (ui->horizontalLayout_4);
  m_frequencyToleranceRow->addStretch (1);

  ui->TxFreqSpinBox->setPrefix ({});
  ui->TxFreqSpinBox->setSuffix (tr (" Hz"));
  ui->RxFreqSpinBox->setPrefix ({});
  ui->RxFreqSpinBox->setSuffix (tr (" Hz"));
  ui->sbFtol->setPrefix ({});
  ui->rptSpinBox->setPrefix ({});
  ui->sbTR->setPrefix ({});
  ui->sbTR->setSuffix (tr (" s"));
  ui->sbSubmode->setPrefix ({});
  ui->sbMaxDrift->setPrefix ({});

  for (auto * spinBox : {
       static_cast<QWidget *> (ui->TxFreqSpinBox),
       static_cast<QWidget *> (ui->sbFtol),
       static_cast<QWidget *> (ui->RxFreqSpinBox),
       static_cast<QWidget *> (ui->rptSpinBox),
       static_cast<QWidget *> (ui->sbTR),
       static_cast<QWidget *> (ui->sbSubmode),
       static_cast<QWidget *> (ui->sbMaxDrift)})
    {
      spinBox->setSizePolicy (QSizePolicy::Fixed, QSizePolicy::Fixed);
    }

  form->addLayout (makeControlRow (m_txFrequencyLabel, ui->TxFreqSpinBox), 0, 0, Qt::AlignLeft);
  form->addLayout (makeControlRow (m_submodeLabel, ui->sbSubmode), 0, 1, Qt::AlignLeft);
  form->addLayout (m_frequencyToleranceRow, 1, 0, Qt::AlignLeft);
  form->addLayout (makeControlRow (m_frequencyToleranceLabel, ui->sbFtol), 1, 1, Qt::AlignLeft);
  form->addLayout (makeControlRow (m_maxDriftLabel, ui->sbMaxDrift), 2, 1, Qt::AlignLeft);
  form->addLayout (makeControlRow (m_rxFrequencyLabel, ui->RxFreqSpinBox), 2, 0, Qt::AlignLeft);
  form->addLayout (makeControlRow (m_reportLabel, ui->rptSpinBox), 3, 0, Qt::AlignLeft);
  form->addWidget (ui->opt_controls_stack, 3, 1, Qt::AlignLeft);
  form->addLayout (makeControlRow (m_trPeriodLabel, ui->sbTR), 4, 0, Qt::AlignLeft);
  form->addWidget (ui->syncSpinBox, 4, 1, Qt::AlignLeft);
  form->setAlignment (Qt::AlignLeft | Qt::AlignTop);

  panelLayout->addLayout (checkboxRow);
  panelLayout->addWidget (formPanel, 0, Qt::AlignLeft);
  panelLayout->addLayout (ui->submode_gridLayout);
  panelLayout->addStretch (1);
  ui->gridLayout_3->addWidget (panel, 0, 0, 1, 2);
  delete ui->verticalLayout_14;
  delete ui->verticalLayout_13;

  ui->gridLayout_3->removeItem (ui->horizontalLayout_5);
  ui->horizontalLayout_5->removeWidget (ui->respondComboBox);
  auto * sequencingLayout = new QVBoxLayout;
  sequencingLayout->setContentsMargins (0, 0, 0, 0);
  sequencingLayout->addLayout (ui->horizontalLayout_5);
  ui->respondComboBox->setSizeAdjustPolicy (QComboBox::AdjustToContents);
  sequencingLayout->addWidget (ui->respondComboBox, 0, Qt::AlignLeft);
  ui->gridLayout_3->addLayout (sequencingLayout, 2, 0, 1, 2);

  for (auto * button : {ui->pb15A, ui->pb15C, ui->pb30B, ui->pb60C, ui->pb60D, ui->pb60E})
    {
      button->setMinimumWidth (0);
      button->setSizePolicy (QSizePolicy::MinimumExpanding, QSizePolicy::Fixed);
    }
}

void MainWindow::updateModeControlsLayout ()
{
  if (!m_modeCheckboxRow || ui->tabWidget->currentIndex () != 0) return;
  auto const bothVisible = !ui->txFirstCheckBox->isHidden () && !ui->cbHoldTxFreq->isHidden ();
  auto const checkboxWidth = ui->txFirstCheckBox->sizeHint ().width ()
    + ui->cbHoldTxFreq->sizeHint ().width () + m_modeCheckboxRow->spacing ();
  // Preserve the message editor's preferred width before reserving a single
  // checkbox row. The remaining width includes tabs, Next/Now and native buttons.
  auto const messageChrome = qMax (0, ui->tabWidget->width () - ui->tx1->width ());
  auto const requiredWidth = checkboxWidth + ui->horizontalLayout_6->spacing ()
    + messageChrome + ui->tx1->sizeHint ().width ();
  auto const availableCheckboxWidth = m_modeCheckboxRow->parentWidget ()->contentsRect ().width ();
  auto const direction = bothVisible && (ui->QSO_controls_widget->width () < requiredWidth
                                        || availableCheckboxWidth < checkboxWidth)
    ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
  if (m_modeCheckboxRow->direction () != direction)
    m_modeCheckboxRow->setDirection (direction);
}

bool MainWindow::decoderBackendRunning () const
{
  return m_decoderBackend->running ();
}

QFuture<QString> MainWindow::save_wave_file (QString name, int samples, Frequency frequency,
                                             std::function<void (bool)> completed)
{
  int const sample_capacity = static_cast<int> (sizeof (dec_data.d2) / sizeof (dec_data.d2[0]));
  if (samples <= 0 || samples > sample_capacity) {
    if (completed) completed (false);
    MessageBox::critical_message (this, tr ("Error Writing WAV File"),
                                  tr ("%1.wav: invalid sample count %2").arg (name).arg (samples));
    return {};
  }

  auto data = std::make_shared<std::vector<short> > (samples);
  {
    QMutexLocker lock {&dec_data_mutex ()};
    std::copy (dec_data.d2, dec_data.d2 + samples, data->begin ());
  }

  auto const dgrd = astroDataEnabled () ? QString::number (m_astroController.getDgrd (), 'f', 1) : QString {"NoVal"};
  QString const my_callsign = m_config.my_callsign ();
  QString const my_grid = m_config.my_grid ();
  QString const mode = m_mode;
  qint32 const sub_mode = m_nSubMode;
  QString const his_call = m_hisCall;
  QString const his_grid = m_hisGrid;

  auto const futures = m_saveWAVSynchronizer.futures ();
  bool all_finished = true;
  for (auto const& future : futures) {
    if (!future.isFinished ()) {
      all_finished = false;
      break;
    }
  }
  if (all_finished) {
    m_saveWAVSynchronizer.clearFutures ();
  }

  auto const future = QtConcurrent::run ([name, data, samples, my_callsign, my_grid,
                                          mode, sub_mode, frequency, his_call, his_grid, dgrd] {
    return Radio::WavFile::save (name, data->data (), samples, my_callsign, my_grid,
                                 mode, sub_mode, frequency, his_call, his_grid, dgrd);
  });
  m_saveWAVSynchronizer.addFuture (future);
  auto * watcher = new QFutureWatcher<QString> {this};
  connect (watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, completed] {
    auto const error = watcher->result ();
    watcher->deleteLater ();
    if (m_closing) return;
    if (completed) completed (error.isEmpty ());
    if (!error.isEmpty ()) {
      MessageBox::critical_message (this, tr ("Error Writing WAV File"), error);
    }
  });
  watcher->setFuture (future);
  return future;
}

//-------------------------------------------------------- writeSettings()

void MainWindow::update_tx5(const QString &qsy_text)
{
  if (m_hisCall=="") {
    QMessageBox::warning(this, "WSJT-X","There must be a callsign in the\n DX Call Box to send QSY Request");
  } else {
    ui->tx6->setText(expandTxMacros(qsy_text));
    ui->txb6->click();
    stopWRTimer.stop();
    if(!m_auto) {
      ui->autoButton->click();
      startWaitRetry(true, int(1750.0*m_TRperiod), m_dateTimeSeqStart, false);
    }
  }
}

void MainWindow::reply_tx5(const QString &qsy_reply)
{
  ui->tx6->setText(qsy_reply);
  ui->txb6->click();
  stopWRTimer.stop();
  if(!m_auto) ui->autoButton->click();
  startWaitRetry(true, int(1750.0*m_TRperiod), m_dateTimeSeqStart, false);
}

void MainWindow::setQSYMessageCreatorStatus(const bool &QSYMessageCreatorValue)
{
  m_QSYMessageCreatorValue = QSYMessageCreatorValue;
}

//---------------------------------------------------------- readSettings()

void MainWindow::checkMSK144ContestType()
{
  if(SpecOp::NONE != m_specOp)
    {
      if(m_mode=="MSK144" && SpecOp::EU_VHF < m_specOp)
        {
          MessageBox::warning_message (this, tr ("Improper mode"),
          "Mode will be changed to FT8. MSK144 not available if Fox, Hound, Field Day, FT Roundup, WW Digi. or ARRL Digi contest is selected.");
          on_actionFT8_triggered();
        }
    }
}

void MainWindow::set_application_font (QFont const& font)
{
  applyApplicationStyle (font);
  qreal pointSize = m_config.text_font().pointSizeF();
  if (m_config.PWR_and_SWR()) {
      ui->label->setMinimumWidth (2.8*pointSize + 8);
      ui->label->setAlignment(Qt::AlignCenter);
      ui->outAttenuation->setMinimumWidth (2.8*pointSize + 8);
      updateCentralMinimumWidth ();
  }
}

void MainWindow::applyApplicationStyle (QFont const& font)
{
  auto const previous_theme = Theme::activeId ();
  auto const previous_contrast = Theme::systemContrast ();
  m_theme.apply (Configuration::interface_theme_request (m_config.interface_theme ()), font);
  auto const fusion = Theme::usesFusionStyling ();
  ui->outAttenuation->setUsesFusionStyling (fusion);
  auto const theme = Theme::activeId ();
  auto const contrast = Theme::systemContrast ();
  auto const system_palette = contrast ? std::optional<QPalette> {qApp->palette ()} : std::nullopt;
  m_wideGraph->setPlotAppearance (theme, system_palette);
  m_echoGraph->setPlotAppearance (theme, system_palette);
  m_fastGraph->setPlotAppearance (theme, system_palette);
  if (previous_theme != theme || previous_contrast != contrast)
    {
      bandActivityDisplay ()->refreshThemeColors ();
      rxFrequencyDisplay ()->refreshThemeColors ();
      if (m_mode == "JTTY")
        {
          QScopedValueRollback<bool> guard {m_guardingJttyLiveEntryLock, true};
          applyJttyLiveEntryFormatting ();
        }
      if (m_ActiveStationsWidget) m_ActiveStationsWidget->refreshThemeColors ();
      auto const is_special = [] (Theme::Id id) {return id == Theme::Id::ColorblindSafe || id == Theme::Id::NightRed;};
      if (m_colorHighlighting && (previous_contrast != contrast || is_special (previous_theme) || is_special (theme)))
        m_colorHighlighting->set_items (m_config.decode_highlighting ());
    }
  m_config.refresh_theme_colors ();
  ui->tabWidget->setTabShape (fusion ? QTabWidget::Rounded : QTabWidget::Triangular);
  check_button_color ();
  updateMainWindowControlSizes ();
  for (auto * widget : qApp->topLevelWidgets ()) widget->updateGeometry ();
}

void MainWindow::updateMainWindowControlSizes()
{
  ui->bandComboBox->updateMinimumWidth (*m_config.bands ());

  auto setMinimumHintWidth = [] (QWidget * widget)
    {
      widget->setMinimumWidth (0);
      widget->ensurePolished ();
      widget->setMinimumWidth (widget->minimumSizeHint ().width ());
    };
  for (auto * widget : {static_cast<QWidget *> (ui->cbCQonly),
                        static_cast<QWidget *> (ui->cbBypass),
                        static_cast<QWidget *> (ui->lookupButton),
                        static_cast<QWidget *> (ui->addButton),
                        static_cast<QWidget *> (ui->ignoreButton),
                        static_cast<QWidget *> (ui->genStdMsgsPushButton)})
    {
      setMinimumHintWidth (widget);
    }

  ui->sbFtol_2->setMinimumWidth (0);
  ui->sbFtol_2->setMaximumWidth (QWIDGETSIZE_MAX);
  ui->sbFtol_2->ensurePolished ();
  auto const toleranceText = ui->sbFtol_2->prefix ()
    + QString::number (ui->sbFtol_2->maximum ()) + ui->sbFtol_2->suffix ();
  auto const toleranceChrome = ui->sbFtol_2->style ()->pixelMetric (
    QStyle::PM_ScrollBarExtent, nullptr, ui->sbFtol_2)
    + 2 * ui->sbFtol_2->style ()->pixelMetric (
      QStyle::PM_SpinBoxFrameWidth, nullptr, ui->sbFtol_2) + 4;
  ui->sbFtol_2->setMinimumWidth (qMax (
    ui->sbFtol_2->sizeHint ().width (),
    ui->sbFtol_2->fontMetrics ().horizontalAdvance (toleranceText) + toleranceChrome));

  // These short action labels are not dialog confirmation buttons. Keep their
  // native decoration, but give the message editors the otherwise reserved space.
  for (auto * button : {static_cast<QPushButton *> (ui->lookupButton),
                        static_cast<QPushButton *> (ui->addButton),
                        static_cast<QPushButton *> (ui->ignoreButton)})
    {
      button->ensurePolished ();
      // Share the callsign row without imposing the style's dialog-button size
      // hint on its parent or reserving space from the message editors.
      button->setMinimumWidth (compactButtonSize (button).width ());
      button->setMaximumWidth (QWIDGETSIZE_MAX);
      button->setSizePolicy (QSizePolicy::Ignored, button->sizePolicy ().verticalPolicy ());
      ui->lookup_control_layout->setStretchFactor (button, 1);
    }
  for (auto * button : {static_cast<QPushButton *> (ui->txb1),
                        static_cast<QPushButton *> (ui->txb2),
                        static_cast<QPushButton *> (ui->txb3),
                        static_cast<QPushButton *> (ui->txb4),
                        static_cast<QPushButton *> (ui->txb5),
                        static_cast<QPushButton *> (ui->txb6)})
    {
      button->ensurePolished ();
      button->setFixedWidth (compactButtonSize (button).width ());
    }

  for (auto * button : {ui->monitorButton, ui->autoButton})
    {
      button->setMinimumWidth (0);
      button->ensurePolished ();
      auto text = button->text ();
      text.remove (QLatin1Char ('&'));
      auto const horizontalRoom = 4 * button->fontMetrics ().horizontalAdvance (QStringLiteral ("M"));
      button->setMinimumWidth (qMax (button->minimumSizeHint ().width (),
                                    button->fontMetrics ().horizontalAdvance (text) + horizontalRoom));
    }

  auto const actionTextHeight = ui->DecodeButton->fontMetrics ().height ();
  auto const compactActionHeight = actionTextHeight + actionTextHeight / 2;
  auto const prominentActionHeight = compactActionHeight + actionTextHeight / 4;
  auto setActionHeight = [] (QWidget * button, int preferredHeight)
    {
      button->setMinimumHeight (0);
      button->setMaximumHeight (QWIDGETSIZE_MAX);
      button->ensurePolished ();
      button->setMinimumHeight (preferredHeight);
    };
  for (auto * button : {ui->logQSOButton, ui->stopButton, ui->EraseButton,
                        ui->ClrAvgButton, ui->DecodeButton, ui->stopTxButton,
                        ui->tuneButton})
    {
      setActionHeight (button, compactActionHeight);
    }
  for (auto * button : {ui->monitorButton, ui->autoButton})
    {
      setActionHeight (button, prominentActionHeight);
    }

  ui->cbHoldTxFreq->setMinimumWidth (0);
  ui->cbHoldTxFreq->setMinimumHeight (0);
  ui->cbHoldTxFreq->ensurePolished ();
  ui->cbHoldTxFreq->setMinimumWidth (
    ui->cbHoldTxFreq->minimumSizeHint ().width ());
  ui->cbHoldTxFreq->setMinimumHeight (ui->cbHoldTxFreq->minimumSizeHint ().height ());

  constexpr int formControlSpacing = 4;
  struct FormRow
  {
    QLabel * label;
    QWidget * control;
    int extraWidth;
  };
  FormRow rows[] = {
    {m_txFrequencyLabel, ui->TxFreqSpinBox, 0},
    {m_rxFrequencyLabel, ui->RxFreqSpinBox, 0},
    {m_reportLabel, ui->rptSpinBox,
     ui->rptSpinBox->fontMetrics ().horizontalAdvance (QStringLiteral ("M"))},
    {m_trPeriodLabel, ui->sbTR, 0}
  };

  int commonRowWidth = 0;
  for (auto const& row : rows)
    {
      row.label->ensurePolished ();
      row.control->setMinimumWidth (0);
      row.control->setMaximumWidth (QWIDGETSIZE_MAX);
      row.control->ensurePolished ();
      commonRowWidth = qMax (commonRowWidth,
                             row.label->sizeHint ().width () + formControlSpacing
                             + row.control->minimumSizeHint ().width () + row.extraWidth);
    }
  for (auto const& row : rows)
    {
      row.control->setFixedWidth (commonRowWidth - row.label->sizeHint ().width ()
                                  - formControlSpacing);
    }

  {
    // sbFtol's range (and so its minimumSizeHint) changes per mode -- e.g.
    // on_actionMSK144_triggered() narrows it to 500 Hz, while switch_mode()'s
    // generic path widens it back to 1000 Hz for most other modes. Measure it
    // at its widest so the column doesn't end up sized for whichever mode
    // last called HintedSpinBox::values(), then restore the active mode's
    // actual range.
    constexpr int kMaxFrequencyToleranceHz = 1000;
    auto const savedMinimum = ui->sbFtol->minimum ();
    auto const savedMaximum = ui->sbFtol->maximum ();
    ui->sbFtol->setRange (qMin (savedMinimum, 1),
                          qMax (savedMaximum, kMaxFrequencyToleranceHz));
    alignFormColumn ({m_submodeLabel, m_frequencyToleranceLabel, m_maxDriftLabel},
                     {ui->sbSubmode, ui->sbFtol, ui->sbMaxDrift});
    ui->sbFtol->setRange (savedMinimum, savedMaximum);
  }
  updateFrequencyToleranceRowAlignment ();
}

void MainWindow::updateFrequencyToleranceRowAlignment()
{
  auto const leftMargin = m_frequencyToleranceLabel->isHidden ()
    ? m_txFrequencyLabel->sizeHint ().width () + 4 : 0;
  m_frequencyToleranceRow->setContentsMargins (leftMargin, 0, 0, 0);
  updateCentralMinimumWidth ();
}

void MainWindow::updateCentralMinimumWidth()
{
  if (!m_dockWorkspace) return;
  auto * central = m_dockWorkspace->manager ()->centralWidget ();
  auto * area = central ? central->dockAreaWidget () : nullptr;
  if (!area) return;

  int width = central->minimumWidth ();
  if (!ui->lower_panel_widget->isHidden ())
    {
      auto const gridSpacing = ui->gridLayout_5->horizontalSpacing () >= 0
        ? ui->gridLayout_5->horizontalSpacing () : ui->gridLayout_5->spacing ();
      int const bandWidth = ui->band_controls_widget->isHidden ()
        ? 0 : ui->band_controls_widget->minimumSizeHint ().width ();
      int const meterWidth = ui->verticalLayout_11->minimumSize ().width ();
      int const modeButtonsWidth = ui->modeButtonsWidget->isHidden ()
        ? 0 : ui->modeButtonsWidget->minimumSizeHint ().width ();
      int const leftWidth = qMax (bandWidth,
                                  meterWidth + (modeButtonsWidth > 0 ? gridSpacing + modeButtonsWidth : 0));

      int dxWidth = 0;
      for (auto * widget : {static_cast<QWidget *> (ui->labDialFreq),
                            static_cast<QWidget *> (ui->DX_controls_widget),
                            static_cast<QWidget *> (ui->labUTC)})
        if (!widget->isHidden ()) dxWidth = qMax (dxWidth, widget->minimumSizeHint ().width ());

      int stackWidth = 0;
      if (!ui->controls_stack_widget->isHidden ())
        if (auto * page = ui->controls_stack_widget->currentWidget ())
          {
            auto invalidateLayout = [] (auto&& self, QLayout * layout) -> void {
              if (!layout) return;
              for (int i = 0; i < layout->count (); ++i)
                {
                  auto * item = layout->itemAt (i);
                  if (auto * childLayout = item->layout ())
                    self (self, childLayout);
                  else if (auto * childWidget = item->widget ())
                    {
                      self (self, childWidget->layout ());
                      childWidget->updateGeometry ();
                    }
                }
              layout->invalidate ();
            };
            // The Tx-even / Hold-Tx row wraps vertically when narrow, so measure
            // the QSO controls page at its wrapped minimum to keep the floor stable.
            bool const wrapCheckboxes = page == ui->controls_stack_widget->widget (0)
              && m_modeCheckboxRow && m_modeCheckboxRow->direction () == QBoxLayout::LeftToRight
              && !ui->txFirstCheckBox->isHidden () && !ui->cbHoldTxFreq->isHidden ();
            if (wrapCheckboxes) m_modeCheckboxRow->setDirection (QBoxLayout::TopToBottom);
            invalidateLayout (invalidateLayout, page->layout ());
            page->updateGeometry ();
            stackWidth = page->minimumSizeHint ().width ();
            if (wrapCheckboxes)
              {
                m_modeCheckboxRow->setDirection (QBoxLayout::LeftToRight);
                invalidateLayout (invalidateLayout, page->layout ());
                page->updateGeometry ();
              }
          }

      int driveWidth = 0;
      for (auto * widget : {static_cast<QWidget *> (ui->label),
                            static_cast<QWidget *> (ui->outAttenuation)})
        if (!widget->isHidden ()) driveWidth = qMax (driveWidth, widget->minimumSizeHint ().width ());

      int lowerRowWidth = 0;
      for (int columnWidth : {leftWidth, dxWidth, stackWidth, driveWidth})
        if (columnWidth > 0)
          lowerRowWidth += (lowerRowWidth > 0 ? gridSpacing : 0) + columnWidth;

      auto const gridMargins = ui->gridLayout_5->contentsMargins ();
      lowerRowWidth += gridMargins.left () + gridMargins.right ();
      ui->horizontalLayout_2->invalidate ();
      int panelWidth = qMax (lowerRowWidth, ui->horizontalLayout_2->minimumSize ().width ());

      auto const lowerMargins = ui->lower_panel_widget->layout ()
        ? ui->lower_panel_widget->layout ()->contentsMargins () : QMargins {};
      panelWidth += lowerMargins.left () + lowerMargins.right ();

      auto const centralMargins = ui->centralWidget->layout ()
        ? ui->centralWidget->layout ()->contentsMargins () : QMargins {};
      int extraWidth = centralMargins.left () + centralMargins.right ();
      for (QWidget * widget = ui->centralWidget; widget;
           widget = widget == area ? nullptr : widget->parentWidget ())
        {
          auto const margins = widget->contentsMargins ();
          extraWidth += margins.left () + margins.right ();
        }
      width = qMax (width, panelWidth + extraWidth);
    }
  if (area->minimumWidth () != width) area->setMinimumWidth (width);
}

void MainWindow::setDecodedTextFont (QFont const& font)
{
  set_widget_font_style (ui->Tx_Message, font);
  ui->lh_decodes_widget->setContentFont (font);
  ui->rh_decodes_widget->setContentFont (font);
  ui->houndQueueTextBrowser->setContentFont(font);
  ui->houndQueueTextBrowser->displayHoundToBeCalled(" ");
  ui->houndQueueTextBrowser->clear();

  ui->foxTxListTextBrowser->setContentFont(font);
  ui->foxTxListTextBrowser->displayHoundToBeCalled(" ");
  ui->foxTxListTextBrowser->clear();

  if (m_msgAvgWidget) {
    m_msgAvgWidget->changeFont (font);
  }
  if (m_foxLogWindow) {
    m_foxLogWindow->set_log_view_font (font);
  }
  if (m_contestLogWindow) {
    m_contestLogWindow->set_log_view_font (font);
    m_contestLogWindow->set_nQSO(m_logBook.contest_log()->n_qso());
  }
  if(m_ActiveStationsWidget != NULL) {
    m_ActiveStationsWidget->changeFont(font);
  }
  if (m_heardByWindow) m_heardByWindow->change_font (font);
  if (m_liveCQViewWindow) m_liveCQViewWindow->change_font (font);
  updateGeometry ();
}

void MainWindow::fixStop()
{
  m_hsymStop=179;
  if(m_mode=="WSPR") {
    m_hsymStop=396;
  } else if(m_mode=="Echo") {
    m_hsymStop=9;
  } else if (m_mode=="JT4"){
    m_hsymStop=176;
    if(m_config.decode_at_52s()) m_hsymStop=179;
  } else if (m_mode=="JT9"){
    m_hsymStop=173;
    if(m_config.decode_at_52s()) m_hsymStop=179;
  } else if (m_mode=="JT65"){
    m_hsymStop=174;
    if(m_config.decode_at_52s()) m_hsymStop=179;
  } else if (m_mode=="Q65"){
    m_hsymStop=48;                                  // 13.8 s
//    if(m_TRperiod==15 && m_config.decode_at_52s()) m_hsymStop=50;  // 14.1 s for Q65-15 EME
    if(m_TRperiod==30) {
      m_hsymStop=96;                                // 27.6 s
      if(m_config.decode_at_52s()) m_hsymStop=100;  // 28.8 s
    }
    if(m_TRperiod==60) m_hsymStop=196;              // 56.4 s
    if(m_TRperiod==120) m_hsymStop=408;             // 117.5 s
    if(m_TRperiod==300) m_hsymStop=1030;            // 296.6 s
  } else if (m_mode=="FreqCal"){
    m_hsymStop=((int(m_TRperiod/0.288))/8)*8;
  } else if (m_mode=="FT8") {
    if (usesFt8MtdFinal ()) {
      if (m_ft8DecoderStart==0) m_hsymStop=49;
      else if (m_ft8DecoderStart==1) {
        m_hsymStop=50;
        m_earlyDecode2=46;
      }
      else if (m_ft8DecoderStart==2) m_hsymStop=48;
      else if (m_ft8DecoderStart==3) m_hsymStop=49;
      else if (m_ft8DecoderStart==4) m_hsymStop=50;
    } else {
      m_hsymStop=50;
      m_earlyDecode2=47;
    }
  } else if (m_mode=="FT4") {
  m_hsymStop=21;
  } else if(m_mode=="FST4" or m_mode=="FST4W") {
    int stop[] = {39,85,187,387,1003,3107,6232};
    int stop_EME[] = {48,95,197,396,1012,3107,6232};
    int i=0;
    if(m_TRperiod==30) i=1;
    if(m_TRperiod==60) i=2;
    if(m_TRperiod==120) i=3;
    if(m_TRperiod==300) i=4;
    if(m_TRperiod==900) i=5;
    if(m_TRperiod==1800) i=6;
    if(m_config.decode_at_52s()) {
      m_hsymStop=stop_EME[i];
    } else {
      m_hsymStop=stop[i];
    }
  } else if(m_mode=="JTTY") {
    m_hsymStop=620;
  }
}

void MainWindow::handleReceiveAudio (ReceiveAudio audio)
{
  m_receiveQueue.enqueue (std::move (audio));
  // decode() may dispatch GUI events. Queue nested deliveries until the
  // current DSP invocation has finished using its consumer-owned samples.
  if (m_receivingAudio) return;
  m_receivingAudio = true;
  while (!m_receiveQueue.isEmpty ())
    {
      auto const block = m_receiveQueue.dequeue ();
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
      if (m_automated_test) Q_EMIT liveAudioTestReceiveBlock (block);
#endif
      if (m_wav_load_coordinator.isLoading () || m_diskData)
        {
          m_receiveConsumer.invalidate ();
          continue;
        }
      auto const previousEpoch = m_receiveConsumer.epoch ();
      if (!m_receiveConsumer.accept (block, dec_data))
        {
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
          if (m_automated_test)
            {
              Q_EMIT liveAudioTestReceiveRejected (block->end ());
              Q_EMIT liveAudioTestReceiveRange (block->epoch, block->start, block->end (), false);
            }
#endif
          continue;
        }
      if (previousEpoch != m_receiveConsumer.epoch ())
        {
          m_referenceInput.reset ();
          beginDecoderInput ();
        }
      auto const frames = block->end ();
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
      if (m_automated_test)
        Q_EMIT liveAudioTestReceiveRange (block->epoch, block->start, frames, true);
      if (m_automated_test && frames > 0
          && isSignalConnected (QMetaMethod::fromSignal (
               &MainWindow::liveAudioTestReceiveCallback)))
        {
          QMutexLocker lock {&dec_data_mutex ()};
          auto const currentFrames = qint64 {block->sourceFrames ()};
          auto const sample = frames <= currentFrames
            ? dec_data.d2[frames - 1] : qint16 {0};
          Q_EMIT liveAudioTestReceiveCallback (frames, currentFrames, sample);
        }
#endif
      if (block->silentPrefix)
        {
          if (m_mode == "JTTY") continue;
          int end = block->end ();
          m_referenceInput.reset (end);
          int nsps = 2 * m_FFTSize;
          symspec_silence_ (&dec_data, &end, &nsps, &m_ihsym);
          if (m_mode == "WSPR" || m_mode == "FST4W")
            {
              fixStop ();
              wspr_downsample_silence_ (&end);
              if (m_ihsym >= 3 * m_hsymStop / 4) m_dialFreqRxWSPR = m_operatingFrequency.rx ();
            }
          continue;
        }
      if (m_monitoring && networkTxSelected () && (m_mode == "FT8" || m_mode == "FT4"))
        m_networkHandoff.observe (block->periodStartUtcMs ? block->periodStartUtcMs
                                                         : block->localPeriodStartUtcMs, block->epoch);
      m_activeReceiveAudio = block;
      dataSink (frames);
      m_activeReceiveAudio.reset ();
    }
  m_receivingAudio = false;
}

//-------------------------------------------------------------- dataSink()
void MainWindow::dataSink(qint64 frames)
{
  if (m_mode == "JTTY") {
    if (m_diskData) decodeJttyDisk(int(frames));
    return;
  }
  static float s[NSMAX];
  char line[80];
  int k(frames);
  auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir ().absoluteFilePath ("refspec.dat")).toLocal8Bit ()};

  if(m_diskData) {
    dec_data.params.ndiskdat=1;
  } else {
    dec_data.params.ndiskdat=0;
    m_wideGraph->setDiskUTC(-1);
  }

  m_bUseRef=m_wideGraph->useRef();
  if(!m_diskData) {
    if (m_bClearRefSpec)
      {
        int count = 0;
        refspectrum_ (dec_data.d2, &count, &m_bClearRefSpec, &m_bRefSpec,
                      &m_bUseRef, fname.constData (), (FCL) fname.size ());
      }
    m_bClearRefSpec=false;
    m_referenceInput.consume (dec_data.d2, k, m_bRefSpec ? 1 : m_bUseRef ? 2 : 0,
      [&] (short * samples, int count) {
        refspectrum_ (samples, &count, &m_bClearRefSpec, &m_bRefSpec,
                      &m_bUseRef, fname.constData (), (FCL) fname.size ());
      });
  }
  if (usesJt9Process () && "Echo" != m_mode && "FreqCal" != m_mode)
    m_decoderBackend->acceptAudio (dec_data.d2, k);

  if(m_mode=="MSK144" or m_bFast9) {
    fastSink(frames);
    if(m_bFastMode) return;
  }


// Get power, spectrum, and ihsym
  dec_data.params.nfa=m_wideGraph->nStartFreq();
  dec_data.params.nfb=m_wideGraph->Fmax();
  if(m_mode=="FST4") {
    dec_data.params.nfa=ui->sbF_Low->value();
    dec_data.params.nfb=ui->sbF_High->value();
  }
  int nsps=m_nsps;
  if(m_bFastMode) nsps=6912;
  int nsmo=m_wideGraph->smoothYellow()-1;
  bool bLowSidelobes=m_config.lowSidelobes();
  int npct=0;
  if(m_mode.startsWith("FST4")) npct=ui->sbNB->value();
  symspec_(&dec_data,&k,&nsps,&m_inGain,&bLowSidelobes,&nsmo,&m_px,s,
           &m_df3,&m_ihsym,&m_npts8,&m_pxmax,&npct);
  if(m_mode=="WSPR" or m_mode=="FST4W") wspr_downsample_(dec_data.d2,&k);
  if(m_ihsym <=0) return;
  if(ui) ui->signal_meter_widget->setValue(m_px,m_pxmax); // Update thermometer
  if(m_monitoring || m_diskData) {
    m_wideGraph->dataSink2(s,m_df3,m_ihsym,m_diskData,m_px);
  }
  if(m_mode=="MSK144" || !ModeTraits::hasDecoder (m_mode)) return;

  fixStop();
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  if (m_automated_test && m_mode == "FT8" && !m_diskData)
    Q_EMIT liveAudioTestFt8SchedulingPoint (
      m_ihsym, !decoderBusy () && m_decoderBackend->available ());
#endif
  if (m_mode == "FreqCal"
      // only calculate after 1st chunk, also skip chunk where rig
      // changed frequency
      && !(m_ihsym % 8) && m_ihsym > 8 && m_ihsym <= m_hsymStop) {
    int RxFreq=ui->RxFreqSpinBox->value ();
    int nkhz=(m_operatingFrequency.rx ()+RxFreq)/1000;
    int ftol = ui->sbFtol->value ();
    freqcal_(&dec_data.d2[0], &k, &nkhz, &RxFreq, &ftol, &line[0], (FCL)80);
    QString t=QString::fromLatin1(line);
    DecodedText decodedtext {t};
    bandActivityDisplay ()->displayDecodedText (decodedtext, m_config.my_callsign(),
          m_mode, m_config.DXCC(), m_logBook, nominalRxBand (), m_config.ppfx());
    if (ui->measure_check_box->isChecked ()) {
      // Append results text to file "fmt.all".
      QFile f {m_config.writeable_data_dir ().absoluteFilePath ("fmt.all")};
      if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
        QTextStream out(&f);
        out << t
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
            << Qt::endl
#else
            << endl
#endif
          ;
        f.close();
      } else {
        MessageBox::warning_message (this, tr ("File Open Error")
                                     , tr ("Cannot open \"%1\" for append: %2")
                                     .arg (f.fileName ()).arg (f.errorString ()));
      }
    }
    if(m_ihsym==m_hsymStop && ui->actionFrequency_calibration->isChecked()) {
      freqCalStep();
    }
    ui->lh_decodes_widget->restoreHorizontalScroll ();
  }

  if(m_ihsym==3*m_hsymStop/4) {
    m_dialFreqRxWSPR=m_operatingFrequency.rx ();
  }

  if(m_mode=="FT8") {
    if(m_ihsym==40 and decoderBusy ()) {
      recoverDecoderAtBoundary ("FT8 symbol-40 boundary", false);
    }
  }

  // ft8md
  static QDateTime last {QDateTime::currentDateTimeUtc().addSecs(-300)}; // ft8md
  static bool lastdelayed {false}; // ft8md

  if (m_mode=="FT8" && m_multithreadFT8) {
    if(m_diskData) m_delay=0;

    int ihsymdelay=0;
    if(m_delay > 0) {
    float fdelta=float(m_delay)*0.345; // 1/(0.29*10)
    if(fmod(fdelta,1.0)>0.49) ihsymdelay=qCeil(fdelta)+m_ihsym;
    else ihsymdelay=qFloor(fdelta)+m_ihsym;
    }
  //cycling approximately once per 269..301 milliseconds
    if((m_delay==0 && m_ihsym == m_hsymStop)
       || (m_delay > 0 && ihsymdelay >= m_hsymStop)) {
      QDateTime now = QDateTime::currentDateTimeUtc();
  //prevent dupe decoding
      if(lastdelayed && !m_modeChanged) {
        if(last.secsTo(now)<12) {
          lastdelayed=false;
          return;
        }
        lastdelayed=false;
      }
      if(m_delay>0) lastdelayed=true;
    }
  }
  // end of ft8md
  
  bool bCallDecoder=false;
  auto ft8Stage = Ft8MtdDecodeCoordinator::Stage::None;

  if(m_multithreadFT8 && m_ft8DecoderStart==1) m_earlyDecode2 = 46; // ft8md

  if(m_ihsym==m_hsymStop) bCallDecoder=true;
  if(m_mode=="FT8" && !m_diskData && !(m_multithreadFT8 && m_ft8DecoderStart>1)) {  //ft8md Try to call MTD two times when "Very early" has been selected
    if(m_ihsym==m_earlyDecode) bCallDecoder=true;
    if(m_ihsym==m_earlyDecode2 && !(m_multithreadFT8 && m_ft8DecoderStart!=1)) bCallDecoder=true;
  }
  // Standard FT8 passes share subtraction state; only an independent MTD final can be deferred.
  if (m_mode == "FT8" && !m_diskData && bCallDecoder && usesFt8MtdFinal ())
    {
      if (m_ihsym == m_hsymStop) ft8Stage = Ft8MtdDecodeCoordinator::Stage::Final;
      else if (m_ihsym == m_earlyDecode) ft8Stage = Ft8MtdDecodeCoordinator::Stage::EarlyOne;
      else if (m_ihsym == m_earlyDecode2) ft8Stage = Ft8MtdDecodeCoordinator::Stage::EarlyTwo;
    }

  if(bCallDecoder) {
    if(m_mode=="Echo") {
      if (!m_diskData && !m_monitoring && !m_auto) return;
      float dBerr=0.0;
      int nfrit = astroDataEnabled () ? m_astroController.nfRIT () : 0;
      int nauto = m_diskData ? m_auto : m_echoRun.useOwnPath (m_auto);
      int nqual=0;
      float f1=1500.0 + m_fDither;
      float xlevel=0.0;
      float sigdb=0.0;
      float dfreq=0.0;
      float width=m_fSpread;
      // Enable Tx selects own-path Doppler before the first transmission.
      auto const source = m_diskData ? EchoSource::Playback
                        : m_echoRun.awaitingReturn () ? EchoSource::Own : EchoSource::Monitor;
      bool const sourceChanged = source != m_echoAverageSource;
      echocom_.nclearave = m_nclearave || sourceChanged;
      m_echoAverageSource = source;
      int nDop=m_fAudioShift;
      if(m_astroController.doppler_tracking () && m_astroController.DopplerMethod ()==2) nDop=0;   //Using CFOM
      int nDopTotal=m_fDop;
      int navg=ui->sbEchoAvg->value();
      int ndf=0;
      int idir=1;
      if(!ui->rbFixedTone->isChecked() and !m_diskData) {
        if(ui->rbEchoMessage->isChecked()) ndf=ui->sbToneSpacing->value();
        save_echo_params_(&nDopTotal,&nDop,&nfrit,&f1,&width,&ndf,&itone[0],dec_data.d2,&idir);
      }
      if(m_diskData) {
        idir=-1;
        save_echo_params_(&nDopTotal,&nDop,&nfrit,&f1,&width,&ndf,&itone[0],dec_data.d2,&idir);
        if(ndf>=10 and ndf<=30) {
          ui->rbEchoMessage->setChecked(true);
        } else {
          ui->rbFixedTone->setChecked(true);
        }
      }

      bool bEchoCall=ui->rbEchoMessage->isChecked();
      auto const txcall = ui->leEchoMessage->text().toLatin1().leftJustified(6, ' ', true);
      static char crxcall[7];
      avecho_(dec_data.d2,&nDop,&nfrit,&nauto,&navg,&nqual,&f1,&xlevel,&sigdb,
          &dBerr,&dfreq,&width,&m_diskData,&bEchoCall,txcall.constData(),
          &crxcall[0],(FCL)6,(FCL)6);
      crxcall[6]=0;
      QString rxcall {QString::fromLatin1(crxcall)};

      QString t0,t1;
      if(m_diskData) {
        t0=t0.asprintf("%06d  ",m_UTCdisk);
      } else {
        QDateTime now=receiveDateTime();
        int ihr=now.toString("hh").toInt();
        int imin=now.toString("mm").toInt();
        int isec=now.toString("ss").toInt();
        isec -= isec % (nauto ? 6 : 3);
        t0=t0.asprintf("%02d%02d%02d  ",ihr,imin,isec);
        t1=now.toString("yyMMdd_");
      }
      int n=t0.toInt();
      int nsec=((n/10000)*3600) + (((n/100)%100)*60) + (n%100);
      if(!m_echoRunning or echocom_.nsum<2) m_echoSec0=nsec;
      float hour=n/10000 + ((n/100)%100)/60.0 + (n%100)/3600.0;
      m_echoRunning=true;
      if(ndf<0 or ndf>30) ndf=0;
      QString t;
      if (!m_diskData) {
          if (astroDataEnabled ()) {
            auto const dgrd = QByteArray::number(m_astroController.getDgrd (), 'f', 1);
            t = t.asprintf("%7.4f  %5.2f %7d %7.1f %5s %5d %5d %6d %6.1f %7.1f  %3d",hour,xlevel,
                   nDopTotal,width,dgrd.constData(),echocom_.nsum,nqual,qRound(dfreq),sigdb,dBerr,ndf);
            t = t0 + t + "  " + rxcall;
          } else {
            t = t.asprintf("%7.4f  %5.2f",hour,xlevel);
            t = t0 + t + "  Astronomical Data off; Level only";
          }
      } else {
          t = t.asprintf("%7.4f  %5.2f %7d %7.1f       %5d %5d %6d %6.1f %7.1f  %3d",hour,xlevel,
                 nDopTotal,width,echocom_.nsum,nqual,qRound(dfreq),sigdb,dBerr,ndf);
          t = t0 + t + "        " + rxcall;
      }

      if(!bEchoCall) t=t.left(84);
      if(ui) bandActivityDisplay ()->insertText(t);
      t=t1 + t;
      write_all("Rx",t);
      ui->lh_decodes_widget->restoreHorizontalScroll ();

      // An out-of-range return leaves the previous plot untouched in avecho.
      if (sourceChanged && !echocom_.nsum) m_echoGraph->clearAvg ();
      else if (m_echoGraph->isVisible ()) m_echoGraph->plotSpec ();
      if(m_saveAll and !m_diskData) {
        if(ui->rbEchoMessage->isChecked()) ndf=ui->sbToneSpacing->value();
        int idir=1;
        save_echo_params_(&m_fDop,&nDop,&nfrit,&f1,&width,&ndf,&itone[0],dec_data.d2,&idir);
        m_fSpread=width;
      }
      m_nclearave=0;
      if (!m_diskData && m_echoRun.finishMeasurement (m_auto)) monitor (false);
    }

    if(m_mode=="FreqCal") return;

    if(m_dialFreqRxWSPR==0) m_dialFreqRxWSPR=m_operatingFrequency.rx ();
    m_dataAvailable=true;
    dec_data.params.newdat=1;
    dec_data.params.nagain=0;
    dec_data.params.nagainfil=0;	
    dec_data.params.nzhsym=m_hsymStop;
    if(m_mode=="FT8" and m_ihsym==m_earlyDecode and !m_diskData && !(m_multithreadFT8 && m_ft8DecoderStart>1)) dec_data.params.nzhsym=m_earlyDecode;
    if(m_mode=="FT8" and m_ihsym==m_earlyDecode2 and !m_diskData && !(m_multithreadFT8 && m_ft8DecoderStart!=1)) dec_data.params.nzhsym=m_earlyDecode2;
    QDateTime now {QDateTime::currentDateTimeUtc ()};
    m_dateTime = receiveDateTime ().toString ("yyyy-MMM-dd hh:mm");
    if(m_mode!="WSPR") {
      if (m_mode=="FT8" && m_multithreadFT8 && m_ihsym>47) last=now;  // ft8md
      bool deferLiveAudioTestFinal {false};
      qint64 liveAudioTestFinalPeriod {-1};
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
      deferLiveAudioTestFinal = m_automated_test
        && m_liveAudioTestAwaitFt8InputCompletion
        && Ft8MtdDecodeCoordinator::Stage::Final == ft8Stage;
      if (deferLiveAudioTestFinal)
        {
          m_liveAudioTestPendingFt8FinalPeriod = currentFt8DecodePeriod ();
          if (m_liveAudioTestFt8InputComplete)
            {
              liveAudioTestFinalPeriod = m_liveAudioTestPendingFt8FinalPeriod;
              m_liveAudioTestPendingFt8FinalPeriod = -1;
              m_liveAudioTestAwaitFt8InputCompletion = false;
              m_liveAudioTestFt8InputComplete = false;
              deferLiveAudioTestFinal = false;
            }
        }
#endif
      if (!deferLiveAudioTestFinal)
        {
          auto const liveFinal = m_activeReceiveAudio && !m_diskData && m_monitoring
            && (m_mode == "FT8" || m_mode == "FT4") && m_ihsym == m_hsymStop;
          decode (ft8Stage, liveAudioTestFinalPeriod,
                  liveFinal ? m_activeReceiveAudio->epoch : 0);
        }
    }

    if(m_mode=="FT8" and !(m_diskData or (m_multithreadFT8 && m_ft8DecoderStart<2)) and (m_ihsym==m_earlyDecode or m_ihsym==m_earlyDecode2)) return;
    if (!m_diskData)
      {
        if (!(m_mode=="FT8" && m_multithreadFT8)) Q_EMIT reset_audio_input_stream (true); // reports dropped samples
      }
    if (m_mode == "WSPR") {
      decodeWspr (now);
    } else if (!m_diskData && (m_saveAll || m_saveDecoded)) {
      if(m_TRperiod < 60) {
        int n=fmod(double(now.time().second()),m_TRperiod);
        if(n<(m_TRperiod/2)) n=n+m_TRperiod;
        if(m_mode=="Echo") n+=3;
        auto const& period_start=now.addSecs(-n);
        m_fnameWE=m_config.save_directory().absoluteFilePath (period_start.toString("yyMMdd_hhmmss"));
      } else {
        auto const& period_start = now.addSecs (-(now.time ().minute () % (int(m_TRperiod) / 60)) * 60);
        m_fnameWE=m_config.save_directory ().absoluteFilePath (period_start.toString ("yyMMdd_hhmm"));
      }
      int samples=m_TRperiod*12000;
      if(m_mode=="FT4") samples=21*3456;
      save_wave_file (m_fnameWE, samples, m_freqNominalPeriod);
    }
    if (!m_diskData && m_beaconTxController.active ())
      {
        processBeaconActions (m_beaconTxController.receiveCompleted ());
      }
  }
}

void MainWindow::decodeWspr (QDateTime const& now)
{
  bool const decoding = beginDecode (DecodeOwner::Wsprd);
  if (!decoding && (m_diskData || !m_saveAll)) return;

  if (decoding) {
    ui->DecodeButton->setChecked (true);
    m_cmndP1.clear ();
    int const depth = m_ndepth & 7;
    if (depth == 1) m_cmndP1 << "-qB";
    if (depth == 2 || depth == 3) m_cmndP1 << "-C" << "500" << "-o" << "4";
    if (depth == 3) m_cmndP1 << "-d";
    m_cmndP1 << "-a" << QDir::toNativeSeparators (m_config.writeable_data_dir ().absolutePath ());
    if (m_diskData) {
      m_cmndP1 << m_path;
      p1Timer.start (1000);
      return;
    }
  }

  auto const start = now.addSecs (-(now.time ().minute () % 2) * 60);
  WsprRecording recording {m_config.temp_dir (), m_config.save_directory (),
                           start.toString ("yyMMdd_hhmm"), m_saveAll, m_saveDecoded};
  auto const name = recording.baseName ();
  auto const dialMHz = m_dialFreqRxWSPR / 1e6;
  int const samples = int (m_TRperiod * 12000);
  // savec2 reads the live downsample buffer, which the next period can overwrite.
  bool const c2Error = !recording.saveC2 (dialMHz);
  if (!decoding) {
    // Save All must not replace the running decoder's command or recording.
    save_wave_file (name, samples, m_dialFreqRxWSPR);
    if (c2Error) MessageBox::warning_message (this, tr ("Error saving c2 file"), name + ".c2");
    return;
  }

  m_wsprRecording = std::move (recording);
  m_cmndP1 << "-f" << QString::number (dialMHz, 'f', 6) << name + ".wav";
  auto const onWritten = [this, c2Error] (bool written) {
    if (!written) {
      m_wsprRecording->finish (WsprRecording::Result::WriteFailed);
      m_wsprRecording.reset ();
      ui->DecodeButton->setChecked (false);
      endDecode (DecodeOwner::Wsprd, DecodeEndState::Aborted);
      return;
    }
    startP1 ();
    if (c2Error) {
      MessageBox::warning_message (this, tr ("Error saving c2 file"), m_wsprRecording->baseName () + ".c2");
    }
  };
  m_wsprWaveSave = save_wave_file (name, samples, m_dialFreqRxWSPR, onWritten);
}

void MainWindow::startP1()
{
  p1.start (QDir::toNativeSeparators (QDir {QApplication::applicationDirPath ()}.absoluteFilePath ("wsprd")), m_cmndP1);
}


//-------------------------------------------------------------- fastSink()
void MainWindow::fastSink(qint64 frames)
{
  int k (frames);
  bool decodeNow=false;
  filtered = false;
  m_muted = false;

  if(k < m_k0) {                                 //New sequence ?
    memcpy(fast_green2,fast_green,4*703);        //Copy fast_green[] to fast_green2[]
    memcpy(fast_s2,fast_s,4*703*64);             //Copy fast_s[] into fast_s2[]
    fast_jh2=fast_jh;
    m_bFastDecodeCalled=false;
    m_bDecoded=false;
  }
  m_k0 = k;

  QDateTime tnow=receiveDateTime();
  if (!m_diskData && m_receiveConsumer.periodStartUtcMs ())
    m_dateTimeSeqStart = tnow;
  int ihr=tnow.toString("hh").toInt();
  int imin=tnow.toString("mm").toInt();
  int isec=tnow.toString("ss").toInt();
  isec=isec - fmod(double(isec),m_TRperiod);
  int nutc0=10000*ihr + 100*imin + isec;
  if(m_diskData) nutc0=m_UTCdisk;
  char line[80];
  bool bmsk144=((m_mode=="MSK144") and (m_monitoring or m_diskData));
  line[0]=0;

  int RxFreq=ui->RxFreqSpinBox->value ();
  int nTRpDepth=m_TRperiod + 1000*(m_ndepth & 3);
  qint64 ms0 = QDateTime::currentMSecsSinceEpoch();
//  ::memcpy(dec_data.params.mycall, (m_baseCall+"            ").toLatin1(),sizeof dec_data.params.mycall);
  ::memcpy(dec_data.params.mycall,(m_config.my_callsign () + "            ").toLatin1(),sizeof dec_data.params.mycall);
  QString hisCall {ui->dxCallEntry->text ()};
  bool bshmsg=ui->cbShMsgs->isChecked();
  bool bswl=ui->cbSWL->isChecked();
//  ::memcpy(dec_data.params.hiscall,(Radio::base_callsign (hisCall) +  "            ").toLatin1 ().constData (), sizeof dec_data.params.hiscall);
  ::memcpy(dec_data.params.hiscall,(hisCall + "            ").toLatin1 ().constData (), sizeof dec_data.params.hiscall);
  ::memcpy(dec_data.params.mygrid, (m_config.my_grid()+"      ").toLatin1(), sizeof dec_data.params.mygrid);
  auto data_dir {m_config.writeable_data_dir ().absolutePath ().toLocal8Bit ()};
  float pxmax = 0;
  float rmsNoGain = 0;
  int ftol = ui->sbFtol->value ();
  hspec_(dec_data.d2,&k,&nutc0,&nTRpDepth,&RxFreq,&ftol,&bmsk144,
      &m_bTrain,m_phaseEqCoefficients.constData(),&m_inGain,&dec_data.params.mycall[0],
      &dec_data.params.hiscall[0],&bshmsg,&bswl,
      data_dir.constData (),fast_green,fast_s,&fast_jh,&pxmax,&rmsNoGain,&line[0],(FCL)12,
      (FCL)12,(FCL)data_dir.size (),(FCL)80);
  float px = fast_green[fast_jh];
  QString t;
  t = t.asprintf(" Rx noise: %5.1f ",px);
  ui->signal_meter_widget->setValue(rmsNoGain,pxmax); // Update thermometer
  m_fastGraph->plotSpec(m_diskData,m_UTCdisk);


  if(bmsk144 and (line[0]!=0)) {
    QString message {QString::fromLatin1 (line)};
    DecodedText decodedtext {message.replace (QChar::LineFeed, "")};
    if (!m_diskData) m_decodedGridHistory.observe(decodedtext);
    auto operating = currentDecodeOperatingContext ();
    operating.sequenceStart = QDateTime {tnow.date (), QTime {ihr, imin, isec}, Qt::UTC};
    operating.captureReceivedSamples (k);
    bool const validRuleDecode = decodedtext.hasValidHeader () && !decodedtext.payload ().isEmpty ();
    auto const evidence = validRuleDecode ? rememberDecodeRuleSample (decodedtext, operating) : nullptr;
    std::optional<DecodeRules::DecodeContext> ruleContext;
    auto sharedRuleContext = [&] () -> DecodeRules::DecodeContext const * {
      if (!ruleContext) ruleContext = decodeRuleContext (decodedtext, &operating, nullptr, evidence.get ());
      return &*ruleContext;
    };
    DecodeRules::EditorRuleEffects ruleEffects;
    if (auto const policy = validRuleDecode ? m_config.decode_rule_policy () : nullptr)
      ruleEffects = DecodeRules::editor_rule_effects (DecodeRules::evaluate_editor_rules (*policy, *sharedRuleContext (), false));

    QString text = decodedtext.string().replace("<","").replace(">","");   // for Wait features

    auto const filterResult = MessageFilterLogic::evaluateMSK144 (decodedtext, msk144FilterContext (), &m_logBook);
    if (filterResult.filtered) filtered = true;
    auto const classification = classifyDecode (decodedtext, operating.mode, operating.band, m_logBook, &m_config.lotw_users ());
    auto const hidden = hiddenDecodePresentation (decodedtext, classification.sender, operating.receiveCall ());
    bool const effectiveHidden = hidden.hidden;
    bool const hiddenForAlerts = hidden.muteAlerts;
    bool const hideStationRow = hidden.suppress;
    auto const exclusions = selectionExclusions (classification, QDateTime::currentDateTimeUtc ().date ());
    m_muted = DecodeOutputPlan::shouldMuteAlerts (
      exclusions, pounce || m_auto, ui->cbBypass->isChecked (), hiddenForAlerts);
    if (filterResult.shouldReturn) {
      if (hideStationRow)
        {
          recordHiddenDecode (decodedtext, operating.band, operating.mode,
                              hiddenStationReason (hidden.entry), true, hidden.caller, operating.diskData);
        }
      else
        {
          recordHiddenDecode (decodedtext, operating.band, operating.mode,
                              plainFilterReason (filterResult.ruleKey, operating.band),
                              false, hidden.caller, operating.diskData);
        }
      playDecodeAlertSound (false, false, decodeRuleAlert (ruleEffects, decodedtext, operating, ruleContext ? &*ruleContext : nullptr));
      return;
    }

    auto const& sender = decodedtext.fields().sender;
    auto const mskExtraRule = msk144AdditionalFilterRule (sender, ui->cbBypass->isChecked (),
                                                          ui->actionHideToday->isChecked (), m_config.twoDays ());
    if (!mskExtraRule.isEmpty ()) filtered = true;
    if (filterResult.resetPoints && !exclusions.excluded ()) m_autoRespondScores.reset ();

    auto const waitReaction = processWaitReplyCall(
      decodedtext, DecodedMessageReaction::WaitDecodeSource::Msk144FastDecoder);
    if (waitReaction == WaitReaction::IgnoreDecode) return;

    updateRespondTarget(decodedtext, pounce, m_dateTimeSeqStart, m_diskData, filtered || exclusions.excluded ());
    // show distance and bearing for MSK144
    bool const display_rx_signoff = !hideStationRow && m_mode == "MSK144" && decodedtext.fields ().exchange == "73"
      && Radio::base_callsign (decodedtext.fields ().destination) == m_baseCall
      && decodedtext.fields ().sender == m_hisCall;
    if (evidence) evidence->routing.rx_frequency = display_rx_signoff;
    bool displayed_left {false};
    bool const hiddenByRule = hideByDecodeRule (ruleEffects, operating);
    auto const beforeRow = beginBandActivityPeriod (text.left (6), operating);
    if (!filtered or m_config.filters_for_Wait_and_Pounce_only()) {
        QString distance;
        QString deCall;
        QString deGrid;
        deCall = decodedtext.fields().sender;
        deGrid = decodedtext.fields().grid;
        if ((m_config.showDistance() || m_config.showAzimuth()) && deGrid.contains(MainWindow::grid_regexp)) {
            double utch=0.0;
            int nAz,nEl,nDmiles,nDkm,nHotAz,nHotABetter;
            QString my_Grid = m_config.my_grid();
            if (my_Grid.length() < 5) my_Grid = m_config.my_grid().left(4)+"mm";
            QString de_Grid= deGrid.left(4)+"mm";
            azdist_(const_cast <char *> (my_Grid.toLatin1().constData()),
                    const_cast <char *> (de_Grid.toLatin1().constData()),&utch,
                    &nAz,&nEl,&nDmiles,&nDkm,&nHotAz,&nHotABetter,(FCL)6,(FCL)6);
            if (m_config.showDistance()) {
                int nd=nDkm;
                if(m_config.miles()) nd=nDmiles;
                distance = QString::number(nd);
                if(m_config.miles()) distance += " mi";
                if(!m_config.miles()) distance += " km";
            }
            if (m_config.showAzimuth()) {
                if (distance.length()) distance += " / ";
                distance += QString::number(nAz) + "°";
            }
        }

        // display decodes for the fast modes must be done before highlighting any call or grid for MSK144
        bool haveFSpread {false};
        float fSpread {0.};
        bool bDisplayPoints {false};
        m_points = 0;

        StateColors const customRowColors {ruleEffects.row_background, ruleEffects.row_foreground};
        displayed_left = bandActivityDisplay ()->displayDecodedText (decodedtext, m_config.my_callsign (), m_mode, m_config.DXCC (),
          m_logBook, m_currentBandPeriod, m_config.ppfx (),
          cqOnlyActive (),
          haveFSpread, fSpread, bDisplayPoints, m_points, distance, m_muted, &classification, !hiddenByRule && !hideStationRow, customRowColors, !hiddenForAlerts, beforeRow, hiddenForAlerts);
        if (!hiddenByRule && !hideStationRow) ui->lh_decodes_widget->restoreHorizontalScroll ();

        if (display_rx_signoff) {
            auto const displayed_right = rxFrequencyDisplay ()->displayDecodedText (decodedtext, m_config.my_callsign (), m_mode, m_config.DXCC (),
              m_logBook, nominalRxBand (), m_config.ppfx (), false, false, 0.0, false, -99, "", m_muted, &classification, true, customRowColors, !hiddenForAlerts, {}, hiddenForAlerts);
            if (displayed_right) applyHighlighting(decodedtext, rxFrequencyDisplay (), false, play_Wanted, play_DXcall, &operating,
                                                   ruleHighlightingEnabled () ? sharedRuleContext () : nullptr);
            if (displayed_right && (ruleEffects.sender_background.isValid () || ruleEffects.sender_foreground.isValid ()))
              highlight_rule_sender (*rxFrequencyDisplay (), *sharedRuleContext (),
                                     ruleEffects.sender_background, ruleEffects.sender_foreground);
            if (displayed_right && effectiveHidden)
              rxFrequencyDisplay ()->highlight_callsign (classification.sender, Theme::Text::Blocked, true);
        }
    }


    if (!displayed_left && !hideStationRow && (hidden.revealCaller
        || keepCallerVisible (m_config.builtin_decode_rules (), decodedtext, operating.receiveCall (),
          operating.specOp, operating.diskData, ui->cbBypass->isChecked (), filterResult.ruleKey)))
      displayed_left = bandActivityDisplay ()->displayDecodedText (decodedtext, operating.myCall, operating.mode,
        m_config.DXCC (), m_logBook, operating.band, m_config.ppfx (), false, false, 0.0, false, m_points,
        calculateDistanceAndBearing (decodedtext), m_muted, &classification, true,
        {ruleEffects.row_background, ruleEffects.row_foreground}, false, beforeRow, hiddenForAlerts);

    if (!displayed_left)
      {
        if (hideStationRow)
          {
            recordHiddenDecode (decodedtext, operating.band, operating.mode,
                                hiddenStationReason (hidden.entry), true, hidden.caller, operating.diskData);
          }
        else if (hiddenByRule)
          recordHiddenDecode (decodedtext, operating.band, operating.mode,
                              ruleEffects.hide_rule_name.isEmpty () ? tr ("Custom decode rule")
                                : tr ("Custom rule: %1").arg (ruleEffects.hide_rule_name),
                              false, false, operating.diskData);
        else if (filtered && !m_config.filters_for_Wait_and_Pounce_only ())
          recordHiddenDecode (decodedtext, operating.band, operating.mode,
                              plainFilterReason (!mskExtraRule.isEmpty () ? mskExtraRule : filterResult.ruleKey, operating.band),
                              false, false, operating.diskData);
        else if (cqOnlyActive ())
          recordHiddenDecode (decodedtext, operating.band, operating.mode, tr ("CQ only"), false, false, operating.diskData);
      }

    auto * const decodePane = displayed_left ? bandActivityDisplay () : nullptr;
    bool const whitelist_wanted = m_config.alert_Enabled ()
      && m_config.builtin_decode_rules ().enabled (QStringLiteral ("WantedWhitelist")) && !m_muted;
    // highlight user-defined rules and Whitelist entries for MSK144
    if (userRuleHighlightingEnabled () || ui->actionHighlight_Whitelist_entries->isChecked () || whitelist_wanted) {
        if (userRuleHighlightingEnabled () && (decodePane || (m_config.alert_Enabled() && m_config.alert_Wanted() && !m_muted)))
          applyUserHighlighting (*sharedRuleContext (), decodePane, true, play_Wanted);
        auto const& deCall = decodedtext.fields().sender;
        if ((ui->actionHighlight_Whitelist_entries->isChecked () || whitelist_wanted) && deCall.size () > 2
            && MessageFilter::containsAny (deCall, m_config.whitelist_keywords ())) {
          if (decodePane && ui->actionHighlight_Whitelist_entries->isChecked ())
            decodePane->highlight_callsign (deCall, Theme::Text::Whitelist, true);
          if (whitelist_wanted) play_Wanted = true;
        }
    }

    // highlight callsigns worked B4 on band or worked today or from the Ignore List for MSK144
    if (displayed_left && workedStatusHighlightingEnabled ())
      highlightWorkedStatus (*sharedRuleContext (), bandActivityDisplay ());

    // Highlight DX Call/Grid for MSK144
    if (!pounce && (m_config.highlight_DXcall () or m_config.alert_Enabled())
        && !m_hisCall.isEmpty() && decodedtext.fields().sender == m_hisCall) {
      if (m_config.alert_Enabled() && m_config.alert_DXcall() && !m_muted) play_DXcall = true;
      if (decodePane && m_config.highlight_DXcall() && !effectiveHidden) {
        // repeated highlighting to override JTAlert
        auto const highlightDxCall = [this, call = m_hisCall] {
          if (m_hisCall == call && (!isStationHidden (call) || isActiveQsoPartner (call)))
            bandActivityDisplay ()->highlight_callsign (call, Theme::Text::DxCall, true);
        };
        highlightDxCall ();
        QTimer::singleShot (500, this, highlightDxCall);
        QTimer::singleShot (1000, this, highlightDxCall);
        QTimer::singleShot (2500, this, highlightDxCall);
      }
    }
    if (!pounce && (m_config.highlight_DXgrid () or m_config.alert_Enabled())
        && !m_hisGrid.isEmpty() && decodedtext.fields().grid.left(4) == m_hisGrid.left(4)) {
      if (decodePane && m_config.highlight_DXgrid()) bandActivityDisplay ()->highlight_callsign(m_hisGrid.left(4), Theme::Text::DxGrid, true);
      if (m_config.alert_Enabled() && m_config.alert_DXcall() && !m_muted) play_DXcall = true;
    }
    if (decodePane && (ruleEffects.sender_background.isValid () || ruleEffects.sender_foreground.isValid ()))
      highlight_rule_sender (*decodePane, *sharedRuleContext (),
                             ruleEffects.sender_background, ruleEffects.sender_foreground);
    if (decodePane && effectiveHidden)
      decodePane->highlight_callsign (classification.sender, Theme::Text::Blocked, true);
    playDecodeAlertSound (play_Wanted, play_DXcall, decodeRuleAlert (ruleEffects, decodedtext, operating, ruleContext ? &*ruleContext : nullptr));
    play_Wanted = play_DXcall = false;

    m_bDecoded=true;
    if (waitReaction != WaitReaction::WaitCallOpening)
      auto_sequence (decodedtext, ui->sbFtol->value (), std::numeric_limits<unsigned>::max (), exclusions.excluded ());
    postDecode (true, decodedtext.string ());
//    writeAllTxt(message);
    write_all("Rx",message);
    bool stdMsg = decodedtext.report(m_baseCall,
                  Radio::base_callsign(ui->dxCallEntry->text()),m_rptRcvd);
    if (stdMsg) pskPost (decodedtext);
    if (!effectiveHidden && (ui->actionEnable_QSY_Popups->isChecked() || m_qsymonitorWidget)) showQSYMessage(message);
  }

  float fracTR=float(k)/(12000.0*m_TRperiod);
  decodeNow=false;
  if(fracTR>0.92) {
    m_dataAvailable=true;
    fast_decode_done();
    m_bFastDone=true;
  }

  if(m_diskData and m_k0 >= dec_data.params.kin - 7 * 512) decodeNow=true;
  if(!m_diskData and m_tRemaining<0.35 and !m_bFastDecodeCalled) decodeNow=true;
  if(m_mode=="MSK144") decodeNow=false;

  if(decodeNow) {
    m_dataAvailable=true;
    m_t0=0.0;
    m_t1=k/12000.0;
    m_kdone=k;
    dec_data.params.newdat=1;
    if(!decoderBusy ()) {
      m_bFastDecodeCalled=true;
      decode();
    }
  }

  if(decodeNow or m_bFastDone) {
    if(!m_diskData and (m_saveAll or m_saveDecoded)) {
      QDateTime now {QDateTime::currentDateTimeUtc()};
      int n=fmod(double(now.time().second()),m_TRperiod);
      if(n<(m_TRperiod/2)) n=n+m_TRperiod;
      auto const period_start = m_receiveConsumer.periodStartUtcMs ()
        ? receiveDateTime () : now.addSecs (-n);
      m_fnameWE = m_config.save_directory ().absoluteFilePath (period_start.toString ("yyMMdd_hhmmss"));
      if(m_saveAll or m_bAltV or (m_bDecoded and m_saveDecoded) or (m_mode!="MSK144")) {
        m_bAltV=false;
        save_wave_file (m_fnameWE, int (m_TRperiod * 12000.0), m_operatingFrequency.rx ());
      }
      if(m_mode!="MSK144") {
        killFileTimer.start (int(750.0*m_TRperiod)); //Kill 3/4 period from now
      }
    }
    m_bFastDone=false;
  }
  float tsec=0.001*(QDateTime::currentMSecsSinceEpoch() - ms0);
  m_fCPUmskrtd=0.9*m_fCPUmskrtd + 0.1*tsec;
}


void MainWindow::showQSYMessage(QString message)
{
  QString the_line = message;
  if (!QSYMessageParser::mightContainMessage (the_line.mid (22))) return;
  DecodedText const decoded {message};
  auto const sender = decoded.fields ().sender;
  if (!sender.isEmpty () && isStationHidden (sender) && !isActiveQsoPartner (sender)) return;
  QString qCall = QString(Radio::base_callsign(m_config.my_callsign ()));
  QString qDXCall = QString(Radio::base_callsign(ui->dxCallEntry->text()));
  if (true) {
    if(!(the_line.contains("OKQSY") || the_line.contains("NOQSY"))) {
      QStringList bhList = the_line.split(" ",SkipEmptyParts);
      QSYMessageParser::LineResult const qsy = QSYMessageParser::decodeLine (the_line, m_config.region ());
      if (qsy.message) {
        QString const the_call = qsy.call;
        QString const finalMatch = qsy.payload;
        if(the_call == qCall && ui->actionEnable_QSY_Popups->isChecked()) {
          if(m_QSYMessageWidget) m_QSYMessageWidget->write_settings();
          m_QSYMessageWidget.reset (new QSYMessage(finalMatch, qCall, m_settings, m_config.region ()));

          connect (this, &MainWindow::finished, m_QSYMessageWidget.data (), &QSYMessage::close);
          connect (m_QSYMessageWidget.data (), &QSYMessage::sendReply, this, &MainWindow::reply_tx5,static_cast<Qt::ConnectionType>(Qt::UniqueConnection));
          m_QSYMessageWidget->setWindowFlags(m_QSYMessageWidget->windowFlags() | Qt::WindowStaysOnTopHint);
          m_QSYMessageWidget->show();
          m_QSYMessageWidget->raise();
          m_QSYMessageWidget->activateWindow();
        }
        if(m_qsymonitorWidget && qsy.message.type == QSYMessageParser::Type::Frequency) m_qsymonitorWidget->getQSYData(QString(bhList[0]) + " " + the_call + " " + finalMatch);
        if (m_config.alert_Enabled() && m_config.alert_QSYmessage() && (the_line.contains(qCall) or the_line.contains(qDXCall))) alertQSYmessage();
      }
    }
    else if (((the_line.mid(22).contains(qDXCall + QString(".") + "OKQSY") || the_line.mid(22).contains(qDXCall +QString(".") + "NOQSY"))) && ui->actionEnable_QSY_Popups->isChecked()) {
      QString yesOrNo = " ";
      if (the_line.contains("OKQSY")) {
        yesOrNo = QString(" OKQSY");
      } else {
        yesOrNo = QString(" NOQSY");
      }
      on_stopTxButton_clicked();
      QString qNewMessage = QString("$ ") + qDXCall + yesOrNo;
      if(m_QSYMessageWidget) m_QSYMessageWidget->write_settings();
      m_QSYMessageWidget.reset (new QSYMessage(qNewMessage, qDXCall, m_settings, m_config.region ()));

      connect (this, &MainWindow::finished, m_QSYMessageWidget.data (), &QSYMessage::close);
      m_QSYMessageWidget->show();
      m_QSYMessageWidget->raise();
      m_QSYMessageWidget->activateWindow();
      if (m_config.alert_Enabled() && m_config.alert_QSYmessage() && (the_line.contains(qCall) or the_line.contains(qDXCall))) alertQSYmessage();
    }
  }
}

void MainWindow::on_actionSettings_triggered()           // Setup Dialog (Settings dialog)
{
  cancelNetworkPreparation (tr ("Opening settings."));
  if ((m_hamlibTxActive || m_networkTxDrainPending
       || (m_tx_when_ready && m_config.hamlib_audio_tx ()))
      && (m_transmitting || g_iptt == 1 || m_tx_when_ready || m_networkTxDrainPending))
    requestTxStop (TxEvidence::TxStopReason::UserHalt);
  inSettings = true;
  m_config.pause_recovery (true);
  m_config.read_CALL3_version();
  // things that might change that we need know about
  auto callsign = m_config.my_callsign ();
  auto my_grid = m_config.my_grid ();
  SpecOp nContest0=m_specOp;
  auto psk_on = m_config.spot_to_psk_reporter ();
  auto const previous_hamlib_rx = m_config.hamlib_audio_rx ();
  auto const previous_hamlib_tx = m_config.hamlib_audio_tx ();
  // The radio's frequency for this dial depends on the station (transverter) offset.
  // The dial can still follow the radio while Settings is open.
  StationList const stations_before {m_config.bands (), m_config.stations ()->station_list ()};
  if (QDialog::Accepted == m_config.exec ()) {
    // Before anything below can open a message box, during which a transmission could start.
    if (stationOffsetChanged (stations_before))
      m_config.hold_tx_for_station_offset ();
    resetReceiveContext ("settings changed");
    updateJttySentExchange ();  // the contest exchange may have changed
    applyFootswitchSettings ();
    updateCwRxVfoCwEnabled ();
    checkMSK144ContestType();
    if (m_config.my_callsign () != callsign) {
      m_baseCall = Radio::base_callsign (m_config.my_callsign ());
      ui->tx1->setEnabled (elide_tx1_not_allowed () || ui->tx1->isEnabled ());
      morse_(const_cast<char *> (m_config.my_callsign ().toLatin1().constData()),
             const_cast<int *> (icw), &m_ncw, (FCL)m_config.my_callsign().length());
    }
    if (m_config.my_callsign () != callsign || m_config.my_grid () != my_grid) {
      statusUpdate ();
    }
    on_dxGridEntry_textChanged (m_hisGrid); // recalculate distances in case of units change
    enable_DXCC_entity (m_config.DXCC ());  // sets text window proportions and (re)inits the logbook

    pskSetLocal (nominalRxBand ());
    // this will close the connection to PSKReporter if it has been
    // disabled
    if (psk_on && !m_config.spot_to_psk_reporter ())
      {
        m_psk_Reporter.sendReport (true);
      }

    bool const next_tci_audio = m_config.tci_audio () && m_config.is_tci ();
    bool const network_rx_changed = previous_hamlib_rx != m_config.hamlib_audio_rx ();
    bool const network_tx_changed = previous_hamlib_tx != m_config.hamlib_audio_tx ();
    bool const next_iq_audio = m_config.iq_audio ();
    bool const next_rx_from_radio = next_tci_audio || next_iq_audio;
    bool const receive_source_changed = receive_source_changes (m_tci_audio, m_iq_audio,
                                                              next_tci_audio, next_iq_audio)
      || network_rx_changed;
    bool was_monitoring = m_monitoring;
    bool const reopening_radio_iq = next_iq_audio && m_config.restart_tci ();
    if (reopening_radio_iq)
      {
        // The rig is opened again and its new connection starts on a slice at the radio's defaults.
        // What is scheduled or under way is stopped and transmission is held until the antennas, the
        // dial and Monitor have been sent to it (resumeMonitorAfterRigRestart).
        stop_transmit_on_rig_failure (tr ("The radio is being reopened"));
        holdTxForRigRestore ();
        // A restore that is already pending keeps the dial it saved.
        if (!m_resumeMonitorAfterRig) m_resumeDial = m_operatingFrequency.rx ();
        m_resumeMonitorAfterRig = true;
        m_resumeMonitorWanted = true;          // Monitor always comes back, also when a transmission was running
        m_resumeMonitorRigOnline = false;
      }
    else if (!next_iq_audio)
      abandonRigRestore ();
    if (m_monitoring && (receive_source_changed || m_config.restart_tci ()
                         || !next_rx_from_radio))
      setMonitorEnabled (false);
    if (receive_source_changed) m_localInputFailureGeneration.reset ();
    if (receive_source_changed && !rxFromRadio ()) Q_EMIT stopAudioInputStream ();
    if (receive_source_changed && next_rx_from_radio)
      {
        if (next_tci_audio) Q_EMIT m_config.transceiver_period (m_TRperiod);
        Q_EMIT m_config.transceiver_audio (false);
      }
    m_tci_audio = next_tci_audio;
    bool const iq_changed = m_iq_audio != next_iq_audio;
    m_iq_audio = next_iq_audio;
    m_iqPeriodSent = 0.0;
    if (iq_changed)
      {
        m_iqTxReported = 0;
        m_iqTxResent = false;
        iqTxAntennaCheck ();
        // The window must not outlive radio IQ: it would still be able to retune the next rig.
        if (m_iqWaterfall) m_iqWaterfall->setRadioIqActive (m_iq_audio);
        if (!m_iq_audio) ++m_iqHuntPlaceSerial;      // a placement still waiting is for the rig left
        noteJttyWithoutIqReceive ();
      }
    if (m_actionIqSpectrum) m_actionIqSpectrum->setEnabled (m_iq_audio);
    if (receive_source_changed)
      {
        m_receiveConsumer.invalidate ();
        m_receiveQueue.clear ();
      }
    applyAudioSourceSelection ();
    if (!rxFromRadio ()
        && (receive_source_changed || m_config.restart_audio_input ())) {
      startSoundcardInputStream ();
      if (!was_monitoring) Q_EMIT suspendAudioInputStream ();
    }
    if (!m_tci_audio) {
      if ((network_tx_changed || m_config.restart_audio_output ())
          && (m_config.hamlib_audio_tx () || !m_config.audio_output_device ().isNull ())) {
        Q_EMIT initializeAudioOutputStream (m_config.audio_output_device ()
                                            , AudioDevice::Mono == m_config.audio_output_channel () ? 1 : 2
                                            , m_tx_audio_buffer_frames);
      }
    }
    if (was_monitoring && (receive_source_changed || m_config.restart_tci ()
                           || !rxFromRadio ())
        && !m_monitoring && !m_transmitting && g_iptt!=1) {
      if(m_mode=="MSK144") {
        if (m_tci_audio) {
          Q_EMIT m_config.transceiver_trfrequency(1000.0);
        } else {
          Q_EMIT transmitFrequency (1000.0);
        }
      } else {
        if (m_tci_audio) {
          Q_EMIT m_config.transceiver_trfrequency(ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ());
        } else {
          Q_EMIT transmitFrequency (ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ());
        }
      }
      // A reopened radio IQ rig gets Monitor back from resumeMonitorAfterRigRestart.
      if (!reopening_radio_iq)
        setMonitorEnabled (true); // reset audio streams
    }

    if (rigFailed or operatingBand ().isEmpty ()) displayDialFrequency ();   // reset frequency only when needed
    bool vhf {m_config.enable_VHF_features()};
    m_wideGraph->setVHF(vhf);
    if (!vhf && m_mode != "Q65") ui->sbSubmode->setValue (0);

    setup_status_bar (vhf);
    bool b = vhf && (m_mode=="JT4" or m_mode=="JT65" or
                     m_mode=="JT9" or m_mode=="MSK144" or m_mode=="Q65");
    if (b) {
      VHF_features_enabled(b);
      // Same mode again: pressing OK must not move a dial the operator chose.
      set_mode (m_mode, ModeEntry::RetunePolicy::Preserve);
      VHF_features_enabled(b);
    }

    if (!m_config.recovery_active ()) m_config.transceiver_online ();
    sync_tci_tx_volume (true);
    if(!m_bFastMode) setXIT (ui->TxFreqSpinBox->value ());
    if ((m_config.single_decode () && !m_mode.startsWith ("FST4")) || m_mode=="JT4") {
      setDecodeTitles(tr ("Single-Period Decodes"), tr ("Average Decodes"));
    }

    update_watchdog_label ();
    if(!m_splitMode) ui->cbCQTx->setChecked(false);
    if(!m_config.enable_VHF_features()) {
      ui->actionInclude_averaging->setVisible(false);
      ui->actionInclude_correlation->setVisible (false);
      ui->actionInclude_averaging->setChecked(false);
      ui->actionInclude_correlation->setChecked(false);
      ui->actionEnable_AP_JT65->setVisible(false);
      ui->actionAuto_Clear_Avg->setVisible(false);
    }
    if(!(m_config.enable_VHF_features() && m_mode=="Q65")) {
      ui->actionDisable_clicks_on_waterfall->setVisible(false);
    }
    m_specOp=m_config.special_op_id();
    if(m_specOp!=nContest0) {
      m_q65PileupCopiedLastRxCall.clear();
      m_q65PileupCopiedCallers.clear();
      ui->tx1->setEnabled(true);
      ui->txb1->setEnabled(true);
      set_mode(m_mode, ModeEntry::RetunePolicy::Preserve);
    }
    chkFT4();
    if(SpecOp::EU_VHF==m_specOp and m_config.my_grid().size()<6) {
      MessageBox::information_message (this,
          "EU VHF Contest messages require a 6-character locator.");
    }
    if((m_specOp==SpecOp::FOX or m_specOp==SpecOp::HOUND) and
       m_mode!="FT8") {
      MessageBox::information_message (this,
          "Fox-and-Hound operation is available only in FT8 mode.\nGo back and change your selection.");
    }
    ui->labDXped->setVisible(SpecOp::NONE != m_specOp);
    set_mode(m_mode, ModeEntry::RetunePolicy::Preserve);
    // Preserve keeps the dial, so nothing above sent it again.
    reapplyDialAfterStationOffsetChange (stations_before);

    // ensure a balanced layout
    qreal pointSize = m_config.text_font().pointSizeF();
    if (m_config.PWR_and_SWR()) {
      ui->label->setMinimumWidth (2.8*pointSize + 8);
      ui->label->setAlignment(Qt::AlignCenter);
      ui->outAttenuation->setMinimumWidth (2.8*pointSize + 8);
    }

    configActiveStations();
    refreshCallRosterPresentation ();
    // A newly selected activity can prevent MSK144 setup from reaching statusChanged().
    MainWindowHelp::updateModeHelp (*ui, m_mode, m_specOp, m_config.superFox ());
    check_button_color();
    cancelBestSPForCQSelection ();
    rigFailed = false;

    inSettings = false;
  } else {

    inSettings = false;
    if (m_footswitchPortReleased) applyFootswitchSettings ();  // Test CAT/PTT released its port
  }
  m_config.pause_recovery (false);
  updateDopplerStatus ();
}


bool MainWindow::monitorInputAvailable () const
{
  return rxFromRadio () || m_config.hamlib_audio_rx () || !m_audioRouter || m_automated_test
    || (!m_microphonePermissionDenied && !m_config.audio_input_device ().isNull ());
}

void MainWindow::monitor (bool state)
{
  if (state && (m_localInputFailureGeneration || jttyDrainInProgress ())) return;
  if (!state) cancelDialSteps ();
  m_config.set_hamlib_receive_expected (state && m_config.hamlib_audio_rx () && !m_tci_audio);
  if (state && !monitorInputAvailable ()) state = false;
  bool const leavingDiskData = state && m_diskData;
  if (state && !m_monitoring && m_mode == "JTTY") updateJttyReceiveContext();
  if (!state && m_mode == "JTTY") {
    auto const reason = m_jttyTxLifecycle.active () ? JttyReceiveReason::Transmission
                                     : JttyReceiveReason::MonitorStopped;
    m_detector->setInputStopReason(reason);
    m_config.transceiver_receive_stop_reason(reason);
  }
  ui->monitorButton->setChecked (state);
  if (state) {
    m_diskData = false;	// no longer reading WAV files
    if (!m_monitoring) {
      int ms=0;
      if(m_mode=="Echo") {
         float t_rxdelay=0.001*(QDateTime::currentMSecsSinceEpoch() - m_msEchoTxStart);
         if(t_rxdelay > 2.3 && t_rxdelay < 2.8 && m_tEcho > t_rxdelay) ms=int(1000*(m_tEcho-t_rxdelay));
      }
      if (rxFromRadio ()) {
        if(ms>=10) {
          QTimer::singleShot (ms, this, [this] {
            if (m_monitoring && rxFromRadio ())
              Q_EMIT m_config.transceiver_audio (true);
          });
        } else {
          Q_EMIT m_config.transceiver_audio(true);
        }
      } else {
        if(ms>=10) {
          QTimer::singleShot (ms, this, [this] {
            if (m_monitoring && !rxFromRadio ()) Q_EMIT resumeAudioInputStream ();
          });
        } else {
          Q_EMIT resumeAudioInputStream ();
        }
      }
    }
  } else {
    if (rxFromRadio ()) {
      Q_EMIT m_config.transceiver_audio(false);
    } else {
      Q_EMIT suspendAudioInputStream ();
    }
  }
  if (state && !m_monitoring)
    {
      m_monitorStartedMs = guiUtcNow ().toMSecsSinceEpoch ();
      if (m_networkHandoff.id () && networkFinalExpected (m_networkHandoff.plan ().slot_start_ms))
        m_networkHandoff.expectFinal (qRound64 (1000. * m_TRperiod));
    }
  m_monitoring = state;
  updateJttyPttStateLabel ();
  if (!state) resetReceiveContext ("monitoring stopped");
  if (leavingDiskData) {
    updateDecodeControls ();
    updateCallRosterCallAvailability ();
  }
  check_button_color();
}

void MainWindow::applyAudioSourceSelection ()
{
  if (m_audioRouter)
    {
      auto const source = m_config.hamlib_audio_rx () && !m_tci_audio
        ? AudioSourceRouter::Source::Hamlib : AudioSourceRouter::Source::Device;
      m_config.set_hamlib_audio_rx_active (source == AudioSourceRouter::Source::Hamlib);
      m_audioRouter->selectSource (source);
    }
  if (m_outputRouter)
    {
      m_outputRouter->selectSink (m_config.hamlib_audio_tx () && !m_tci_audio
                                  ? SoundOutputRouter::Sink::Hamlib
                                  : SoundOutputRouter::Sink::Device);
    }
}

void MainWindow::on_actionAbout_triggered()                  //Display "About"
{
  CAboutDlg {this}.exec ();
}

void MainWindow::on_actionCheck_for_Updates_triggered ()
{
#if WSJT_ENABLE_UPDATE_CHECK
  if (!m_updateChecker) return;
  m_updateCheckStatusMessage = tr ("Checking for updates...");
  statusBar ()->showMessage (m_updateCheckStatusMessage, 5000);
  m_updateChecker->check_for_updates (m_updateChannel, true);
#endif
}

#if WSJT_ENABLE_UPDATE_CHECK
namespace
{
  QString lastUpdateCheckKey (UpdateChecker::Channel channel)
  {
    return QStringLiteral ("UpdateCheckLastCheckedUtc-") + UpdateChecker::channel_to_key (channel);
  }
}

void MainWindow::initializeUpdateChecker ()
{
  constexpr char enabled_key[] {"UpdateCheckEnabled"};
  constexpr char channel_key[] {"UpdateCheckChannel"};

  auto const default_channel = UpdateChecker::default_channel_for_current_build ();
  m_updateAutoCheckEnabled = m_multi_settings->common_value (enabled_key, true).toBool ();
  m_updateChannel = UpdateChecker::channel_from_key (
    m_multi_settings->common_value (channel_key).toString (), default_channel);

  auto const legacy = m_multi_settings->common_value ("UpdateCheckLastCheckedUtc");
  if (legacy.isValid ())
    {
      auto const key = lastUpdateCheckKey (m_updateChannel);
      if (!m_multi_settings->common_value (key).isValid ())
        m_multi_settings->set_common_value (key, legacy);
      m_multi_settings->remove_common_value ("UpdateCheckLastCheckedUtc");
      m_settings->sync ();
    }

  m_config.set_update_check_preferences (
    m_updateAutoCheckEnabled, UpdateChecker::channel_to_key (m_updateChannel));
  connect (&m_config, &Configuration::update_check_preferences_changed,
           this, &MainWindow::applyUpdatePreferences);

  m_updateBanner = new UpdateBanner {ui->centralWidget};
  m_centralLayout->addUpdateBanner (m_updateBanner);
  connect (m_updateBanner, &UpdateBanner::details_requested,
           this, &MainWindow::showUpdateDetailsDialog);
  connect (m_updateBanner, &UpdateBanner::skip_version_requested,
           this, &MainWindow::skipUpdateVersion);
  connect (m_updateBanner, &UpdateBanner::dismissed,
           this, &MainWindow::dismissUpdateForSession);

  // Use a dedicated QNetworkAccessManager (nullptr) so background update checks
  // reject TLS errors silently instead of opening m_network_manager's modal
  // certificate prompt during operation.
  m_updateChecker.reset (new UpdateChecker {nullptr, this});

  connect (m_updateChecker.data (), &UpdateChecker::check_completed_utc, this,
           [this] (QDateTime const& checked_at_utc, UpdateChecker::Channel channel) {
             m_multi_settings->set_common_value (
               lastUpdateCheckKey (channel), checked_at_utc.toUTC ().toString (Qt::ISODate));
             m_settings->sync ();
           });

  connect (m_updateChecker.data (), &UpdateChecker::update_available, this,
           [this] (UpdateChecker::ReleaseInfo const& release, bool manual) {
             reconcileUpdateResult (release.version_string);
             if (manual)
               {
                 clearUpdateCheckStatusMessage ();
                 showUpdateDetailsDialog (release);
                 return;
               }
             if (!shouldNotifyBackgroundUpdate (release))
               {
                 return;
               }
             m_notifiedUpdateRelease = release;
             showPendingUpdateBannerIfIdle ();
           });

  connect (m_updateChecker.data (), &UpdateChecker::no_update_available, this,
           [this] (bool manual, QString const& message) {
             reconcileUpdateResult ({});
             if (!manual) return;
             clearUpdateCheckStatusMessage ();
             MessageBox::information_message (this, message);
           });

  connect (m_updateChecker.data (), &UpdateChecker::check_failed, this,
           [this] (QString const& reason, bool manual) {
             if (!manual) return;
             clearUpdateCheckStatusMessage ();
             MessageBox::warning_message (this, tr ("Update Check Failed"), reason);
           });

  m_updatePollTimer.setInterval (UpdateChecker::poll_timer_interval_ms);
  connect (&m_updatePollTimer, &QTimer::timeout, this, &MainWindow::maybeRunScheduledUpdateCheck);

  if (!m_automated_test && !m_updateChecker->current_version ().is_devel ())
    {
      m_updatePollTimer.start ();
      QTimer::singleShot (5000, this, &MainWindow::maybeRunScheduledUpdateCheck);
    }
}

void MainWindow::maybeRunScheduledUpdateCheck ()
{
  if (!m_updateAutoCheckEnabled
      || !m_updatePollTimer.isActive ()
      || !m_updateChecker
      || m_updateChecker->current_version ().is_devel ()
      || m_updateChecker->is_checking ())
    {
      return;
    }
  auto const now_utc = QDateTime::currentDateTimeUtc ();
  auto const key = lastUpdateCheckKey (m_updateChannel);
  auto const last_str = m_multi_settings->common_value (key).toString ();
  auto const last_utc = QDateTime::fromString (last_str, Qt::ISODate);
  if (!UpdateChecker::is_check_due (last_utc, now_utc))
    {
      return;
    }
  // Record the automatic check attempt at dispatch time so offline or
  // rate-limited environments still honor the 24-hour cap across restarts.
  m_multi_settings->set_common_value (
    key, now_utc.toString (Qt::ISODate));
  m_settings->sync ();
  m_updateChecker->check_for_updates (m_updateChannel, false);
}

bool MainWindow::shouldNotifyBackgroundUpdate (UpdateChecker::ReleaseInfo const& release) const
{
  if (!m_updateAutoCheckEnabled) return false;
  if (m_updateChecker && m_updateChecker->current_version ().is_devel ()) return false;
  if (m_updateChannel == UpdateChecker::Channel::Stable && release.prerelease) return false;
  if (!m_sessionDismissedUpdateVersion.isEmpty ()
      && m_sessionDismissedUpdateVersion == release.version_string)
    {
      return false;
    }
  auto const skipped = m_multi_settings->common_value ("UpdateCheckSkippedVersion").toString ();
  if (!skipped.isEmpty () && skipped == release.version_string)
    {
      return false;
    }
  return true;
}

void MainWindow::clearUpdateCheckStatusMessage ()
{
  if (!m_updateCheckStatusMessage.isEmpty ()
      && statusBar ()->currentMessage () == m_updateCheckStatusMessage)
    {
      statusBar ()->clearMessage ();
    }
  m_updateCheckStatusMessage.clear ();
}

void MainWindow::showPendingUpdateBannerIfIdle ()
{
  if (!m_notifiedUpdateRelease) return;
  if (!shouldNotifyBackgroundUpdate (*m_notifiedUpdateRelease))
    {
      clearUpdateNotification ();
      return;
    }
  if (m_transmitting)
    {
      QTimer::singleShot (5000, this, &MainWindow::showPendingUpdateBannerIfIdle);
      return;
    }
  m_updateBanner->show_release (*m_notifiedUpdateRelease);
}

void MainWindow::clearUpdateNotification ()
{
  m_notifiedUpdateRelease.reset ();
  m_updateBanner->hide ();
}

void MainWindow::reconcileUpdateResult (QString const& version)
{
  if (m_notifiedUpdateRelease && m_notifiedUpdateRelease->version_string != version)
    clearUpdateNotification ();
  if (m_updateDialog && m_updateDialog->version_string () != version)
    m_updateDialog->close ();
}

void MainWindow::showUpdateDetailsDialog (UpdateChecker::ReleaseInfo const& release)
{
  if (m_updateDialog) m_updateDialog->close ();
  auto const current = m_updateChecker
    ? m_updateChecker->current_version ().normalized_string ()
    : UpdateChecker::SemanticVersion::current_build_version ().normalized_string ();
  auto * dialog = new UpdateDialog {release, current, m_updateAutoCheckEnabled, this};
  m_updateDialog = dialog;
  connect (dialog, &UpdateDialog::skip_version_requested, this, &MainWindow::skipUpdateVersion);
  connect (dialog, &UpdateDialog::remind_later_requested, this, &MainWindow::dismissUpdateForSession);
  connect (dialog, &UpdateDialog::auto_check_toggled, this, [this] (bool enabled) {
    applyUpdatePreferences (enabled, UpdateChecker::channel_to_key (m_updateChannel));
    m_config.set_update_check_preferences (
      m_updateAutoCheckEnabled, UpdateChecker::channel_to_key (m_updateChannel));
  });
  dialog->show ();
}

void MainWindow::applyUpdatePreferences (bool enabled, QString const& channel_key)
{
  auto const new_channel = UpdateChecker::channel_from_key (
    channel_key, UpdateChecker::default_channel_for_current_build ());
  bool const channel_changed = new_channel != m_updateChannel;
  bool const reenabled = enabled && !m_updateAutoCheckEnabled;

  m_updateAutoCheckEnabled = enabled;
  m_updateChannel = new_channel;

  m_multi_settings->set_common_value ("UpdateCheckEnabled", m_updateAutoCheckEnabled);
  m_multi_settings->set_common_value ("UpdateCheckChannel",
                                      UpdateChecker::channel_to_key (m_updateChannel));
  if (channel_changed)
    {
      m_updateChecker->abort ();
      clearUpdateCheckStatusMessage ();
      if (m_updateDialog) m_updateDialog->close ();
      if (m_updateChannel == UpdateChecker::Channel::Stable
          && m_notifiedUpdateRelease && m_notifiedUpdateRelease->prerelease)
        clearUpdateNotification ();
    }
  if (!m_updateAutoCheckEnabled)
    {
      clearUpdateNotification ();
    }
  m_settings->sync ();
  if (enabled && (channel_changed || reenabled)) maybeRunScheduledUpdateCheck ();
}

void MainWindow::dismissUpdateForSession (QString const& version_string)
{
  m_sessionDismissedUpdateVersion = version_string;
  if (m_notifiedUpdateRelease && m_notifiedUpdateRelease->version_string == version_string)
    clearUpdateNotification ();
}

void MainWindow::skipUpdateVersion (QString const& version_string)
{
  if (m_notifiedUpdateRelease && m_notifiedUpdateRelease->version_string == version_string)
    clearUpdateNotification ();
  m_multi_settings->set_common_value ("UpdateCheckSkippedVersion", version_string);
  m_settings->sync ();
}
#endif


void MainWindow::on_sbTxPercent_valueChanged (int n)
{
  Theme::setState (ui->sbTxPercent, n ? State::Normal : State::Warning);
}

void MainWindow::auto_tx_mode (bool state)
{
  if (!state) endQsoRepeat (QsoRepeatEnd::AutoDisabled);
  setAutoTxEnabled (state, TxControlOrigin::Automatic);
}

void MainWindow::keyPressEvent (QKeyEvent * e)
{
  if(SpecOp::FOX == m_specOp) {
    switch (e->key()) {
      case Qt::Key_Return:
      case Qt::Key_Enter:
        doubleClickOnCall2(bandActivityDisplay ()->document()->firstBlock().text(), QString {},
                           Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier,
                           QString {});
        return;
      case Qt::Key_Backspace:
        qDebug() << "Key Backspace";
        return;
      case Qt::Key_X:
        if(e->modifiers() & Qt::AltModifier) {
            foxTest();
            return;
          }
    }
    QMainWindow::keyPressEvent (e);
  }
  if (liveEntryMode ()) {
    bool handled = jtty_key_struck(e, this);
    if(handled) return;
  }
  int n;
  bool bAltF1F6=m_config.alternate_bindings();
  switch(e->key())
    {
    case Qt::Key_A:
      if(m_mode=="Q65" && e->modifiers() & Qt::AltModifier) {
        m_EMECall.clear();
        qmapcom.ndecodes=0;
        displayQ65ActiveStations();
      }
    return;
  case Qt::Key_B:
    if(m_mode=="FT4" && e->modifiers() & Qt::AltModifier) {
      setBestSPArmed (!m_bestSP.armed ());
    }
  return;
    case Qt::Key_C:
    if(e->modifiers() & Qt::AltModifier) {
        cycleRespondMode();
      }
    return;
    case Qt::Key_D:
      if(m_mode != "WSPR" && e->modifiers() & Qt::ShiftModifier) {
        if(!decoderBusy ()) {
          dec_data.params.newdat=0;
          dec_data.params.nagain=0;
          decode();
          return;
        }
      }
      break;
    case Qt::Key_F1:
      if(bAltF1F6) {
        setAutoTxEnabled (true, TxControlOrigin::Local);
        on_txb6_clicked();
        return;
      } else {
        ui->actionOnline_User_Guide->trigger ();  // does nothing while the action is disabled
        return;
      }
    case Qt::Key_F2:
      if(bAltF1F6) {
        setAutoTxEnabled (true, TxControlOrigin::Local);
        on_txb2_clicked();
        return;
      } else {
        on_actionSettings_triggered();
        return;
      }
    case Qt::Key_F3:
      if(bAltF1F6) {
        setAutoTxEnabled (true, TxControlOrigin::Local);
        on_txb3_clicked();
        return;
      } else {
        on_actionKeyboard_shortcuts_triggered();
        return;
      }
    case Qt::Key_F4:
      if(bAltF1F6) {
        setAutoTxEnabled (true, TxControlOrigin::Local);
        on_txb4_clicked();
        return;
      } else {
        clearDX ();
        ui->dxCallEntry->setFocus();
        return;
      }
    case Qt::Key_F5:
      if(bAltF1F6) {
        setAutoTxEnabled (true, TxControlOrigin::Local);
        on_txb5_clicked();
        return;
      } else {
        on_actionSpecial_mouse_commands_triggered();
        return;
      }
    case Qt::Key_F6:
      if(bAltF1F6) {
        cycleRespondMode();
      } else {
        if(e->modifiers() & Qt::ShiftModifier) {
          on_actionDecode_remaining_files_in_directory_triggered();
        } else {
          on_actionOpen_next_in_directory_triggered();
        }
      }
      return;
    case Qt::Key_F11:
      if((e->modifiers() & Qt::ControlModifier) and (e->modifiers() & Qt::ShiftModifier)) {
        stepDial (-1000, FrequencyChangeIntent::BandSelection);
      } else {
        n=11;
        if(e->modifiers() & Qt::ControlModifier) n+=100;
        if(e->modifiers() & Qt::ShiftModifier) {
          int offset=60;
          if(m_mode=="FT4") offset=90;
          ui->TxFreqSpinBox->setValue(ui->TxFreqSpinBox->value()-offset);
        } else{
          bumpFqso(n);
        }
      }
      return;
    case Qt::Key_F12:
      if((e->modifiers() & Qt::ControlModifier) and (e->modifiers() & Qt::ShiftModifier)) {
        stepDial (1000, FrequencyChangeIntent::BandSelection);
      } else {
        n=12;
        if(e->modifiers() & Qt::ControlModifier) n+=100;
        if(e->modifiers() & Qt::ShiftModifier) {
          int offset=60;
          if(m_mode=="FT4") offset=90;
          ui->TxFreqSpinBox->setValue(ui->TxFreqSpinBox->value()+offset);
        } else {
          bumpFqso(n);
        }
      }
      return;
    case Qt::Key_Escape:
      m_nextCall="";
      on_stopTxButton_clicked();
      abortQSO();
      return;
    case Qt::Key_E:
      if((e->modifiers() & Qt::ShiftModifier) and m_specOp!=SpecOp::FOX and m_specOp!=SpecOp::HOUND) {
          ui->txFirstCheckBox->setChecked(false);
          return;
      }
      else if((e->modifiers() & Qt::ControlModifier) and m_specOp!=SpecOp::FOX and m_specOp!=SpecOp::HOUND) {
          ui->txFirstCheckBox->setChecked(true);
          return;
      }
      break;
    case Qt::Key_F:
      if(e->modifiers() & Qt::ControlModifier) {
        if(ui->tabWidget->currentIndex()==standard_messages_tab_index) {
          ui->tx5->clearEditText();
          ui->tx5->setFocus();
        }
        return;
      }
      break;
    case Qt::Key_G:
      if(e->modifiers() & Qt::AltModifier) {
        genStdMsgsForSelection (m_rpt, true);
        return;
      }
      break;
    case Qt::Key_H:
      if(e->modifiers() & Qt::AltModifier) {
        on_stopTxButton_clicked();
        return;
      }
      break;
    case Qt::Key_I:
      if(e->modifiers() & Qt::ControlModifier) {
        hideStation (m_hisCall, false);
        return;
      }
      break;
    case Qt::Key_L:
      if(e->modifiers() & Qt::ControlModifier) {
        lookup();
        genStdMsgsForSelection(m_rpt);
        return;
      }
      break;
    case Qt::Key_O:
      if(e->modifiers() & Qt::ControlModifier) {
          on_actionOpen_triggered();
          return;
      }
      else if(e->modifiers() & Qt::AltModifier) {
        bool ok;
        auto call = QInputDialog::getText (this, tr ("Change Operator"), tr ("New operator:"),
                                           QLineEdit::Normal, m_config.opCall (), &ok);
        if (ok) {
          m_config.opCall (call);
        }
        return;
      }
      break;
  case Qt::Key_R:
    if(m_mode=="Q65" and e->modifiers() & Qt::ShiftModifier and
       e->modifiers() & Qt::ControlModifier) {
      if(m_specOp==SpecOp::Q65_PILEUP) {
        refreshPileupList();
      } else {
        displayQ65ActiveStations();
      }
      return;
    }
    if(e->modifiers() & Qt::AltModifier) {
      set_rr73_tx4 (true);
      return;
    }
    if(e->modifiers() & Qt::ControlModifier) {
      set_rr73_tx4 (false);
      return;
    }
    break;
  case Qt::Key_X:

    if(e->modifiers() & Qt::AltModifier) {
      //foxTest();
      return;
    }
    break;
  case Qt::Key_Z:
    if(e->modifiers() & Qt::AltModifier) {
      clearHungDecoderStatus("Alt+Z");
      return;
    }
    break;
  }

  QMainWindow::keyPressEvent (e);
}


void MainWindow::handleVerifyMsg(int status, QDateTime ts, QString callsign, QString code, unsigned int hz, QString const &response)
{
  (void)status;
  if (response.length() > 0) {
    QString msg = FoxVerifier::formatDecodeMessage(ts, callsign, hz, response, code);
      if (msg.length() > 0) {
        // Hound label
        if (isHoundOperation () && msg.contains(" verified")) {
          m_houndVerified = true;
          updateHoundVerificationStyle ();
        }
        bandActivityDisplay ()->displayDecodedText(DecodedText{msg}, m_config.my_callsign(), m_mode, m_config.DXCC(),
                                                   m_logBook, nominalRxBand (), m_config.ppfx(), false, false, 0.0, false, -99, "", true);
        write_all("Ck",msg);
      }
    }
  LOG_INFO(QString("FoxVerifier response for [%1]: - [%2]").arg(callsign).arg(response).toStdString());
}

void MainWindow::bumpFqso(int n)                                 //bumpFqso()
{
  int i;
  bool ctrl = (n>=100);
  n=n%100;
  i=ui->RxFreqSpinBox->value();
  bool bTrackTx=ui->TxFreqSpinBox->value() == i;
  if(n==11) i--;
  if(n==12) i++;
  if (ui->RxFreqSpinBox->isEnabled ()) {
    ui->RxFreqSpinBox->setValue (i);
  }
  if(ctrl and m_mode=="WSPR") {
    ui->WSPRfreqSpinBox->setValue(i);
  } else {
    if(ctrl and bTrackTx) {
      ui->TxFreqSpinBox->setValue (i);
    }
  }
}

void MainWindow::displayDialFrequency ()
{
  auto const dial_frequency = displayedDialFrequency ();
  updateBandEditor ();

  // search working frequencies for one we are within 10kHz of (1 Mhz
  // of on VHF and up)
  bool valid {false};
  quint64 min_offset {99999999};
  for (auto const& item : *m_config.frequencies ())
    {
      // we need to do specific checks for above and below here to
      // ensure that we can use unsigned Radio::Frequency since we
      // potentially use the full 64-bit unsigned range.
      auto const& working_frequency = item.frequency_;
      auto const& offset = dial_frequency > working_frequency ?
        dial_frequency - working_frequency :
        working_frequency - dial_frequency;
      if (offset < min_offset) {
        min_offset = offset;
      }
    }
  if (min_offset < 10000u || (m_config.enable_VHF_features() && min_offset < 1000000u)) {
    valid = true;
  }

  Theme::setState (ui->labDialFreq, valid ? State::Readout : State::OutOfBand);
  ui->labDialFreq->setText (Radio::pretty_frequency_MHz_string (dial_frequency));
  updateCentralMinimumWidth ();
}

void MainWindow::cancelWaitRetry(bool reply)
{
  if (reply) {
    stopWRTimer.stop();
    m_waitReplyAttempt.reset();
  } else {
    stopWCTimer.stop();
    m_waitCallAttempt.reset();
    m_waitCallTimeoutOwner = WaitCallTimeoutOwner::None;
    no_wait_and_call = false;
  }
}

void MainWindow::invalidateWaitRetries()
{
  cancelWaitRetry(true);
  cancelWaitRetry(false);
}

bool MainWindow::isWaitStation (QString const& call) const
{
  // DX Call can gain a prefix or suffix during a QSO, so a timer started for the base call stays.
  return call == m_hisCall
    || DecodedMessageReaction::isSelectedStation (call, m_hisCall, m_mode, m_specOp);
}

void MainWindow::startWaitRetry(bool reply, int milliseconds, QDateTime const& receivedPeriod,
                                bool acknowledge, WaitCallTimeoutOwner owner)
{
  cancelWaitRetry(reply);
  WaitRetryContext context {m_hisCall, m_mode, nominalRxBand (),
                            m_TRperiod, receivedPeriod, ++m_waitRetryGeneration, acknowledge};
  auto& timer = reply ? stopWRTimer : stopWCTimer;
  timer.disconnect(this);
  connect(&timer, &QTimer::timeout, this, [this, reply, generation = context.generation] {
    dispatchWaitRetryTimeout(reply, generation);
  });
  if (reply) {
    m_waitReplyAttempt = context;
    stopWRTimer.start(milliseconds);
  } else {
    m_waitCallAttempt = context;
    m_waitCallTimeoutOwner = owner;
    no_wait_and_call = owner == WaitCallTimeoutOwner::WaitAndCall;
    stopWCTimer.start(milliseconds);
  }
}

void MainWindow::dispatchWaitRetryTimeout(bool reply, quint64 generation)
{
  auto const& attempt = reply ? m_waitReplyAttempt : m_waitCallAttempt;
  if (!attempt || attempt->generation != generation) return;
  if (reply) stopWRTimeout();
  else stopWCTimeout();
}

void MainWindow::acknowledgeWaitReply(DecodedText const& message, QDateTime const& receivedPeriod,
                                      bool sequencedReply)
{
  auto const& fields = message.fields();
  if (m_mode == "FT8" && m_specOp == SpecOp::HOUND
      && message.timeInSeconds() % 30 != 0) return;
  if (m_mode == "MSK144" && ui->actionFull_Duplex_Mode->isChecked() && m_txing) return;
  if (message.isTX() || m_tune) return;
  bool const directed = message.isStandardMessage() && fields.sender != "..." && fields.destination != "..."
    && DecodedMessageReaction::isSelectedStation(fields.sender, m_hisCall, m_mode, m_specOp,
                                                 !fields.acknowledgedRecipient.isEmpty())
    && DecodedMessageReaction::isSelectedStation(fields.destination, m_config.my_callsign (), m_mode, m_specOp);
  if (!directed && !sequencedReply) return;
  if (directed && m_mode == "MSK144" && ui->DX_Call_Button->isChecked()) {
    disarmWaitAndCall ();
  }
  auto acknowledge = [&] (bool reply, std::optional<WaitRetryContext> const& attempt) {
    if (!attempt || !attempt->acknowledgeReply || !receivedPeriod.isValid()
        || receivedPeriod < attempt->receivedPeriod
        || ((reply || m_mode != "MSK144") && receivedPeriod == attempt->receivedPeriod)) return;
    if (!isWaitStation (attempt->call) || attempt->mode != m_mode
        || attempt->band != nominalRxBand () || attempt->period != m_TRperiod) return;
    bool const waitCall = !reply && m_waitCallTimeoutOwner == WaitCallTimeoutOwner::WaitAndCall;
    if (waitCall) disarmWaitAndCall ();
    else cancelWaitRetry (reply);
  };
  if (directed) acknowledge(true, m_waitReplyAttempt);
  if (directed || m_waitCallTimeoutOwner == WaitCallTimeoutOwner::WaitAndCall)
    acknowledge(false, m_waitCallAttempt);
}

void MainWindow::stopWRTimeout()
{
  auto const attempt = m_waitReplyAttempt;
  cancelWaitRetry(true);
  if (!attempt || !isWaitStation (attempt->call) || attempt->mode != m_mode
      || attempt->band != nominalRxBand () || attempt->period != m_TRperiod) return;
  auto_tx_mode(false);
}

void MainWindow::stopWCTimeout()
{
  auto const attempt = m_waitCallAttempt;
  auto const owner = m_waitCallTimeoutOwner;
  cancelWaitRetry(false);
  if (!attempt || !isWaitStation (attempt->call) || attempt->mode != m_mode
      || attempt->band != nominalRxBand () || attempt->period != m_TRperiod) return;
  if (owner == WaitCallTimeoutOwner::None) return;
  if (owner == WaitCallTimeoutOwner::WaitAndCall && ui->DX_Call_Button->isChecked())
    ui->DX_Call_Button->click();
  auto_tx_mode(false);
}

void MainWindow::statusChanged()
{
  if (m_modeSetupActive) return;
  auto const prior_spec_op = m_specOp;
  m_specOp=m_config.special_op_id();  // update m_specOp
  if (m_specOp != prior_spec_op) {
    m_q65PileupCopiedLastRxCall.clear();
    m_q65PileupCopiedCallers.clear();
  }
  if (m_specOp==SpecOp::Q65_PILEUP && m_mode != "Q65") on_actionQ65_triggered();
  if (m_specOp != prior_spec_op) updateFilterStatusButton ();
  MainWindowHelp::updateModeHelp (*ui, m_mode, m_specOp, m_config.superFox ());
  QTimer::singleShot (50, this, &MainWindow::refreshWaitFeatureControls);
  statusUpdate ();
  QFile f {m_config.temp_dir ().absoluteFilePath ("wsjtx_status.txt")};
  if(f.open(QFile::WriteOnly | QIODevice::Text)) {
    QTextStream out(&f);
    QString tmpGrid = m_hisGrid;
    if (!tmpGrid.size ()) tmpGrid="n/a"; // Not Available
    out << qSetRealNumberPrecision (12) << (m_operatingFrequency.rx () / 1.e6)
        << ";" << m_mode << ";" << m_hisCall << ";"
        << ui->rptSpinBox->value() << ";" << m_mode << ";" << tmpGrid
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        << Qt::endl
#else
        << endl
#endif
      ;
    f.close();
  } else {
    if (m_splash && m_splash->isVisible ()) m_splash->hide ();
    MessageBox::warning_message (this, tr ("Status File Error")
                                 , tr ("Cannot open \"%1\" for writing: %2")
                                 .arg (f.fileName ()).arg (f.errorString ()));
  }
  on_dxGridEntry_textChanged(m_hisGrid);
  if (m_specOp!=SpecOp::HOUND) {
    setTxButtonsEnabled(true);
    ui->houndButton->setChecked(false);
  }
  if (m_specOp==SpecOp::FOX) {
    if (m_config.superFox()) ui->comboBoxCQ->setCurrentIndex(0);    // No directional calls supported yet for SuperFox mode
  }
  ui->actionInclude_averaging->setVisible (supportsAveraging ());
  ui->actionAuto_Clear_Avg->setVisible (supportsAveraging ());
  ui->actionDisable_clicks_on_waterfall->setVisible (m_config.enable_VHF_features () && m_mode == "Q65");
  if (m_mode=="JT4" or m_mode=="Q65" or m_mode=="JT65") {
    if (averagingEnabled ()) {
      setDecodeTitles(tr ("Single-Period Decodes"), tr ("Average Decodes"));
    } else {
      if (m_config.enable_VHF_features()) {
        setDecodeTitles(tr ("Band Activity"), tr ("Decodes containing My Call"));
      } else {
        setDecodeTitles(tr ("Band Activity"), tr ("Rx Frequency"));
      }
    }
  }
  if (m_mode=="Q65" && m_config.enable_VHF_features()) {
    ui->pb15A->setVisible(true);
    ui->pb15C->setVisible(true);
    ui->pb30B->setVisible(true);
    ui->pb60C->setVisible(true);
    ui->pb60D->setVisible(true);
    ui->pb60E->setVisible(true);
  } else {
    ui->pb15C->setVisible(false);
    ui->pb15A->setVisible(false);
    ui->pb30B->setVisible(false);
    ui->pb60C->setVisible(false);
    ui->pb60D->setVisible(false);
    ui->pb60E->setVisible(false);
  }
  if (SpecOp::FOX==m_specOp) {
    ui->pbFreeText->setVisible(true);
    ui->cbSendMsg->setVisible(true);
    if (ui->txb6->isEnabled ()) selectTx6Message ();
    if (m_config.superFox()) {
      ui->sbNslots->setVisible(true);
      m_operatingFrequency.requestTxPlan ({m_operatingFrequency.tx (), 0}, {}, false, false);
      if(ui->cbSendMsg->isChecked()) {
        ui->sbNslots->setValue(2);
        m_Nslots=2;
      } else {
        ui->sbNslots->setValue(5);
        m_Nslots=5;
      }
    } else {
      ui->sbNslots->setVisible(true);
      ui->sbNslots->setValue(m_Nslots0);
    }
  } else {
    ui->sbNslots->setVisible(true);
    ui->pbFreeText->setVisible(false);
    ui->cbSendMsg->setVisible(false);
    ui->sbNslots->setValue(m_Nslots0);
  }
  if (SpecOp::HOUND==m_specOp) ui->cbRxAll->setVisible(!m_config.superFox());
  if ((SpecOp::HOUND!=m_specOp && SpecOp::FOX!=m_specOp) or !m_config.superFox()) {
    m_wideGraph->setSuperFox(false);
    m_wideGraph->setSuperHound(false);
  }
  if (ui->tx1->text()=="" && !(m_mode=="FT8" && (SpecOp::HOUND==m_specOp or SpecOp::FOX==m_specOp))
      && !m_bDoubleClicked && ui->txb6->isEnabled ()) selectTx6Message ();
  if (ui->actionBand_Buttons->isChecked()) {
    ui->actionVHF_UHF_Buttons->setVisible(true);
  } else {
    ui->actionVHF_UHF_Buttons->setVisible(false);
  }
  check_button_color();
}

bool MainWindow::eventFilter (QObject * object, QEvent * event)
{
  if (!m_event_filter_ready)
    {
      return QObject::eventFilter (object, event);
    }

  if ((object == ui->QSO_controls_widget
       || (m_modeCheckboxRow && object == m_modeCheckboxRow->parentWidget ()))
      && (event->type () == QEvent::Resize || event->type () == QEvent::LayoutRequest))
    QTimer::singleShot (0, this, &MainWindow::updateModeControlsLayout);

  switch (event->type())
    {
    case QEvent::FocusIn:
      {
        auto const focus_reason = static_cast<QFocusEvent *> (event)->reason ();
        if (focus_reason == Qt::MouseFocusReason)
          {
            m_keyboard_focus_active = false;
          }
        else if (focus_reason == Qt::TabFocusReason
                 || focus_reason == Qt::BacktabFocusReason
                 || focus_reason == Qt::ShortcutFocusReason)
          {
            m_keyboard_focus_active = true;
          }

        auto *widget = qobject_cast<QWidget *> (object);
        auto const indicator_widgets = focusIndicatorWidgets ();
        auto const is_focus_indicator_target = std::find (indicator_widgets.cbegin (), indicator_widgets.cend (), widget)
          != indicator_widgets.cend ();
        if (is_focus_indicator_target)
          {
            if (m_keyboard_focus_active)
              {
                showMainWindowFocusIndicator (widget);
              }
            else
              {
                hideMainWindowFocusIndicators ();
              }
          }
        break;
      }

    case QEvent::FocusOut:
      if (object == ui->tabWidget->tabBar ())
        {
          m_message_selector_focus_frame->hide ();
        }
      if (m_main_window_focus_frame->widget () == object)
        {
          m_main_window_focus_frame->hide ();
          m_main_window_focus_frame->setWidget (nullptr);
        }
      break;

    case QEvent::KeyPress:
      {
        m_keyboard_focus_active = true;
        auto *widget = qobject_cast<QWidget *> (object);
        auto const indicator_widgets = focusIndicatorWidgets ();
        if (std::find (indicator_widgets.cbegin (), indicator_widgets.cend (), widget)
            != indicator_widgets.cend ())
          {
            showMainWindowFocusIndicator (widget);
          }

        auto const key_event = static_cast<QKeyEvent *> (event);
        if (jtty_key_struck (key_event, object)) return true;
        if (object == ui->Tx_Message && !key_event->isAutoRepeat ()
            && key_event->key () == Qt::Key_K
            && key_event->modifiers () == (Qt::ControlModifier | Qt::ShiftModifier))
          {
            clearJttyLiveEntry ();
            return true;
          }
        if (object == ui->Tx_Message && !key_event->isAutoRepeat ()
            && key_event->key () == Qt::Key_K
            && key_event->modifiers () == Qt::ControlModifier)
          {
            commitJttyLiveEntry ();
            return true;
          }
        // Alt+J: start/continue the live session (pairs with Alt+K to end it, Alt+H/Esc to stop immediately).
        if (object == ui->Tx_Message && !key_event->isAutoRepeat ()
            && key_event->key () == Qt::Key_J
            && key_event->modifiers () == Qt::AltModifier)
          {
            startJttyLiveStream ();
            return true;
          }
        if (object == ui->Tx_Message && !key_event->isAutoRepeat ()
            && key_event->key () == Qt::Key_K
            && key_event->modifiers () == Qt::AltModifier)
          {
            insertJttyChatSignoff ();
            return true;
          }
        if (object == ui->Tx_Message && !key_event->isAutoRepeat ()
            && key_event->key () == Qt::Key_H
            && key_event->modifiers () == Qt::ControlModifier)
          {
            insertJttyChatOpener ();
            return true;
          }
        // An undo reaching into locked text can't be fixed by guardJttyLiveEntryLock's own undo() (wrong direction), so block the shortcuts outright while anything is locked.
        if (object == ui->Tx_Message && !key_event->isAutoRepeat ()
            && m_jttyLiveEntryCommitted > 0
            && (key_event->matches (QKeySequence::Undo)
                || key_event->matches (QKeySequence::Redo)))
          {
            return true;
          }
        auto const handled = switchMainWindowTab (key_event) || switchTxNextMessage (key_event);
        tx_watchdog (false);
        if (handled) return true;
        break;
      }

    case QEvent::EnabledChange:
      {
        auto const buttons = txNextButtons ();
        if (std::find (buttons.cbegin (), buttons.cend (), qobject_cast<QRadioButton *> (object))
            != buttons.cend ())
          {
            QTimer::singleShot (0, this, &MainWindow::updateTxNextFocusPolicies);
          }
        break;
      }

    case QEvent::Leave:
      if (object == ui->labDialFreq) m_dialWheelDelta = 0;
      break;

    case QEvent::Wheel:
      if (object == ui->labDialFreq)
        {
          handleDialFreqWheelEvent (static_cast<QWheelEvent *> (event));
          event->accept ();
          return true;
        }
      break;

    case QEvent::MouseButtonDblClick:
      if (object == ui->labDialFreq)
        {
          m_keyboard_focus_active = false;
          hideMainWindowFocusIndicators ();
          tx_watchdog (false);
          if (handleDialFreqMousePressEvent (static_cast<QMouseEvent *> (event)))
            {
              event->accept ();
              return true;
            }
        }
      break;

    case QEvent::MouseButtonPress:
      m_keyboard_focus_active = false;
      hideMainWindowFocusIndicators ();
      // reset the Tx watchdog
      tx_watchdog (false);
      if (object == ui->labDialFreq
          && handleDialFreqMousePressEvent (static_cast<QMouseEvent *> (event)))
        {
          event->accept ();
          return true;
        }
      if (object == ui->txFirstCheckBox
          && static_cast<QMouseEvent *> (event)->button () == Qt::RightButton)
        {
          if (m_tx_first_mode_enabled)
            {
              // Disabling a focused widget advances focus to the next widget.
              ui->txFirstCheckBox->clearFocus ();
              m_tx_first_user_enabled = !m_tx_first_user_enabled;
              updateTxFirstEnabledState ();
            }
          return true;
        }
      break;

    case QEvent::ChildAdded:
      // ensure our child widgets get added to our event filter
      add_child_to_event_filter (static_cast<QChildEvent *> (event)->child ());
      break;

    case QEvent::ChildRemoved:
      // ensure our child widgets get d=removed from our event filter
      remove_child_from_event_filter (static_cast<QChildEvent *> (event)->child ());
      break;

    default: break;
    }
  return QObject::eventFilter(object, event);
}

void MainWindow::createStatusBar()                           //createStatusBar
{
  tx_status_label.setAlignment (Qt::AlignHCenter);
  tx_status_label.setMinimumSize (QSize  {100, 18});
  Theme::setState (&tx_status_label, State::Active);
  tx_status_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar()->addWidget (&tx_status_label);
  connect (&m_config, &Configuration::tx_inhibit_status_changed,
           this, &MainWindow::handleTxInhibitStatus);

  m_filterStatusButton = new QToolButton {this};
  m_filterStatusButton->setObjectName (QStringLiteral ("filterStatusButton"));
  m_filterStatusButton->setAccessibleName (tr ("Filter status"));
  m_filterStatusButton->setToolTip (tr ("Show active filters and recently hidden decodes"));
  m_filterStatusButton->setFocusPolicy (Qt::TabFocus);
  m_filterStatusButton->setAutoRaise (false);
  m_filterStatusButton->setMinimumHeight (18);
  m_filterStatusButton->hide ();
  statusBar ()->addWidget (m_filterStatusButton);
  connect (m_filterStatusButton, &QToolButton::clicked, this, &MainWindow::showFilterStatusPopup);

  config_label.setAlignment (Qt::AlignHCenter);
  config_label.setMinimumSize (QSize {80, 18});
  config_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar()->addWidget (&config_label);
  config_label.hide ();         // only shown for non-default configuration

  mode_label.setAlignment (Qt::AlignHCenter);
  mode_label.setMinimumSize (QSize {80, 18});
  mode_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar()->addWidget (&mode_label);

  ndecodes_label.setAlignment (Qt::AlignHCenter);
  ndecodes_label.setMinimumSize (QSize {30, 18});
  ndecodes_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar()->addWidget (&ndecodes_label);

  last_tx_label.setAlignment (Qt::AlignHCenter);
  last_tx_label.setMinimumSize (QSize {150, 18});
  last_tx_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar()->addWidget (&last_tx_label);

  band_hopping_label.setAlignment (Qt::AlignHCenter);
  band_hopping_label.setMinimumSize (QSize {80, 18});
  band_hopping_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar ()->addWidget (&band_hopping_label);
  band_hopping_label.setVisible (m_mode == "WSPR");

  swr_label.setAlignment (Qt::AlignHCenter);
  swr_label.setMinimumSize (QSize {80, 18});
  swr_label.setFrameStyle (QFrame::Panel | QFrame::Sunken);
  statusBar ()->addPermanentWidget (&swr_label);
  swr_label.setVisible (m_config.PWR_and_SWR () && m_mode != "Echo");

  m_dopplerStatus = new QToolButton {statusBar ()};
  m_dopplerStatus->setObjectName ("dopplerStatus");
  m_dopplerStatus->setPopupMode (QToolButton::InstantPopup);
  m_dopplerStatus->setFocusPolicy (Qt::StrongFocus);
  auto * menu = new QMenu {m_dopplerStatus};
  menu->addAction (ui->actionAstronomical_data);
  m_stopDopplerTracking = menu->addAction (tr ("Stop Doppler tracking"));
  m_stopDopplerTracking->setObjectName ("stopDopplerTracking");
  connect (m_stopDopplerTracking, &QAction::triggered, this, [this] {
    m_astroController.set_tracking_selected (false);
  });
  m_dopplerStatus->setMenu (menu);
  statusBar ()->addPermanentWidget (m_dopplerStatus);
  connect (&m_astroController, &AstroController::tracking_update, this, &MainWindow::updateDopplerStatus);
  updateDopplerStatus ();

  auto * paused = new QToolButton {statusBar ()};
  paused->setAutoRaise (true);
  paused->setIcon (style ()->standardIcon (QStyle::SP_MediaVolumeMuted));
  paused->setAccessibleName (tr ("Audio alerts paused. Open alert output settings."));
  auto update_alert_indicator = [paused] (QString const& issue) {
    paused->setToolTip (issue + " " + tr ("Click to choose an alert output."));
    paused->setAccessibleDescription (issue);
    paused->setVisible (!issue.isEmpty ());
  };
  statusBar ()->addPermanentWidget (paused);
  connect (&m_config, &Configuration::alert_audio_issue_changed, paused, update_alert_indicator);
  update_alert_indicator (m_config.alert_audio_issue ());
  connect (paused, &QToolButton::clicked, this, [this] {
    m_config.select_alert_output ();
    on_actionSettings_triggered ();
  });

  statusBar()->addPermanentWidget(&progressBar);
  progressBar.setMinimumSize (QSize {150, 18});

  statusBar ()->addPermanentWidget (&watchdog_label);
  update_watchdog_label ();

  statusBar ()->setAccessibleName (tr ("Application status"));
  statusBar ()->setAccessibleDescription (tr ("Current WSJT-X status messages and operating indicators."));

  tx_status_label.setAccessibleName (tr ("Transmit status"));
  config_label.setAccessibleName (tr ("Configuration"));
  mode_label.setAccessibleName (tr ("Mode"));
  ndecodes_label.setAccessibleName (tr ("Decode count"));
  last_tx_label.setAccessibleName (tr ("Last transmitted message"));
  band_hopping_label.setAccessibleName (tr ("WSPR band-hopping period"));
  swr_label.setAccessibleName (tr ("SWR status"));
  progressBar.setAccessibleName (tr ("T/R period progress"));
  progressBar.setAccessibleDescription (tr ("Elapsed time in the current transmit or receive period."));
  watchdog_label.setAccessibleName (tr ("Transmit watchdog"));
}

void MainWindow::handleTxInhibitStatus (bool supported, bool inhibited,
                                        QString const& holder, quint32 hold_rx,
                                        quint32 release_rx, quint32 expiries,
                                        quint32 invalid)
{
  m_tx_inhibited = inhibited;

  if (!inhibited)
    {
      tx_status_label.setToolTip ({});
      tx_status_label.setAccessibleDescription ({});
    }
  else
    {
      auto const description = holder.isEmpty ()
        ? tr ("TX is inhibited by an external interlock controller.")
        : tr ("TX is inhibited by %1.").arg (holder);
      tx_status_label.setToolTip (description);
      tx_status_label.setAccessibleDescription (description);
    }

  if (inhibited) startTxAudioAfterPttDelay ();
  if (m_messageClient)
    {
      m_messageClient->inhibit_status (supported, inhibited, holder, hold_rx,
                                       release_rx, expiries, invalid);
    }
}

void MainWindow::startTxAudioAfterPttDelay ()
{
  if (!m_tx_when_ready || !g_iptt || !m_config.radio_mode_ready ()) return;

  auto const delay_ms = txAudioDelayMs ();
  if (m_keyedPreparation)
    qInfo () << "Network TX PTT ready" << m_keyedPreparation << "delay ms" << delay_ms
             << "elapsed ms" << m_networkStartClock.elapsed ();
  ptt1Timer.start (delay_ms);
  m_tx_when_ready = false;
}

void MainWindow::handleRadioModeControl (bool yielded, bool ready)
{
  if (yielded)
    {
      m_jttyLiveEntryArmed = false;
      m_jttyAutoAdvanceIdleTimer.stop ();
      requestTxStop (TxEvidence::TxStopReason::Error);
    }
  else if (ready && (m_auto || m_tune || m_jttyTxLifecycle.active ()))
    {
      setXIT (ui->TxFreqSpinBox->value ());
      if (m_tune && m_tci_audio) m_config.transceiver_tune (true);
      if (!m_keyedPreparation || m_rigState.ptt () || m_tx_inhibited)
        startTxAudioAfterPttDelay ();
    }
  if (ready) startPendingRigTune ();
  updateRadioModeStatus ();
}

void MainWindow::cancelRigTune ()
{
  bool const active = rigTuneTimer.isActive ();
  bool const pending = m_pendingRigTune;
  m_pendingRigTune = false;
  rigTuneTimer.stop ();
  if (active) m_config.transceiver_tune (false);
  if (active || pending)
    {
      ui->tuneButton->setChecked (false);
      ui->tuneButton->setText (tr ("Tune"));
    }
}

void MainWindow::startPendingRigTune ()
{
  if (!m_pendingRigTune || !m_config.radio_mode_ready ()) return;
  int const second = QDateTime::currentDateTimeUtc ().time ().second ();
  bool const fox_receiving = m_specOp == SpecOp::HOUND && m_config.superFox ()
    && (second < 15 || (second >= 30 && second < 45));
  if (m_closing || blocked || m_tx_inhibited || fox_receiving
      || !rigFrequencyChangeDecision (RigFrequencyChangePolicy::ChangeKind::NominalQsy).allowed)
    {
      cancelRigTune ();
      return;
    }
  m_pendingRigTune = false;
  cancelDialSteps ();
  m_config.transceiver_tune (false);
  QScopedValueRollback<bool> blockTuneSlot {blocked, true};
  m_config.transceiver_tune (true);
  ui->tuneButton->setChecked (true);
  ui->tuneButton->setText (tr ("Tuning"));
  rigTuneTimer.start (6000);
}

void MainWindow::noteUnresolvedRefusal (Frequency dial)
{
  auto const refused = m_config.refused_rx_frequency ();
  auto message = tr ("Tx is held: the radio does not accept %1 MHz").arg (Radio::frequency_MHz_string (refused, 6));
  if (refused != dial) message += tr (" (%1 MHz on the dial)").arg (Radio::frequency_MHz_string (dial, 6));
  auto const shown = std::make_pair (m_config.frequency_generation (), dial + m_config.stations ()->offset (dial));
  if (shown == m_refusalShown) return;
  m_refusalShown = shown;
  // What was armed must not start by itself when the radio accepts the frequency later.
  requestTxStop (TxEvidence::TxStopReason::Error);
  updateRadioModeStatus ();
  showStatusWarning (message);
}

void MainWindow::updateRadioModeStatus ()
{
  bool const unavailable = m_config.rig_unavailable ();
  bool const blocked = unavailable || m_config.radio_mode_yielded () || !m_config.radio_mode_ready ();
  bool const visible = blocked && !m_transmitting && !m_tx_watchdog
    && !m_generated_message_error && !m_tx_inhibited && !m_diskData;
  if (visible)
    {
      QString details;
      Theme::setState (&tx_status_label, State::Warning);
      if (unavailable)
        {
          tx_status_label.setText (tr ("Rig unavailable"));
          details = tr ("This version does not support %1. Select a rig in Settings | Radio to enable rig control.")
            .arg (m_config.rig_name ());
        }
      else if (m_config.rig_restore_hold ())
        {
          tx_status_label.setText (tr ("Radio not restored yet; Tx is held"));
          details = tr ("Transmission is held until the radio is connected and the antennas, the dial and the mode have been sent to it.");
        }
      else if (auto const refused = m_config.refused_rx_frequency ())
        {
          tx_status_label.setText (tr ("Radio refused %1 MHz; Tx is held")
                                   .arg (Radio::frequency_MHz_string (refused, 6)));
          details = tr ("The radio is not on the frequency that the dial and the station offset call for. "
                        "Correct the station offset in Settings | Frequencies or choose another band; "
                        "transmission is held until the radio accepts the frequency.");
        }
      else if (m_config.station_offset_hold () && !m_config.radio_mode_yielded ())
        {
          tx_status_label.setText (tr ("Waiting for the new station offset; Tx is held"));
          details = tr ("The radio is not yet on the frequency that the dial and the new station offset call for. "
                        "Monitor, Tune and Enable Tx send it; transmission is held until the radio accepts it.");
        }
      else if (m_config.tx_antenna_hold ())
        {
          auto const hold_kind = static_cast<IqTxAntennaView::Hold> (m_iqTxHold);
          if (hold_kind == IqTxAntennaView::Hold::Unconfirmed)
            {
              tx_status_label.setText (tr ("Choose the Tx antenna (IQ window)"));
              details = tr ("No transmit antenna has been chosen for this band. Choose or confirm one in the Tx box of the "
                            "Radio IQ Spectrum window; transmission is held until then.");
            }
          else if (hold_kind == IqTxAntennaView::Hold::Mismatch)
            {
              tx_status_label.setText (tr ("Tx antenna differs from the one chosen"));
              details = tr ("The radio reports a transmit antenna other than the one chosen for this band. The chosen one is "
                            "sent once more; transmission is held until the radio reports it. If it keeps reporting another, "
                            "choose the antenna in the Tx box again.");
            }
          else
            {
              tx_status_label.setText (tr ("Waiting for the radio's Tx antenna"));
              details = tr ("Waiting for the radio to report its transmit antenna; transmission is held until it shows the "
                            "one chosen for this band.");
            }
        }
      else if (m_config.radio_mode_yielded ())
        {
          tx_status_label.setText (tr ("Radio mode not ready; Enable Tx is off"));
          details = tr ("The radio mode changed or could not be applied. Enable Tx or Tune to resume "
                        "digital operation at the current dial frequency.");
        }
      else
        {
          tx_status_label.setText (tr ("Preparing radio mode"));
          details = tr ("Waiting for the radio to apply the configured digital mode.");
        }
      tx_status_label.setToolTip (details);
      tx_status_label.setAccessibleDescription (details);
    }
  else if (m_radioModeStatusVisible && !m_tx_watchdog && !m_generated_message_error
           && !m_tx_inhibited)
    {
      tx_status_label.setToolTip ({});
      tx_status_label.setAccessibleDescription ({});
      if (!m_transmitting && !m_diskData)
        {
          Theme::setState (&tx_status_label, State::Normal);
          tx_status_label.setText (m_monitoring ? tr ("Receiving") : QString {});
        }
    }
  m_radioModeStatusVisible = visible;
}

void MainWindow::show_generated_message_error ()
{
  m_generated_message_error = true;
  if (!m_tx_watchdog) update_generated_message_error ();
}

void MainWindow::clear_generated_message_error ()
{
  if (!m_generated_message_error) return;

  m_generated_message_error = false;
  tx_status_label.setToolTip (QString {});
  tx_status_label.setAccessibleDescription (QString {});
  if (!m_transmitting && !m_tx_watchdog) {
    Theme::setState (&tx_status_label, State::Normal);
    tx_status_label.setText ("");
  }
}

void MainWindow::update_generated_message_error ()
{
  auto const details = tr ("The selected transmit message cannot be encoded. "
                           "Enable Tx has been turned off. Edit the selected "
                           "message or check station settings before trying again.");
  Theme::setState (&tx_status_label, State::Warning);
  tx_status_label.setText (tr ("Tx message cannot be encoded; Enable Tx is off"));
  tx_status_label.setToolTip (details);
  tx_status_label.setAccessibleDescription (details);
}

void MainWindow::updateDopplerStatus ()
{
  bool const shift_only = m_astroController.DopplerMethod () == 10;
  bool const split = m_config.split_mode ();
  auto const label = shift_only
    ? (split ? tr ("Tx shift") : tr ("Tx shift inactive"))
    : (split ? tr ("Doppler") : tr ("Doppler inactive"));
  auto const tip = !split
    ? tr ("Rig correction requires Split Operation set to Rig or Fake It with a supported rig.")
    : shift_only
      ? tr ("Tx shift is enabled. Show Astronomical Data or stop the shift.")
      : tr ("Doppler tracking is enabled. Show Astronomical Data or stop tracking.");
  m_dopplerStatus->setText (label);
  m_dopplerStatus->setToolTip (tip);
  m_dopplerStatus->setAccessibleDescription (tip);
  m_stopDopplerTracking->setText (shift_only ? tr ("Stop Tx shift") : tr ("Stop Doppler tracking"));
  m_dopplerStatus->setVisible (m_astroController.doppler_tracking ());
}

void MainWindow::setup_status_bar (bool vhf)
{
  auto submode = current_submode ();
  if ((vhf || m_mode == "Q65") && submode != QChar::Null) {
    QString t{m_mode + " " + submode};
    if(m_mode=="Q65") t=m_mode + "-" + QString::number(m_TRperiod) + submode;
    mode_label.setText (t);
  } else {
    mode_label.setText (m_mode);
  } 
  Theme::setMode (&mode_label, m_mode);
  keep_last_tx_label = true;
  last_tx_label.setText (QString {});
  band_hopping_label.setVisible (m_mode == "WSPR");
  updateRigMeters (m_rigState);
}


void MainWindow::paintEvent (QPaintEvent * event)
{
  MultiGeometryWidget::paintEvent (event);
  if (!m_startup_paint_reported)
    {
      m_startup_paint_reported = true;
      PerformanceTrace::finish_run (m_startup_trace_run, "ui.first_paint");
    }
}

// Decoding FT8, JT65 and Q65 over the whole span shown in the IQ window: works out
// which extra channels of the IQ stream are wanted and tells the stream reader.
void MainWindow::updateIqWide ()
{
  if (!m_iqWaterfall || !m_iqMulti) return;
  auto& hub = IqMultiChannelHub::instance ();
  bool const mode_ok = m_iq_audio && (m_mode == "Q65" || m_mode == "JT65" || m_mode == "FT8");
  m_iqWaterfall->setWideDecodeAvailable (
    mode_ok, tr ("Wide decode needs radio IQ and FT8, JT65 or Q65"));
  iqBandWatch ();
  if (m_iqWideMode != m_mode)
    {
      // wide labels of another mode must not start a QSO in this one
      m_iqWaterfall->clearCallsWhere ([this] (QString const& line) {return m_iqWideLines.contains (line);});
      m_iqWideLines.clear ();
      m_iqWideMode = m_mode;
      ++m_iqWideGeneration;                  // periods the hub already posted are of the old mode
      QMetaObject::invokeMethod (m_iqMulti, [d = m_iqMulti] {d->cancel ();}, Qt::QueuedConnection);   // and would delay the first of this one
    }
  double const dial = static_cast<double> (m_operatingFrequency.rx ());
  if (!mode_ok || !m_iqWaterfall->wideDecode () || !m_iqWaterfall->isVisible ()
      || dial <= 0.0 || m_iqWaterfall->centreHz () <= 0.0)
    {
      hub.setPlan ({}, m_TRperiod, {});
      ++m_iqWideGeneration;                  // periods the hub already posted are no longer wanted
      QMetaObject::invokeMethod (m_iqMulti, [d = m_iqMulti] {d->cancel ();}, Qt::QueuedConnection);   // nor does a decoder process keep running for them
      m_iqWaterfall->setWideCoverage (false);
      return;
    }
  constexpr double pitch_hz = 3000.0;      // channels are 4.6 kHz wide: 1.6 kHz of overlap
  double lo = 0.0, hi = 0.0;
  m_iqWaterfall->viewRangeRelCentre (lo, hi);
  // The view follows the dial, and a changed list restarts every channel (the periods under
  // way are lost). So the channels are planned for the view plus a margin and kept while the
  // view stays inside that range.
  double const centre = m_iqWaterfall->centreHz ();
  // The stream carries the rate of its newest row, which is not the chosen one until the stream is reopened.
  int const stream_rate = m_iqWaterfall->runningRateHz ();
  int const max_channels = std::min (m_iqWaterfall->maxChannels (), IqStreamRate::maxChannels (stream_rate));
  double const usable = IqStreamRate::usableHz (stream_rate);
  bool outside = false;                     // a planned channel the stream no longer carries
  // IqChannelizer::fits rounds the channel's offset to a bin (5.86 Hz) before it tests the edges,
  // so the test here keeps half a bin of slack to never call a channel inside that fits rejects
  constexpr double half_bin_hz = 3.0;
  for (double f : m_iqPlanFrequencies)
    if (f - centre + 100.0 - half_bin_hz < -usable || f - centre + 4900.0 + half_bin_hz > usable) outside = true;
  // The plan is cut to what the stream carries, so a move of the IQ center can make the stream
  // carry part of the view that the plan left out (unless the channel limit is what stopped it).
  double const need_lo = std::max (lo, -usable + 112.0);   // the audio range of the outermost channels
  double const need_hi = std::min (hi, usable - 112.0);
  bool const short_of_view = !m_iqPlanFrequencies.empty () && need_hi > need_lo
    && static_cast<int> (m_iqPlanFrequencies.size ()) < max_channels
    && (centre + need_lo < m_iqCoverLo - 20.0 || centre + need_hi > m_iqCoverHi + 20.0);
  if (m_iqPlanFrequencies.empty () || outside || short_of_view || max_channels != m_iqPlanChannels
      || stream_rate != m_iqPlanRate || centre + lo < m_iqPlanLo || centre + hi > m_iqPlanHi)
    {
      m_iqPlanRate = stream_rate;
      m_iqPlanLo = centre + lo - pitch_hz;  // radio frequencies, so a new IQ center alone changes nothing
      m_iqPlanHi = centre + hi + pitch_hz;
      m_iqPlanChannels = max_channels;
      m_iqPlanFrequencies.clear ();
      for (double z : IqMultiChannelRx::planZeroOffsets (lo - pitch_hz, hi + pitch_hz, pitch_hz, max_channels,
                                                         stream_rate,
                                                         IqStreamRate::usable_fraction))
        m_iqPlanFrequencies.push_back (centre + z);          // audio 0 Hz of the channel
      if (!m_iqPlanFrequencies.empty ())
        {
          auto const [first, last] = std::minmax_element (m_iqPlanFrequencies.begin (), m_iqPlanFrequencies.end ());
          m_iqCoverLo = *first + 200.0;
          m_iqCoverHi = *last + 4800.0;
        }
    }
  auto frequencies = m_iqPlanFrequencies;
  {
    // decoded: the main decoder's own range, and the channels' audio (200 to 4800 Hz of each; the
    // channels overlap, so they form one range). The plan can be empty (view above the stream).
    std::vector<std::pair<double, double>> ranges;
    double main_low = 0.0, main_high = 0.0;
    iqMainDecodeRange (main_low, main_high, m_mode);
    ranges.emplace_back (dial - centre + main_low, dial - centre + main_high);
    if (!frequencies.empty ())
      {
        auto const [first, last] = std::minmax_element (frequencies.begin (), frequencies.end ());
        ranges.emplace_back (*first - centre + 200.0, *last - centre + 4800.0);
      }
    m_iqWaterfall->setWideCoverage (true, ranges);
  }
  IqMultiDecoder::Params params;
  params.jt9_path = QDir {QCoreApplication::applicationDirPath ()}.filePath (
#if defined (Q_OS_WIN)
    "jt9.exe");
#else
    "jt9");
#endif
  params.mode = m_mode;
  int const widest = m_mode == "Q65" ? q65HighestSubmode (static_cast<int> (m_TRperiod)) : 2;   // JT65: C
  params.submode = QChar {'A' + std::max (0, std::min (widest, ui->sbSubmode->value ()))};
  params.vhf = m_config.enable_VHF_features ();
  params.call3_path = m_config.writeable_data_dir ().absoluteFilePath ("CALL3.TXT");
  params.share_dir = m_decoderDataDir.absolutePath ();
  params.my_call = m_config.my_callsign ();
  params.maxParallel = std::max (2, std::min (12, QThread::idealThreadCount () - 1));
  params.period_s = m_TRperiod;
  QPointer<MainWindow> const self {this};
  unsigned const generation = m_iqWideGeneration;
  // the period length is the one it was cut under; the mode and submode are those of the refresh
  // that installed this sink (up to 2 s old, and the hub can be behind the stream)
  hub.setPlan (std::move (frequencies), m_TRperiod,
               [self, params, generation] (IqMultiChannelRx::Period period, std::vector<double> freqs) {
                 if (!self) return;
                 QMetaObject::invokeMethod (
                   self.data (), [self, params, generation, period = std::move (period),
                                  freqs = std::move (freqs)] () mutable {
                     if (!self || !self->m_iqMulti || self->m_closing || !self->m_iqWaterfall->wideDecode ()
                         || generation != self->m_iqWideGeneration) return;
                     // a channel whose whole band the main decoder reads is not decoded again
                     double nfa = 0.0, nfb = 0.0;
                     self->iqMainDecodeRange (nfa, nfb, self->m_mode);
                     double const dial = static_cast<double> (self->m_operatingFrequency.rx ());
                     for (std::size_t k = freqs.size (); k-- > 0;)
                       if (freqs[k] - dial + 200.0 >= nfa - 300.0 && freqs[k] - dial + 4800.0 <= nfb + 300.0
                           && k < period.audio.size ())
                         {
                           freqs.erase (freqs.begin () + static_cast<std::ptrdiff_t> (k));
                           period.audio.erase (period.audio.begin () + static_cast<std::ptrdiff_t> (k));
                         }
                     if (freqs.empty ()) return;
                     // what is main band and what is not is judged against this dial
                     self->m_iqPeriodDial.insert (static_cast<qint64> (period.start_utc_s), dial);
                     auto const shared_period = std::make_shared<IqMultiChannelRx::Period> (std::move (period));
                     auto const shared_freqs = std::make_shared<std::vector<double>> (std::move (freqs));
                     QMetaObject::invokeMethod (
                       self->m_iqMulti, [d = self->m_iqMulti, params, shared_period, shared_freqs] {
                         d->setParams (params);
                         d->decode (std::move (*shared_period), std::move (*shared_freqs));
                       }, Qt::QueuedConnection);
                   }, Qt::QueuedConnection);
               });
}

// The main decoder takes up the mode, submode, period and working frequency of a slot, with
// Rx and Tx on the signal at radio frequency rf. Returns false when the dial cannot move
// (nothing is switched) or when the signal cannot be placed (the mode is already switched). When the
// radio-mode policy is still retuning for the new mode, the mode is switched, the signal is placed once
// that has finished, and *audio_out is left at -1 until then.
bool MainWindow::iqHuntSwitchTo (IqHuntRun::Slot what, double rf, double table_hz, int * audio_out)
{
  QAction * action = nullptr;
  switch (what.mode)
    {
    case IqHuntRun::Mode::FT8: action = ui->actionFT8; break;
    case IqHuntRun::Mode::FT4: action = ui->actionFT4; break;
    case IqHuntRun::Mode::JT65: action = ui->actionJT65; break;
    case IqHuntRun::Mode::Q65: action = ui->actionQ65; break;
    case IqHuntRun::Mode::WSPR: break;       // WSPR results are not clickable
    }
  if (!action || table_hz <= 0.0) return false;
  // before anything is switched: a label that is not of the band in use is stale, and the dial
  // must not leave the band
  if (!iqLabelRetuneStaysInBand (table_hz) || !iqLabelRetuneStaysInBand (rf)) return false;
  {
    auto const target = iqHuntTarget (what, rf, table_hz);
    if (target.ok && !iqLabelRetuneStaysInBand (target.dial_hz)) return false;
  }
  // nothing is switched when the dial cannot move (transmitting, tuning)
  if (!nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) return false;
  bool const mode_changed = !action->isChecked ();
  if (mode_changed) action->trigger ();
  // a mode change can be refused (for example while JTTY is still sending): nothing else is done
  if (!action->isChecked ()) return false;
  if (what.mode == IqHuntRun::Mode::Q65)
    {
      ui->sbTR->setValue (what.period_s);
      // set with the period only when that changes; JT65 leaves its own limit
      ui->sbSubmode->setMaximum (q65HighestSubmode (what.period_s));
    }
  if (what.mode == IqHuntRun::Mode::JT65 || what.mode == IqHuntRun::Mode::Q65)
    ui->sbSubmode->setValue (what.submode - 'A');
  // a newer double click replaces the placement a pending one is still waiting to make
  quint64 const serial = ++m_iqHuntPlaceSerial;
  int const placed = iqHuntPlace (what, rf, table_hz, mode_changed, audio_out);
  if (placed < 0) iqHuntPlaceLater (what, rf, table_hz, 20, serial);
  if (placed == 0)
    statusBar ()->showMessage (tr ("The mode is switched, but that signal is outside the audio range the decoder reads in it."), 8000);
  return placed != 0;
}

// A double click on a slot's label or result row: the main decoder takes up the slot's mode and
// frequency and the QSO is set up from the line as for a main label, never enabling Tx (a WSPR spot
// does nothing).
void MainWindow::iqHuntLineClicked (QString const& line, IqHuntLine clicked, Qt::KeyboardModifiers modifiers)
{
  if (clicked.what.mode == IqHuntRun::Mode::WSPR || line.isEmpty ()) return;
  if (iqRefusedBySpecialOp (line)) return;
  int audio = -1;
  auto const dial_before = m_operatingFrequency.rx ();
  if (!iqHuntSwitchTo (clicked.what, clicked.rf, clicked.table_hz, &audio)) return;
  // the mode's own switch can move the dial too, before iqHuntPlace looks at it
  if (m_auto && m_operatingFrequency.rx () != dial_before) auto_tx_mode (false);
  // the line's own audio column is relative to the slot's table frequency, so the audio frequency
  // is put back afterwards
  {
    QScopedValueRollback<bool> no_tx {m_suppressTxEnable, true};
    doubleClickOnCall2 (line, QString {}, modifiers, QString {});
  }
  if (audio >= 0) iqPlaceOnSignal (audio, modifiers);       // otherwise placed when the mode's retune is done
}

// handleDecodeSelection would refuse these (Hound off the :00/:30 period) or take the line for an
// entry of the Hounds list (Fox), after the mode and dial had been moved: so nothing is moved
bool MainWindow::iqRefusedBySpecialOp (QString const& line)
{
  if (m_specOp != SpecOp::FOX
      && !(m_specOp == SpecOp::HOUND && DecodedText {line, m_mode}.timeInSeconds () % 30 != 0))
    return false;
  statusBar ()->showMessage (m_specOp == SpecOp::FOX ? tr ("Fox: select a Hound in the Hounds list.")
                             : tr ("Hound: select a Fox at :00 or :30."), 5000);
  return true;
}

// Rx goes onto the signal; Tx too unless Hold Tx Freq is checked. Shift or Ctrl still takes Tx there,
// as a Band Activity double click does. (The line's own audio column, which a double click may have put
// in Tx, is relative to the old dial and is not the signal's frequency here.)
void MainWindow::iqPlaceOnSignal (int audio, Qt::KeyboardModifiers modifiers)
{
  bool const hold = ui->cbHoldTxFreq->isChecked ()
    && !(modifiers & (Qt::ShiftModifier | Qt::ControlModifier));
  setFreq4 (audio, hold ? ui->TxFreqSpinBox->value () : audio);
}

bool MainWindow::iqLabelRetuneStaysInBand (double hz)
{
  auto const dial = m_operatingFrequency.rx ();
  if (m_config.bands ()->find (static_cast<Frequency> (std::llround (hz))) == m_config.bands ()->find (dial)) return true;
  statusBar ()->showMessage (tr ("That would leave the band in use, so nothing was changed."), 8000);
  return false;
}

// The dial moved from the IQ window by a click outside the audio range or by the wheel.
bool MainWindow::iqMoveDial (double hz)
{
  // from outside every band there is no band to stay in
  bool const in_band = !m_config.bands ()->find (m_operatingFrequency.rx ()).isEmpty ();
  if (hz <= 0.0 || (in_band && !iqLabelRetuneStaysInBand (hz))
      || !requestNominalFrequencyChange (static_cast<Frequency> (std::llround (hz)), FrequencyRequestOrigin::User))
    return false;
  // the next transmission would otherwise go out on the new frequency unasked
  if (m_auto) auto_tx_mode (false);
  return true;
}

void MainWindow::iqLabelRange (double& low_hz, double& high_hz, QString const& mode) const
{
  iqMainDecodeRange (low_hz, high_hz, mode, false);
  low_hz = std::max (200.0, low_hz);
  if (mode == "JT65") high_hz = std::min (high_hz, 4000.0);
}

IqHuntSlots::DialTarget MainWindow::iqHuntTarget (IqHuntRun::Slot what, double rf, double table_hz) const
{
  QString const mode = what.mode == IqHuntRun::Mode::FT8 ? "FT8" : what.mode == IqHuntRun::Mode::FT4 ? "FT4"
    : what.mode == IqHuntRun::Mode::JT65 ? "JT65" : "Q65";
  double range_low, range_high;
  iqLabelRange (range_low, range_high, mode);
  return IqHuntSlots::slotDial (rf, table_hz, range_low, range_high);
}

// Puts Rx and Tx on the signal. 1: placed; 0: it cannot be (outside what the decoder reads);
// -1: the retune for the new mode is still waiting, so the dial is not moved yet.
int MainWindow::iqHuntPlace (IqHuntRun::Slot what, double rf, double table_hz, bool mode_changed, int * audio_out)
{
  // At the slot's working frequency when the signal is within the main decoder's range of it; a signal
  // further up (the slot's higher channels) is reached by whole channel steps from it. Rx is about to
  // be moved onto the signal, so the window around the Rx now in force is not the one that applies.
  double range_low, range_high;
  iqLabelRange (range_low, range_high, what.mode == IqHuntRun::Mode::FT8 ? "FT8" : what.mode == IqHuntRun::Mode::FT4 ? "FT4"
                : what.mode == IqHuntRun::Mode::JT65 ? "JT65" : "Q65");
  auto const target = IqHuntSlots::slotDial (rf, table_hz, range_low, range_high);
  if (!target.ok) return 0;
  double const dial = target.dial_hz;
  // The mode change can leave the radio-mode policy preparing, which refuses this request; the
  // mode's own working frequency is then already set, so the signal is placed against the dial
  // the application has. A retune of the mode that is still waiting would move the dial later,
  // so then the signal is placed after it.
  // a retry runs up to 5 s after the click: the band may have been changed since
  if (!iqLabelRetuneStaysInBand (dial)) return 0;
  double actual_dial = dial;
  double const dial_before = static_cast<double> (m_operatingFrequency.rx ());
  bool refused = false;
  if (!requestNominalFrequencyChange (static_cast<Frequency> (std::llround (dial)),
                                      FrequencyRequestOrigin::User))
    {
      if (m_pendingModeRetune.pending ()) return -1;
      refused = true;
      actual_dial = static_cast<double> (m_operatingFrequency.rx ());
    }
  double const placed = rf - actual_dial;
  if (placed < range_low || placed > range_high)
    return refused ? -1 : 0;     // after a refusal the dial may simply not have reached the mode's frequency yet
  int const audio = static_cast<int> (std::llround (placed));
  iqPlaceOnSignal (audio);
  if (!refused && dial != dial_before && m_auto) auto_tx_mode (false);
  // A mode's setup puts Rx and Tx back to their saved values 50 ms after the switch, so the
  // placement is made again once that has run.
  if (mode_changed)
    scheduleModeRefresh (120, m_mode, [this, audio] {iqPlaceOnSignal (audio);});
  if (audio_out) *audio_out = audio;
  return 1;
}

// Tries again every quarter second (up to `tries` times) while the mode's retune is waiting.
void MainWindow::iqHuntPlaceLater (IqHuntRun::Slot what, double rf, double table_hz, int tries, quint64 serial)
{
  QTimer::singleShot (250, this, [this, what, rf, table_hz, tries, serial] {
      if (m_closing || serial != m_iqHuntPlaceSerial) return;
      if (tries <= 0)
        {
          statusBar ()->showMessage (tr ("Rx and Tx could not be put on that signal: the radio did not finish changing mode."), 8000);
          return;
        }
      char const * const name = what.mode == IqHuntRun::Mode::FT8 ? "FT8" : what.mode == IqHuntRun::Mode::FT4 ? "FT4"
        : what.mode == IqHuntRun::Mode::JT65 ? "JT65" : "Q65";
      if (m_mode != name) return;                // the operator has moved on
      if (iqHuntPlace (what, rf, table_hz, true, nullptr) < 0) iqHuntPlaceLater (what, rf, table_hz, tries - 1, serial);
    });
}

// The other-mode slots of the IQ window: each is one hub group at the slot mode's working
// frequency; every channel of every period becomes a decode job of its own.
void MainWindow::updateIqHunt ()
{
  if (!m_iqWaterfall || !m_iqHunt || !m_iqHuntPanel || m_closing) return;
  static_assert (IqHuntPanel::slot_count == 3, "m_iqHuntSignature and m_iqHuntTable hold one entry per slot");
  static_assert (IqHuntPanel::slot_count + 1 <= IqMultiChannelHub::max_groups, "group 0 is Wide decode, the slots follow");
  auto& hub = IqMultiChannelHub::instance ();
  iqBandWatch ();
  double const dial = static_cast<double> (m_operatingFrequency.rx ());
  double const centre = m_iqWaterfall->centreHz ();
  bool const active = m_iq_audio && m_iqWaterfall->isVisible () && dial > 0.0 && centre > 0.0;

  IqHuntScheduler::Params params;
  QDir const app_dir {QCoreApplication::applicationDirPath ()};
#if defined (Q_OS_WIN)
  params.jt9_path = app_dir.filePath ("jt9.exe");
  params.wsprd_path = app_dir.filePath ("wsprd.exe");
#else
  params.jt9_path = app_dir.filePath ("jt9");
  params.wsprd_path = app_dir.filePath ("wsprd");
#endif
  params.my_call = m_config.my_callsign ();
  params.share_dir = m_decoderDataDir.absolutePath ();
  params.call3_path = m_config.writeable_data_dir ().absoluteFilePath ("CALL3.TXT");
  params.maxParallel = std::max (1, std::min (4, QThread::idealThreadCount () / 4));
  params.budget_s = m_iqHuntPanel->budgetSeconds ();
  QMetaObject::invokeMethod (m_iqHunt, [d = m_iqHunt, params] {d->setParams (params);}, Qt::QueuedConnection);

  // the Working Frequencies of the band in use, those not out of their dates
  std::vector<IqHuntSlots::Entry> table;
  if (active)
    {
      auto const now = QDateTime::currentDateTimeUtc ();
      for (auto const& item : m_config.frequencies ()->frequency_list ())
        {
          if (item.start_time_.isValid () && now < item.start_time_) continue;
          if (item.end_time_.isValid () && now > item.end_time_) continue;
          table.push_back ({static_cast<double> (item.frequency_), static_cast<int> (item.mode_),
                            static_cast<int> (item.region_), item.preferred_,
                            m_config.bands ()->find (item.frequency_) == m_iqBand});
        }
    }
  QPointer<MainWindow> const self {this};
  for (int i = 0; i < IqHuntPanel::slot_count; ++i)
    {
      auto const s = m_iqHuntPanel->slot (i);
      std::vector<double> frequencies;
      QString status;
      m_iqHuntTable[i] = 0.0;
      if (active && s.enabled)
        {
          int mode = Modes::FT8;
          switch (s.what.mode)
            {
            case IqHuntRun::Mode::FT8: mode = Modes::FT8; break;
            case IqHuntRun::Mode::FT4: mode = Modes::FT4; break;
            case IqHuntRun::Mode::JT65: mode = Modes::JT65; break;
            case IqHuntRun::Mode::Q65: mode = Modes::Q65; break;
            case IqHuntRun::Mode::WSPR: mode = Modes::WSPR; break;
            }
          auto const placed = IqHuntSlots::place (table, mode, static_cast<int> (m_config.region ()), centre,
                                                  s.what.mode == IqHuntRun::Mode::WSPR ? 1 : s.channels,
                                                  m_iqWaterfall->runningRateHz (),
                                                  IqStreamRate::usable_fraction,
                                                  s.what.mode == IqHuntRun::Mode::WSPR ? 0.0 : IqHuntSlots::max_slide_hz,
                                                  // (keeps a slid channel where it was while it still fits, so that a move of
                                                  // the IQ center does not restart the slot)
                                                  m_iqHuntLastTable[i] == IqHuntSlots::pickFrequency (table, mode,
                                                    static_cast<int> (m_config.region ())).value_or (0.0)
                                                    ? m_iqHuntLastFrequencies[i] : std::vector<double> {});
          if (!placed) status = tr ("no working frequency on this band");
          else if (placed->zero_offsets.empty ())
            status = tr ("the slot at %1 MHz is outside what the IQ stream carries").arg (placed->table_hz / 1e6, 0, 'f', 6);
          else
            {
              m_iqHuntTable[i] = placed->table_hz;
              for (double z : placed->zero_offsets) frequencies.push_back (centre + z);
              m_iqHuntLastTable[i] = placed->table_hz;
              m_iqHuntLastFrequencies[i] = frequencies;
              // the working frequency, then the part of the band the slot decodes (200 to 4800 Hz
              // of each channel, the channels 3 kHz apart)
              // (wsprd searches only 1500 Hz +/- 110 Hz of its one channel)
              bool const wspr = s.what.mode == IqHuntRun::Mode::WSPR;
              // (a channel slid to fit, or left out, changes both ends)
              double const bottom = wspr ? placed->table_hz + 1390.0 : centre + placed->zero_offsets.front () + 200.0;
              double const top = wspr ? placed->table_hz + 1610.0 : centre + placed->zero_offsets.back () + 4800.0;
              status = tr ("%1 MHz, decodes %2 to %3 MHz").arg (placed->table_hz / 1e6, 0, 'f', 6)
                .arg (bottom / 1e6, 0, 'f', 6).arg (top / 1e6, 0, 'f', 6);
              if (placed->slide_hz > 0.5)
                status += tr (", channel moved %1 Hz to fit").arg (std::lround (placed->slide_hz));
              int const dropped = m_iqHunt->dropped (i);
              if (dropped > 0) status += tr (", %1 dropped").arg (dropped);
              int const failed = m_iqHunt->failed (i);
              if (failed > 0) status += tr (", %1 failed").arg (failed);
            }
        }
      m_iqHuntPanel->setStatus (i, status);
      QString signature;
      for (double f : frequencies) signature += QString::number (f, 'f', 1) + ',';
      signature += QString {"|%1|%2|%3"}.arg (static_cast<int> (s.what.mode)).arg (s.what.submode).arg (s.what.period_s);
      if (signature == m_iqHuntSignature[i]) continue;
      m_iqHuntSignature[i] = signature;
      ++m_iqHuntGeneration[i];               // periods of the old setting that the hub already posted are no longer wanted
      QMetaObject::invokeMethod (m_iqHunt, [d = m_iqHunt, i] {d->cancelSlot (i);}, Qt::QueuedConnection);   // periods of the setting that was replaced are of no use
      if (frequencies.empty ())
        {
          hub.setGroupPlan (i + 1, {}, 60.0, {});
          continue;
        }
      auto const what = s.what;
      double const table_hz = m_iqHuntTable[i];
      unsigned const generation = m_iqHuntGeneration[i];
      hub.setGroupPlan (i + 1, std::move (frequencies), IqHuntRun::periodSeconds (what),
                        [self, i, what, table_hz, generation] (IqMultiChannelRx::Period period, std::vector<double> freqs) {
                          if (!self) return;
                          QMetaObject::invokeMethod (
                            self.data (), [self, i, what, table_hz, generation, period = std::move (period),
                                           freqs = std::move (freqs)] () mutable {
                              if (!self || self->m_closing || !self->m_iqHunt || generation != self->m_iqHuntGeneration[i]) return;
                              auto const shared = std::make_shared<IqMultiChannelRx::Period> (std::move (period));
                              QMetaObject::invokeMethod (
                                self->m_iqHunt, [d = self->m_iqHunt, i, what, table_hz, shared,
                                                 freqs = std::move (freqs)] {
                                  for (std::size_t k = 0; k < freqs.size () && k < shared->audio.size (); ++k)
                                    d->submit (i, what, shared->start_utc_s, std::move (shared->audio[k]),
                                               freqs[k], table_hz);
                                }, Qt::QueuedConnection);
                            }, Qt::QueuedConnection);
                        });
    }
}

QString MainWindow::iqAntennaKey (QString const& band)
{
  return "IqWaterfall/AntennaByBand/" + band;
}

QString MainWindow::iqCenterKey (QString const& band)
{
  return "IqWaterfall/CenterByBand/" + band;
}

void MainWindow::iqCenterRequested (double hz)
{
  if (!m_iq_audio) return;                 // the window can stay open after radio IQ is turned off
  iqBandWatch ();                          // a band change not yet noticed comes first
  double const dial = static_cast<double> (m_operatingFrequency.rx ());
  if (hz > 0.0 && dial <= 0.0) return;    // no dial yet: nothing to judge a center by, and nothing to drop
  double const held = IqCenter::clampRequest (hz, dial, m_iqWaterfall->runningRateHz (),
                                              IqStreamRate::usable_fraction);
  if (hz > 0.0 && std::fabs (held - hz) > 50.0)
    statusBar ()->showMessage (tr ("The IQ center is limited to %1 MHz so that the dial stays inside the stream.")
                               .arg (held / 1e6, 0, 'f', 4), 8000);
  if (!m_iqBand.isEmpty ())
    {
      if (held > 0.0) m_settings->setValue (iqCenterKey (m_iqBand), held);
      else m_settings->remove (iqCenterKey (m_iqBand));
    }
  m_iqCenterHeld = held;
  m_config.transceiver_iq_center (held);
}

// A band returns to the center it had: kept while the dial is still covered by it, the dial's own
// frequency (stored in its place) when it is not, and nothing is held for a band that never had one.
void MainWindow::iqCenterForBand ()
{
  double const stored = !m_iqBand.isEmpty () ? m_settings->value (iqCenterKey (m_iqBand), 0.0).toDouble () : 0.0;
  if (!m_iq_audio)
    {
      // without radio IQ no stream rate is known to judge the dial by, and nothing is rewritten:
      // the stored center is simply the one to hold when the stream is there
      m_iqCenterHeld = stored;
      return;
    }
  double const dial = static_cast<double> (m_operatingFrequency.rx ());
  auto const back = IqCenter::onBandReturn (stored, dial, m_iqWaterfall->runningRateHz (),
                                            IqStreamRate::usable_fraction);
  if (!m_iqBand.isEmpty ())
    {
      if (back.store_hz > 0.0) m_settings->setValue (iqCenterKey (m_iqBand), back.store_hz);
      else m_settings->remove (iqCenterKey (m_iqBand));
    }
  m_iqCenterHeld = back.held_hz;
  m_config.transceiver_iq_center (back.held_hz);
}

// The radio holds the center wherever the dial goes. When a move within the band leaves the dial
// uncovered, the center goes to the dial, and that is what the band keeps.
void MainWindow::iqCenterFollowDial ()
{
  if (!m_iqWaterfall || !m_iq_audio) return;
  auto const move = IqCenter::onDialMove (m_iqCenterHeld, m_iqBand, m_config.bands ()->find (m_operatingFrequency.rx ()),
                                          static_cast<double> (m_operatingFrequency.rx ()),
                                          m_iqWaterfall->runningRateHz (), IqStreamRate::usable_fraction);
  if (!move.changed) return;
  m_iqCenterHeld = move.held_hz;
  if (!m_iqBand.isEmpty ()) m_settings->setValue (iqCenterKey (m_iqBand), move.store_hz);
  m_config.transceiver_iq_center (m_iqCenterHeld);
}

QString MainWindow::iqTxAntennaKey (QString const& band)
{
  return "IqWaterfall/TxAntennaByBand/" + band;
}

// A band's transmit antenna is stored only when the operator chooses or confirms it in the window.
// Inside a band, transmission is held until the radio reports exactly that port.
bool MainWindow::iqTxKeyed () const
{
  return m_transmitting || g_iptt || m_rigState.ptt () || rigTuneTimer.isActive ();
}

std::optional<int> MainWindow::iqStoredTxAntenna (QString const& band) const
{
  if (band.isEmpty () || !m_settings->contains (iqTxAntennaKey (band))) return std::nullopt;
  int const port = m_settings->value (iqTxAntennaKey (band)).toInt ();
  if (port != 1 && port != 2 && port != 4 && port != 6) return std::nullopt;   // not a transmit port
  return port;
}

void MainWindow::iqTxAntennaCheck ()
{
  if (!m_iqWaterfall) return;
  auto const stored = iqStoredTxAntenna (m_iqBand);
  // Test CAT can have opened another rig than the accepted one: the rig that would key is judged.
  bool const iq_rig = m_config.is_transceiver_online () ? m_config.radio_iq_rig_open () : m_iq_audio;
  auto const view = iq_tx_antenna_view (iq_rig, !m_iqBand.isEmpty (), stored, m_iqTxReported);
  m_iqTxHold = static_cast<int> (view.hold);
  m_iqWaterfall->showTxAntenna (view.shown_port, view.settled);
  bool const hold = view.hold != IqTxAntennaView::Hold::None;
  if (m_config.tx_antenna_hold () != hold)
    {
      m_config.set_tx_antenna_hold (hold);
      updateRadioModeStatus ();
    }
  // A rig tune waiting for the radio mode is not restarted when the hold ends, so any hold drops it.
  if (view.hold != IqTxAntennaView::Hold::None && !iqTxKeyed ())
    cancelRigTune ();
  // A band with no confirmed Tx antenna: what was armed before must not start when the operator
  // chooses one. The other holds wait for the radio to report the port already confirmed, so what
  // is armed may continue then (WSPR band hopping, an Enable Tx that survives a CAT reopen).
  // Checked on every call, so a hold that began during a transmission is still handled afterwards.
  if (view.hold == IqTxAntennaView::Hold::Unconfirmed && !iqTxKeyed ())
    {
      if (m_auto) auto_tx_mode (false);
      if (ui->tuneButton->isChecked ())
        {
          ui->tuneButton->setChecked (false);
          setTuneEnabled (false, TxControlOrigin::Local);
        }
    }
  // The radio's own port (a rig reopened, or a recall after the band change) differs from the one
  // the operator confirmed: send the confirmed one, once, unless a transmission is under way.
  if (view.hold == IqTxAntennaView::Hold::Mismatch && stored && !m_iqTxResent && !iqTxKeyed ())
    {
      m_iqTxResent = true;
      iqSendTxAntenna (*stored);
    }
}

void MainWindow::iqSendTxAntenna (int port)
{
  m_iqTxReported = 0;                      // the next report must show this port
  m_config.transceiver_tx_antenna (0);     // a different value first: the radio may have changed it itself
  m_config.transceiver_tx_antenna (port);
}

void MainWindow::iqMainDecodeRange (double& low_hz, double& high_hz, QString const& mode, bool near_rx_window) const
{
  low_hz = m_wideGraph->nStartFreq ();
  high_hz = m_wideGraph->Fmax ();
  if (mode == "FT8" && SpecOp::HOUND == m_specOp && !ui->cbRxAll->isChecked () && !m_config.superFox ())
    high_hz = std::min (high_hz, 1000.0);
  // JT65 also looks only near Rx with VHF features on and an Ftol under 1000 (jt65_decode.f90)
  bool const near_rx = mode == "Q65" ? m_config.single_decode ()
    : mode == "JT65" && (m_config.single_decode () || (m_config.enable_VHF_features () && ui->sbFtol->value () < 1000));
  if (near_rx && near_rx_window)
    {
      double const rx = m_wideGraph->rxFreq ();
      double const tol = ui->sbFtol->value ();
      low_hz = std::max (low_hz, mode == "JT65" ? std::max (200.0, rx - tol) : rx - tol);
      high_hz = std::min (high_hz, mode == "JT65" ? std::min (4000.0, rx + tol) : rx + tol);
    }
}

// Called every half second: what belongs to one band is dropped when the band changes.
void MainWindow::iqBandWatch ()
{
  if (!m_iqWaterfall) return;
  // Until the restore after a reopen has sent the dial back, the dial is the new slice's default and
  // not a band the operator chose
  if (m_resumeMonitorAfterRig) return;
  QString const now_band = m_config.bands ()->find (m_operatingFrequency.rx ());
  // a held center that no longer covers the dial is replaced before it is sent
  iqCenterFollowDial ();
  // the configuration sends a value only when it differs, and drops it while the rig is not active
  if (m_iq_audio) m_config.transceiver_iq_center (m_iqCenterHeld);
  if (now_band == m_iqBand) return;
  // the band being left keeps the antenna it was using (not one picked a moment ago for the next band)
  if (m_iq_audio && m_iqAntennaChosen && !m_iqBand.isEmpty ())
    m_settings->setValue (iqAntennaKey (m_iqBand), m_iqBandAntenna);
  m_iqBand = now_band;
  iqCenterForBand ();
  m_iqWaterfall->clearCalls ();
  m_iqWideLines.clear ();
  m_iqWideBandChangeUtc = QDateTime::currentSecsSinceEpoch ();
  if (m_iqHunt)
    {
      QMetaObject::invokeMethod (m_iqHunt, [d = m_iqHunt] {d->cancel ();}, Qt::QueuedConnection);   // periods of the band left are of no use
      m_iqHuntPanel->clearResults ();
      m_iqHuntLines.clear ();                // the labels were cleared above
      ++m_iqHuntPlaceSerial;                 // a placement still waiting is for the band left
      for (auto& s : m_iqHuntSignature) s.clear ();   // replanned on the next refresh
      for (auto& g : m_iqHuntGeneration) ++g;
    }
  // The antenna this band was last used with, or the one in use when none was chosen for it. The
  // radio recalls a band's own antenna on a band change, so it is always sent. Nothing is sent
  // until the operator has chosen an antenna in the window once.
  if (m_iq_audio && m_iqAntennaChosen)
    {
      int const antenna = !now_band.isEmpty () && m_settings->contains (iqAntennaKey (now_band))
        ? std::max (1, m_settings->value (iqAntennaKey (now_band)).toInt ()) : m_iqWaterfall->rxAntenna ();
      m_iqWaterfall->setRxAntenna (antenna);
      sendIqAntenna (m_iqWaterfall->rxAntenna ());   // the combo's value is clamped to its entries (1..6)
    }
  m_iqBandAntenna = m_iqWaterfall->rxAntenna ();
  // The transmit antenna the operator confirmed for this band; nothing is sent for a band without
  // one. Tx is held until the radio reports it. During a transmission the check sends it afterwards.
  m_iqTxReported = 0;
  m_iqTxResent = false;
  if (auto const port = iqStoredTxAntenna (now_band); m_iq_audio && port && !iqTxKeyed ())
    iqSendTxAntenna (*port);
  iqTxAntennaCheck ();
}

void MainWindow::iqResendAntennas ()
{
  if (!m_iq_audio || !m_iqWaterfall) return;
  // The same values as a band change sends: what the operator chose for this band, or for Rx the
  // one in use when none was chosen for it.
  if (m_iqAntennaChosen)
    {
      int const antenna = !m_iqBand.isEmpty () && m_settings->contains (iqAntennaKey (m_iqBand))
        ? std::max (1, m_settings->value (iqAntennaKey (m_iqBand)).toInt ()) : m_iqWaterfall->rxAntenna ();
      m_iqWaterfall->setRxAntenna (antenna);
      sendIqAntenna (m_iqWaterfall->rxAntenna ());
    }
  if (auto const port = iqStoredTxAntenna (m_iqBand); port && !iqTxKeyed ())
    iqSendTxAntenna (*port);
  iqTxAntennaCheck ();
}

void MainWindow::resumeMonitorAfterRigRestart ()
{
  m_resumeMonitorTimer.stop ();
  if (m_closing) return;
  if (!m_resumeMonitorAfterRig || !m_resumeMonitorRigOnline)
    {
      abandonRigRestore ();
      return;
    }
  if (m_transmitting || g_iptt == 1)
    {
      m_resumeMonitorTimer.start (1000);     // the stop requested when the rig was reopened has not finished
      return;
    }
  Frequency const dial = m_resumeDial;     // turning Monitor on may request the last used frequency
  if (m_resumeDialTries == 0)
    {
      // A connection lost with a dial request unanswered leaves dial requests blocked until a retry.
      if (m_operatingFrequency.recoveryRequired () && m_config.is_transceiver_online ())
        m_operatingFrequency.retry (m_config.frequency_generation ());
      // A band chosen since the rig was closed gets its antennas from iqBandWatch, as after any
      // band change.
      if (!dial || m_config.bands ()->find (dial) == m_iqBand) iqResendAntennas ();
      // Monitor may already be on: a mode change turns it on, also while no radio is connected to
      // take the request for its audio. Off and on asks the new connection.
      bool const on = m_resumeMonitorWanted || m_monitoring;
      if (m_monitoring) on_monitorButton_clicked (false);
      if (on) on_monitorButton_clicked (true);
    }
  // Monitor restores the dial only when "Monitor returns to last used frequency" is set; the dial
  // this application had is requested again in any case, which also prepares the radio mode.
  m_resumeDial = dial;
  if (dial)
    {
      bool const requested = m_monitoring
        ? requestNominalFrequencyChange (dial, FrequencyRequestOrigin::User)
        : requestBandChange (dial, FrequencyRequestOrigin::User);  // sent although Monitor is off
      if (!requested)
        {
          // The request is refused while a transmission or its timers are still winding down.
          if (++m_resumeDialTries < rig_restore_dial_tries)
            {
              m_resumeMonitorTimer.start (1000);
              return;
            }
          statusBar ()->showMessage (tr ("The dial could not be restored; set it again"), 20000);
        }
    }
  m_resumeMonitorAfterRig = false;
  m_resumeDial = 0;
  m_resumeDialTries = 0;
  m_config.set_rig_restore_hold (false);
  updateRadioModeStatus ();
}

void MainWindow::noteDialChosen (Frequency frequency, FrequencyRequestOrigin origin)
{
  if (m_resumeMonitorAfterRig && FrequencyRequestOrigin::User == origin) m_resumeDial = frequency;
}

void MainWindow::beginRigRestore (bool stop_monitor)
{
  // A restore that is already pending keeps what it saved: by now the dial and Monitor are those
  // of the new connection.
  if (!m_resumeMonitorAfterRig)
    {
      m_resumeMonitorWanted = m_monitoring;
      m_resumeDial = m_operatingFrequency.rx ();
    }
  m_resumeMonitorRigOnline = false;
  m_resumeMonitorAfterRig = true;
  holdTxForRigRestore ();
  if (stop_monitor && m_monitoring) on_monitorButton_clicked (false);
}

void MainWindow::holdTxForRigRestore ()
{
  m_resumeMonitorTimer.stop ();
  m_resumeDialTries = 0;
  m_config.set_rig_restore_hold (true);
  updateRadioModeStatus ();
}

void MainWindow::abandonRigRestore ()
{
  m_resumeMonitorTimer.stop ();
  m_resumeMonitorAfterRig = false;
  m_resumeMonitorRigOnline = false;
  m_resumeDial = 0;
  m_resumeDialTries = 0;
  m_config.set_rig_restore_hold (false);
  updateRadioModeStatus ();
}

void MainWindow::sendIqAntenna (int antenna)
{
  // The configuration sends only a value that differs from the last one, and the radio may have
  // changed the antenna itself with a band change made at the radio: so a different value is
  // always sent first.
  m_config.transceiver_rx_antenna (0);
  m_config.transceiver_rx_antenna (antenna);
}

void MainWindow::closeEvent(QCloseEvent * e)
{
  cancelRigTune ();
  if (jttyDrainInProgress()) { closeAfterJttyDrain(); e->ignore(); return; }
  if (m_closing) { e->accept(); return; }
  m_closing = true;
  updateCompanionActivity ();
  m_resumeMonitorTimer.stop ();
  m_decoderBackend->prepareForClose ();
  drainJttyReceive();
  auto const active_run = PerformanceTrace::current_run ();
  if (active_run == m_startup_trace_run)
    {
      auto const shutdown_run = PerformanceTrace::begin_run ("shutdown", "application_exit");
      PerformanceTrace::milestone (shutdown_run, "shutdown.requested");
    }
  PerformanceTrace::Phase close {"window.close"};
  resetReceiveContext ("application closing");
  if (m_hamlibTxActive || m_keyedPreparation)
    QMetaObject::invokeMethod (m_soundOutput, &AudioOutputSink::abortTransmit, Qt::QueuedConnection);
  releaseNetworkPreparation (std::exchange (m_keyedPreparation, 0));
  m_closing = true;
  m_valid = false;              // suppresses subprocess errors
  ++m_networkTxDrainEpoch;
  m_networkTxDrainPending = false;
  m_tx_when_ready = false;
  ptt1Timer.stop ();
  ptt0Timer.stop ();
  tuneButtonTimer.stop ();
  bool const jttyActive = m_jttyTxLifecycle.active ();
  if (jttyActive)
    {
      m_jttyTxWatchdog.stop ();
      m_jttyEnqueueWatchdog.stop ();
      m_jttyAutoAdvanceIdleTimer.stop ();
      m_jttyTxLifecycle.reset ();
      m_pendingJttyMessages.clear ();
      if (!m_tci_audio) Q_EMIT endJttyStream ();
    }
  if (m_hamlibTxActive || m_transmitting || g_iptt == 1 || m_tune || jttyActive)
    {
      m_hamlibTxActive = false;
      m_btxok = false;
      m_transmitting = false;
      g_iptt = 0;
      m_tune = false;
      stopTxEvidence (0);
      if (m_tci_audio) Q_EMIT m_config.transceiver_modulator_stop ();
      else Q_EMIT endTransmitMessage (true);
      QMetaObject::invokeMethod (m_soundOutput, &AudioOutputSink::reset, Qt::QueuedConnection);
    }
  else if (m_txEvidenceSession.isValid ())
    {
      stopTxEvidence (0);
    }
  {
    PerformanceTrace::Phase rig_shutdown {"rig.shutdown_request"};
    m_config.transceiver_offline ();
  }
  if (m_iqWaterfall)
    {
      // whether the radio IQ spectrum window is open is remembered with its other settings
      m_settings->setValue ("IqWaterfallVisible", m_iqWaterfall->isVisible ());
      if (m_iqWaterfall->isVisible ()) m_iqWaterfall->saveSettings ();
      if (m_iqWideTimer) m_iqWideTimer->stop ();
      if (m_iqBandTimer) m_iqBandTimer->stop ();
      IqMultiChannelHub::instance ().setPlan ({}, 60.0, {});
      for (int g = 1; g <= IqHuntPanel::slot_count; ++g) IqMultiChannelHub::instance ().setGroupPlan (g, {}, 60.0, {});
      if (m_iqHunt) QMetaObject::invokeMethod (m_iqHunt, [d = m_iqHunt] {d->cancel ();}, Qt::QueuedConnection);
      if (m_iqHuntPanel) m_iqHuntPanel->saveSettings ();
    }
  {
    PerformanceTrace::Phase settings_write {"mainwindow.settings_write"};
    writeSettings ();
  }
  if(m_decodeMarginDialog) m_decodeMarginDialog.reset ();
  if(m_QSYMessageCreatorWidget) {
    QCloseEvent closeEvent;
    QApplication::sendEvent(m_QSYMessageCreatorWidget.data(), &closeEvent);
    m_QSYMessageCreatorWidget.reset ();
  }
  if(m_QSYMessageWidget) {
    QCloseEvent closeEvent;
    QApplication::sendEvent(m_QSYMessageWidget.data(), &closeEvent);
    m_QSYMessageWidget.reset ();
  }
  if(m_qsymonitorWidget) {
    QCloseEvent closeEvent;
    QApplication::sendEvent(m_qsymonitorWidget.data(), &closeEvent);
    m_qsymonitorWidget.reset ();
  }
  m_guiTimer.stop ();
  m_prefixes.reset ();
  m_shortcuts.reset ();
  m_mouseCmnds.reset ();
  m_colorHighlighting.reset ();
  if(m_mode!="MSK144" and m_mode!="FT8" and m_mode!="JTTY") killWaveFile();
  float sw=0.0;
  int nw=400;
  int nh=100;
  int irow=-99;
  plotsave_(&sw,&nw,&nh,&irow);
  {
    PerformanceTrace::Phase decoder_shutdown {"decoder.shutdown"};
    GuiTestTrace::phase ("decoder.shutdown");
    m_decoderBackend->shutdownAtClose ();
  }
  Q_EMIT finished ();
  QMainWindow::closeEvent (e);
  GuiTestTrace::phase (e->isAccepted () ? "close.accepted" : "close.rejected");
  close.finish ();
}



void MainWindow::on_actionRelease_Notes_triggered ()
{
  QDesktopServices::openUrl (QUrl {"https://wsjtx.github.io/wsjtx/Release_Notes.txt"});
}

void MainWindow::on_actionFT8_DXpedition_Mode_User_Guide_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjt.sourceforge.io/FT8_DXpedition_Mode.pdf"});
}

void MainWindow::on_actionSuperFox_User_Guide_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjt.sourceforge.io/SuperFox_User_Guide.pdf"});
}

void MainWindow::on_actionQSG_FST4_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjt.sourceforge.io/FST4_Quick_Start.pdf"});
}

void MainWindow::on_actionQSG_Q65_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjt.sourceforge.io/Q65_Quick_Start.pdf"});
}

void MainWindow::on_actionQSG_X250_M3_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjt.sourceforge.io/WSJTX_2.5.0_MAP65_3.0_Quick_Start.pdf"});
}

void MainWindow::on_actionQuick_Start_Guide_to_WSJT_X_2_7_and_QMAP_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjt.sourceforge.io/Quick_Start_WSJT-X_2.7_QMAP.pdf"});
}

void MainWindow::on_actionOnline_User_Guide_triggered()      //Display manual
{
  QDesktopServices::openUrl (QUrl {"https://wsjtx.github.io/wsjtx/guide-full.html"});

}



//Display local copy of manual
void MainWindow::on_actionLocal_User_Guide_triggered()
{
#if defined (CMAKE_BUILD)
  m_manual.display_html_file (m_config.doc_dir (), PROJECT_MANUAL);
#endif
}

void MainWindow::on_actionWide_Waterfall_triggered()      //Display Waterfalls
{
  DockWorkspace::activate (m_wideGraphDock);
}

void MainWindow::on_actionReset_Window_Layout_triggered ()
{
  {
    QScopedValueRollback<bool> const guard {m_arrangingCompanions, true};
    auto const profile = modeSpectrumProfile (m_mode, m_bFast9, m_config.enable_VHF_features (), m_nSubMode);
    QList<ads::CDockWidget *> openGraphs {
      profile.primary == PrimarySpectrum::Fast ? m_fastGraphDock : m_wideGraphDock};
    if (profile.echoSupplement) openGraphs.append (m_echoGraphDock);
    m_dockWorkspace->resetLayout (openGraphs);
    m_astroCompactSize = {};
    m_astroExpandedSize = {};
    m_astroFittedForTracking = false;
    fitFloatingAstro ();
  }
  updateCompanionActivity ();
}

void MainWindow::on_actionEcho_Graph_triggered()
{
  DockWorkspace::activate (m_echoGraphDock);
}

void MainWindow::on_actionFast_Graph_triggered()
{
  DockWorkspace::activate (m_fastGraphDock);
}

void MainWindow::on_actionSolve_FreqCal_triggered()
{
  auto data_dir {QDir::toNativeSeparators(m_config.writeable_data_dir().absolutePath()).toLocal8Bit ()};
  int iz,irc;
  double a,b,rms,sigmaa,sigmab;
  calibrate_(data_dir.constData(), &iz, &a, &b, &rms, &sigmaa, &sigmab, &irc, (FCL)data_dir.size());
  QString t2;
  if(irc==-1) t2="Cannot open " + data_dir + "/fmt.all";
  if(irc==-2) t2="Cannot open " + data_dir + "/fcal2.out";
  if(irc==-3) t2="Insufficient data in fmt.all";
  if(irc==-4) t2 = tr ("Invalid data in fmt.all at line %1").arg (iz);
  if(irc>0 or rms>1.0) t2="Check fmt.all for possible bad data.";
  if (irc < 0 || irc > 0 || rms > 1.) {
    MessageBox::warning_message (this, "Calibration Error", t2);
  }
  else if (MessageBox::Apply == MessageBox::query_message (this
                                                           , tr ("Good Calibration Solution")
                                                           , tr ("<pre>"
                                                                 "%1%L2 ±%L3 ppm\n"
                                                                 "%4%L5 ±%L6 Hz\n\n"
                                                                 "%7%L8\n"
                                                                 "%9%L10 Hz"
                                                                 "</pre>")
                                                           .arg ("Slope: ", 12).arg (b, 0, 'f', 3).arg (sigmab, 0, 'f', 3)
                                                           .arg ("Intercept: ", 12).arg (a, 0, 'f', 2).arg (sigmaa, 0, 'f', 2)
                                                           .arg ("N: ", 12).arg (iz)
                                                           .arg ("StdDev: ", 12).arg (rms, 0, 'f', 2)
                                                           , QString {}
                                                           , MessageBox::Cancel | MessageBox::Apply)) {
    m_config.set_calibration (Configuration::CalibrationParams {a, b});
    if (MessageBox::Yes == MessageBox::query_message (this
                                                      , tr ("Delete Calibration Measurements")
                                                      , tr ("The \"fmt.all\" file will be renamed as \"fmt.bak\""))) {
      // rename fmt.all as we have consumed the resulting calibration
      // solution
      auto const& backup_file_name = m_config.writeable_data_dir ().absoluteFilePath ("fmt.bak");
      QFile::remove (backup_file_name);
      QFile::rename (m_config.writeable_data_dir ().absoluteFilePath ("fmt.all"), backup_file_name);
    }
  }
}

void MainWindow::on_actionCopyright_Notice_triggered()
{
  MessageBox::warning_message (this, copyright_notice_text ());
}

void MainWindow::on_actionTrademark_Policy_triggered()
{
  QDesktopServices::openUrl (QUrl {"https://wsjtx.github.io/wsjtx/trademark.html"});
}

// Implement the MultiGeometryWidget::change_layout() operation.
void MainWindow::change_layout (std::size_t n)
{
  m_swlView = n == 1;
  switch (n)
    {
    case 1:                     // SWL view
      ui->menuBar->show ();
      m_centralLayout->setOperatingControlsVisible (false);
      trim_view (false);        // ensure we can switch back
      break;

    case 2:                     // hide menus view
      ui->menuBar->hide ();
      m_centralLayout->setOperatingControlsVisible (true);
      trim_view (true);
      break;

    default:                    // normal view
      ui->menuBar->setVisible (ui->cbMenus->isChecked ());
      m_centralLayout->setOperatingControlsVisible (true);
      trim_view (!ui->cbMenus->isChecked ());
      break;
    }
  cancelBestSPForCQSelection ();
  updateCentralMinimumWidth ();
}

void MainWindow::cycleRespondMode()
{
  ui->respondComboBox->setCurrentIndex (
    next_cyclic_index (ui->respondComboBox->currentIndex (), ui->respondComboBox->count ()));
}

QString MainWindow::selectedTxMessage() const
{
  switch (m_ntx) {
  case 1: return ui->tx1->text();
  case 2: return ui->tx2->text();
  case 3: return ui->tx3->text();
  case 4: return ui->tx4->text();
  case 5: return ui->tx5->currentText();
  case 6: return ui->tx6->text();
  default: return {};
  }
}

AutoRespondPolicy MainWindow::autoRespondPolicy() const
{
  bool ok;
  auto const value = ui->respondComboBox->currentData ().toInt (&ok);
  if (!ok) return AutoRespondPolicy::None;

  switch (static_cast<AutoRespondPolicy> (value))
    {
    case AutoRespondPolicy::None:
    case AutoRespondPolicy::First:
    case AutoRespondPolicy::MaxDistance:
    case AutoRespondPolicy::MaxSignal:
    case AutoRespondPolicy::MinSignal:
      return static_cast<AutoRespondPolicy> (value);
    }
  return AutoRespondPolicy::None;
}

bool MainWindow::operatingControl (ModeUiControl control) const
{
  return !m_swlView && !liveEntryMode () && m_modeControls.contains (control);
}

bool MainWindow::autoSequenceAvailable () const
{
  return m_modeControls.contains (ModeUiControl::AutoSequence) && !liveEntryMode ()
    && (m_mode != "FT8" || (m_specOp != SpecOp::FOX && m_specOp != SpecOp::HOUND));
}

bool MainWindow::autoSequenceActive () const
{
  return !m_swlView && autoSequenceAvailable () && ui->cbAutoSeq->isChecked ();
}

void MainWindow::setRespondEnabled (bool enabled)
{
  m_respondEnabled = enabled && m_modeControls.contains (ModeUiControl::Respond);
  ui->respondComboBox->setVisible (m_respondEnabled);
}

bool MainWindow::respondActive () const
{
  return !m_swlView && m_respondEnabled;
}

bool MainWindow::cqOnlyActive () const
{
  return operatingControl (ModeUiControl::CqOnly) && ui->cbCQonly->isChecked ();
}

bool MainWindow::cqTxFrequencyAvailable () const
{
  return m_modeControls.contains (ModeUiControl::CqTxFrequency)
    && (m_config.my_callsign () == m_baseCall || shortList (m_config.my_callsign ()));
}

bool MainWindow::cqTxFrequencyActive () const
{
  return !m_swlView && ui->cbCQTx->isChecked () && cqTxFrequencyAvailable ();
}

bool MainWindow::supportsAveraging () const
{
  return m_config.enable_VHF_features () && m_modeControls.contains (ModeUiControl::IncludeAveraging);
}

bool MainWindow::averagingEnabled () const
{
  return supportsAveraging () && ui->actionInclude_averaging->isChecked ();
}

bool MainWindow::pendingCqAutoRespondIntent() const
{
  return m_auto
    && !m_diskData
    && !m_tune
    && m_specOp != SpecOp::FOX && m_specOp != SpecOp::HOUND
    && CALLING == m_QSOProgress
    && autoSequenceActive () && respondActive ()
    && AutoRespondPolicy::None != autoRespondPolicy()
    && selectedTxMessage().contains(cq_or_qrz_message_regexp);
}

bool MainWindow::hasDockedPanels () const
{
  // The operating controls occupy the central dock area in every layout.
  return m_dockWorkspace->manager ()->openedDockAreas ().size () > 1;
}

void MainWindow::on_actionSWL_Mode_triggered (bool checked)
{
  select_geometry (checked ? 1 : ui->cbMenus->isChecked () ? 0 : 2, hasDockedPanels ());
}

void MainWindow::trim_view (bool checked)
{
  auto const spacing = checked ? 1 : 6;
  m_centralLayout->setDecodePresentation (!checked, spacing);
  std::array<QLayout *, 17> const compactLayouts {{
    ui->gridLayout_5,
    ui->horizontalLayout_2,
    ui->horizontalLayout_5,
    ui->horizontalLayout_6,
    ui->horizontalLayout_7,
    ui->horizontalLayout_8,
    ui->horizontalLayout_9,
    ui->horizontalLayout_10,
    ui->horizontalLayout_11,
    ui->horizontalLayout_12,
    ui->horizontalLayout_13,
    ui->horizontalLayout_14,
    ui->verticalLayout_2,
    ui->verticalLayout_5,
    ui->verticalLayout_7,
    ui->verticalLayout_8,
    ui->tab->layout ()
  }};
  for (auto * layout : compactLayouts) layout->setSpacing (spacing);
  ui->horizontalLayout_5->setSpacing (qMax (spacing, 4));
  if (!checked) ui->horizontalLayout_2->setSpacing (2);

  if (checked) {
      statusBar ()->removeWidget (&auto_tx_label);
  } else {
      statusBar ()->addWidget(&auto_tx_label);
  }
}

bool MainWindow::astroDataEnabled () const
{
  return ui->actionAstronomical_data->isChecked () || m_astroController.doppler_tracking ()
    || m_mode == "Echo";
}

void MainWindow::resetAstroRigCorrection ()
{
  m_operatingFrequency.setDesiredCorrection (0, 0);
  reapplyCurrentRigFrequencyCorrection ();
  setXIT (ui->TxFreqSpinBox->value ());
  displayDialFrequency ();
}

void MainWindow::prepareAstro ()
{
  if (!m_astroWidget)
    {
      auto * scroll = new QScrollArea {m_astroDock->widget ()};
      scroll->setBackgroundRole (QPalette::Window);
      scroll->setFocusPolicy (Qt::NoFocus);
      scroll->setFrameShape (QFrame::NoFrame);
      scroll->setAlignment (Qt::AlignHCenter | Qt::AlignTop);
      m_astroWidget.reset (new Astro {m_settings, m_astroController, scroll->viewport ()});
      m_astroWidget->setKeepAboveMainWindow (DockWorkspace::floatingKeepAboveMainWindow (m_astroDock));
      m_astroWidget->setKeepAboveMainWindowVisible (m_astroDock->isInFloatingContainer ());
      scroll->setWidget (m_astroWidget.data ());
      m_astroDock->widget ()->layout ()->addWidget (scroll);
      connect (m_astroWidget.data (), &Astro::skedFreq, this, &MainWindow::skedFreq);
      connect (m_astroWidget.data (), &Astro::keepAboveMainWindowToggled, this, [this] (bool keepAbove) {
        m_settings->setValue ("Astro/KeepAboveMainWindow", keepAbove);
        m_dockWorkspace->setFloatingKeepAboveMainWindow (m_astroDock, keepAbove);
      });
      connect (&m_astroController, &AstroController::tracking_update, this, &MainWindow::fitFloatingAstro);
      connect (m_astroDock, &ads::CDockWidget::visibilityChanged, this, &MainWindow::scheduleFitFloatingAstro);
      connect (m_astroDock, &ads::CDockWidget::topLevelChanged, this, &MainWindow::scheduleFitFloatingAstro);
    }
  if (m_operatingFrequency.rx ())
    m_astroController.nominal_frequency (m_operatingFrequency.rx (), m_operatingFrequency.tx (),
                                         QApplication::keyboardModifiers ().testFlag (Qt::ControlModifier));
}

void MainWindow::scheduleFitFloatingAstro ()
{
  if (!m_astroWidget) return;
  m_astroWidget->setKeepAboveMainWindowVisible (m_astroDock->isInFloatingContainer ());
  auto * floating = m_astroDock->floatingDockContainer ();
  if (!floating || floating->dockWidgets ().size () != 1)
    {
      m_astroCompactSize = {};
      m_astroExpandedSize = {};
      m_astroFittedForTracking = false;
      return;
    }
  if (m_astroFitPending) return;
  m_astroFitPending = true;
  // Non-opaque drag-out creates the floating container inside
  // CFloatingDragPreview::finishDragging(), pumps events, and then resizes the
  // container back to the preview's docked size before deleting the preview.
  for (auto * widget : QApplication::topLevelWidgets ())
    {
      if (qobject_cast<ads::CFloatingDragPreview *> (widget))
        {
          connect (widget, &QObject::destroyed, this, [this] {
            m_astroFitPending = false;
            fitFloatingAstro ();
          }, Qt::QueuedConnection);
          return;
        }
    }
  QTimer::singleShot (0, this, [this] {
    m_astroFitPending = false;
    fitFloatingAstro ();
  });
}

void MainWindow::fitFloatingAstro ()
{
  if (!m_astroWidget) return;
  m_astroWidget->setKeepAboveMainWindowVisible (m_astroDock->isInFloatingContainer ());
  auto * floating = m_astroDock->floatingDockContainer ();
  if (!floating || floating->dockWidgets ().size () != 1)
    {
      m_astroCompactSize = {};
      m_astroExpandedSize = {};
      m_astroFittedForTracking = false;
      return;
    }
  if (!floating->isVisible () || floating->isMaximized () || floating->isFullScreen ()
      || floating->isDraggingActive ())
    return;
  if (!m_astroController.tracking_selected ())
    {
      if (m_astroCompactSize.isValid ()
          && (!m_astroExpandedSize.isValid () || floating->size () == m_astroExpandedSize))
        floating->resize (m_astroCompactSize);
      m_astroCompactSize = {};
      m_astroExpandedSize = {};
      m_astroFittedForTracking = false;
      return;
    }
  if (m_astroFittedForTracking) return;
  m_astroFittedForTracking = true;
  auto const frame = floating->size () - m_astroDock->widget ()->size ();
  auto const size = floating->size ().expandedTo (m_astroWidget->sideBySideSizeHint () + frame);
  if (size == floating->size ()) return;
  m_astroCompactSize = floating->size ();
  floating->resize (size);
  if (auto * screen = floating->screen ()) WindowGeometryGuard::fitOnScreen (*floating, *screen);
  m_astroExpandedSize = floating->size ();
}

void MainWindow::skedFreq (double freqMHz)
{
  auto const frequency = qRound64 (1000000.0 * freqMHz);
  auto const previous = m_astroController.sked_frequency ();
  m_astroController.set_sked_frequency (requestBandChange (frequency, FrequencyRequestOrigin::User)
                                        ? freqMHz : previous);
}

void MainWindow::on_actionQSYMessage_Creator_triggered()
{
  if (!m_QSYMessageCreatorWidget) {
    m_QSYMessageCreatorWidget.reset (new QSYMessageCreator {m_settings, [this] { return m_config.region (); }});
    // hook up termination signal
    connect (this, &MainWindow::finished, m_QSYMessageCreatorWidget.data (), &QSYMessageCreator::close);
    connect (&m_config, &Configuration::region_changed, m_QSYMessageCreatorWidget.data (), &QSYMessageCreator::refresh_for_region);
    //connect to signal from QSYMessageCreator
    connect (m_QSYMessageCreatorWidget.data (), &QSYMessageCreator::sendMessage, this, &MainWindow::update_tx5);
    connect (m_QSYMessageCreatorWidget.data (), &QSYMessageCreator::sendQSYMessageCreatorStatus, this, &MainWindow::setQSYMessageCreatorStatus);
  }
  m_QSYMessageCreatorValue = true;
//  m_QSYMessageCreatorWidget->setWindowFlags(m_QSYMessageCreatorWidget->windowFlags() | Qt::WindowStaysOnTopHint);
  m_QSYMessageCreatorWidget->showNormal();
  m_QSYMessageCreatorWidget->raise();
  m_QSYMessageCreatorWidget->activateWindow();
  m_QSYMessageCreatorWidget->getDxBase(QString(Radio::base_callsign(ui->dxCallEntry->text())));
  ui->actionEnable_QSY_Popups->setChecked(true);
}

void MainWindow::on_actionQSY_Monitor_triggered()
{
  if (!m_qsymonitorWidget) {
    m_qsymonitorWidget.reset (new QSYMonitor {m_settings, m_config.decoded_text_font (),
                                              [this] { return m_config.region (); }});
    // hook up termination signal
    connect (this, &MainWindow::finished, m_qsymonitorWidget.data (), &QSYMonitor::close);
  }
  m_qsymonitorValue = true;
  m_qsymonitorWidget->showNormal();
  m_qsymonitorWidget->raise();
  m_qsymonitorWidget->activateWindow();
}

void MainWindow::prepareFoxLog ()
{
  if (!m_foxLogWindow)
    {
      m_foxLogWindow.reset (new FoxLogWindow {m_settings, m_config.decoded_text_font (),
                                              m_config.bands (), m_config.writeable_data_dir (),
                                              m_logBook.fox_log (), m_foxLogDock->widget ()});
      m_foxLogDock->widget ()->layout ()->addWidget (m_foxLogWindow.data ());
      connect (m_foxLogWindow.data (), &FoxLogWindow::reset_log_model, [this] () {
          m_logBook.fox_log ()->reset ();
        });
    }
}

void MainWindow::prepareContestLog ()
{
  if (!m_contestLogWindow)
    {
      m_contestLogWindow.reset (new CabrilloLogWindow {m_settings, m_config.decoded_text_font (),
                                                       m_logBook.contest_log ()->model (),
                                                       m_contestLogDock->widget ()});
      m_contestLogDock->widget ()->layout ()->addWidget (m_contestLogWindow.data ());
      connect (m_logBook.contest_log (), &CabrilloLog::qso_count_changed,
               m_contestLogWindow.data (), &CabrilloLogWindow::set_nQSO);
    }
  m_contestLogWindow->set_nQSO(m_logBook.contest_log()->n_qso());
}

void MainWindow::on_actionColors_triggered()
{
  if (!m_colorHighlighting)
    {
      m_colorHighlighting.reset (new ColorHighlighting {m_settings, m_config.decode_highlighting ()});
      connect (&m_config, &Configuration::decode_highlighting_changed, m_colorHighlighting.data (), &ColorHighlighting::set_items);
    }
  m_colorHighlighting->showNormal ();
  m_colorHighlighting->raise ();
  m_colorHighlighting->activateWindow ();
}

void MainWindow::on_actionMessage_averaging_triggered()
{
  if(m_msgAvgWidget == NULL) {
    m_msgAvgWidget.reset (new MessageAveraging {m_settings, m_config.decoded_text_font ()});

    // Connect signals from Message Averaging window
    connect (this, &MainWindow::finished, m_msgAvgWidget.data (), &MessageAveraging::close);
  }
  m_msgAvgWidget->showNormal();
  m_msgAvgWidget->raise();
  m_msgAvgWidget->activateWindow();
}

bool MainWindow::azimuth_and_km (QString const& grid, int& az, int& km) const
{
  auto const mine = m_config.my_grid ();
  // receivers may report 8 or 10 characters; the first 6 are enough here
  auto const theirs = grid.left (6);
  if (mine.length () < 4 || !theirs.contains (grid_regexp)) return false;
  double utch = 0.0;
  int nEl, nDmiles, nHotAz, nHotABetter;
  auto const my_grid = (mine + "      ").left (6).toLatin1 ();
  auto const his_grid = (theirs + "      ").left (6).toLatin1 ();
  azdist_ (const_cast<char *> (my_grid.constData ()), const_cast<char *> (his_grid.constData ()), &utch,
           &az, &nEl, &nDmiles, &km, &nHotAz, &nHotABetter, (fortran_charlen_t)6, (fortran_charlen_t)6);
  return true;
}

std::function<double (QString const&)> MainWindow::distance_to_grid () const
{
  return [this] (QString const& grid) {
    int az, km;
    return azimuth_and_km (grid, az, km) ? static_cast<double> (km) : -1.0;
  };
}

std::function<double (QString const&)> MainWindow::bearing_to_grid () const
{
  return [this] (QString const& grid) {
    int az, km;
    // the same spot has no direction
    return azimuth_and_km (grid, az, km) && km > 0 ? static_cast<double> (az) : -1.0;
  };
}

void MainWindow::on_actionOpen_triggered()                     //Open File
{
  if (decoderBusy () || m_wav_load_coordinator.isLoading ()) return;
  monitor (false);

  QString fname;
  fname=QFileDialog::getOpenFileName(this, "Open File", m_path,
                                     "WSJT Files (*.wav)", nullptr, Theme::fileDialogOptions ());
  if(!fname.isEmpty ()) {
    m_path=fname;
    // Native dialogs on Windows can return backslash-separated paths;
    // check both so baseName strips the directory either way.
    int i1=qMax(fname.lastIndexOf("/"), fname.lastIndexOf("\\"));
    QString baseName=fname.mid(i1+1);
    Theme::setState (&tx_status_label, State::Replay);
    tx_status_label.setText(" " + baseName + " ");
    m_diskData=true;
    on_stopButton_clicked();
    read_wav_file (fname);
  }
}

void MainWindow::read_wav_file (QString const& fname)
{
  if (jttyDrainInProgress()) return;
  if (m_wav_load_coordinator.isLoading ()) return;
  updateCallRosterCallAvailability ();

  // A delayed band selection would resume live monitoring during file playback.
  cancelDialSteps ();
  m_pendingModeRetune.cancel ();

  if (m_mode=="FT8" && (m_multithreadFT8 or m_operatingFrequency.rx ()>45000000)) {
    m_nDecodes=0;                  // reset the decodes counter
    ndecodes_label.setText("");
    earlyDecodeKeys.clear();
  }
  // call diskDat() when done
  int i0=fname.lastIndexOf("_");
  int i1=fname.indexOf(".wav");
  // Native dialogs on Windows can return backslash-separated paths; check
  // both so baseName (and so m_UTCdiskDateTime below) is derived from just
  // the filename either way.
  int i3=qMax(fname.lastIndexOf("/"), fname.lastIndexOf("\\"));
  QString baseName=fname.mid(i3+1);
  int i4=baseName.indexOf(".wav");
  m_nutc0=m_UTCdisk;
  if (i1-i3 > 13) {
    m_UTCdisk=baseName.mid(7, 6).toInt();
    // i4 is already an index into baseName (not fname), so compare it
    // against a plain threshold rather than subtracting i3 (an fname-
    // relative index) from it -- that mismatch made this check fail for
    // any file whose directory path was longer than a few characters,
    // even though baseName itself was perfectly valid.
    if (i4 > 6) {
      m_UTCdiskDateTime = QDateTime::fromString("20" + baseName.mid(0, 13) + "Z", "yyyyMMdd_hhmmsst").toUTC();
    } else {
      m_UTCdiskDateTime = QDateTime{};
    }
  } else {
    m_UTCdisk=fname.mid(i0+1,i1-i0-1).toInt();
    if (i0 > 6) {
      m_UTCdiskDateTime = QDateTime::fromString("20" + fname.mid(i0 - 6, 13) + "Z", "yyyyMMdd_hhmmsst").toUTC();
    } else {
      m_UTCdiskDateTime = QDateTime{};
    }
  }

  if (m_config.insert_blank() && !averagingEnabled ()) {   // insert blank line
    if(!fname.isEmpty ()) {
      bandActivityDisplay ()->insertLineSpacer("----- " + baseName + " -----");
    }
  }

  int const nsamples=m_TRperiod * RX_SAMPLE_RATE;
  int const sample_capacity=sizeof (dec_data.d2) / sizeof (dec_data.d2[0]);
  int const sample_limit=std::min (nsamples, sample_capacity);
  m_discardJttyWavLoad = false;
  m_wav_load_coordinator.start ([fname, sample_limit] {
    return std::make_shared<Radio::WavInputResult> (
        Radio::load_wav_input (fname, sample_limit));
  });
}

void MainWindow::wav_file_loaded ()
{
  if (m_discardJttyWavLoad || jttyDrainInProgress()) {
    m_discardJttyWavLoad = false;
    m_loopall = false;
    m_startAnother = false;
    m_bNoMoreFiles = false;
    m_diskData = false;
    updateCallRosterCallAvailability ();
    ui->DecodeButton->setChecked(false);
    return;
  }
  if (!m_valid) return;

  auto const result=m_wav_load_coordinator.result ();
  if (!result) return;
  m_receiveConsumer.invalidate ();
  m_referenceInput.reset ();

  {
    QMutexLocker lock {&dec_data_mutex ()};
    dec_data.params.nutc=result->nutc;
    dec_data.params.yymmdd=result->yymmdd;
    if (result->valid) {
      std::copy (result->samples.cbegin (), result->samples.cend (), dec_data.d2);
      dec_data.params.kin=result->frames;
      dec_data.params.newdat=1;
    } else {
      dec_data.params.kin=0;
      dec_data.params.newdat=0;
    }
  }
  m_dataAvailable = result->valid && result->frames > 0;
  if (result->valid) {
    beginDecoderInput ();
    // Opening another file supersedes retained audio even if monitoring resumes before decoding.
    if (!decoderBusy ()) m_decoderBackend->discardRetainedAudio ();
  }
  m_fileDateTime=result->fileDateTime;
  if (m_mode == "JTTY") {
    if (result->firstSampleUtc.isValid()) m_UTCdiskDateTime = result->firstSampleUtc;
    beginJttyDisk();
  }
  diskDat ();
  if (!m_valid) return;
}

void MainWindow::update_wav_file_actions ()
{
  auto const backendReady = !usesJt9Process () || m_decoderBackend->ready ();
  bool const enabled=!decoderBusy () && backendReady
    && !m_wav_load_coordinator.isLoading ();
  ui->actionOpen->setEnabled(enabled);
  ui->actionOpen_next_in_directory->setEnabled(enabled);
  ui->actionDecode_remaining_files_in_directory->setEnabled(enabled);
  ui->monitorButton->setEnabled(!m_wav_load_coordinator.isLoading ());
}

void MainWindow::on_actionOpen_next_in_directory_triggered()   //Open Next
{
  if(decoderBusy () || m_wav_load_coordinator.isLoading ()) return;
  monitor (false);
  int i,len;
  QFileInfo fi(m_path);
  QStringList list;
  list= fi.dir().entryList().filter(".wav",Qt::CaseInsensitive);
  for (i = 0; i < list.size()-1; ++i) {
    len=list.at(i).length();
    if(list.at(i)==m_path.right(len)) {
      int n=m_path.length();
      QString fname=m_path.replace(n-len,len,list.at(i+1));
      m_path=fname;
      // Native dialogs on Windows can return backslash-separated paths;
      // check both so baseName strips the directory either way.
      int i1=qMax(fname.lastIndexOf("/"), fname.lastIndexOf("\\"));
      QString baseName=fname.mid(i1+1);
      Theme::setState (&tx_status_label, State::Replay);
      tx_status_label.setText(" " + baseName + " ");
      m_diskData=true;
      read_wav_file (fname);
      if(m_loopall and (i==list.size()-2)) {
        m_loopall=false;
        m_bNoMoreFiles=true;
      }
      return;
    }
  }
}
//Open all remaining files
void MainWindow::on_actionDecode_remaining_files_in_directory_triggered()
{
  if(decoderBusy () || m_wav_load_coordinator.isLoading ()) return;
  m_loopall=true;
  on_actionOpen_next_in_directory_triggered();
}

void MainWindow::diskDat()                                   //diskDat()
{
  m_wideGraph->setDiskUTC(dec_data.params.nutc);
  if(dec_data.params.kin>0) {
    int k;
    int kstep=m_FFTSize;
    m_diskData=true;
    float db=m_config.degrade();
    float bw=m_config.RxBandwidth();
    if(db > 0.0) degrade_snr_(dec_data.d2,&dec_data.params.kin,&db,&bw);
    if (m_mode == "JTTY") {
      for (int first = 0; first < dec_data.params.kin; first += kstep) {
        dataSink(std::min(first + kstep, dec_data.params.kin));
        qApp->processEvents(QEventLoop::ExcludeUserInputEvents);
        if (!m_valid || m_mode != "JTTY" || !m_diskData || !jttyDiskActive()) { finishJttyDisk(); return; }
      }
      finishJttyDisk();
      finishDecodeUi();
      return;
    }
    for(int n=1; n<=m_hsymStop; n++) {                      // Do the waterfall spectra
      k=n*kstep;
      if(k > dec_data.params.kin) break;
      dataSink(k);
      qApp->processEvents();                                //Update the waterfall
      if (!m_valid) return;
    }
  } else {
    MessageBox::information_message(this, tr("No data read from disk. Wrong file format?"));
  }
}

//Delete ../save/*.wav
void MainWindow::on_actionDelete_all_wav_files_in_SaveDir_triggered()
{
  auto button = MessageBox::query_message (this, tr ("Confirm Delete"),
                                             tr ("Are you sure you want to delete all *.wav and *.c2 files in \"%1\"?")
                                             .arg (QDir::toNativeSeparators (m_config.save_directory ().absolutePath ())));
  if (MessageBox::Yes == button) {
    Q_FOREACH (auto const& file
               , m_config.save_directory ().entryList ({"*.wav", "*.c2"}, QDir::Files | QDir::Writable)) {
      m_config.save_directory ().remove (file);
    }
  }
}

void MainWindow::on_actionDownload_EME_Ephemeris_Chart_triggered()
{
  bool ok{false};
  qint32 nyear = QInputDialog::getInt(this,tr("EME Chart"),
       tr("Select Year"),QDate::currentDate().year(),2025,2040,1,&ok);
  if(ok) {
    QString URL="https://wsjt.sourceforge.io/EMEchart_2025.pdf";
    URL.replace("2025",QString::number(nyear));
    QDesktopServices::openUrl (QUrl {URL});
  }
}

void MainWindow::on_actionNone_triggered()                    //Save None
{
  m_saveDecoded=false;
  m_saveAll=false;
  ui->actionNone->setChecked(true);
  updateJttySavePolicy();
}

void MainWindow::on_actionSave_decoded_triggered()
{
  m_saveDecoded=true;
  m_saveAll=false;
  ui->actionSave_decoded->setChecked(true);
  updateJttySavePolicy();
}

void MainWindow::on_actionSave_all_triggered()                //Save All
{
  m_saveDecoded=false;
  m_saveAll=true;
  ui->actionSave_all->setChecked(true);
  updateJttySavePolicy();
}

void MainWindow::on_actionKeyboard_shortcuts_triggered()
{
  if (!m_shortcuts)
    {
      QFont font;
      font.setPointSize (10);
      m_shortcuts.reset (new HelpTextWindow {tr ("Keyboard Shortcuts"),
                                               Radio::HelpText::keyboardShortcuts(), font});
    }
  m_shortcuts->showNormal ();
  m_shortcuts->raise ();
}

void MainWindow::on_actionSpecial_mouse_commands_triggered()
{
  if (!m_mouseCmnds)
    {
      QFont font;
      font.setPointSize (10);
      m_mouseCmnds.reset (new HelpTextWindow {tr ("Special Mouse Commands"),
                                                Radio::HelpText::specialMouseCommands(), font});
    }
  m_mouseCmnds->showNormal ();
  m_mouseCmnds->raise ();
}


void MainWindow::freezeDecode(int n)                          //freezeDecode()
{
  if((n%100)==2) {
    if(m_mode=="FST4" and m_config.single_decode() and ui->sbFtol->value()>10) ui->sbFtol->setValue(10);
    on_DecodeButton_clicked (true);
  }
}


void MainWindow::msgAvgDecode2()
{
  on_DecodeButton_clicked (true);
}

void MainWindow::decode()                                       //decode()
{
  decode (Ft8MtdDecodeCoordinator::Stage::None);
}

void MainWindow::decode (Ft8MtdDecodeCoordinator::Stage ft8Stage,
                         qint64 ft8Period, quint64 liveFinalEpoch)
{
  if (ft8Period < 0) ft8Period = currentFt8DecodePeriod ();
  auto const scheduledFt8 = Ft8MtdDecodeCoordinator::Stage::None != ft8Stage;
  Ft8MtdDecodeCoordinator::Decision ft8Decision;
  if (scheduledFt8)
    {
      ft8Decision = m_ft8MtdDecodeCoordinator.request (
        ft8Stage, ft8Period, configuredFt8MtdEarlyStageCount (), decoderBusy ());
      reportFt8BackpressureDecision (ft8Decision, ft8Period);
      if (Ft8MtdDecodeCoordinator::Action::SkipEarly == ft8Decision.action)
        {
          ui->DecodeButton->setChecked (false);
          return;
        }
    }

  auto const deferFt8Final = scheduledFt8
    && (Ft8MtdDecodeCoordinator::Action::DeferFinal == ft8Decision.action
        || Ft8MtdDecodeCoordinator::Action::ReplaceFinal == ft8Decision.action);
  if(decoderBusy () && !deferFt8Final) {
    recoverDecoderAtBoundary ("decode cycle boundary", false);
    if (decoderBusy ()) {
      logDecoderBusyRequest("decode request");
      return;                        //Don't start decoder if it's already busy.
    }
  }
  if (usesJt9Process () && !m_decoderBackend->available ()
      && Ft8MtdDecodeCoordinator::Stage::Final != ft8Stage)
    {
      ui->DecodeButton->setChecked (false);
      showStatusMessage (tr ("Decoder is starting; decode request skipped."));
      return;
    }
  if (!m_dataAvailable || m_TRperiod == 0.0)
    {
      ui->DecodeButton->setChecked (false);
      return;
    }
  auto const retained = m_decoderBackend->retainedAudio ();
  if (usesJt9Process () && m_diskData && !retained.fromCurrentInput)
    {
      dec_data.params.newdat = true;
      dec_data.params.nagain = false;
    }
  if (m_mode == "FST4W" && !m_diskData && !dec_data.params.newdat)
    {
      ui->DecodeButton->setChecked (false);
      showStatusMessage (tr ("FST4W manual decoding is available only for WAV files."));
      return;
    }
  int const retainedMode = m_mode == "Q65" ? 66 : m_mode == "FST4" ? 240
    : m_mode == "FST4W" ? 241 : 0;
  if (retainedMode && !dec_data.params.newdat
      && !(retained.available && retained.mode == retainedMode
           && retained.period == int (m_TRperiod)))
    {
      ui->DecodeButton->setChecked (false);
      showStatusMessage (tr ("No completed %1 reception is available to decode again.").arg (m_mode));
      return;
    }
  if (usesJt9Process () && !dec_data.params.newdat && !retained.available)
    {
      dec_data.params.newdat = true;
      dec_data.params.nagain = false;
    }
  m_fetched=0;
  QDateTime now = QDateTime::currentDateTimeUtc ();
  if( m_dateTimeLastTX.isValid () ) {
    qint64 isecs_since_tx = m_dateTimeLastTX.secsTo(now);
    dec_data.params.lapcqonly= (isecs_since_tx > 300); 
  } else { 
    m_dateTimeLastTX = now.addSecs(-900);
    dec_data.params.lapcqonly=true;
  }
  if(m_diskData) {
    dec_data.params.lapcqonly=false;
  } else {
    dec_data.params.yymmdd=-1;
  }
  ui->DecodeButton->setChecked (true);
  if(!dec_data.params.nagain && m_diskData && m_TRperiod >= 60. && m_mode != "Q65"
      && m_mode != "FST4" && m_mode != "FST4W") {
    dec_data.params.nutc=dec_data.params.nutc/100;
  }
  if(dec_data.params.nagain==0 && dec_data.params.newdat==1 && (!m_diskData)) {
    if(m_mode=="Q65" and m_specOp==SpecOp::Q65_PILEUP) {
      m_q65PileupCopiedLastRxCall.clear();  // starting a decode pass over fresh audio
    }
    m_dateTimeSeqStart = qt_truncate_date_time_to (receiveDateTime (), m_TRperiod * 1.e3);
    if (m_receiveConsumer.periodStartUtcMs ())
      m_dateTime = m_dateTimeSeqStart.toString ("yyyy-MMM-dd hh:mm");
    auto t = m_dateTimeSeqStart.time ();
    dec_data.params.nutc = t.hour () * 100 + t.minute ();
    if (m_TRperiod < 60. || m_mode == "Q65" || m_mode == "FST4" || m_mode == "FST4W")
      {
        dec_data.params.nutc = dec_data.params.nutc * 100 + t.second ();
      }
  }

  if(m_nPick==1 and !m_diskData) {
    QDateTime t=receiveDateTime();
    int ihr=t.toString("hh").toInt();
    int imin=t.toString("mm").toInt();
    int isec=t.toString("ss").toInt();
    isec=isec - fmod(double(isec),m_TRperiod);
    dec_data.params.nutc=10000*ihr + 100*imin + isec;
  }
  if(m_nPick==2) dec_data.params.nutc=m_nutc0;
  dec_data.params.nQSOProgress = static_cast<int> (m_QSOProgress);
  dec_data.params.nfqso=m_wideGraph->rxFreq();
  dec_data.params.nftx = ui->TxFreqSpinBox->value ();
  qint32 depth {m_ndepth};
  if (!supportsAveraging ()) depth &= ~(16 | 128);
  if (!m_config.enable_VHF_features () || !m_modeControls.contains (ModeUiControl::IncludeCorrelation)) depth &= ~32;
  if (!m_modeControls.contains (ModeUiControl::ApDxCall)) depth &= ~64;
  dec_data.params.ndepth=depth;
  dec_data.params.n2pass=1;
  if(m_config.twoPass()) dec_data.params.n2pass=2;
  dec_data.params.nranera=m_config.ntrials();
  dec_data.params.naggressive=m_config.aggressive();
  dec_data.params.ndiskdat=0;
  if(m_diskData) dec_data.params.ndiskdat=1;
  dec_data.params.nfa=m_wideGraph->nStartFreq();

  dec_data.params.nfb=m_wideGraph->Fmax();
  if(m_mode=="FT8" and SpecOp::HOUND==m_specOp and !ui->cbRxAll->isChecked() and
     !m_config.superFox()) dec_data.params.nfb=1000;
  if(m_mode=="FT8" and SpecOp::FOX == m_specOp ) dec_data.params.nfqso=200;
  dec_data.params.b_even_seq=(dec_data.params.nutc%10)==0;
  dec_data.params.b_superfox=(m_config.superFox() and (SpecOp::FOX == m_specOp or SpecOp::HOUND == m_specOp));
  if(dec_data.params.b_superfox and dec_data.params.b_even_seq and m_ihsym<50) return;

  dec_data.params.ntol=ui->sbFtol->value ();
  if(m_mode=="FST4") {
    dec_data.params.ntol=ui->sbFtol->value();
    if(m_config.single_decode()) {
      dec_data.params.nfa=m_wideGraph->rxFreq() - ui->sbFtol->value();
      dec_data.params.nfb=m_wideGraph->rxFreq() + ui->sbFtol->value();
    } else {
      dec_data.params.nfa=ui->sbF_Low->value();
      dec_data.params.nfb=ui->sbF_High->value();
    }
  }
  if(m_mode=="FST4W") dec_data.params.ntol=ui->sbFST4W_FTol->value();
  if(dec_data.params.nutc < m_nutc0) m_RxLog = 1;       //Date and Time to file "ALL.TXT".
  if(dec_data.params.newdat==1 and !m_diskData) m_nutc0=dec_data.params.nutc;
  dec_data.params.nmode=9;
  if(m_mode=="JT65") dec_data.params.nmode=65;
  if(m_mode=="JT65") dec_data.params.ljt65apon = m_config.enable_VHF_features () &&
      m_modeControls.contains (ModeUiControl::ApJt65) &&
      ui->actionEnable_AP_JT65->isChecked ();
  if(m_mode=="Q65") dec_data.params.nmode=66;
  if(m_mode=="JT4") dec_data.params.nmode=4;
  if(m_mode=="FT8") dec_data.params.nmode=8;
  if(m_mode=="FT8") dec_data.params.lft8apon = m_modeControls.contains (ModeUiControl::ApFt8) &&
      ui->actionEnable_AP_FT8->isChecked ();
  if(m_mode=="FT8") dec_data.params.napwid=50;
  if(m_mode=="FT4") {
    dec_data.params.nmode=5;
  }
  if(m_mode=="FST4") dec_data.params.nmode=240;
  if(m_mode=="FST4W") dec_data.params.nmode=241;
  // The JT9 decoder reads its own spectra; bit 0x100 of ndepth asks it to
  // window them as symspec does for the "Low sidelobes" setting.
  dec_data.params.ndepth &= ~0x100;
  if(dec_data.params.nmode==9 && m_config.lowSidelobes()) dec_data.params.ndepth |= 0x100;
  dec_data.params.ntrperiod=m_TRperiod;
  dec_data.params.nsubmode=m_nSubMode;
  dec_data.params.minw=0;
  dec_data.params.nclearave=m_nclearave;
  if (m_mode == "JT65" && m_jt65ClearAveragesPending) dec_data.params.nclearave=1;
  if (m_mode == "Q65") {
    dec_data.params.nclearave = m_q65ClearAveragesPending ? 1 : 0;
  }
  if(dec_data.params.nclearave!=0 && m_mode != "Q65") {
    QFile f(m_config.temp_dir ().absoluteFilePath ("avemsg.txt"));
    f.remove();
  }
  dec_data.params.dttol=m_DTtol;
  dec_data.params.emedelay=0.0;
  if(m_config.decode_at_52s()) dec_data.params.emedelay=2.5;
  dec_data.params.minSync=operatingControl (ModeUiControl::Sync) ? m_minSync : 0;
  dec_data.params.nexp_decode=int(m_specOp);
  if(dec_data.params.nexp_decode==5) dec_data.params.nexp_decode=1;  //NA VHF, WW Digi, ARRL Digi contests
  if(dec_data.params.nexp_decode==8) dec_data.params.nexp_decode=1;  //and Q65 Pileup all use 4-character
  if(dec_data.params.nexp_decode==9) dec_data.params.nexp_decode=1;  //grid exchange
  if(m_mode=="Q65" && m_specOp==SpecOp::Q65_PILEUP) {
    dec_data.params.nexp_decode |= q65PileupDecodeFlag;
  }
  if(m_config.single_decode()) dec_data.params.nexp_decode += 32;
  if(m_config.enable_VHF_features()) dec_data.params.nexp_decode += 64;
  if(m_mode.startsWith("FST4")) dec_data.params.nexp_decode += 256*(ui->sbNB->value()+3);
  dec_data.params.max_drift=ui->sbMaxDrift->value();
  QString hisGrid;
  hisGrid=ui->dxGridEntry->text ();
  QString hisCall;
  hisCall=ui->dxCallEntry->text ();
    
  if(m_mode=="FT8" && m_multithreadFT8)
  {
    //FT8 block of parameters for multithreaded FT8 decoder
    dec_data.params.nstophint = 0;  // stophint should be false to avoid truncating decode process
    dec_data.params.nQSOProgress = static_cast<int> (m_QSOProgress);
    dec_data.params.nftx = ui->TxFreqSpinBox->value ();
    if(m_operatingFrequency.rx () < 30000000) dec_data.params.napwid=5; // FT8AP decoding bandwidth for 'mycall hiscall ???' and RRR,RR73,73 messages
    else if(m_operatingFrequency.rx () < 100000000) dec_data.params.napwid=15;
    else dec_data.params.napwid=50;
    dec_data.params.nmt=m_ft8threads;
    dec_data.params.ncandthin=m_ncandthin;
    dec_data.params.ndtcenter=0;  // ft8mod was 100 * ui->DTCenterSpinBox->value();
    if (m_ihsym==m_earlyDecode or m_ihsym==m_earlyDecode2) {
      dec_data.params.nft8cycles=2;
    } else {
      dec_data.params.nft8cycles=m_nFT8Cycles;
    }
    if(m_houndMode) { dec_data.params.nft8rxfsens=1; } else { dec_data.params.nft8rxfsens=m_nFT8RXfSens; }
    dec_data.params.nft4depth=m_nFT4depth;
    if(m_ft8Sensitivity==1) dec_data.params.lft8lowth=false;
    else  dec_data.params.lft8lowth=true;
    if(m_ft8Sensitivity==3) dec_data.params.lft8subpass=true;
    else dec_data.params.lft8subpass=false;
    dec_data.params.ltxing=(m_auto && (QDateTime::currentMSecsSinceEpoch()-m_mslastTX) < 26000) ? 1 : 0;  // ft8mdwas ( m_enableTx and jtdxTime etc.
    dec_data.params.lhideft8dupes=ui->actionHide_FT8_dupe_messages->isChecked() ? 1 : 0; //ft8md ui->actionHide_FT8_dupe_messages->isChecked() ? 1 : 0;
    dec_data.params.lhound=m_houndMode ? 1 : 0;
    dec_data.params.lcommonft8b=m_commonFT8b;    
    m_bMyCallStd=stdCall(m_config.my_callsign ()); //ft8md
    m_bHisCallStd=stdCall(m_hisCall); //ft8md
    dec_data.params.lmycallstd=m_bMyCallStd;
    dec_data.params.lhiscallstd=m_bHisCallStd;
    dec_data.params.lapmyc=m_lapmyc;
    dec_data.params.lmodechanged=false; // m_modeChanged ? 1 : 0; m_modeChanged=false;
    dec_data.params.lbandchanged=m_band_changed ? 1 : 0; // m_band_changed=false;
    dec_data.params.lmultinst=m_multInst ? 1 : 0;
    dec_data.params.lskiptx1=m_skipTx1 ? 1 : 0;
    dec_data.params.nlasttx=m_nlasttx;
    //ft8md dec_data.params.lforcesync=ui->syncButton->isChecked() && m_mode=="FT8";
    dec_data.params.ndecoderstart=m_ft8DecoderStart;
    dec_data.params.nsecbandchanged=m_nsecBandChanged; m_nsecBandChanged=0;
    dec_data.params.nhint=m_hint ? 1 : 0;
    dec_data.params.ndelay=m_delay;
    dec_data.params.nfqso=m_wideGraph->rxFreq();
    dec_data.params.ndepth=m_ndepth;
    dec_data.params.nranera=m_config.ntrials();
    dec_data.params.lmultift8=m_multithreadFT8; //ft8md
    dec_data.params.ntrials10=0; //ft8md was =m_config.ntrials10();
    dec_data.params.ntrialsrxf10=0; //ft8md was m_config.ntrialsrxf10();
    dec_data.params.nprepass=4; //ft8md was m_config.npreampass();
    dec_data.params.naggressive=1; //ft8md was m_config.aggressive();
    dec_data.params.nharmonicsdepth=0;  //ft8md was m_config.harmonicsdepth();
    dec_data.params.ntopfreq65=3000; //ft8md was m_config.ntopfreq65();
    dec_data.params.nsdecatt=1; //ft8md was m_config.nsingdecatt();
    dec_data.params.fmaskact=true; //ft8md was m_config.fmaskact();
    if (m_ihsym==m_earlyDecode or m_ihsym==m_earlyDecode2 or (m_specOp==SpecOp::HOUND && m_config.superFox())) {
      dec_data.params.lmultift8 = false; // use the standard FT8 decoder for early decoding step
      if (m_ihsym==m_earlyDecode2) dec_data.params.ndepth=2;
    }
//    qDebug() << "dec_data.params.lmultift8 is" << dec_data.params.lmultift8; //ft8md
    dec_data.params.ndiskdat=0;
    if(m_diskData) dec_data.params.ndiskdat=1;
    dec_data.params.nfa=m_wideGraph->nStartFreq();
    if(m_specOp==SpecOp::HOUND && !m_config.superFox() && !ui->cbRxAll->isChecked()) {
      dec_data.params.nfb=1000;
    } else {
      dec_data.params.nfb=m_wideGraph->Fmax();
    }
    dec_data.params.ntol=50; // this value is not being used
    dec_data.params.ntrperiod=int(m_TRperiod);
    dec_data.params.lwidedxcsearch=m_FT8WideDxCallSearch ? 1 : 0;
  }
  auto const dateTime = m_dateTime.toLatin1().leftJustified (sizeof dec_data.params.datetime, ' ', true);
  ::memcpy(dec_data.params.datetime, dateTime.constData (), sizeof dec_data.params.datetime);
  ::memcpy(dec_data.params.mycall, (m_config.my_callsign()+"            ").toLatin1(),12);
  
  ::memcpy(dec_data.params.mybcall, (Radio::base_callsign(m_config.my_callsign())+"            ").toLatin1(),12);
  ::memcpy(dec_data.params.hiscall,(hisCall+"            ").toLatin1(),12);
  if(hisCall.length()<3) { 
    hisCall.clear();
    ::memcpy(dec_data.params.hisbcall,(hisCall+"            ").toLatin1(),12); 
  } else {
    ::memcpy(dec_data.params.hisbcall,(Radio::base_callsign(hisCall)+"            ").toLatin1(),12);
  }
  ::memcpy(dec_data.params.hisgrid,(hisGrid+"      ").toLatin1(),6);    
  ::memcpy(dec_data.params.mygrid, (m_config.my_grid()+"      ").toLatin1(),6);
  
  if(!hisCall.isEmpty() && !m_auto && hisCall != m_lastloggedcall) dec_data.params.lenabledxcsearch=true;  //ft8md was && !m_enableTx
  else dec_data.params.lenabledxcsearch=false;

  if(m_mode=="MSK144" or m_bFast9) {
    float t0=m_t0;
    float t1=m_t1;
    m_fastDecodePending = true;
    qApp->processEvents();                                //Update the waterfall
    if(m_nPick > 0) {
      t0=m_t0Pick;
      t1=m_t1Pick;
    }
    narg[0]=dec_data.params.nutc;
    if(m_kdone>int(12000.0*m_TRperiod)) {
      m_kdone=int(12000.0*m_TRperiod);
    }
    narg[1]=m_kdone;
    narg[2]=m_nSubMode;
    narg[3]=dec_data.params.newdat;
    narg[4]=dec_data.params.minSync;
    narg[5]=m_nPick;
    narg[6]=1000.0*t0;
    narg[7]=1000.0*t1;
    narg[8]=2;                                //Max decode lines per decode attempt
    if(dec_data.params.minSync<0) narg[8]=50;
    if(m_mode=="JT9") narg[9]=102;            //Fast JT9
    if(m_mode=="MSK144") narg[9]=104;         //MSK144
    narg[10]=ui->RxFreqSpinBox->value();
    narg[11]=ui->sbFtol->value ();
    narg[12]=0;
    narg[13]=-1;
    narg[14]=m_config.aggressive();
    watcher3.setFuture (startFastDecode (dec_data.d2, &narg[0], m_TRperiod,
        dec_data.params.mycall, dec_data.params.hiscall));
  } else {
    decoder_params_t decoderParams;
    {
      QMutexLocker lock {&dec_data_mutex ()};
      decoderParams = dec_data.params;
    }
    m_decoderBackend->applySettings (decoderParams);
    if (deferFt8Final)
      {
        auto pending = capturePendingFt8MtdDecode (ft8Period, liveFinalEpoch);
        auto const action = m_ft8MtdDecodeCoordinator.deferFinal (std::move (pending));
        qWarning () << (Ft8MtdDecodeCoordinator::Action::ReplaceFinal == action
                         ? "Replacing pending FT8 final decode"
                         : "Deferring FT8 final decode")
                    << "period:" << ft8Period
                    << "backoffPeriods:" << m_ft8MtdDecodeCoordinator.skippedPeriods ();
        ui->DecodeButton->setChecked (false);
        updateDecodeControls ();
        return;
      }

    auto const publishResult = publishDecodeRequest (
      decoderParams.newdat, ft8Stage, ft8Period);
    if (DecodePublishResult::Published == publishResult && liveFinalEpoch)
      networkFinalSubmitted (liveFinalEpoch, decoderParams.nzhsym);
    if (DecodePublishResult::Published == publishResult && m_mode == "JT65")
      m_jt65ClearAveragesPending = false;
    if (DecodePublishResult::Published == publishResult && m_mode == "Q65") {
      m_q65ClearAveragesPending = false;
    }
    if (DecodePublishResult::Published == publishResult && scheduledFt8)
      {
        if (m_ft8MtdDecodeCoordinator.published (ft8Stage, ft8Period))
          {
            reportFt8BackpressureRecovery (ft8Period);
          }
        emitFt8DecoderInvocation (decoderParams);
      }
    if (DecodePublishResult::Published != publishResult)
      {
        ui->DecodeButton->setChecked (false);
        if (DecodePublishResult::Unavailable == publishResult
            && Ft8MtdDecodeCoordinator::Stage::Final == ft8Stage)
          {
            auto pending = capturePendingFt8MtdDecode (ft8Period, liveFinalEpoch);
            m_ft8MtdDecodeCoordinator.deferFinal (std::move (pending));
            qWarning () << "Deferring FT8 final decode while decoder starts"
                        << "period:" << ft8Period;
            updateDecodeControls ();
          }
        if (DecodePublishResult::Failed == publishResult)
          {
            m_ft8MtdDecodeCoordinator.publicationFailed (ft8Stage, ft8Period);
            requestDecoderRestart ("decode publication failed");
          }
      }
    }
  if((m_mode=="FT4" or (m_mode=="FT8" and m_ihsym==41) or m_diskData) and
     m_ActiveStationsWidget != NULL) {
    if(m_mode!="Q65") m_ActiveStationsWidget->erase();  //TEMP
  }
}

#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
bool MainWindow::liveAudioTestStallDecoder ()
{
  if (!m_automated_test || !m_decoderBackend->available ()) return false;
  handleDecoderFailure ({DecoderBackend::Failure::Kind::Unresponsive, {}, 0, false, {}, {}});
  return true;
}

bool MainWindow::startWavDecodeTest (QString const& path)
{
  auto const fixtureMode = ((m_mode == QStringLiteral ("JT4")
                            || m_mode == QStringLiteral ("JT9")
                            || m_mode == QStringLiteral ("JT65")
                            || m_mode == QStringLiteral ("Q65")) && m_TRperiod == 60.0)
    || (m_mode == QStringLiteral ("FST4") && m_TRperiod == 15.0)
    || (m_mode == QStringLiteral ("FST4W") && m_TRperiod == 120.0);
  if (!m_automated_test || !m_config.is_dummy_rig ()
      || !fixtureMode || m_nSubMode != 0 || m_bFast9 || m_bFastMode
      || decoderBusy () || !decoderBackendRunning ()
      || !ui->actionOpen->isEnabled () || m_wav_load_coordinator.isLoading ())
    return false;
  monitor (false);
  m_path = path;
  m_diskData = true;
  on_stopButton_clicked ();
  read_wav_file (path);
  return true;
}

bool MainWindow::configureLiveAudioTestDecodeRange ()
{
  // FT8's 1500/2048 Hz bins make 956 pixels at 4 bins/pixel span 200-3000 Hz.
  m_wideGraph->setFrequencyScale (liveAudioTestDecodeLowFrequency (), 4, 956);
  return m_wideGraph->nStartFreq () == liveAudioTestDecodeLowFrequency ()
    && m_wideGraph->Fmax () == liveAudioTestDecodeHighFrequency ();
}

bool MainWindow::prepareLiveAudioTestFt8InputCompletion ()
{
  if (!m_automated_test || m_mode != QStringLiteral ("FT8")) return false;
  m_liveAudioTestPendingFt8FinalPeriod = -1;
  m_liveAudioTestAwaitFt8InputCompletion = true;
  m_liveAudioTestFt8InputComplete = false;
  return true;
}

bool MainWindow::configureLiveAudioTestHandoff ()
{
  if (!m_automated_test || m_mode != "FT8") return false;
  m_multithreadFT8 = true;
  m_ft8DecoderStart = 3;
  m_delay = 0;
  fixStop ();
  return m_hsymStop == 49;
}

QString MainWindow::completeLiveAudioTestFt8Input (qint64 frames)
{
  auto const expectedInputFrames =
    static_cast<qint64> (DecoderIpc::Ft8SampleCount)
    * static_cast<qint64> (m_downSampleFactor);
  if (!m_automated_test || !m_liveAudioTestAwaitFt8InputCompletion
      || frames != expectedInputFrames)
    {
      return tr ("FT8 input completion was rejected: automated=%1 awaiting=%2 frames=%3.")
        .arg (m_automated_test)
        .arg (m_liveAudioTestAwaitFt8InputCompletion)
        .arg (frames);
    }

  if (!QMetaObject::invokeMethod (
        m_detector, "flushBufferedFrames", Qt::BlockingQueuedConnection,
        Q_ARG (qint64, DecoderIpc::Ft8SampleCount)))
    {
      return tr ("Unable to flush the final FT8 audio block.");
    }

  // The flush transfers its final owned block through the ordinary queued
  // handoff. Complete that delivery before this test-only completeness check.
  QCoreApplication::sendPostedEvents (this, QEvent::MetaCall);

  {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data.params.kin != DecoderIpc::Ft8SampleCount)
      {
        return tr ("FT8 input completed with %1 of %2 samples in the decode buffer.")
          .arg (dec_data.params.kin)
          .arg (DecoderIpc::Ft8SampleCount);
      }
  }

  m_liveAudioTestFt8InputComplete = true;
  if (m_liveAudioTestPendingFt8FinalPeriod >= 0)
    {
      auto const period = m_liveAudioTestPendingFt8FinalPeriod;
      m_liveAudioTestPendingFt8FinalPeriod = -1;
      m_liveAudioTestAwaitFt8InputCompletion = false;
      m_liveAudioTestFt8InputComplete = false;
      decode (Ft8MtdDecodeCoordinator::Stage::Final, period);
    }
  return {};
}

QString MainWindow::checkLiveAudioTestOutputFaults ()
{
  if (!m_automated_test || !qobject_cast<FixtureSoundOutput *> (m_soundOutput)
      || m_transmitting || m_tune || m_auto || m_tx_when_ready
      || ptt0Timer.isActive () || ptt1Timer.isActive ())
    return tr ("Output fault checks require an idle synthetic output.");

  bool const guiTimerActive = m_guiTimer.isActive ();
  m_guiTimer.stop ();
  auto const savedBeacon = m_beaconTxController;
  QObject scope;
  connect (&scope, &QObject::destroyed, this, [this, guiTimerActive, savedBeacon] {
    m_beaconTxController = savedBeacon;
    m_tx_when_ready = false;
    m_hamlibTxActive = false;
    m_networkTxDrainPending = false;
    ++m_networkTxDrainEpoch;
    m_transmitting = false;
    m_tune = false;
    m_auto = false;
    g_iptt = 0;
    ptt1Timer.stop ();
    ptt0Timer.stop ();
    tuneATU_Timer.stop ();
    tuneButtonTimer.stop ();
    m_txEvidenceSession = {};
    m_pendingTxStopReason = TxEvidence::TxStopReason::NormalEnd;
    ui->autoButton->setChecked (false);
    ui->tuneButton->setChecked (false);
    if (guiTimerActive) m_guiTimer.start (100);
  });
  int stopRequests {0};
  int pttReleaseCallbacks {0};
  connect (this, &MainWindow::endTransmitMessage, &scope,
           [&stopRequests] {++stopRequests;});
  connect (&ptt0Timer, &QTimer::timeout, &scope,
           [&pttReleaseCallbacks] {++pttReleaseCallbacks;});

  auto waitForPttRelease = [this] {
    if (!ptt0Timer.isActive ()) return;
    QEventLoop wait;
    connect (&ptt0Timer, &QTimer::timeout, &wait, &QEventLoop::quit);
    QTimer::singleShot (2000, &wait, &QEventLoop::quit);
    wait.exec ();
  };
  auto deliver = [this] (TxEvidence::TxOutputError const& fault,
                         bool expectDialog, bool expectStopped) -> QString {
    QEventLoop loop;
    QTimer dialogPoll;
    QTimer deadline;
    deadline.setSingleShot (true);
    QString failure;
    bool delivered {false};
    bool sawDialog {false};
    auto checkDialog = [&] {
      auto * box = qobject_cast<QMessageBox *> (QApplication::activeModalWidget ());
      if (!box || box->informativeText () != fault.message) return;
      sawDialog = true;
      if (!expectDialog)
        failure = tr ("A stale output fault opened a dialog.");
      else if (expectStopped
               && (m_transmitting || m_tune || m_auto || m_tx_when_ready
                   || ptt1Timer.isActive () || tuneATU_Timer.isActive ()
                   || m_txEvidenceSession.isValid () || g_iptt != 0))
        failure = tr ("Output fault cleanup did not precede its dialog.");
      else if (!expectStopped && !m_transmitting)
        failure = tr ("A timed output underrun stopped transmission.");
      box->accept ();
      loop.quit ();
    };
    connect (&dialogPoll, &QTimer::timeout, &loop, checkDialog);
    connect (&deadline, &QTimer::timeout, &loop, [&] {
      failure = tr ("Timed out while delivering an output fault.");
      checkDialog ();
      if (QApplication::activeModalWidget ()) QCoreApplication::exit (1);
      loop.quit ();
    });
    connect (m_soundOutput, &AudioOutputSink::error, &loop,
             [&] (TxEvidence::TxOutputError const& received) {
      if (received.message != fault.message) return;
      delivered = true;
      if (!expectDialog) loop.quit ();
    }, Qt::QueuedConnection);
    auto * output = m_soundOutput;
    QMetaObject::invokeMethod (output, [output, fault] {
      Q_EMIT output->error (fault);
    }, Qt::QueuedConnection);
    dialogPoll.start (5);
    deadline.start (2000);
    loop.exec ();
    if (failure.isEmpty () && (!delivered || sawDialog != expectDialog))
      failure = tr ("Output fault notification did not follow its expected route.");
    return failure;
  };

  for (auto const& scenario : {QStringLiteral ("pending"), QStringLiteral ("timed"),
                               QStringLiteral ("tune")})
    {
      beginTxEvidenceSession ();
      beginTxEvidenceGeneration ();
      TxEvidence::TxPlaybackContext const context {
        m_txEvidenceSourceSession, m_txEvidenceGeneration};
      m_transmitting = scenario != "pending";
      m_tx_when_ready = scenario == "pending";
      m_tune = scenario == "tune";
      m_auto = !m_tune;
      ui->autoButton->setChecked (m_auto);
      ui->tuneButton->setChecked (m_tune);
      g_iptt = 1;
      if (m_tx_when_ready) ptt1Timer.start (10000);
      if (m_tune) tuneATU_Timer.start (10000);
      auto const stopsBefore = stopRequests;
      auto const releasesBefore = pttReleaseCallbacks;
      TxEvidence::TxOutputError const fault {
        context, TxEvidence::TxBackendError::Fatal,
        QStringLiteral ("Synthetic output fault preflight: ") + scenario};
      auto error = deliver (fault, true, true);
      if (!error.isEmpty ()) return error;
      if (stopRequests != stopsBefore + 1)
        return tr ("A terminal output fault did not request exactly one source stop.");
      error = deliver (fault, false, true);
      if (!error.isEmpty ()) return error;
      waitForPttRelease ();
      if (stopRequests != stopsBefore + 1 || pttReleaseCallbacks != releasesBefore + 1
          || ptt0Timer.isActive ())
        return tr ("A duplicate output fault repeated or prevented PTT release.");
    }

  beginTxEvidenceSession ();
  beginTxEvidenceGeneration ();
  m_transmitting = true;
  g_iptt = 1;
  TxEvidence::TxPlaybackContext const current {
    m_txEvidenceSourceSession, m_txEvidenceGeneration};
  auto const stopsBefore = stopRequests;
  TxEvidence::TxOutputError fault {current, TxEvidence::TxBackendError::Fatal,
                                  QStringLiteral ("Synthetic stale output fault preflight")};
  fault.context.generation = TxEvidence::TxGeneration {current.generation.value () - 1};
  auto error = deliver (fault, false, false);
  if (!error.isEmpty ()) return error;
  if (!m_transmitting || stopRequests != stopsBefore)
    return tr ("A stale output fault affected the current transmission.");
  fault = {current, TxEvidence::TxBackendError::Underrun,
           QStringLiteral ("Synthetic timed underrun preflight")};
  error = deliver (fault, true, false);
  if (!error.isEmpty ()) return error;
  if (!m_transmitting || stopRequests != stopsBefore)
    return tr ("A timed underrun requested source cancellation.");
  fault = {current, TxEvidence::TxBackendError::Open,
           QStringLiteral ("Synthetic startup output fault preflight")};
  error = deliver (fault, true, true);
  if (!error.isEmpty ()) return error;

  // A normal network stop has ended modulation but still owns PTT until the sink drains.
  waitForPttRelease ();
  if (ptt0Timer.isActive ()) return tr ("Timed out releasing synthetic PTT.");
  bool sawQuickStop = false;
  auto quickStopConn = connect (this, &MainWindow::endTransmitMessage, &scope,
                                [&sawQuickStop] (bool quick) { if (quick) sawQuickStop = true; });
  beginTxEvidenceSession ();
  beginTxEvidenceGeneration ();
  monitor (false);
  m_hamlibTxActive = true;
  m_networkTxDrainPending = true;
  auto const epoch = ++m_networkTxDrainEpoch;
  ui->tuneButton->setChecked (true);
  on_tuneButton_clicked (true);
  if (m_tune || ui->tuneButton->isChecked () || m_monitoring)
    return tr ("Tune interrupted a pending network audio drain.");
  if (startTx2 ())
    return tr ("startTx2 dispatched playback during a pending network audio drain.");
  completeNetworkTxDrain (epoch - 1);
  if (expireNetworkTxDrain (epoch - 1) || !m_networkTxDrainPending || m_monitoring)
    return tr ("A stale completion ended the current network audio drain.");
  // Shutdown must fence pending drain completions and expiry without resuming Monitor.
  m_closing = true;
  completeNetworkTxDrain (epoch);
  auto const expiredWhileClosing = expireNetworkTxDrain (epoch);
  m_closing = false;
  if (expiredWhileClosing || !m_networkTxDrainPending || m_monitoring)
    return tr ("Drain callbacks ran while the window was closing.");
  // A direct stopTx must cancel any pending delayed start and use quick close on abnormal Hamlib stop.
  m_tx_when_ready = true;
  ptt1Timer.start (10000);
  auto const releasesBefore = pttReleaseCallbacks;
  if (!expireNetworkTxDrain (epoch) || !m_monitoring || m_networkTxDrainPending
      || !ptt0Timer.isActive () || !networkTxStopping () || m_txEvidenceSession.isValid ()
      || m_tx_when_ready || ptt1Timer.isActive () || !sawQuickStop)
    return tr ("Network audio expiry did not cancel delayed start, quick-stop, restore RX and schedule PTT release.");
  disconnect (quickStopConn);
  completeNetworkTxDrain (epoch);
  if (expireNetworkTxDrain (epoch)) return tr ("Network audio expiry ran twice.");

  // A delayed source commit may outlive its session while a beacon plan awaits
  // source acceptance; it must remain diagnostic evidence only.
  m_beaconTxController.enterMode (1000);
  m_beaconTxController.setAutoEnabled (true);
  m_beaconTxController.observeUtc (100);
  for (auto const& action : m_beaconTxController.receiveCompleted ())
    if (action.kind == BeaconTx::ActionKind::RequestScheduleProposal)
      {
        BeaconTx::ScheduleProposal proposal;
        proposal.disposition = BeaconTx::Disposition::Transmit;
        m_beaconTxController.proposalDelivered (action.planId, proposal);
      }
  m_beaconTxController.observeUtc (1100);
  m_beaconTxController.txStartRequested ();
  m_beaconTxController.txStartResult (m_beaconTxController.txPlanId (), true);
  if (m_beaconTxController.txLifecycle () != BeaconTx::TxLifecycle::StartRequested)
    return tr ("Unable to stage a pending beacon source commit.");
  TxEvidence::TxStartSnapshot snapshot;
  snapshot.session_id = current.session_id;
  snapshot.generation = current.generation;
  snapshot.mode = QStringLiteral ("WSPR");
  snapshot.sample_rate_hz = TX_SAMPLE_RATE;
  recordTxSourceCommit (snapshot);
  if (m_beaconTxController.txLifecycle () != BeaconTx::TxLifecycle::StartRequested)
    return tr ("A stopped source commit marked a beacon transmission as started.");
  m_beaconTxController = savedBeacon;

  QEventLoop drained;
  QPointer<QEventLoop> drainGuard {&drained};
  QMetaObject::invokeMethod (m_soundOutput, [drainGuard] {
    if (drainGuard) QMetaObject::invokeMethod (drainGuard, "quit", Qt::QueuedConnection);
  }, Qt::QueuedConnection);
  QTimer deadline;
  deadline.setSingleShot (true);
  connect (&deadline, &QTimer::timeout, &drained, &QEventLoop::quit);
  deadline.start (2000);
  drained.exec ();
  if (!deadline.isActive ()) return tr ("Timed out draining synthetic output stop requests.");
  waitForPttRelease ();
  if (pttReleaseCallbacks != releasesBefore + 1 || networkTxStopping () || m_hamlibTxActive)
    return tr ("Network audio expiry did not finish PTT release exactly once.");

  // Rapid Tune re-enable while Tune is still stopping must be rejected independently
  // of networkTxStopping().
  if (networkTxStopping () || m_tune || ptt0Timer.isActive ())
    return tr ("Expected idle TX state before checking tuneButtonTimer guard.");
  tuneButtonTimer.start (250);
  ui->tuneButton->setChecked (true);
  on_tuneButton_clicked (true);
  auto const rejectedDuringTuneStop = !m_tune && !ui->tuneButton->isChecked ();
  tuneButtonTimer.stop ();
  if (!rejectedDuringTuneStop)
    return tr ("Tune re-enabled while tuneButtonTimer was still active.");

  // Late FST4W-120 silentPrefix after FST4-1800 must refresh m_hsymStop, dial frequency,
  // and m_referenceInput; stale queued silentPrefix blocks must be ignored in JTTY mode.
  {
    auto const savedMode = m_mode;
    auto const savedPeriod = m_TRperiod;
    auto const savedStop = m_hsymStop;
    auto const savedDial = m_dialFreqRxWSPR;
    auto const savedIhsym = m_ihsym;
    auto const savedFft = m_FFTSize;
    auto const savedDisk = m_diskData;
    auto const savedTci = m_tci_audio;
    m_FFTSize = 3456;
    m_diskData = false;
    m_tci_audio = false;
    auto makePrefix = [] (int prefixSamples, int periodFrames) {
      auto const ep = receiveAudioEpochCounter ().fetch_add (1, std::memory_order_relaxed) + 1;
      auto source = std::make_shared<ReceiveAudioSourceState> ();
      source->epoch = ep;
      source->frames = prefixSamples;
      auto block = std::make_shared<ReceiveAudioBlock> ();
      block->epoch = ep;
      block->start = 0;
      block->periodFrames = periodFrames;
      block->periodStartUtcMs = 1800000;
      block->silentPrefix = prefixSamples;
      block->source = source;
      return ReceiveAudio {std::move (block)};
    };
    m_mode = QStringLiteral ("FST4W");
    m_TRperiod = 120;
    m_hsymStop = 6232; // stale FST4-1800 stop
    m_dialFreqRxWSPR = m_operatingFrequency.rx () + 1000;
    m_ihsym = 0;
    handleReceiveAudio (makePrefix (347 * 3456, 120 * RX_SAMPLE_RATE));
    int const expectedFst4wStop = m_config.decode_at_52s () ? 396 : 387;
    bool const fst4wOk = (m_hsymStop == expectedFst4wStop && m_ihsym == 347
                          && m_dialFreqRxWSPR == m_operatingFrequency.rx ());
    QVector<QPair<int, int>> refCalls;
    m_referenceInput.consume (dec_data.d2, 348 * 3456, 2, [&] (short * ptr, int count) {
      refCalls.append ({int (ptr - dec_data.d2), count});
    });
    bool const refPrefixSkipped = (refCalls.size () == 2
                                   && refCalls[0] == qMakePair (0, 0)
                                   && refCalls[1] == qMakePair (347 * 3456, 3456));
    m_mode = QStringLiteral ("JTTY");
    m_ihsym = 12;
    handleReceiveAudio (makePrefix (200 * 3456, 120 * RX_SAMPLE_RATE));
    bool const jttyIgnored = (m_ihsym == 12);
    m_receiveConsumer.invalidate ();
    m_referenceInput.reset ();
    m_mode = savedMode;
    m_TRperiod = savedPeriod;
    m_hsymStop = savedStop;
    m_dialFreqRxWSPR = savedDial;
    m_ihsym = savedIhsym;
    m_FFTSize = savedFft;
    m_diskData = savedDisk;
    m_tci_audio = savedTci;
    if (!fst4wOk)
      return tr ("FST4W-120 silentPrefix did not refresh stale m_hsymStop or dial frequency.");
    if (!refPrefixSkipped)
      return tr ("MainWindow silentPrefix did not advance m_referenceInput past skipped silence.");
    if (!jttyIgnored)
      return tr ("JTTY mode did not ignore a queued silentPrefix block.");
  }
  return {};
}

MainWindow::LiveAudioTestFt8TransmitRequest
MainWindow::startLiveAudioTestFt8Transmit (qint64 targetPeriodStartMs)
{
  if (!m_automated_test || m_mode != QStringLiteral ("FT8"))
    {
      std::cerr << "FT8 TX loopback trigger rejected: automated="
                << m_automated_test << " mode=" << m_mode.toStdString ()
                << std::endl;
      return {};
    }

  if (!m_transmitting)
    {
      g_iptt = 1;
      m_iptt0 = 0;
      guiUpdate ();
    }
  if (!m_transmitting)
    {
      std::cerr << "FT8 TX loopback could not arm transmission: g_iptt="
                << g_iptt << " m_iptt0=" << m_iptt0
                << " message=" << m_currentMessage.toStdString ()
                << " generated_error=" << m_generated_message_error
                << std::endl;
      return {};
    }

  // The fixture has no rig backend, so release the generated waveform at the
  // same seam normally reached after the rig acknowledges PTT.
  m_liveAudioTestFt8StartWindowOpenMs = targetPeriodStartMs;
  m_liveAudioTestFt8StartWindowCloseMs = targetPeriodStartMs + 499;
  m_liveAudioTestFt8StartSessionId = -1;
  m_liveAudioTestFt8StartGeneration = -1;
  m_tx_when_ready = false;
  ptt1Timer.stop ();
  auto const dispatched = startTx2 ();
  m_liveAudioTestFt8StartWindowOpenMs = -1;
  m_liveAudioTestFt8StartWindowCloseMs = -1;
  if (!dispatched)
    {
      return {};
    }
  return {m_liveAudioTestFt8StartSessionId,
          m_liveAudioTestFt8StartGeneration};
}

QString MainWindow::liveAudioTestFt8BackpressureDiagnostics () const
{
  return QString {"degraded=%1 pending_final=%2 backoff_periods=%3 "
                  "next_probe_period=%4 owner=%5 "}
    .arg (m_ft8MtdDecodeCoordinator.degraded ())
    .arg (m_ft8MtdDecodeCoordinator.hasPending ())
    .arg (m_ft8MtdDecodeCoordinator.skippedPeriods ())
    .arg (m_ft8MtdDecodeCoordinator.nextProbePeriod ())
    .arg (static_cast<int> (m_decodeOwner))
    + m_decoderBackend->diagnostics ()
    + QString {" decoder_elapsed_ms=%1 decoder_idle_ms=%2"}
    .arg (decoderDiagnosticElapsedMs ())
    .arg (decoderDiagnosticIdleMs ());
}
#endif

void::MainWindow::fast_decode_done()
{
  if (m_fastDecodePending) return;
  float t,tmax=-99.0;
  dec_data.params.nagain=false;
  dec_data.params.ndiskdat=false;
  for(int i=0; i<100 && m_msg[i][0]; i++) {
    QString message=QString::fromLatin1(m_msg[i], 80);
    m_msg[i][0]=0;
    if(message.length()>80) message=message.left (80);
    if(narg[13]/8==narg[12]) message=message.trimmed().replace("<...>",m_calls);

    //Left (Band activity) window
    DecodedText decodedtext {message.replace (QChar::LineFeed, "")};
    if (!m_diskData) m_decodedGridHistory.observe(decodedtext);
    auto const& sender = decodedtext.fields ().sender;
    auto const hidden = hiddenDecodePresentation (decodedtext, sender, m_config.my_callsign ());
    bool const effectiveHidden = hidden.hidden;
    bool const hiddenForAlerts = hidden.muteAlerts;
    bool const hideStationRow = hidden.suppress;
    if(!m_bFastDone) {
      bool const displayed = !hideStationRow
        && bandActivityDisplay ()->displayDecodedText (decodedtext, m_config.my_callsign (), m_mode, m_config.DXCC (),
           m_logBook, m_currentBandPeriod, m_config.ppfx (), false, false, 0.0, false, -99, "",
           m_muted || hiddenForAlerts, nullptr, true, {}, !hiddenForAlerts, {}, hiddenForAlerts);
      if (displayed && effectiveHidden)
        bandActivityDisplay ()->highlight_callsign (sender, Theme::Text::Blocked, true);
      if (displayed)
        ui->lh_decodes_widget->restoreHorizontalScroll ();
      else if (hideStationRow)
        recordHiddenDecode (decodedtext, nominalRxBand (), m_mode,
                            hiddenStationReason (hidden.entry), true, hidden.caller, m_diskData);
    }

    t=decodedtext.dt();
    if(t>tmax) {
      tmax=t;
      m_bDecoded=true;
    }
    postDecode (true, decodedtext.string ());
    write_all("Rx",message);

    if(m_mode=="JT9" or m_mode=="MSK144") {
// find and extract any report for myCall
      bool stdMsg = decodedtext.report(m_baseCall,
                    Radio::base_callsign(ui->dxCallEntry->text()), m_rptRcvd);

// extract details and send to PSKreporter
      if (stdMsg) pskPost (decodedtext);
    }
    if (tmax >= 0.0 && (!m_config.builtin_decode_rules ().skips_station (sender) || isActiveQsoPartner (sender)))
      auto_sequence (decodedtext, ui->sbFtol->value (), ui->sbFtol->value ());
  }
  m_startAnother=m_loopall;
  m_nPick=0;
  ui->DecodeButton->setChecked (false);
  m_bFastDone=false;
}

void MainWindow::failDecoderStartup (QString const& reason)
{
  m_valid = false;
  updateDecodeControls ();
  auto const detail = m_decoderBackend->failureDetail (reason);
  qCritical () << "Decoder startup failed:" << detail;
  Q_EMIT decoderBackendFailed (detail);
  QTimer::singleShot (0, this, SLOT (close ()));
  if (!m_automated_test)
    MessageBox::critical_message (this, tr ("Decoder Error"), detail);
}

void MainWindow::handleDecoderFailure (DecoderBackend::Failure const& failure)
{
  m_bestSP.failRequest ();
  using Kind = DecoderBackend::Failure::Kind;
  switch (failure.kind)
    {
    case Kind::StartError:
      if (m_closing || !m_valid) return;
      failDecoderStartup (failure.reason);
      return;
    case Kind::StartExit:
      if (m_closing || !m_valid) return;
      failDecoderStartup (tr ("The decoder exited before completing its startup handshake (code %1).")
                            .arg (failure.code));
      return;
    case Kind::StartTimeout:
      failDecoderStartup (tr ("The decoder did not complete its startup handshake within five seconds."));
      return;
    case Kind::HandshakeInvalid:
      failDecoderStartup (tr ("The decoder reported an incompatible or unexpected startup handshake (version %1).")
                            .arg (failure.code));
      return;
    case Kind::HandshakeRefused:
      failDecoderStartup (tr ("The decoder rejected the shared-memory contract: %1.")
                            .arg (failure.reason));
      return;
    case Kind::HandshakeMalformed:
      failDecoderStartup (tr ("The decoder reported a malformed or out-of-order startup handshake."));
      return;
    case Kind::ProcessError:
      if (m_closing || !m_valid) return;
      Q_EMIT decoderBackendFailed (m_decoderBackend->failureDetail (failure.reason));
      subProcessError (failure.program, failure.arguments,
                       m_decoderBackend->failureDetail (failure.reason));
      return;
    case Kind::Exit:
      {
        if (m_closing || !m_valid) return;
        auto const failed = subProcessFailed (
          failure.program, failure.arguments, failure.code,
          failure.crashed ? QProcess::CrashExit : QProcess::NormalExit,
          m_decoderBackend->diagnosticsTail ());
        if (!failed && m_valid)
          {
            MessageBox::critical_message (this, tr ("Decoder Error"),
                                          tr ("The decoder subprocess exited unexpectedly."));
          }
        if (m_valid)
          {
            Q_EMIT decoderBackendFailed (
              tr ("jt9 exited unexpectedly with code %1.").arg (failure.code));
            m_valid = false;          // ensures exit if still
                                      // constructing
            QTimer::singleShot (0, this, SLOT (close ()));
          }
      }
      return;
    case Kind::StopFailed:
      MessageBox::critical_message (this, tr ("Decoder Error"),
                                    tr ("The decoder subprocess could not be stopped."));
      m_valid = false;
      QTimer::singleShot (0, this, SLOT (close ()));
      return;
    case Kind::StateUnavailable:
      m_valid = false;
      QTimer::singleShot (0, this, SLOT (close ()));
      return;
    case Kind::Unresponsive:
      requestDecoderRestart ("decoder hard timeout");
      return;
    }
}

DecodeOperatingContext MainWindow::currentDecodeOperatingContext () const
{
  // WAV input is independent of the live period retained across a dial change.
  auto const periodFrequency = !m_diskData && m_freqNominalPeriod ? m_freqNominalPeriod
                                                                 : m_operatingFrequency.rx ();
  auto const periodBand = m_diskData || m_currentBandPeriod.isEmpty ()
    ? m_config.bands ()->find (periodFrequency) : m_currentBandPeriod;
  DecodeOperatingContext context;
  context.mode = m_mode;
  context.specOp = m_specOp;
  context.periodFrequency = periodFrequency;
  context.band = periodBand;
  context.sequenceStart = m_dateTimeSeqStart;
  context.trPeriod = m_TRperiod;
  context.submode = m_nSubMode;
  context.diskData = m_diskData;
  context.multithreadFt8 = m_multithreadFT8;
  context.ft8DecoderStart = m_ft8DecoderStart;
  context.ft8ThreadCount = m_ft8threads;
  context.decodeDepth = m_ndepth;
  context.ft8Cycles = m_nFT8Cycles;
  context.ft8Sensitivity = m_ft8Sensitivity;
  context.ft8RxFrequencySensitivity = m_nFT8RXfSens;
  context.decodeLowFrequency = m_wideGraph->nStartFreq ();
  context.decodeHighFrequency = m_wideGraph->Fmax ();
  context.ft8WideDxCallSearch = m_FT8WideDxCallSearch;
  context.hideFt8DuplicateMessages = ui->actionHide_FT8_dupe_messages->isChecked ();
  context.ft8ApEnabled = ui->actionEnable_AP_FT8->isChecked ();
  context.superFox = m_config.superFox ();
  context.myCall = m_config.my_callsign ();
  context.myGrid = m_config.my_grid ();
  return context;
}

bool MainWindow::activeDecodeOperatingContextMatchesCurrent () const
{
  return decodeOperatingContextMatchesCurrent (m_activeJt9Decode.requestContext);
}

bool MainWindow::decodeOperatingContextMatchesCurrent (
    DecodeOperatingContext const& context) const
{
  auto current = currentDecodeOperatingContext ();
  current.periodFrequency = m_operatingFrequency.rx ();
  current.band = m_config.bands ()->find (m_operatingFrequency.rx ());
  return context.hasSameDecodeIdentity (current);
}

bool MainWindow::pendingFt8DecodeOperatingContextMatchesCurrent (
    DecodeOperatingContext const& context) const
{
  auto current = currentDecodeOperatingContext ();
  current.periodFrequency = m_operatingFrequency.rx ();
  current.band = m_config.bands ()->find (m_operatingFrequency.rx ());
  return context.hasSameFt8PendingIdentity (current);
}

qint64 MainWindow::currentFt8DecodePeriod () const
{
  auto const periodMs = qMax<qint64> (1, qRound64 (m_TRperiod * 1000.0));
  return receiveDateTime ().toMSecsSinceEpoch () / periodMs;
}

QDateTime MainWindow::receiveDateTime () const
{
  auto const periodStart = m_receiveConsumer.periodStartUtcMs ();
  return !m_diskData && periodStart
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    ? QDateTime::fromMSecsSinceEpoch (periodStart, QTimeZone::UTC)
#else
    ? QDateTime::fromMSecsSinceEpoch (periodStart, Qt::UTC)
#endif
    : QDateTime::currentDateTimeUtc ();
}

void MainWindow::beginDecoderInput ()
{
  m_decoderBackend->beginInput ();
}

bool MainWindow::usesFt8MtdFinal () const
{
  auto const standardFinalRequired =
    SpecOp::HOUND == m_specOp && m_config.superFox ();
  return m_mode == "FT8"
    && Ft8MtdDecodeScheduler::supportsBackpressure (
      m_multithreadFT8, standardFinalRequired);
}

int MainWindow::configuredFt8MtdEarlyStageCount () const
{
  Q_ASSERT (usesFt8MtdFinal ());
  if (0 == m_ft8DecoderStart) return 1;
  if (1 == m_ft8DecoderStart) return 2;
  return 0;
}

std::unique_ptr<Ft8MtdDecodeCoordinator::PendingMtdDecode>
MainWindow::capturePendingFt8MtdDecode (qint64 period, quint64 liveFinalEpoch)
{
  auto pending = std::make_unique<Ft8MtdDecodeCoordinator::PendingMtdDecode> ();
  pending->period = period;
  pending->liveFinalEpoch = liveFinalEpoch;
  pending->request = m_decoderBackend->capture ();
  pending->context = currentDecodeOperatingContext ();
  pending->context.captureReceivedSamples (pending->request->settings ().kin);
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  if (m_automated_test)
    {
      auto const captured = ShmemDecoderBackend::describe (*pending->request);
      if (captured.samples)
        Q_EMIT liveAudioTestFt8RequestCaptured (
          captured.params, captured.metadata, captured.samples, pending->period);
    }
#endif
  return pending;
}

void MainWindow::reportFt8BackpressureDecision (
    Ft8MtdDecodeCoordinator::Decision const& decision, qint64 period)
{
  if (decision.enteredDegraded)
    {
      showStatusMessage (tr (
        "FT8 decoding is running behind; early passes are temporarily reduced."));
      qWarning () << "FT8 decoder entered bounded backpressure"
                  << "period:" << period
                  << "backoffPeriods:" << decision.skippedPeriods;
    }
  else if (Ft8MtdDecodeCoordinator::Action::SkipEarly == decision.action)
    {
      qInfo () << "Skipping FT8 early decode during backpressure"
               << "period:" << period
               << "backoffPeriods:" << decision.skippedPeriods
               << "nextProbePeriod:" << m_ft8MtdDecodeCoordinator.nextProbePeriod ();
    }
}

void MainWindow::reportFt8BackpressureRecovery (qint64 period)
{
  showStatusMessage (tr ("FT8 decoding caught up; configured early passes restored."));
  qInfo () << "FT8 decoder recovered from bounded backpressure"
           << "period:" << period;
}

void MainWindow::emitFt8DecoderInvocation (decoder_params_t const& params) const
{
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  if (m_automated_test)
    {
      Q_EMIT ft8DecoderInvocation (
        params.lmultift8, params.nmt, params.ndepth & 7,
        params.nft8cycles, params.lft8subpass, params.ndecoderstart,
        params.nzhsym, params.kin, params.nfa, params.nfb);
    }
#else
  Q_UNUSED (params);
#endif
}

MainWindow::DecodePublishResult MainWindow::publishDecodeRequest (
    bool copySamples, Ft8MtdDecodeCoordinator::Stage ft8Stage, qint64 ft8Period)
{
  if (!m_decoderBackend->available () || decoderBusy ())
    {
      return DecodePublishResult::Unavailable;
    }
  if (!copySamples && !m_decoderBackend->retainedAudio ().available)
    {
      return DecodePublishResult::Failed;
    }

  if (!m_freqNominalPeriod)
    {
      m_freqNominalPeriod = m_operatingFrequency.rx ();
      m_currentBandPeriod = m_config.bands ()->find (m_operatingFrequency.rx ());
    }

  if (!beginDecode (DecodeOwner::Jt9))
    {
      return DecodePublishResult::Failed;
    }
  m_activeJt9Decode = {};
  m_activeJt9Decode.requestContext = currentDecodeOperatingContext ();
  auto const retained = m_decoderBackend->retainedAudio ();
  // The backend snapshots current audio when the retained mode or period differs.
  bool const reuseSamples = !copySamples && retained.available
    && retained.mode == dec_data.params.nmode && retained.period == dec_data.params.ntrperiod;
  m_activeJt9Decode.context = reuseSamples
    ? m_activeJt9Decode.requestContext.withRetainedReception (m_retainedRuleContext)
    : m_activeJt9Decode.requestContext;
  if (!reuseSamples) m_activeJt9Decode.context.captureReceivedSamples (dec_data.params.kin);
  m_activeJt9Decode.ft8Stage = ft8Stage;
  m_activeJt9Decode.ft8Period = ft8Period;
  if (!m_decoderBackend->submit (copySamples ? DecoderBackend::Audio::Current
                                             : DecoderBackend::Audio::Retained))
    {
      logDecoderAbnormalClear ("decode publication failed");
      m_activeJt9Decode = {};
      endDecode (DecodeOwner::Jt9, DecodeEndState::Aborted);
      return DecodePublishResult::Failed;
    }
  m_bestSP.beginRequest ({m_decodeCycleGeneration,
                          static_cast<quint64> (m_decoderBackend->activeRequest ()),
                          m_activeJt9Decode.context});

#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  if (m_automated_test && Ft8MtdDecodeCoordinator::Stage::None != ft8Stage)
    if (auto const * shmem = dynamic_cast<ShmemDecoderBackend const *> (m_decoderBackend.get ()))
      {
        auto const published = shmem->lastSubmission ();
        Q_EMIT liveAudioTestFt8RequestPublished (
          published.params, published.metadata, published.samples, ft8Period);
      }
#endif
  return DecodePublishResult::Published;
}

MainWindow::DecodePublishResult MainWindow::publishPendingFt8Decode ()
{
  using DrainResult = Ft8MtdDecodeCoordinator::DrainResult;
  using PendingPublishResult = Ft8MtdDecodeCoordinator::PendingPublishResult;

  auto const outcome = m_ft8MtdDecodeCoordinator.drainPending (
    [this] (Ft8MtdDecodeCoordinator::PendingMtdDecode const& pending) {
      return m_monitoring
        && pendingFt8DecodeOperatingContextMatchesCurrent (pending.context);
    },
    [this] (Ft8MtdDecodeCoordinator::PendingMtdDecode const& pending) {
      if (!m_decoderBackend->available ())
        {
          return PendingPublishResult::Unavailable;
        }
      if (!beginDecode (DecodeOwner::Jt9, &pending.request->settings (),
                        &pending.context))
        {
          return PendingPublishResult::Unavailable;
        }
      m_activeJt9Decode = {};
      m_activeJt9Decode.context = pending.context;
      m_activeJt9Decode.requestContext = pending.context;
      m_activeJt9Decode.ft8Stage = Ft8MtdDecodeCoordinator::Stage::Final;
      m_activeJt9Decode.ft8Period = pending.period;

      if (!m_decoderBackend->submit (*pending.request))
        {
          logDecoderAbnormalClear ("pending FT8 decode publication failed");
          m_activeJt9Decode = {};
          endDecode (DecodeOwner::Jt9, DecodeEndState::Aborted);
          return PendingPublishResult::Failed;
        }

#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
      if (m_automated_test)
        {
          auto const published = ShmemDecoderBackend::describe (*pending.request);
          if (published.samples)
            Q_EMIT liveAudioTestFt8RequestPublished (
              published.params, published.metadata, published.samples, pending.period);
        }
#endif
      networkFinalSubmitted (pending.liveFinalEpoch, pending.request->settings ().nzhsym);
      emitFt8DecoderInvocation (pending.request->settings ());
      qInfo () << "Published pending FT8 final decode"
               << "period:" << pending.period
               << "request:" << m_decoderBackend->activeRequest ();
      return PendingPublishResult::Published;
    });

  if (DrainResult::Obsolete == outcome.result)
    {
      qInfo () << "Canceling obsolete pending FT8 final decode"
               << "period:" << outcome.period;
      updateDecodeControls ();
    }
  if (outcome.recovered) reportFt8BackpressureRecovery (outcome.period);
  if (DrainResult::Published == outcome.result)
    {
      return DecodePublishResult::Published;
    }
  if (DrainResult::Failed == outcome.result) return DecodePublishResult::Failed;
  return DecodePublishResult::Unavailable;
}

void MainWindow::resetReceiveContext (QString const& reason)
{
  cancelNetworkPreparation (reason);
  m_networkHandoff.resetReception ();
  cancelPendingFt8Decode (reason);
}

void MainWindow::cancelPendingFt8Decode (QString const& reason)
{
  if (m_ft8MtdDecodeCoordinator.hasPending () || m_ft8MtdDecodeCoordinator.degraded ())
    {
      qInfo () << "Resetting FT8 decode backpressure" << "reason:" << reason;
    }
  m_ft8MtdDecodeCoordinator.cancel ();
  updateDecodeControls ();
}

void MainWindow::requestDecoderRestart (QString const& reason)
{
  if (m_closing || m_decoderBackend->restartInProgress ()) return;
  if (DecodeOwner::Wsprd == m_decodeOwner) return;

  logDecoderAbnormalClear (reason);
  m_decoderBackend->restart ();
}

bool MainWindow::usesJt9Process () const
{
  return ModeTraits::usesJt9Process (m_mode, m_bFast9);
}

bool MainWindow::beginDecode (
    DecodeOwner owner, decoder_params_t const * diagnosticParams,
    DecodeOperatingContext const * diagnosticContext)
{
  if (DecodeOwner::None == owner || DecodeOwner::None != m_decodeOwner) return false;
  m_decodeOwner = owner;
  Q_EMIT decodeCycleStarted (++m_decodeCycleGeneration);
  if (DecodeOwner::Jt9 == owner)
    {
      beginDecoderDiagnostic (diagnosticParams, diagnosticContext);
    }
  updateDecodeControls ();
  return true;
}

void MainWindow::endDecode (DecodeOwner owner, DecodeEndState state)
{
  if (owner != m_decodeOwner)
    {
      qWarning () << "Ignoring decode completion from a non-owning decoder";
      return;
    }
  if (DecodeOwner::Jt9 == owner)
    {
      finishDecoderDiagnostic ();
    }
  m_decodeOwner = DecodeOwner::None;
  if (DecodeEndState::Completed == state)
    {
      Q_EMIT decodeCycleCompleted (m_decodeCycleGeneration);
    }
  else
    {
      Q_EMIT decodeCycleAborted (m_decodeCycleGeneration);
    }
  updateDecodeControls ();
}

void MainWindow::updateDecodeControls ()
{
  auto const backendReady = !usesJt9Process () || m_decoderBackend->ready ();
  auto const enabled = !decoderBusy () && backendReady
    && !m_wav_load_coordinator.isLoading ();
  ui->DecodeButton->setEnabled (enabled && ModeTraits::hasDecoder (m_mode) && "WSPR" != m_mode
                                && ("FST4W" != m_mode || m_diskData) && "Echo" != m_mode);
  update_wav_file_actions ();
  statusUpdate ();
}

void MainWindow::abortJt9Transaction ()
{
  m_bestSP.failRequest ();
  m_ft8MtdDecodeCoordinator.publicationFailed (
    m_activeJt9Decode.ft8Stage, m_activeJt9Decode.ft8Period);
  m_activeJt9Decode = {};
  m_decoderBackend->abandonDecode ();
  dec_data.params.nagain = false;
  dec_data.params.ndiskdat = false;
  m_nclearave = 0;
  m_RxLog = 0;
  m_nDecodes = 0;
  m_bDecoded = false;
  m_manualDecode = false;
  m_startAnother = false;
  m_loopall = false;
  m_bNoMoreFiles = false;
  ui->DecodeButton->setChecked (false);
  ndecodes_label.setText ("Q65" == m_mode ? "0  0" : "0");
  if (DecodeOwner::Jt9 == m_decodeOwner)
    {
      endDecode (DecodeOwner::Jt9, DecodeEndState::Aborted);
    }
  else updateDecodeControls ();
}

qint64 MainWindow::decoderDiagnosticElapsedMs() const
{
  if(!m_decoderDiagActive || !m_decoderDiagElapsedTimer.isValid()) return -1;
  return m_decoderDiagElapsedTimer.elapsed();
}

qint64 MainWindow::decoderDiagnosticIdleMs() const
{
  if(!m_decoderDiagActive || !m_decoderDiagProgressTimer.isValid()) return -1;
  return m_decoderDiagProgressTimer.elapsed();
}

qint64 MainWindow::decoderRequestDeadlineMs() const
{
  auto const automaticLiveDecode = m_decoderCompletedSinceStart
    && !m_decoderDiagStartNdiskdat
    && m_decoderDiagStartNewdat
    && !m_decoderDiagStartNagain;
  if (automaticLiveDecode && "FT4" == m_decoderDiagStartMode) return 6000;
  if (automaticLiveDecode && "FT8" == m_decoderDiagStartMode) return 10000;

  auto const minimum = m_decoderCompletedSinceStart ? 60000 : 300000;
  return std::max<qint64> (
      minimum, static_cast<qint64> (4.0 * m_decoderDiagStartTRperiod * 1000.0));
}

bool MainWindow::decoderRequestDeadlineExpired() const
{
  auto const idle = decoderDiagnosticIdleMs ();
  return idle >= 0 && idle >= decoderRequestDeadlineMs ();
}

void MainWindow::beginDecoderDiagnostic(
    decoder_params_t const * params, DecodeOperatingContext const * context)
{
  auto const& diagnosticParams = params ? *params : dec_data.params;
  m_decoderDiagActive=true;
  m_decoderDiagActiveSequence=++m_decoderDiagSequence;
  m_decoderDiagElapsedTimer.start();
  m_decoderDiagProgressTimer.start();
  m_decoderDiagStartMode=context ? context->mode : m_mode;
  m_decoderDiagStartTRperiod=context ? context->trPeriod : m_TRperiod;
  m_decoderDiagStartIhsym=params ? diagnosticParams.nzhsym : m_ihsym;
  m_decoderDiagStartHsymStop=params ? diagnosticParams.nzhsym : m_hsymStop;
  m_decoderDiagStartNzhsym=diagnosticParams.nzhsym;
  m_decoderDiagStartNewdat=diagnosticParams.newdat;
  m_decoderDiagStartNagain=diagnosticParams.nagain;
  m_decoderDiagStartNdiskdat=diagnosticParams.ndiskdat;
  m_decoderDiagProgressCount=0;
  m_decoderDiagBusyRequestLogged=false;
  m_decoderDiagOverrunLogged=false;
  m_decoderDiagHardHangLogged=false;
  m_decoderDiagAbnormalClear=false;
}

void MainWindow::markDecoderProgress()
{
  if(m_decoderDiagActive) m_decoderDiagProgressTimer.restart();
}

void MainWindow::logDecoderBusyRequest(QString const& reason)
{
  if(!m_decoderDiagActive || m_decoderDiagBusyRequestLogged) return;

  qWarning() << "Decoder busy; decode request skipped"
             << "reason:" << reason
             << "seq:" << m_decoderDiagActiveSequence
             << "mode:" << m_decoderDiagStartMode
             << "elapsedMs:" << decoderDiagnosticElapsedMs()
             << "currentMode:" << m_mode
             << "currentIhsym:" << m_ihsym
             << "startIhsym:" << m_decoderDiagStartIhsym
             << "hsymStop:" << m_decoderDiagStartHsymStop
             << "nzhsym:" << m_decoderDiagStartNzhsym;
  m_decoderDiagBusyRequestLogged=true;
}

void MainWindow::logDecoderProgress()
{
  if(DecodeOwner::Jt9 != m_decodeOwner || !m_decoderDiagActive) return;

  qint32 progress {0};
  if (m_decoderBackend->activeProgress (progress)
      && progress != m_decoderDiagProgressCount)
    {
      m_decoderDiagProgressCount = progress;
      markDecoderProgress ();
    }

  auto const elapsedMs = decoderDiagnosticElapsedMs();
  if(elapsedMs < 0) return;

  auto const overrunMs = static_cast<qint64>(1.25 * m_decoderDiagStartTRperiod * 1000.0);
  if(!m_decoderDiagOverrunLogged && overrunMs > 0 && elapsedMs >= overrunMs) {
    qWarning() << "Decoder overrun"
               << "seq:" << m_decoderDiagActiveSequence
               << "mode:" << m_decoderDiagStartMode
               << "elapsedMs:" << elapsedMs
               << "thresholdMs:" << overrunMs
               << "TRperiod:" << m_decoderDiagStartTRperiod
               << "currentIhsym:" << m_ihsym
               << "startIhsym:" << m_decoderDiagStartIhsym
               << "hsymStop:" << m_decoderDiagStartHsymStop
               << "nzhsym:" << m_decoderDiagStartNzhsym;
    m_decoderDiagOverrunLogged=true;
  }

  auto const hardHangMs = decoderRequestDeadlineMs ();
  auto const idleMs = decoderDiagnosticIdleMs ();
  if(!m_decoderDiagHardHangLogged && idleMs >= hardHangMs) {
    qWarning() << "Decoder hard-hang candidate"
               << "seq:" << m_decoderDiagActiveSequence
               << "mode:" << m_decoderDiagStartMode
               << "elapsedMs:" << elapsedMs
               << "idleMs:" << idleMs
               << "thresholdMs:" << hardHangMs
               << "TRperiod:" << m_decoderDiagStartTRperiod
               << "currentMode:" << m_mode
               << "currentIhsym:" << m_ihsym
               << "startIhsym:" << m_decoderDiagStartIhsym
               << "hsymStop:" << m_decoderDiagStartHsymStop
               << "nzhsym:" << m_decoderDiagStartNzhsym;
    if (m_decoderBackend->hasPendingOutput ())
      {
        readFromStdout ();
        if (DecodeOwner::Jt9 != m_decodeOwner || !m_decoderDiagActive) return;
        if (!decoderRequestDeadlineExpired ()) return;
      }
    m_decoderDiagHardHangLogged=true;
    requestDecoderRestart ("decoder hard timeout");
  }
}

void MainWindow::logDecoderAbnormalClear(QString const& reason)
{
  if(!m_decoderDiagActive) return;

  qWarning() << "Clearing decoder busy status"
             << "reason:" << reason
             << "seq:" << m_decoderDiagActiveSequence
             << "mode:" << m_decoderDiagStartMode
             << "elapsedMs:" << decoderDiagnosticElapsedMs()
             << "overrunLogged:" << m_decoderDiagOverrunLogged
             << "hardHangLogged:" << m_decoderDiagHardHangLogged
             << "currentMode:" << m_mode
             << "currentIhsym:" << m_ihsym
             << "startIhsym:" << m_decoderDiagStartIhsym
             << "hsymStop:" << m_decoderDiagStartHsymStop
             << "nzhsym:" << m_decoderDiagStartNzhsym;
  m_decoderDiagAbnormalClear=true;
}

void MainWindow::finishDecoderDiagnostic()
{
  if(!m_decoderDiagActive) return;

  auto const now = QDateTime::currentDateTimeUtc();
  auto const elapsedMs = decoderDiagnosticElapsedMs();
  auto const lastSample = m_decoderDiagLastSampleUtc.value(m_decoderDiagStartMode);
  auto const delayed = m_decoderDiagBusyRequestLogged || m_decoderDiagOverrunLogged || m_decoderDiagHardHangLogged;
  if(!m_decoderDiagAbnormalClear && delayed) {
    qWarning() << "Delayed decoder completed"
               << "seq:" << m_decoderDiagActiveSequence
               << "mode:" << m_decoderDiagStartMode
               << "elapsedMs:" << elapsedMs
               << "decodes:" << m_nDecodes
               << "decoded:" << m_bDecoded
               << "busyRequestLogged:" << m_decoderDiagBusyRequestLogged
               << "overrunLogged:" << m_decoderDiagOverrunLogged
               << "hardHangLogged:" << m_decoderDiagHardHangLogged
               << "TRperiod:" << m_decoderDiagStartTRperiod
               << "currentMode:" << m_mode
               << "currentIhsym:" << m_ihsym
               << "startIhsym:" << m_decoderDiagStartIhsym
               << "hsymStop:" << m_decoderDiagStartHsymStop
               << "nzhsym:" << m_decoderDiagStartNzhsym;
  } else if(!m_decoderDiagAbnormalClear &&
            (!lastSample.isValid() || lastSample.msecsTo(now) >= 5 * 60 * 1000)) {
    qInfo() << "Decoder completion sample"
            << "seq:" << m_decoderDiagActiveSequence
            << "mode:" << m_decoderDiagStartMode
            << "elapsedMs:" << elapsedMs
            << "decodes:" << m_nDecodes
            << "decoded:" << m_bDecoded
            << "TRperiod:" << m_decoderDiagStartTRperiod
            << "currentMode:" << m_mode
            << "currentIhsym:" << m_ihsym
            << "startIhsym:" << m_decoderDiagStartIhsym
            << "hsymStop:" << m_decoderDiagStartHsymStop
            << "nzhsym:" << m_decoderDiagStartNzhsym
            << "newdat:" << m_decoderDiagStartNewdat
            << "nagain:" << m_decoderDiagStartNagain
            << "ndiskdat:" << m_decoderDiagStartNdiskdat;
    m_decoderDiagLastSampleUtc[m_decoderDiagStartMode]=now;
  }

  m_decoderDiagActive=false;
  m_decoderDiagBusyRequestLogged=false;
  m_decoderDiagOverrunLogged=false;
  m_decoderDiagHardHangLogged=false;
  m_decoderDiagAbnormalClear=false;
}

void MainWindow::clearHungDecoderStatus(QString const& reason)
{
  if(DecodeOwner::Jt9 != m_decodeOwner) return;
  recoverDecoderAtBoundary (reason, true);
}

void MainWindow::recoverDecoderAtBoundary (QString const& reason, bool manual)
{
  if (DecodeOwner::Jt9 != m_decodeOwner) return;
  if (!manual && !decoderRequestDeadlineExpired ())
    {
      logDecoderBusyRequest (reason);
      return;
    }
  if (m_decoderBackend->hasPendingOutput ())
    {
      readFromStdout ();
      if (DecodeOwner::Jt9 != m_decodeOwner) return;
    }
  requestDecoderRestart (reason);
}

void MainWindow::finishDecodeUi ()
{
  if (m_mode == "JTTY") {
    ui->DecodeButton->setChecked(false);
    if (m_diskData) m_startAnother = m_loopall;
    update_wav_file_actions();
    return;
  }
  if(m_mode=="Q65") m_wideGraph->drawRed(0,0);
  if ("FST4W" == m_mode)
    {
      if (m_uploadWSPRSpots
          && m_config.is_transceiver_online ()) { // need working rig control
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        uploadTimer.start(QRandomGenerator::global ()->bounded (0, 20000)); // Upload delay
#else
        uploadTimer.start(20000 * qrand()/((double)RAND_MAX + 1.0)); // Upload delay
#endif
      }
    }
  auto tnow = QDateTime::currentDateTimeUtc ();
  double tdone = fmod(double(tnow.time().second()),m_TRperiod);
  int mswait;
  if( tdone < 0.5*m_TRperiod ) {
    mswait = 1000.0 * ( 0.6 * m_TRperiod - tdone );
  } else {
    mswait = 1000.0 * ( 1.6 * m_TRperiod - tdone );
  }
  m_bDecoded=m_nDecodes>0;
  if(!m_diskData and !m_saveAll) {
    if(m_saveDecoded and (m_nDecodes==0)) {
      killFileTimer.start(mswait); //Kill at 3/4 period
    }
  }

  dec_data.params.nagain=0;
  dec_data.params.ndiskdat=0;
  m_nclearave=0;
  ui->DecodeButton->setChecked (false);
  m_RxLog=0;
  if(SpecOp::FOX == m_specOp) {
    houndCallers();
    if(ui->cbWorkDupes->isChecked()) QTimer::singleShot (5000, this, [=] {band_activity_cleared();});
  }
  m_startAnother=m_loopall;
  if(m_bNoMoreFiles) {
    MessageBox::information_message(this, tr("No more files to open."));
    m_bNoMoreFiles=false;
  }

  if (m_mode == "FT8" && m_specOp == SpecOp::FOX && m_ActiveStationsWidget)
    ARRL_Digi_Display ();

  if(m_mode!="FT8" or dec_data.params.nzhsym==50 or (m_mode=="FT8" and m_multithreadFT8 and (m_hsymStop==dec_data.params.nzhsym))) m_nDecodes=0; //ft8md

  if(m_mode=="Q65" and (m_specOp==SpecOp::NA_VHF or m_specOp==SpecOp::ARRL_DIGI
                        or m_specOp==SpecOp::WW_DIGI or m_specOp==SpecOp::Q65_PILEUP)
                        and m_ActiveStationsWidget!=NULL) {
    refreshPileupList();
  }
}

void MainWindow::refreshPileupList()
{
  // Update the ActiveStations display for Q65 pileup situation...
      int nlist=0;
      int capacity=MaxQ65PileupCallers;
      char list[MaxQ65PileupCallers * Q65_CALLER_ROW_WIDTH];
      char line[Q65_CALLER_ROW_WIDTH];
      list[0]=0;
      auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("tsil.3q"))};
      get_q3list_(const_cast<char *> (fname.toLatin1().constData()), &m_diskData, &capacity, &nlist,
                  &list[0], (FCL)fname.length(), (FCL)Q65_CALLER_ROW_WIDTH);
      QString t="";
      QString t0="";
      std::fill(m_callers.begin(), m_callers.end(), QString {});
      for(int i=0; i<qMin(nlist, MaxQ65PileupCallers); i++) {
        memcpy(line,&list[Q65_CALLER_ROW_WIDTH*i],sizeof line);

        // Callsign is at offset 11 (6 chars); the final byte is the otherwise-unused terminating char(0), repurposed here for '#'.
        QString const call = QString::fromLatin1(line + 11, 6).trimmed ();
        if (!call.isEmpty () && isStationHidden (call) && !isActiveQsoPartner (call) && !ui->cbBypass->isChecked ()) {
          continue;
        }
        if (m_q65PileupCopiedCallers.contains (call)) {
          line[Q65_CALLER_ROW_WIDTH - 1] = '#';
        }

        t0=QString::fromLatin1(line, sizeof line)+"\n";
        // Clicks use the printed row number even when earlier callers are hidden.
        m_callers[i]=t0;
        t+=t0;
      }
      m_ActiveStationsWidget->setClickOK(false);
      m_ActiveStationsWidget->displayRecentStations(ActiveStations::DisplayMode::Q65Pileup,t);
      m_ActiveStationsWidget->setClickOK(true);
}



void MainWindow::queueActiveWindowHound2(QString line) {
  // Active Window shows what's going on outside of current F/H display rules (calling below 1000Hz e.g.)
  // TODO should we allow calling a station that's calling another station, not us?
  if (m_mode == "FT8" and m_specOp == SpecOp::FOX) {
    // process the line to get the callsign
    QStringList w = line.split(' ', SkipEmptyParts);
    // make sure our call is the first in the list, or the station is CQing (not a directed CQ)
    if  ( (w.size() > 7) &&
          (w[5] == m_config.my_callsign() || w[5] == "<"+m_config.my_callsign()+">" || w[5]=="CQ") &&
          ( w[7].contains(MainWindow::grid_regexp) || w[7].contains(MainWindow::non_r_db_regexp) )){
      QString caller = w[6];
      QString grid = "";
      QString db = w[1];
      int db_i = w[1].toInt();
      db = (db_i >=0 ? "+":"") + QStringLiteral("%1").arg(db_i, (db_i >=0 ? 2:3), 10, QLatin1Char('0')); // +00, -01 etc.
      // houndcall rpt grid
      if (w[7].contains(MainWindow::grid_regexp)) grid = w[7];
      if (w[7].contains(MainWindow::non_r_db_regexp)) {
        LOG_INFO(QString("ActiveStations Window click: %1 called with signal report %2").arg(caller).arg(w[7]));
      }
      if (caller.length() > 2) {
        if (suppressHoundCaller (caller)) return;
        // make sure it's not already in the queue
        for ( QString hs : m_houndQueue) {
          if (hs.startsWith(caller)) {
            //LOG_INFO(QString("ActiveStations Window click: %1 already in queue. Skipping").arg(hs));
            return;
          }
        }
        // make sure caller is not in fox queue either
        if(m_foxQSOinProgress.contains(caller)) {
          //LOG_INFO(QString("ActiveStations Window click: %1 already in progress. Skipping").arg(caller));
          return;
        }

        QString caller_rpt = (caller+"            ").mid(0,12)+db;
        if (m_houndQueue.count() < MAX_HOUNDS_IN_QUEUE) {
          // add it to the queue
          m_houndQueue.enqueue(caller_rpt + " " + grid);
          refreshHoundQueueDisplay();
          // TODO: remove from active stations window too?
        }
        removeHoundFromCallingList(caller);
      }
    } else {
      LOG_INFO(QString("ActiveStations Window click: skipping %1").arg(line));
    }
  }
}

void MainWindow::callSandP2(int n, bool doubleClick)
{
  setBestSPArmed (false);
  QScopedValueRollback<bool> selectionContext {m_bDoubleClicked};
  m_specOp=m_config.special_op_id();
  bool bCtrl = (n<0);
  n=qAbs(n)-1;
  if(n<0) return;
  if (doubleClick && (m_mode != "Q65" || m_specOp != SpecOp::NONE)) return;
  QStringList w;
  if(m_mode=="Q65" and m_specOp==SpecOp::Q65_PILEUP) {
    if(n>=MaxQ65PileupCallers) return;
    // This code is for 6m EME DXpedition operator
    w=m_callers[n].split(' ', SkipEmptyParts);
    if(w.size() < 4) return;
    m_deCall=w[2];
    if(bCtrl) {
      // Remove this call from q3list.
      auto const fname = QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("tsil.3q")).toLatin1();
      rm_q3list_(const_cast<char *>(fname.constData()),
                  const_cast<char *> (m_deCall.toLatin1().constData()), fname.size(), m_deCall.size());
      refreshPileupList();
      return;
    }
    cancelAutomaticCQSelection ();
    m_deGrid=w[3];
    m_bDoubleClicked=true;
    m_txFirst=true;
    setDXInfo(m_deCall, m_deGrid);
    releaseNoTxSelection ();
    ui->txFirstCheckBox->setChecked(m_txFirst);
    genStdMsgs("-22");
    setTxMsg(3);
    if (!ui->autoButton->isChecked()) ui->autoButton->click(); // Enable Tx
    if(m_transmitting) m_restart=true;
    return;
  }
  if(n>=int(m_ready2call.size())) return;
  if(m_mode!="Q65" and m_ready2call[n]=="") return;
  w=m_ready2call[n].split(' ', SkipEmptyParts);

  if(m_mode=="Q65") {
    if(w.size() < 7) return;
    if (doubleClick) {
      // The press already requested the QSY, which may still be pending.
      if (m_q65SelectionDial && m_q65SelectionDial == m_operatingFrequency.rx ()
          && ui->dxCallEntry->text () == w[4] && !ui->autoButton->isChecked ())
        ui->autoButton->click ();
      return;
    }
    bool frequency_changed = false;
    if(!bCtrl) {
      double kHz=w[1].toDouble();
      int nMHz=m_operatingFrequency.rx ()/1000000;
      frequency_changed = requestNominalFrequencyChange (
        (nMHz*1000 + kHz)* 1000, FrequencyRequestOrigin::User);
    }
    m_q65SelectionDial = (frequency_changed || bCtrl) ? m_operatingFrequency.rx () : 0;
    applyQ65StationSelection ({w[4], w[5], w[3], w[2], w[6]=="0"});
    if (m_specOp == SpecOp::NONE) {
      if (ui->autoButton->isChecked ()) ui->autoButton->click ();
      if (frequency_changed || (bCtrl && reapplyCurrentRigFrequencyCorrection ()))
        setXIT (ui->TxFreqSpinBox->value ());
      return;
    }
  } else {
    if(w.size() < 6) return;
    cancelAutomaticCQSelection ();
    m_deCall=w[0];
    m_deGrid=w[1];
    ui->RxFreqSpinBox->setValue(w[4].toInt());
    m_txFirst = (w[5]=="0");
    if(w[3].left(2)=="30") {
      ui->sbTR->setValue(30);
    } else {
      ui->sbTR->setValue(60);
    }
    if(w[3].right(1)=="A") ui->sbSubmode->setValue(0);
    if(w[3].right(1)=="B") ui->sbSubmode->setValue(1);
    if(w[3].right(1)=="C") ui->sbSubmode->setValue(2);
    if(w[3].right(1)=="D") ui->sbSubmode->setValue(3);
    if(w[3].right(1)=="E") ui->sbSubmode->setValue(4);
    if(w[3].right(1)=="F") ui->sbSubmode->setValue(5);
    m_bDoubleClicked=true;
    setDXInfo(m_deCall, m_deGrid);
    releaseNoTxSelection ();
    genStdMsgs(w[3]);
    setTxMsg(1);
    ui->txFirstCheckBox->setChecked(m_txFirst);
  }
  static qint64 ms0=0;
  qint64 ms=QDateTime::currentMSecsSinceEpoch();
  if(SpecOp::NONE==m_specOp) {
    if(ui->autoButton->isChecked()) {
      if((ms-ms0)>500) ui->autoButton->click(); // Disable Tx on single click
    } else if((ms-ms0)<=500) {
      ui->autoButton->click(); // Enable Tx again, on double click
    }
  } else {
    if(ui->autoButton->isChecked()) {
      if((ms-ms0)<=500) ui->autoButton->click(); // Disable Tx on double click
    } else if((ms-ms0)>500) {
      ui->autoButton->click(); // Enable Tx on single click
    }
  }
  ms0=ms;
  if(m_transmitting) m_restart=true;
}

void MainWindow::applyQ65StationSelection (Q65StationSelection const& selection)
{
  QScopedValueRollback<bool> selectionContext {m_bDoubleClicked};
  cancelAutomaticCQSelection ();
  m_deCall=selection.call;
  m_deGrid=selection.grid;
  m_txFirst=selection.txFirst;
  if (!selection.submode.isEmpty ()) {              // Q65: with none the period and submode are left alone
    auto const period = selection.submode.startsWith ("30") ? 30 : 60;
    // on_sbTR_valueChanged sets the submode's maximum for the period, but only runs when the period changes
    if (period == ui->sbTR->value ()) ui->sbSubmode->setMaximum (q65HighestSubmode (period));
    else ui->sbTR->setValue (period);
    auto const submode = QString {"ABCDEF"}.indexOf (selection.submode.right (1));
    if (submode >= 0) ui->sbSubmode->setValue (submode);
  }

  m_bDoubleClicked=true;
  setDXInfo(m_deCall, m_deGrid);
  releaseNoTxSelection ();
  ui->rptSpinBox->setValue(selection.report.toInt());
  genStdMsgs(selection.report);
  setTxMsg(1);
  ui->txFirstCheckBox->setChecked(m_txFirst);
}

void MainWindow::qmapCallSandP(QMapDecodeRecord const& record, bool doubleClick)
{
  if (m_mode!="Q65" || SpecOp::NONE!=m_specOp
      || !LiveCQ::isValidCallsign (record.callsign)) return;

  auto const clickPolicy = qmapClickPolicy (
    doubleClick, false, ui->autoButton->isChecked (), m_transmitting);
  if (clickPolicy.disarmBeforeQsy) {
    ui->autoButton->click();
  }

  int nMHz=m_operatingFrequency.rx ()/1000000;
  Frequency const frequency = (nMHz*1000 + record.scheduledFrequencyKHz)*1000;
  bool const frequency_changed = requestNominalFrequencyChange (
    frequency, FrequencyRequestOrigin::User);
  auto const completedClickPolicy = qmapClickPolicy (
    doubleClick, frequency_changed, ui->autoButton->isChecked (), m_transmitting);
  QString submode=record.submode;
  int odd=0;
  if(submode.left(2)=="30" and (record.secondsSinceMidnight%60)==0) odd=1;
  if(submode.left(2)=="60" and (record.secondsSinceMidnight%120)==0) odd=1;
  auto grid = record.grid;
  if(grid.isEmpty ()) grid = m_EMECall.value (record.callsign).grid4;
  applyQ65StationSelection ({record.callsign, grid, submode,
                             QString::number (record.snr), odd==0});

  if (frequency_changed) setXIT(ui->TxFreqSpinBox->value());

  if(completedClickPolicy.enableAutoTx) {
    if(!ui->autoButton->isChecked()) ui->autoButton->click();
  } else if(completedClickPolicy.disableAutoTx && ui->autoButton->isChecked()) {
    // Never carry an active transmission over to a newly selected station.
    ui->autoButton->click();
  }
  if(completedClickPolicy.restartTransmission) m_restart=true;
}

// A click on a station of LiveCQView: as a single click on the QMAP list of Active Stations selects
// its station (DX call and grid, the sked frequency, for Q65 the submode and period, the Tx period
// opposite to the station's, Tx1).  It differs from that click in these ways: the mode (Q65 or JT65)
// is switched when it is another, JT65B and C need the VHF features (JT65 has no period to set), the
// report already set is kept (the row's dB is the spotter's), and nothing is done while transmitting,
// when the dial cannot be moved.  A change of mode is refused while the Mode menu is disabled.
void MainWindow::liveCQStationClicked (LiveCQViewWindow::Selection const& selection)
{
  m_specOp = m_config.special_op_id ();
  if (SpecOp::NONE != m_specOp || !LiveCQ::isValidCallsign (selection.call)) return;
  auto const plan = LiveCQViewWindow::plan (
    selection, "Q65" == m_mode ? m_TRperiod : m_settings->value ("TRPeriod_Q65", 30).toInt (), m_config.my_callsign ());
  if (!plan) return;
  if (m_transmitting) {
    showStatusMessage (tr ("Stop transmitting before selecting a station"));
    return;
  }
  if (plan->needs_vhf_features && !m_config.enable_VHF_features ()) {
    showStatusMessage (tr ("JT65B and JT65C need \"Enable VHF and submode features\" (Settings | General)"));
    return;
  }
  bool const mode_change = m_modeEntries.active () || plan->mode != m_mode;
  if (mode_change && !ui->menuMode->isEnabled ()) {
    showStatusMessage (tr ("The mode cannot be changed now (the mode is locked, or JTTY or MMTTY is busy)"));
    return;
  }
  auto const call = selection.call;
  auto grid = selection.grid;
  if (grid.isEmpty ()) grid = m_EMECall.value (call).grid4;       // as the QMAP click does
  // The station: its call and grid, the Tx period, Tx1 and, for Q65, the period and submode, which need
  // the mode to be set up.  JT65 has no period to set, and its submode is set only with the VHF features
  // (without them the control is hidden and the submode is A).  Tx is turned off if it was on, as a single
  // click does: a transmission is never carried over to another station.  The report is the one already
  // set.
  auto const select = [this, call, grid, plan = *plan] {
    bool const jt65 = "JT65" == plan.mode;
    auto const submode = jt65 ? QString {} : QString {"%1%2"}.arg (plan.period).arg (QChar ('A' + plan.submode));
    applyQ65StationSelection ({call, grid, submode, QString::number (ui->rptSpinBox->value ()), plan.tx_first});
    if (jt65 && m_config.enable_VHF_features ()) ui->sbSubmode->setValue (plan.submode);
    if (ui->autoButton->isChecked ()) ui->autoButton->click ();
  };
  // The sked frequency, as the QMAP click requests it.
  auto const tune = [this, sked_hz = plan->sked_hz] {
    if (requestNominalFrequencyChange (sked_hz, FrequencyRequestOrigin::User)) setXIT (ui->TxFreqSpinBox->value ());
  };
  if (mode_change) {
    // The dial is left where it is by the mode change, and the sked frequency is requested once the mode
    // is set up: until then the band's state is judged in the context of the old mode.  Not if another
    // mode or station was chosen in the meantime.
    requestModeChange ({plan->mode, ModeEntry::RetunePolicy::Preserve, {}, true, true},
                       [this, select, tune, mode = plan->mode, call] {
      select ();
      QTimer::singleShot (0, this, [this, tune, mode, call] {
        if (m_mode == mode && m_deCall == call) tune ();
      });
    });
  } else {
    select ();
    tune ();
  }
}

bool MainWindow::handleDecoderOutput (DecoderBackend::Output const& output,
                                      bool& decodeCompleted)
{
  using Kind = DecoderBackend::Output::Kind;
  if (Kind::Rejected == output.kind)
    {
      if (DecodeOwner::Jt9 == m_decodeOwner && output.current)
        {
          m_bestSP.failRequest ();
          qCritical () << "Decoder request rejected"
                       << "request:" << output.request << output.text.trimmed ();
        }
      return true;
    }
  if (Kind::Record == output.kind)
    {
      if (DecodeOwner::Jt9 != m_decodeOwner || !output.current)
        {
          return true;
        }
      markDecoderProgress ();
      if (!m_activeJt9Decode.obsolete
          && !activeDecodeOperatingContextMatchesCurrent ())
        {
          m_activeJt9Decode.obsolete = true;
          setBestSPArmed (false);
          qInfo () << "Discarding obsolete decoder output"
                   << "request:" << output.request;
        }
      return m_activeJt9Decode.obsolete;
    }

  if (Kind::Unframed == output.kind || Kind::MalformedBoundary == output.kind)
    {
      qWarning () << "Ignoring malformed or unframed decoder output:"
                  << output.text.trimmed ();
      if (Kind::MalformedBoundary == output.kind)
        {
          if (m_decoderBackend->ready ()
              && DecodeOwner::Jt9 == m_decodeOwner)
            {
              requestDecoderRestart ("malformed decoder output frame");
            }
        }
      else
        {
          markDecoderProgress ();
        }
      return true;
    }

  if (Kind::CycleStarted == output.kind)
    {
      auto const authoritative = m_decoderBackend->ready ()
        && DecodeOwner::Jt9 == m_decodeOwner
        && output.current;
      if (!authoritative)
        {
          qWarning () << "Quarantining stale decoder output"
                      << "request:" << output.request
                      << "activeRequest:" << m_decoderBackend->activeRequest ();
          if (m_decoderBackend->ready ()
              && DecodeOwner::Jt9 == m_decodeOwner)
            {
              requestDecoderRestart ("decoder output generation mismatch");
            }
        }
      else
        {
          markDecoderProgress ();
        }
      return true;
    }

  auto const authoritative = DecodeOwner::Jt9 == m_decodeOwner
    && output.current;
  if (!authoritative)
    {
      qWarning () << "Ignoring stale decoder completion"
                  << "request:" << output.request;
      return true;
    }

  if (!m_activeJt9Decode.obsolete
      && !activeDecodeOperatingContextMatchesCurrent ())
    {
      m_activeJt9Decode.obsolete = true;
      setBestSPArmed (false);
      qInfo () << "Discarding obsolete decoder completion"
               << "request:" << output.request;
    }

  if (Kind::CycleLost == output.kind)
    {
      requestDecoderRestart ("matching decoder completion could not be consumed");
      return true;
    }

  m_retainedRuleContext = m_activeJt9Decode.obsolete ? DecodeOperatingContext {} : m_activeJt9Decode.context;

  if (!m_activeJt9Decode.obsolete)
    {
      m_bDecoded = output.counts.decoded > 0;
      auto const& context = m_activeJt9Decode.context;
      if(context.mode=="Q65") {
        auto const n0 = output.counts.average / 1000;
        auto const n1 = output.counts.average % 1000;
        ndecodes_label.setText(QString {"%1  %2"}.arg (n0).arg (n1));
      } else if(m_nDecodes==0 && !(context.multithreadFt8 && context.diskData)) {
        ndecodes_label.setText("0");
      }
    }
  decodeCompleted = true;
  return true;
}

void MainWindow::readFromStdout()                             //readFromStdout
{
  bool decodeCompleted {false};
  quint64 completedRequest {0};
  auto const decodeContext = m_activeJt9Decode.context;
  bool bDisplayPoints = false;
  QString all_decodes;
  bDisplayPoints=(decodeContext.mode=="FT4" or decodeContext.mode=="FT8") and
    (decodeContext.specOp==SpecOp::ARRL_DIGI or (m_ActiveStationsWidget!=NULL and !m_activeStationsDock->isClosed ()));
  extern bool no_a7_decodes;
  extern QSet<QString> earlyDecodeKeys;
  DecodeOutputPlan::PreparationContext preparationContext;
  preparationContext.mode = decodeContext.mode;
  preparationContext.specOp = decodeContext.specOp;
  preparationContext.myCall = decodeContext.myCall;
  preparationContext.qsyEnabled = ui->actionEnable_QSY_Popups->isChecked() || m_qsymonitorWidget;
  preparationContext.activeStationsAvailable = m_ActiveStationsWidget != nullptr;
  preparationContext.activeStationsWantedOnly = m_ActiveStationsWidget && m_ActiveStationsWidget->wantedOnly();
  preparationContext.displayPoints = bDisplayPoints;
  preparationContext.noOwnCall = ui->cbNoOwnCall->isChecked ();
  preparationContext.diskData = decodeContext.diskData;
  preparationContext.noA7Decodes = no_a7_decodes;
  preparationContext.multithreadFt8 = decodeContext.multithreadFt8;
  preparationContext.ft8DecoderStart = decodeContext.ft8DecoderStart;
  preparationContext.nominalFrequency = decodeContext.periodFrequency;
  preparationContext.reduceFalseDecodes = ui->actionReduce_false_decodes->isChecked();
  m_decoderBackend->deliverOutput (
    [this, &all_decodes, &preparationContext, &decodeCompleted, &completedRequest,
     &decodeContext, bDisplayPoints]
    (DecoderBackend::Output const& output) {
    if (handleDecoderOutput (output, decodeCompleted))
      {
        if (decodeCompleted && output.current
            && output.kind == DecoderBackend::Output::Kind::CycleFinished)
          completedRequest = static_cast<quint64> (output.request);
        return;
      }
    filtered = false;
    m_muted = false;
    auto const raw_line = output.text;
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
    Q_EMIT decoderOutputLine (raw_line);
#endif
    preparationContext.earlyDecodeKeys = earlyDecodeKeys;
    auto const prepared = DecodeOutputPlan::prepareLine (raw_line, preparationContext);

    bool updateArrlActivity = false;
    // Apply raw-line actions before terminal dispositions; accepted-line
    // persistence actions run only after Ignore and Finish are handled.
    for (auto const& action : prepared.actions) {
      if (action.kind == DecodeOutputPlan::ActionKind::ShowQsyMessage) {
        showQSYMessage (action.text);
      } else if (action.kind == DecodeOutputPlan::ActionKind::AccumulateFoxActivity) {
        DecodedText const foxDecode {action.text, decodeContext.mode};
        auto const foxHidden = hiddenDecodePresentation (foxDecode, foxDecode.fields ().sender, decodeContext.receiveCall ());
        if (!foxHidden.suppress) all_decodes.append (action.text);
      } else if (action.kind == DecodeOutputPlan::ActionKind::UpdateArrlActivity) {
        updateArrlActivity = true;
      }
    }
    if (prepared.disposition != DecodeOutputPlan::LineDisposition::Decode) return;

    auto line_read = prepared.normalizedLine;
    bool haveFSpread = prepared.haveFrequencySpread;
    bool block_right_display {false};
    float fSpread = prepared.frequencySpread;
    QString const message0 = prepared.decodedOriginal;
    auto const& decodedtext0 = prepared.originalMessage;
    DecodedText const& decodedtext {prepared.logicMessage};
    bool const validRuleDecode = decodedtext.hasValidHeader () && !decodedtext.payload ().isEmpty ();
    auto const evidence = validRuleDecode
      ? rememberDecodeRuleSample (decodedtext, decodeContext, prepared.averaged, &decodedtext0, haveFSpread, fSpread)
      : nullptr;
    auto const classification = classifyDecode (decodedtext, decodeContext.mode, decodeContext.band,
                                                 m_logBook, &m_config.lotw_users ());
    m_bestSP.observe ({m_decodeCycleGeneration, static_cast<quint64> (output.request), decodeContext},
                       decodedtext0);
    bool const deferCQSelection = m_bestSP.armed () && decodeContext.mode == "FT4"
      && decodedtext0.isStandardMessage () && decodedtext0.fields().cq;
    if (!decodeContext.diskData) m_decodedGridHistory.observe(decodedtext0);
    std::optional<DecodeRules::DecodeContext> ruleContext;
    auto sharedRuleContext = [&] () -> DecodeRules::DecodeContext const * {
      if (!ruleContext) ruleContext = decodeRuleContext (decodedtext, &decodeContext, &classification, evidence.get ());
      return &*ruleContext;
    };
    std::optional<LegacyDecodeHighlights> legacyHighlights;
    auto sharedLegacyHighlights = [&] () -> LegacyDecodeHighlights const& {
      if (!legacyHighlights)
        legacyHighlights = ruleHighlightingEnabled ()
          ? evaluateLegacyDecodeHighlights (*sharedRuleContext ()) : LegacyDecodeHighlights {};
      return *legacyHighlights;
    };
    DecodeRules::EditorRuleEffects ruleEffects;
    if (auto const policy = validRuleDecode ? m_config.decode_rule_policy () : nullptr)
      ruleEffects = DecodeRules::editor_rule_effects (DecodeRules::evaluate_editor_rules (*policy, *sharedRuleContext (), false));
    Q_EMIT decodedMessageProcessed (decodedtext.message ().simplified ());

    if (m_mode=="Q65" && m_specOp==SpecOp::Q65_PILEUP) {
      auto const& fields = decodedtext.fields();

      // Keep the Active Stations '#' indication current: a later decode from the same caller without '#' removes it.
      if (!fields.sender.isEmpty ()) {
        if (decodedtext.annotations().copied) {
          m_q65PileupCopiedCallers.insert (fields.sender);
        } else {
          m_q65PileupCopiedCallers.remove (fields.sender);
        }
      }

      auto const dx_base_call = Radio::base_callsign (ui->dxCallEntry->text ());
      if (!dx_base_call.isEmpty () && fields.sender == dx_base_call) {
        m_q65PileupCopiedLastRxCall = dx_base_call;
      }
    }

    {
    bool const bAvgMsg = prepared.averaged;

    for (auto const& action : prepared.actions) {
      if (action.kind == DecodeOutputPlan::ActionKind::IncrementDecodeCount) {
        m_nDecodes += 1;
        if(decodeContext.mode!="Q65") ndecodes_label.setText(QString::number(m_nDecodes));
      } else if (action.kind == DecodeOutputPlan::ActionKind::WriteAll) {
        write_all("Rx", action.text, &decodeContext);
      } else if (action.kind == DecodeOutputPlan::ActionKind::UploadWsprSpot) {
        uploadWSPRSpots (true, action.text);
      }
    }

      auto const experimental = experimentalFT8Filter (decodedtext, filtered);
      filtered = experimental.filtered;
      if (evidence)
        {
          evidence->routing.filtered_before_rules = filtered;
          evidence->routing.filter_reason = experimental.reason;
        }

      processFoxSignals(decodedtext);
      auto const waitReaction = !decodeContext.diskData && !deferCQSelection
        && !(m_mode == "FT8" && m_specOp == SpecOp::FOX)
        ? processWaitReplyCall(decodedtext0, DecodedMessageReaction::WaitDecodeSource::SlowDecoder,
                               &block_right_display)
        : WaitReaction::NoReaction;
      if (waitReaction == WaitReaction::IgnoreDecode) return;

      auto const hidden = hiddenDecodePresentation (decodedtext, classification.sender, decodeContext.receiveCall ());
      bool const effectiveHidden = hidden.hidden;
      bool const hiddenForAlerts = hidden.muteAlerts;
      bool const hideStationRow = hidden.suppress;

      auto const exclusions = selectionExclusions (classification, QDateTime::currentDateTimeUtc ().date ());
      m_muted = DecodeOutputPlan::shouldMuteAlerts (
        exclusions, pounce || m_auto, ui->cbBypass->isChecked (), hiddenForAlerts);

//Left (Band activity) window
      if(!bAvgMsg) {
        if(m_mode=="FT8" and SpecOp::FOX == m_specOp) {
          if (hideStationRow && hidden.caller)
            recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                                hiddenStationReason (hidden.entry), true, true, decodeContext.diskData);
          if(!m_bDisplayedOnce) {
            // This hack sets the font.  Surely there's a better way!
            DecodedText dt{"."};
            bandActivityDisplay ()->displayDecodedText (dt, m_config.my_callsign (), m_mode, m_config.DXCC (),
                m_logBook, nominalRxBand (), m_config.ppfx ());
            m_bDisplayedOnce=true;
          }
        } else {

          DecodedText decodedtext1=decodedtext0;
          if (updateArrlActivity) {
            ARRL_Digi_Update(decodedtext1);
          }

          processSFoxVerification(decodedtext0, filtered);

        bool const filtered_before_rules = filtered;
        if (evidence) evidence->routing.filtered_before_rules = filtered_before_rules;
        auto const filter = decodeFilterDecision (decodedtext, filtered, &classification);
        filtered = filter.filtered;
        if (evidence && !decodeContext.diskData && decodeContext.mode != QLatin1String ("Q65")
            && decodeContext.specOp != SpecOp::FOX && !classification.sender.isEmpty ())
          recordCallRosterDecode (decodedtext0, decodedtext, classification, decodeContext, ruleEffects,
                                  sharedLegacyHighlights (), filter, filtered_before_rules, *evidence);
        if (filter.resetPounceScores && !exclusions.excluded ()) m_autoRespondScores.reset ();
        if (!filter.continueProcessing) {
          if (hideStationRow)
            {
              recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                                  hiddenStationReason (hidden.entry), true, hidden.caller, decodeContext.diskData);
            }
          else
            {
              recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                                  plainFilterReason (filter.ruleKey, decodeContext.band),
                                  false, hidden.caller, decodeContext.diskData);
            }
          playDecodeAlertSound (false, false, decodeRuleAlert (ruleEffects, decodedtext, decodeContext, ruleContext ? &*ruleContext : nullptr));
          return;
        }
        bool const hiddenByRule = hideByDecodeRule (ruleEffects, decodeContext);


        auto const beforeRow = beginBandActivityPeriod (message0.left (decodeContext.trPeriod >= 60 ? 4 : 6), decodeContext);

        // SuperHound label
        processSuperHoundVerification(decodedtext0);

        // show distance and bearing
        StateColors const customRowColors {ruleEffects.row_background, ruleEffects.row_foreground};
        bool displayed {false};
        if (DecodeOutputPlan::shouldDisplayLeft(bAvgMsg, decodeContext.mode,
                                                decodeContext.specOp, filtered,
                                                m_config.filters_for_Wait_and_Pounce_only())) {
          QString const distance = (hiddenByRule || hideStationRow) ? QString {} : calculateDistanceAndBearing (decodedtext);
          displayed = displayDecodedTextLine (decodedtext1, beforeRow, distance, haveFSpread, fSpread, bDisplayPoints,
                                              classification, !hiddenByRule && !hideStationRow, customRowColors,
                                              !hiddenForAlerts, hiddenForAlerts, true);
          if (!hiddenByRule && !hideStationRow) ui->lh_decodes_widget->restoreHorizontalScroll ();
        }
        auto const ordinarily_displayed = displayed;
        if (!displayed && !filtered_before_rules && !hideStationRow && (hidden.revealCaller
            || keepCallerVisible (m_config.builtin_decode_rules (), decodedtext, decodeContext.receiveCall (),
                                  decodeContext.specOp, decodeContext.diskData, ui->cbBypass->isChecked (), filter.ruleKey)))
          {
            auto const distance = calculateDistanceAndBearing (decodedtext);
            displayed = displayDecodedTextLine (decodedtext1, beforeRow, distance, haveFSpread, fSpread,
                                                bDisplayPoints, classification, true, customRowColors, false,
                                                hiddenForAlerts, false);
            if (displayed) ui->lh_decodes_widget->restoreHorizontalScroll ();
          }
        if (!displayed)
          {
            if (hideStationRow)
              {
                recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                                    hiddenStationReason (hidden.entry), true, hidden.caller, decodeContext.diskData);
              }
            else if (hiddenByRule)
              recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                                  ruleEffects.hide_rule_name.isEmpty () ? tr ("Custom decode rule")
                                    : tr ("Custom rule: %1").arg (ruleEffects.hide_rule_name),
                                  false, false, decodeContext.diskData);
            else if (filtered && !m_config.filters_for_Wait_and_Pounce_only ())
              recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                                  plainFilterReason (filter.ruleKey, decodeContext.band), false, false, decodeContext.diskData);
            else if (cqOnlyActive ())
              recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode, tr ("CQ only"), false, false, decodeContext.diskData);
          }
        // Callsign labels on the Wide Graph: only a live decode that Band Activity
        // shows, so a station hidden or ignored there (worked today, hidden stations,
        // territory, keywords, CQ only, ...) gets no label and cannot be called
        // from one.
        if (ordinarily_displayed && !hideStationRow && !decodeContext.diskData
            && (decodeContext.mode == "FT8" || decodeContext.mode == "FT4")
            && m_mode == decodeContext.mode && decodeContext.specOp != SpecOp::FOX) {
          auto const& fields = decodedtext0.fields ();
          m_wideGraph->callUpdate (fields.destination, fields.sender, fields.cq,
                                   decodedtext0.frequencyOffset (), decodeContext.trPeriod,
                                   decodeContext.myCall, decodedtext0.string ());
        }
        // The IQ window also labels JT65 and Q65 (the Wide Graph does not).
        if (m_iq_audio && m_iqWaterfall && ordinarily_displayed && !hideStationRow && !decodeContext.diskData
            && (decodeContext.mode == "FT8" || decodeContext.mode == "FT4"
                || decodeContext.mode == "JT65" || decodeContext.mode == "Q65")
            && m_mode == decodeContext.mode && decodeContext.specOp != SpecOp::FOX) {
          auto const& fields = decodedtext0.fields ();
          m_iqWaterfall->callUpdate (fields.destination, fields.sender, fields.cq,
                                     decodedtext0.frequencyOffset (),
                                     static_cast<double> (m_operatingFrequency.rx ()),
                                     decodeContext.trPeriod, decodeContext.myCall, decodedtext0.string (),
                                     m_wideGraph->signalBandwidth ());
        }
        bool const evaluate_highlight_alerts = (ordinarily_displayed && !hiddenForAlerts) || (m_config.alert_Enabled () && !m_muted);
        if (displayed || evaluate_highlight_alerts)
          applyHighlighting (decodedtext, displayed ? bandActivityDisplay () : nullptr,
                            evaluate_highlight_alerts, play_Wanted, play_DXcall, &decodeContext,
                            nullptr, &sharedLegacyHighlights ());
        if (displayed && (ruleEffects.sender_background.isValid () || ruleEffects.sender_foreground.isValid ()))
          highlight_rule_sender (*bandActivityDisplay (), *sharedRuleContext (),
                                 ruleEffects.sender_background, ruleEffects.sender_foreground);
        if (displayed && effectiveHidden)
          bandActivityDisplay ()->highlight_callsign (classification.sender, Theme::Text::Blocked, true);
        if (m_mode=="FT8" && ((m_multithreadFT8 && m_ft8DecoderStart<2) or m_operatingFrequency.rx ()>45000000))
          earlyDecodeKeys.insert(DecodeOutputPlan::duplicateKey(decodedtext));

        if((m_mode=="FT4" or m_mode=="FT8") and bDisplayPoints and decodedtext1.isStandardMessage()) {
         if (classification.workedOnBand && classification.workedOnBand->call)
           m_activeCall[classification.sender].workedBands.insert (decodeContext.band);
        }

        if (!deferCQSelection)
          updateRespondTarget(decodedtext0, pounce, decodeContext.sequenceStart,
                              decodeContext.diskData, filter.filtered || exclusions.excluded ());
        }
      }

      playDecodeAlertSound (play_Wanted, play_DXcall, decodeRuleAlert (ruleEffects, decodedtext, decodeContext, ruleContext ? &*ruleContext : nullptr));
      play_Wanted = play_DXcall = false;

//Right (Rx Frequency) window
      DecodeOutputPlan::RoutingContext routingContext;
      routingContext.mode = decodeContext.mode;
      routingContext.specOp = decodeContext.specOp;
      routingContext.myCall = decodeContext.myCall;
      routingContext.baseCall = Radio::base_callsign (decodeContext.myCall);
      routingContext.hisCall = m_hisCall;
      routingContext.rxFrequency = ui->RxFreqSpinBox->value();
      routingContext.wideGraphRxFrequency = m_wideGraph->rxFreq();
      routingContext.q65Tolerance = ui->sbFtol->value();
      routingContext.enableVhfFeatures = m_config.enable_VHF_features();
      routingContext.averagingAvailable = supportsAveraging ();
      routingContext.includeAveraging = ui->actionInclude_averaging->isChecked();
      routingContext.blockRightDisplay = block_right_display;
      auto const routingDecision =
        DecodeOutputPlan::decideRouting(decodedtext0, decodedtext, bAvgMsg, routingContext);
      bool const bDisplayRight = routingDecision.displayRight;
      bool const for_us = routingDecision.forUs;

      // Reply also to averaged messages that are only displayed in the right window
      if(m_bCallingCQ && !m_bAutoReply && for_us && !exclusions.excluded ()
          && m_specOp!=SpecOp::FOX && m_specOp!=SpecOp::HOUND
          && averagingEnabled ()) {
        bool bProcessMsgNormally=autoRespondPolicy () != AutoRespondPolicy::None or
                                   (m_ActiveStationsWidget!=NULL and m_activeStationsDock->isClosed ());
        if (!decodedtext.fields().sender.isEmpty()) {
          auto const& exchange = decodedtext.fields().exchange;
          if(exchange.startsWith("R+") || exchange.startsWith("R-")
              || exchange=="R" || exchange=="RRR" || exchange=="RR73") bProcessMsgNormally=true;
        } else {
          bProcessMsgNormally=true;
        }
        if(bProcessMsgNormally) {
          QScopedValueRollback<bool> selectionContext {m_bDoubleClicked};
          m_bDoubleClicked=true;
          m_bAutoReply = true;
          processSyntheticMessage(decodedtext, DecodedMessageReaction::SelectionOrigin::AutomaticSelection);
        }
      }

      // Give the Fox a warning when there is probably another Fox on the frequency
      if (routingDecision.competingFoxReport) {
        if (first_Fox_alert) {
          first_Fox_alert = false;
          QTimer::singleShot (120000, this, [=] {first_Fox_alert = true;});
        } else if (second_Fox_alert) {
          second_Fox_alert = false;
          QTimer::singleShot (300000, this, [=] {second_Fox_alert = true;});
        } else if (!no_Fox_alert) {
          MessageBox::warning_message (this,
            "Looks like another fox is working on this frequency.\n\n"
            "Stop transmitting, exit Fox mode for a few minutes,\n"
            "and check the incoming FT8 messages.");
          no_Fox_alert = true;
          QTimer::singleShot (3600000, this, [=] {
            no_Fox_alert = false;
            first_Fox_alert = true;
            second_Fox_alert = true;
          });
        }
      }
      if ((m_mode == "JT65" || m_mode == "JT4") && m_auto
          && m_config.enable_VHF_features() && ui->cbShMsgs->isChecked()
          && ui->cbAutoSeq->isChecked()) {
        auto shortMessageSnapshot = qsoReactionSnapshot();
        shortMessageSnapshot.rxFrequency = m_wideGraph->rxFreq();
        applyQsoReactionPlan(
          DecodedMessageReaction::planAutoSequence(
            decodedtext, shortMessageSnapshot,
            DecodedMessageReaction::AutoSequencePhase::LegacyShortMessage, 15, 15),
          decodedtext);
      }

      if (bDisplayRight && !hideStationRow) {
        // This msg is within 10 hertz of our tuned frequency, or a JT4 or JT65 avg, or contains MyCall

        if(!pounce && (!m_bestSP.armed () or m_mode!="FT4")) {
          if (evidence) evidence->routing.rx_frequency = true;
          // insert blank line when band was changed
          if (m_config.insert_blank () && SpecOp::FOX!=m_specOp && m_band_changed && (m_currentBandPeriod == nominalRxBand ())) {
            rxFrequencyDisplay ()->insertLineSpacer ("------------------- " + m_currentBandPeriod + " -----------------");
            m_band_changed = false;
          }
          if (m_config.alert_Enabled() && averagingEnabled ()) bandActivityDisplay ()->new_period (); // ensure alerts are played
          auto const displayed_right = rxFrequencyDisplay ()->displayDecodedText (decodedtext0, m_config.my_callsign (), m_mode, m_config.DXCC (),
            m_logBook, nominalRxBand (), m_config.ppfx (), false, false, 0.0, bDisplayPoints, m_points, "", m_muted, &classification, true,
            StateColors {ruleEffects.row_background, ruleEffects.row_foreground}, !hiddenForAlerts, {}, hiddenForAlerts);
          if (displayed_right) applyHighlighting(decodedtext, rxFrequencyDisplay (), false, play_Wanted, play_DXcall, &decodeContext,
                                                 ruleHighlightingEnabled () ? sharedRuleContext () : nullptr);
          if (displayed_right && (ruleEffects.sender_background.isValid () || ruleEffects.sender_foreground.isValid ()))
            highlight_rule_sender (*rxFrequencyDisplay (), *sharedRuleContext (),
                                   ruleEffects.sender_background, ruleEffects.sender_foreground);
          if (displayed_right && effectiveHidden)
            rxFrequencyDisplay ()->highlight_callsign (classification.sender, Theme::Text::Blocked, true);
        }
        m_QSOText = decodedtext.string ().trimmed ();
      } else if (bAvgMsg && bDisplayRight && hideStationRow) {
        recordHiddenDecode (decodedtext, decodeContext.band, decodeContext.mode,
                            hiddenStationReason (hidden.entry), true, hidden.caller, decodeContext.diskData);
      }

      postDecode (true, decodedtext.string ());

      if(m_mode=="FT8" and SpecOp::HOUND==m_specOp) {
        auto houndPlan = DecodedMessageReaction::planHoundReply(
          decodedtext0, qsoReactionSnapshot(Qt::NoModifier, DecodedMessageReaction::SelectionOrigin::Synthetic));
        if (houndPlan.disposition == DecodedMessageReaction::ReactionDisposition::IgnoreDecode) return;
        if (m_dxSelectedWithoutTx || exclusions.listed) {
          // Keep Fox RR73/ack logging intact while suppressing automatic Hound replies and Tx.
          using Kind = DecodedMessageReaction::QsoReactionEffect::Kind;
          auto& effects = houndPlan.effects;
          effects.erase (std::remove_if (effects.begin (), effects.end (), [] (auto const& effect) {
            return effect.kind == Kind::PrepareHoundReply
              || effect.kind == Kind::ProcessSyntheticMessageNow
              || (effect.kind == Kind::SetAutoEnabled && effect.boolValue);
          }), effects.end ());
        }
        applyQsoReactionPlan(houndPlan, decodedtext0);
      }

//### I think this is where we are preventing Hounds from spotting Fox ###
      if(m_mode!="FT8" or (SpecOp::HOUND != m_specOp) or (SpecOp::HOUND == m_specOp and m_config.superFox())) {
        if (!deferCQSelection && waitReaction != WaitReaction::WaitCallOpening
            && (m_mode=="FT8" or m_mode=="FT4" or m_mode=="Q65"
           or m_mode=="JT4" or m_mode=="JT65" or m_mode=="JT9" or m_mode=="FST4")) {
          auto_sequence (decodedtext, 25, 50, exclusions.excluded ());
        }

// find and extract any report for myCall, but save in m_rptRcvd only if it's from DXcall
        QString rpt;
        bool stdMsg = decodedtext.report(m_baseCall,
            Radio::base_callsign(ui->dxCallEntry->text()), rpt);
        auto const& deCall = decodedtext.fields().sender;
        {
          auto t = Radio::base_callsign (ui->dxCallEntry->text ());
          auto const& dx_call = decodedtext.call ();
          if (rpt.size ()       // report in message
              && (m_baseCall == Radio::base_callsign (dx_call) // for us
                  || "DE" == dx_call)                          // probably for us
              && (t == deCall   // DX station base call is QSO partner
                  || ui->dxCallEntry->text () == deCall // DX station full call is QSO partner
                  || !t.size ()))                       // not in QSO
            {
              m_rptRcvd = rpt;
            }
        }
// extract details and send to PSKreporter
        bool const okToPost =
          QDateTime::currentMSecsSinceEpoch()/1000-m_secBandChanged > int(4*m_TRperiod)/5;
        if (DecodeOutputPlan::shouldPostPsk(decodeContext.mode, decodeContext.specOp,
                                            decodeContext.superFox,
                                            stdMsg, okToPost)) {
          if(m_mode=="FST4W") {
            line_read=line_read.left(22) + " CQ " + line_read.trimmed().mid(22);
            auto p = line_read.lastIndexOf (' ');
            DecodedText FST4W_post {QString::fromUtf8 (line_read.left (p).constData ())};
            pskPost(FST4W_post, decodeContext);
          } else {
            pskPost(decodedtext, decodeContext);
          }
        }
        if((m_mode=="JT4" or m_mode=="JT65" or m_mode=="Q65")
           and m_msgAvgWidget and m_msgAvgWidget->isVisible()) {
          QFile f(m_config.temp_dir ().absoluteFilePath ("avemsg.txt"));
          if(f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QTextStream s(&f);
            QString t=s.readAll();
            if (!t.isEmpty ()) m_msgAvgWidget->displayAvg(t);
            else qDebug() << "tmp==NULL at s.readAll";
          }
        }
      }
    }
  });
  auto const batchActions = DecodeOutputPlan::finishBatchActions(
    decodeContext.mode, decodeContext.specOp,
    m_ActiveStationsWidget != nullptr, all_decodes);
  for (auto const& action : batchActions) {
    if (action.kind == DecodeOutputPlan::ActionKind::FlushFoxActivity) {
      m_ActiveStationsWidget->addLine(action.text);
    }
  }
  if (decodeCompleted && DecodeOwner::Jt9 == m_decodeOwner)
    {
      if (m_activeJt9Decode.obsolete)
        {
          abortJt9Transaction ();
        }
      else
        {
          m_ft8MtdDecodeCoordinator.completed (
            m_activeJt9Decode.ft8Stage, m_activeJt9Decode.ft8Period);
          m_decoderCompletedSinceStart = true;
          completeBestSP (completedRequest);
          m_activeJt9Decode = {};
          finishDecodeUi ();
          endDecode (DecodeOwner::Jt9);
        }
      auto const pendingResult = publishPendingFt8Decode ();
      if (DecodePublishResult::Failed == pendingResult)
        {
          requestDecoderRestart ("pending FT8 decode publication failed");
        }
    }
}

//
// start_tolerance - only respond to "DE ..." and free text 73
//                   messages within +/- this value
//
// stop_tolerance - kill Tx if running station is seen to reply to
//                  another caller and we are going to transmit within
//                  +/- this value of the reply to another caller
//
void MainWindow::auto_sequence(DecodedText const& message, unsigned start_tolerance,
                               unsigned stop_tolerance, bool excludeCqReply)
{
  auto snapshot = qsoReactionSnapshot();
  if (excludeCqReply && snapshot.callingCq) snapshot.autoReply = false;
  applyQsoReactionPlan(
    DecodedMessageReaction::planAutoSequence(
      message, snapshot, DecodedMessageReaction::AutoSequencePhase::StandardDecode,
      start_tolerance, stop_tolerance),
    message);
}
void MainWindow::pskPost (DecodedText const& decodedtext)
{
  pskPost (decodedtext, currentDecodeOperatingContext ());
}

void MainWindow::pskPost (DecodedText const& decodedtext,
                          DecodeOperatingContext const& context)
{
  auto const baseCall = Radio::base_callsign (context.myCall);
  auto const& fields = decodedtext.fields();
  if (context.diskData || !m_config.spot_to_psk_reporter() || decodedtext.isLowConfidence ()
      || (Radio::base_callsign(fields.sender) == baseCall
          && fields.grid.left(4) == m_config.my_grid().left(4))) return;
  auto const qSpotTime = DecodedTime::spotTime(
    decodedtext.string().section(' ', 0, 0),
    QDateTime::currentDateTimeUtc(), context.trPeriod);
  if (!qSpotTime.isValid()) return;
  QString msgmode=context.mode;
  auto const& deCall = fields.sender;
  auto const& grid = fields.grid;
  int audioFrequency = decodedtext.frequencyOffset();
  int snr = decodedtext.snr();
  Frequency frequency = context.periodFrequency + audioFrequency;
  if(grid.contains (MainWindow::grid_regexp) || fields.cq) {
//    qDebug() << "To PSKreporter:" << deCall << grid << frequency << msgmode << snr;
    if (!m_psk_Reporter.addRemoteStation (deCall, grid, frequency, msgmode, snr, qSpotTime))
      {
        showStatusMessage (tr ("PSK Reporter spot queue full; oldest spot dropped"));
      }
  }
}

void MainWindow::killWaveFile ()
{
  Radio::WavFile::killWaveFile (m_fnameWE, m_saveAll, m_saveDecoded, m_bDecoded);
  m_fnameWE.clear ();
}


void MainWindow::band_activity_cleared ()
{
  m_messageClient->decodes_cleared ();
  QFile f(m_config.temp_dir ().absoluteFilePath ("decoded.txt"));
  if(f.exists()) f.remove();
}

void MainWindow::rx_frequency_activity_cleared ()
{
  m_QSOText.clear();
  set_dateTimeQSO(-1);          // G4WJS: why do we do this?
}

//------------------------------------------------------------- //guiUpdate()
bool MainWindow::networkTxSelected () const
{
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  if (m_networkTxTestUtc.isValid ()) return true;
#endif
  return m_config.hamlib_audio_tx ();
}

bool MainWindow::scheduledNetworkTxMode () const
{
  return networkTxSelected () && !m_tci_audio && !m_tune
    && (m_mode == "FT4" || (m_mode == "FT8"
        && !(m_config.superFox () && m_specOp == SpecOp::FOX)));
}

void MainWindow::queueNetworkTxUpdate ()
{
  if (!m_networkHandoff.ready ()) return;
  auto const id = m_networkHandoff.id ();
  QMetaObject::invokeMethod (this, [this, id] {
    if (!m_closing && id == m_networkHandoff.id () && m_networkHandoff.ready ())
      guiUpdate ();
  }, Qt::QueuedConnection);
}

void MainWindow::networkFinalSubmitted (quint64 epoch, int halfSymbols)
{
  if (m_networkHandoff.submitted (epoch))
    {
      qInfo () << "Network TX final decode submitted" << m_networkHandoff.id ()
               << "epoch" << epoch << "half-symbol" << halfSymbols
               << "elapsed ms" << m_networkStartClock.elapsed ();
      queueNetworkTxUpdate ();
    }
}

void MainWindow::releaseNetworkPreparation (qint64 id)
{
  if (!id) return;
  m_closingPreparation = id;
  auto * router = m_outputRouter;
  QMetaObject::invokeMethod (router, [router, id] {router->cancelNetworkTx (id);},
                             Qt::QueuedConnection);
}

void MainWindow::cancelNetworkPreparation (QString const& reason)
{
  auto const id = m_networkHandoff.take ();
  if (!id) return;
  m_networkTxLastAttemptedSlotMs = m_networkHandoff.plan ().slot_start_ms;
  qInfo () << "Network TX preparation cancelled" << id << reason
           << "elapsed ms" << m_networkStartClock.elapsed ();
  releaseNetworkPreparation (id);
  m_networkStartClock.invalidate ();
}

int MainWindow::txAudioDelayMs () const
{
  return m_mode == "FT4" ? 20 : static_cast<int> (1000 * m_config.txDelay ());
}

bool MainWindow::networkFinalExpected (qint64 slotMs) const
{
  auto const rx = m_iq_audio ? NetworkRxStart::WholePeriods
    : m_config.hamlib_audio_rx () ? NetworkRxStart::Positioned : NetworkRxStart::AtSampleZero;
  auto const captureMs = qint64 {m_hsymStop} * m_FFTSize * 1000 / RX_SAMPLE_RATE;
  auto const joinedMs = m_iq_audio ? m_iqRestart.joinedSince (m_monitorStartedMs) : m_monitorStartedMs;
  return network_final_expected (rx, joinedMs, slotMs,
                                 qRound64 (1000. * m_TRperiod), captureMs);
}

bool MainWindow::prepareNetworkTx (NetworkTxStartPlan const& plan, qint64 periodMs, qint64 now)
{
  if (!m_auto || !m_outputRouter || m_closing || inSettings) return false;
  if (now >= plan.latest_start_ms - txAudioDelayMs ())
    {
      m_networkTxLastAttemptedSlotMs = plan.slot_start_ms;
      showStatusMessage (tr ("Skipping network TX because the TX delay exceeds the remaining start window."));
      return false;
    }
  if (!m_networkHandoff.id ())
    {
      bool const expectFinal = m_monitoring && networkFinalExpected (plan.slot_start_ms);
      auto const id = m_networkHandoff.begin (plan, periodMs, expectFinal);
      m_networkStartClock.start ();
      qInfo () << "Network TX preparing" << id << m_mode << "slot UTC ms" << plan.slot_start_ms
               << "audio UTC ms" << plan.audio_start_ms << "waiting for final"
               << m_networkHandoff.waitingForFinal ();
      auto * router = m_outputRouter;
      QMetaObject::invokeMethod (router, [router, id] {router->prepareNetworkTx (id);},
                                 Qt::QueuedConnection);
      return false;
    }
  return m_networkHandoff.ready () && m_networkHandoff.plan ().slot_start_ms == plan.slot_start_ms;
}

QDateTime MainWindow::guiUtcNow () const
{
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  if (m_networkTxTestUtc.isValid ()) return m_networkTxTestUtc;
#endif
  return QDateTime::currentDateTimeUtc ();
}

void MainWindow::guiUpdate()
{
  guiUpdateAt (guiUtcNow ());
}

void MainWindow::guiUpdateAt (QDateTime const& nowUtc)
{
  if (jttyDrainInProgress()) return;
  // The radio IQ receiver cuts periods itself, so it must be told the
  // current T/R period (the rig state starts at 120 s).
  // While the rig is not active Configuration drops the period, so it is not
  // counted as sent until the rig is back.
  // A reopened rig starts again at 120 s, so a period sent to the old one is forgotten.
  if (!m_config.is_transceiver_online ()) m_iqPeriodSent = 0.0;
  if (m_iq_audio && m_TRperiod > 0.0 && m_TRperiod != m_iqPeriodSent
      && m_config.is_transceiver_online ())
    {
      m_iqPeriodSent = m_TRperiod;
      m_iqRestart.periodSent (m_TRperiod, guiUtcNow ().toMSecsSinceEpoch ());
      Q_EMIT m_config.transceiver_period (m_TRperiod);
    }
  static char message[38];
  static char msgsent[38];
  double txDuration;

  if(m_TRperiod==0) m_TRperiod=60.0;
  txDuration=tx_duration(m_mode,m_TRperiod,m_nsps,m_bFast9);
  if(m_mode=="FT8" and m_specOp==SpecOp::FOX and m_config.superFox()) txDuration=1.0+151*1024.0/12000.0;
  // qDebug () << "DEBUG SF " << m_mode << m_TRperiod << m_nsps << (SpecOp::FOX==m_specOp) << m_config.superFox() << txDuration;
  double tx1=0.0;
  double tx2=txDuration;
  if(m_mode=="FT8" or m_mode=="FT4") icw[0]=0;              //No CW ID in FT4 or FT8 mode
  if((icw[0]>0) and (!m_bFast9)) tx2 += icw[0]*2560.0/48000.0;  //Full length including CW ID
  if(tx2>m_TRperiod) tx2=m_TRperiod;
  if(!m_txFirst and m_mode!="WSPR" and m_mode!="FST4W") {
    tx1 += m_TRperiod;
    tx2 += m_TRperiod;
  }

  qint64 ms = nowUtc.toMSecsSinceEpoch() % 86400000;
  int nsec=ms/1000;
  double tsec=0.001*ms;
  double t2p=fmod(tsec,2*m_TRperiod);
  bool const scheduledNetworkTx = scheduledNetworkTxMode ();
  auto const networkStart = network_tx_start_plan (
    nowUtc.toMSecsSinceEpoch (), qRound64 (1000. * m_TRperiod), m_txFirst,
    m_mode == "FT4" ? 300 : 500, m_networkTxLastAttemptedSlotMs);
  auto const nowMs = nowUtc.toMSecsSinceEpoch ();
  if (m_networkHandoff.id ())
    {
      auto const& plan = m_networkHandoff.plan ();
      if (nowMs >= plan.latest_start_ms - txAudioDelayMs ())
        {
          auto const reason = m_networkHandoff.waitingForFinal ()
            ? tr ("Skipping network TX because the final receive decode was not submitted.")
            : tr ("Skipping network TX because the stream or radio was not ready in time.");
          cancelNetworkPreparation (reason);
          showStatusMessage (reason);
        }
      else if (!scheduledNetworkTx || !m_auto || !networkStart.preparation_window_open
               || plan.slot_start_ms != networkStart.slot_start_ms)
        cancelNetworkPreparation (tr ("Scheduled transmission changed."));
    }
  if (m_keyedPreparation && nowMs >= m_networkTxLatestStartMs)
    {
      noteTxStopReason (TxEvidence::TxStopReason::Error);
      stopTx ();
      showStatusMessage (tr ("Skipping network TX because PTT or the TX delay missed the start window."));
      return;
    }
  m_s6=fmod(tsec,6.0);
  int nseq = fmod(double(nsec),m_TRperiod);
  m_tRemaining=m_TRperiod - fmod(tsec,m_TRperiod);

  if(m_mode=="Echo") {
    tx1=0.0;
    tx2=txDuration;
    if(m_auto and m_s6>4.0) m_bEchoTxOK=true;
  }

  if(m_mode=="WSPR" or m_mode=="FST4W") {
    processBeaconActions (m_beaconTxController.observeUtc (nowUtc.toMSecsSinceEpoch ()));

  } else {
    // For all modes other than WSPR and FST4W
    m_bTxTime = (t2p >= tx1) and (t2p < tx2);
    if(m_mode=="Echo") {
        m_bTxTime = (t2p >= tx1) and (t2p < (tx2+m_config.txDelay())) and m_bEchoTxOK;
    }
    if(m_mode=="FT8" and ui->tx5->currentText().contains("/B ")) {
      //FT8 beacon transmission from Tx5 only at top of a UTC minute
      double t4p=fmod(tsec,4*m_TRperiod);
      if(t4p >= 30.0) m_bTxTime=false;
    }
  }
  if(m_tune) m_bTxTime=true;                 //"Tune" takes precedence
  bool const networkBeaconSlotAllowed = m_mode != "FT8"
    || !ui->tx5->currentText ().contains ("/B ")
    || networkStart.slot_start_ms % 60000 < 30000;
  if (scheduledNetworkTx && networkBeaconSlotAllowed
      && nowUtc.toMSecsSinceEpoch () < networkStart.slot_start_ms
      && (networkStart.preparation_window_open
          || m_networkTxAudioStartMs == networkStart.audio_start_ms))
    m_bTxTime = true;

  bool const nominalTransmitPeriod = m_txFirst ? t2p < m_TRperiod : t2p >= m_TRperiod;
  auto const periodStart = qt_truncate_date_time_to(nowUtc, qRound(m_TRperiod * 1000.0));
  if (m_autoRespondPeriodState.observePeriod(periodStart, !nominalTransmitPeriod,
                                             pendingCqAutoRespondIntent(), autoRespondPolicy())) {
    m_autoRespondScores.reset();
  }

  if(m_transmitting or m_auto or m_tune) {
    m_dateTimeLastTX = QDateTime::currentDateTimeUtc ();

// Check for "txboth" (FT4 testing purposes only)
    QFile f(m_appDir + "/txboth");
    if(f.exists() and fmod(tsec,m_TRperiod) < (0.5 + 105.0*576.0/12000.0)) m_bTxTime=true;

    if (wsprGuardBlocksTx ()) {
      m_bTxTime=false;
      if (m_auto) auto_tx_mode (false);
      // Live entry ignores m_bTxTime, so stop it here.
      if (liveEntryMode () && m_transmitting) abort_jtty_tx ();
    }

    if(m_mode=="FT8" and SpecOp::FOX==m_specOp) {
      auto const guard = FoxGuardBands::check (m_operatingFrequency.rx ());
      if (guard.blocked) {
        m_bTxTime=false;
        if (m_auto) auto_tx_mode (false);
        if (m_tune) stop_tuning();

        QString message;
        if (guard.kind == FoxGuardBands::GuardKind::StandardFT8) {
          message = tr ("Please choose another dial frequency.\n"
                        "Must be 3Khz away from %1.\n"
                        "WSJT-X will not operate in Fox mode\n"
                        "overlapping the standard FT8 sub-bands.").arg (guard.guard_frequency);
        } else {
          message = tr ("Please choose another dial frequency.\n"
                        "WSJT-X will not operate in Fox mode\n"
                        "overlapping the WSPR sub-bands.");
        }

        QTimer::singleShot (0, this, [=] {               // don't block guiUpdate
          MessageBox::warning_message (this, tr ("Fox Mode warning"), message);
        });
      }
    }

    if (m_config.watchdog() && m_mode!="WSPR" && m_mode!="FST4W"
        && m_idleMinutes >= m_config.watchdog ()) {
      tx_watchdog (true);       // disable transmit
    }

    double fTR=float((ms%int(1000.0*m_TRperiod)))/int(1000.0*m_TRperiod);

    QString txMsg;
    if(m_ntx == 1) txMsg=ui->tx1->text();
    if(m_ntx == 2) txMsg=ui->tx2->text();
    if(m_ntx == 3) txMsg=ui->tx3->text();
    if(m_ntx == 4) txMsg=ui->tx4->text();
    if(m_ntx == 5) txMsg=ui->tx5->currentText();
    if(m_ntx == 6) txMsg=ui->tx6->text();
    int msgLength=txMsg.trimmed().length();
    if(should_stop_for_missing_tx_payload (m_mode, msgLength, m_tune)) on_stopTxButton_clicked();

    bool const startWindowOpen = !scheduledNetworkTx || networkStart.preparation_window_open;
    bool const startTransmit = g_iptt == 0 && !networkTxStopping ()
      && m_config.radio_mode_ready () && startWindowOpen
      && can_start_transmit (m_mode, m_bTxTime, scheduledNetworkTx ? 0. : fTR, msgLength, m_tune);
    if (startTransmit && m_waitCallTimeoutOwner == WaitCallTimeoutOwner::WaitAndCall
        && m_waitCallTransmissionsRemaining == 0) {
      stopWCTimeout ();
    } else if (startTransmit && (!scheduledNetworkTx
               || prepareNetworkTx (networkStart, qRound64 (1000. * m_TRperiod), nowMs))) {
      cancelDialSteps ();
      m_networkTxAudioStartMs = scheduledNetworkTx ? networkStart.audio_start_ms : -1;
      m_networkTxLatestStartMs = scheduledNetworkTx ? networkStart.latest_start_ms : -1;
      if (scheduledNetworkTx)
        {
          m_networkTxLastAttemptedSlotMs = networkStart.slot_start_ms;
          m_keyedPreparation = m_networkHandoff.take ();
        }
      setBestSPArmed (false);
      //### Allow late starts
      icw[0]=m_ncw;
      g_iptt = 1;
      if (m_beaconTxController.txLifecycle () == BeaconTx::TxLifecycle::Decided)
        {
          processBeaconActions (m_beaconTxController.txStartRequested ());
        }
      reapplyCurrentRigFrequencyCorrection ();
      if(m_mode=="FT8") {
        if (SpecOp::FOX == m_specOp) {
          if(m_config.superFox()) {
            ui->TxFreqSpinBox->setValue(750);            //SuperFox transmits at 750 Hz
          } else {
            if (ui->TxFreqSpinBox->value() > 900) {
              ui->TxFreqSpinBox->setValue(500);
            }
          }
        }
        else if (SpecOp::HOUND == m_specOp && !m_config.superFox()) {
          HoundTransmissionPolicy::ClassicTxStartInput input;
          input.autoEnabled = m_auto;
          input.tune = m_tune;
          input.selectedTxMessage = m_ntx;
          input.currentTxFrequency = ui->TxFreqSpinBox->value();
          auto const plan = HoundTransmissionPolicy::planClassicTxStart (
            m_houndTransmissionState, input);
          if (HoundTransmissionPolicy::FrequencyAction::RandomizeCalling
              == plan.frequencyDecision.action) {
              // Hound randomized range: 1000-3000 Hz
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
              ui->TxFreqSpinBox->setValue (QRandomGenerator::global ()->bounded (1000, 2999));
#else
              ui->TxFreqSpinBox->setValue ((qrand () % 2000) + 1000);
#endif
          } else if (HoundTransmissionPolicy::FrequencyAction::Set
                     == plan.frequencyDecision.action) {
            ui->TxFreqSpinBox->setValue (plan.frequencyDecision.frequency);
          }
          m_houndTransmissionState = plan.nextState;
        }
      }
      

// If HoldTxFreq is not checked, randomize Fox's Tx Freq
// NB: Maybe this should be done no more than once every 5 minutes or so ?
      if(m_mode=="FT8" and SpecOp::FOX==m_specOp and !ui->cbHoldTxFreq->isChecked() && !m_config.superFox()) {
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        ui->TxFreqSpinBox->setValue (QRandomGenerator::global ()->bounded (300, 599));
#else
        ui->TxFreqSpinBox->setValue(300.0 + 300.0*double(qrand())/RAND_MAX);
#endif
      }

      setXIT (ui->TxFreqSpinBox->value ());
    }
    if(!m_bTxTime and !m_tune and !liveEntryMode ()) m_btxok=false;       //Time to stop transmitting
  }

  if ((m_mode=="WSPR" or m_mode=="FST4W")
      && m_beaconTxController.transmitWindow () && nseq > tx2)
    {
      processBeaconActions (m_beaconTxController.transmitWindowEnded ());
      m_btxok=false;
    }


  // Calculate Tx tones when needed
  if((g_iptt==1 && m_iptt0==0) || m_restart) {
//----------------------------------------------------------------------
    QByteArray ba;
    QByteArray ba0;

    if(m_mode=="WSPR") {
      ba=WSPR_message().toLatin1();
    } else {
        if(SpecOp::HOUND == m_specOp and m_ntx!=3) {   //Hound transmits only Tx1 or Tx3
        m_ntx=1;
        ui->txrb1->setChecked(true);
      }

      QString txText;
      if(m_ntx == 1) txText=ui->tx1->text();
      if(m_ntx == 2) txText=ui->tx2->text();
      if(m_ntx == 3) txText=ui->tx3->text();
      if(m_ntx == 4) txText=ui->tx4->text();
      if(m_ntx == 5) txText=ui->tx5->currentText();
      if(m_ntx == 6) txText=ui->tx6->text();
      ba=expandTxMacros(txText).toLocal8Bit();
    }

    ba2msg(ba,message);
    int ichk=0;
    int msgsent_length=37;
    std::fill_n(msgsent, sizeof msgsent, ' ');
    msgsent[37]=0;
    auto const previous_message = m_currentMessage;
    auto const previous_message_type = m_currentMessageType;
    m_currentMessageType = 0;
    if(m_tune or m_mode=="Echo") {
      itone[0]=0;
      auto const generated_label = m_tune ? QByteArrayLiteral("TUNE") : QByteArrayLiteral("ECHO");
      std::copy(generated_label.cbegin(), generated_label.cend(), msgsent);
      if(!m_tune and (ui->rbEchoMessage->isChecked() or ui->rbEchoCW->isChecked())) {
        QString echoMsg=(ui->leEchoMessage->text()+"      ").left(6);
        gen_echocall_(const_cast <char *> (echoMsg.toLatin1().constData()),const_cast<int *>(itone),(FCL)6);
      }
    } else {
      if(m_mode=="JT4") gen4_(message, &ichk , msgsent, const_cast<int *> (itone),
                                &m_currentMessageType, (FCL)22, (FCL)22);
      if(m_mode=="JT9") gen9_(message, &ichk, msgsent, const_cast<int *> (itone),
                                &m_currentMessageType, (FCL)22, (FCL)22);
      if(m_mode=="JT65") gen65(message, &ichk, msgsent, const_cast<int *> (itone),
                                  &m_currentMessageType);
      if(m_mode=="WSPR") genwspr_(message, msgsent, const_cast<int *> (itone),
                                    (FCL)22, (FCL)22);
      if(m_mode=="JT4" or m_mode=="JT9" or m_mode=="JT65" or m_mode=="WSPR") msgsent_length=22;
      if(m_mode=="MSK144" or m_mode=="FT8" or m_mode=="FT4"
         or m_mode=="FST4" or m_mode=="FST4W" || "Q65" == m_mode) {
        if(m_mode=="MSK144") {
          genmsk_128_90_(message, &ichk, msgsent, const_cast<int *> (itone),
                         &m_currentMessageType, (FCL)37, (FCL)37);
          if(m_restart && !should_block_generated_transmit (
               QString::fromLatin1 (msgsent), m_tune)) {
            int nsym=144;
            if(itone[40]==-40) nsym=40;
            m_modulator->set_nsym(nsym);
          }
        }

        if(m_mode=="FT8") {
          if(SpecOp::FOX==m_specOp and ui->tabWidget->currentIndex()==fox_queue_tab_index) {
            if (!foxTxSequencer()) return;
          } else {
            int i3=0;
            int n3=0;
            char ft8msgbits[77];
            genft8_(message, &i3, &n3, msgsent, const_cast<char *> (ft8msgbits),
                    const_cast<int *> (itone), (FCL)37, (FCL)37);
            if (!should_block_generated_transmit (QString::fromLatin1 (msgsent), m_tune)) {
              int nsym=79;
              int nsps=4*1920;
              float fsample=48000.0;
              float bt=2.0;
              float f0=ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ();
              int icmplx=0;
              int nwave=nsym*nsps;
              gen_ft8wave_(const_cast<int *>(itone),&nsym,&nsps,&bt,&fsample,&f0,foxcom_.wave,
                           foxcom_.wave,&icmplx,&nwave);
              if(SpecOp::FOX == m_specOp) {
                //Fox must generate the full Tx waveform, not just an itone[] array.
                QString fm = QString::fromStdString(message).trimmed();
                clearFoxTxMessages();
                foxGenWaveform(0,fm);
                foxcom_.nslots=1;
                foxcom_.nfreq=ui->TxFreqSpinBox->value();
                if(m_config.split_mode()) foxcom_.nfreq = foxcom_.nfreq - m_operatingFrequency.audioOffset ();  //Fox Tx freq
                QString foxCall=m_config.my_callsign() + "         ";
                ::memcpy(foxcom_.mycall, foxCall.toLatin1(), sizeof foxcom_.mycall); //Copy Fox callsign into foxcom_
                bool bSuperFox=m_config.superFox();
                auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("sfox_1.dat")).toLocal8Bit()};
                foxcom_.bMoreCQs=ui->cbMoreCQs->isChecked();
                foxcom_.bSendMsg=ui->cbSendMsg->isChecked();
                memcpy(foxcom_.textMsg, m_freeTextMsg.leftJustified(26,' ').toLatin1(),26);
                foxgen_(&bSuperFox, fname.constData(), (FCL)fname.size());
                if(bSuperFox) {
                  if(sfox_tx()) {
                    displayFoxTxMsgs();
                    writeFoxTxMsgs();
                  }
                }
              }
            }
          }
        }
        if(m_mode=="FT4") {
          int ichk=0;
          char ft4msgbits[77];
          genft4_(message, &ichk, msgsent, const_cast<char *> (ft4msgbits),
                  const_cast<int *>(itone), (FCL)37, (FCL)37);
          if (!should_block_generated_transmit (QString::fromLatin1 (msgsent), m_tune)) {
            int nsym=103;
            int nsps=4*576;
            float fsample=48000.0;
            float f0=ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ();
            int nwave=(nsym+2)*nsps;
            int icmplx=0;
            gen_ft4wave_(const_cast<int *>(itone),&nsym,&nsps,&fsample,&f0,foxcom_.wave,
                         foxcom_.wave,&icmplx,&nwave);
          }
        }
        if(m_mode=="FST4" or m_mode=="FST4W") {
          int ichk=0;
          int iwspr=0;
          char fst4msgbits[101];
          QString wmsg;
          if(m_mode=="FST4W") {
            iwspr = 1;
            wmsg=WSPR_message();
            ba=wmsg.toLatin1();
            ba2msg(ba,message);
          }
          genfst4_(message,&ichk,msgsent,const_cast<char *> (fst4msgbits),
                   const_cast<int *>(itone), &iwspr, (FCL)37, (FCL)37);
          if (!should_block_generated_transmit (QString::fromLatin1 (msgsent), m_tune)) {
            int hmod=1;
            if(m_config.x2ToneSpacing()) hmod=2;
            if(m_config.x4ToneSpacing()) hmod=4;
            int nsps=720;
            if(m_TRperiod==30) nsps=1680;
            if(m_TRperiod==60) nsps=3888;
            if(m_TRperiod==120) nsps=8200;
            if(m_TRperiod==300) nsps=21504;
            if(m_TRperiod==900) nsps=66560;
            if(m_TRperiod==1800) nsps=134400;
            nsps=4*nsps;                           //48000 Hz sampling
            int nsym=160;
            float fsample=48000.0;
            float dfreq=hmod*fsample/nsps;
            float f0=ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset () + 1.5*dfreq;
            if(m_mode=="FST4W") f0=ui->WSPRfreqSpinBox->value() - m_operatingFrequency.audioOffset () + 1.5*dfreq;
            int nwave=(nsym+2)*nsps;
            int icmplx=0;
            gen_fst4wave_(const_cast<int *>(itone),&nsym,&nsps,&nwave,
                          &fsample,&hmod,&f0,&icmplx,foxcom_.wave,foxcom_.wave);
          }
        }
        if(m_mode=="Q65") {
          int i3=-1;
          int n3=-1;
          int iflag=0;
          if(m_specOp==SpecOp::Q65_PILEUP && !m_q65PileupCopiedLastRxCall.isEmpty () &&
             m_q65PileupCopiedLastRxCall == Radio::base_callsign (ui->dxCallEntry->text ())) {
            iflag=1;
          }
          m_q65PileupCopiedLastRxCall.clear();  // single-consume: don't let a stale match ride a later Tx
          genq65_(message, &ichk,msgsent, const_cast<int *>(itone), &i3, &n3, &iflag, (FCL)37, (FCL)37);
          if (!should_block_generated_transmit (QString::fromLatin1 (msgsent), m_tune)) {
            int nsps=1800;
            if(m_TRperiod==30) nsps=3600;
            if(m_TRperiod==60) nsps=7200;
            if(m_TRperiod==120) nsps=16000;
            if(m_TRperiod==300) nsps=41472;
            int nsps4=4*nsps;                           //48000 Hz sampling
            int nsym=85;
            float fsample=48000.0;
            int nwave=(nsym+2)*nsps4;
            int icmplx=0;
            float f0=ui->TxFreqSpinBox->value()-m_operatingFrequency.audioOffset ();
            double toneSpacing=fsample/nsps4;
            genwave_(const_cast<int *>(itone),&nsym,&nsps4,&nwave,
                     &fsample,&toneSpacing,&f0,&icmplx,foxcom_.wave,foxcom_.wave);
          }
        }
      }
      msgsent[msgsent_length]=0;
    }

    QString const generated_message = QString::fromLatin1(msgsent);
    if (should_block_generated_transmit (generated_message, m_tune)) {
      m_currentMessageType = previous_message_type;
      m_tx_when_ready = false;
      ptt1Timer.stop ();
      m_btxok = false;
      m_bTxTime = false;
      m_restart = false;
      if (m_beaconTxController.txLifecycle () == BeaconTx::TxLifecycle::StartRequested)
        {
          auto const failedPlanId = m_beaconTxController.txPlanId ();
          processBeaconActions (m_beaconTxController.txStartResult (
            failedPlanId, false));
          processBeaconActions (m_beaconTxController.txStopped (failedPlanId));
        }
      releaseNetworkPreparation (std::exchange (m_keyedPreparation, 0));
      show_generated_message_error ();
      if (m_auto) auto_tx_mode (false);
      if (m_transmitting) {
        stopTx ();
      } else {
        g_iptt = 0;
      }
      statusUpdate ();
      return;
    }

    clear_generated_message_error ();
    if (m_lastMessageSent != previous_message
        || m_lastMessageType != previous_message_type)
      {
        m_lastMessageSent = previous_message;
        m_lastMessageType = previous_message_type;
      }
    m_currentMessage = generated_message;
    if (m_currentMessage != previous_message) statusUpdate ();

    if(m_QSOProgress==REPORT || m_QSOProgress==ROGER_REPORT) m_bSentReport=true;
    if(m_bSentReport and (m_QSOProgress<REPORT or m_QSOProgress>ROGER_REPORT)) m_bSentReport=false;
    if(SpecOp::EU_VHF==m_specOp) {
      if(m_ntx==2) m_xSent=ui->tx2->text().right(13);
      if(m_ntx==3) m_xSent=ui->tx3->text().right(13);
    }
    if(SpecOp::FIELD_DAY==m_specOp or SpecOp::RTTY==m_specOp) {
      if(m_ntx==2 or m_ntx==3) {
        QStringList t=ui->tx2->text().split(' ', SkipEmptyParts);
        int n=t.size();
        if (n > 3) m_xSent=t.at(n-2) + " " + t.at(n-1);
      }
    }
    if (m_keyedPreparation && !m_config.radio_mode_ready ())
      {
        requestTxStop (TxEvidence::TxStopReason::Error);
        return;
      }
    if (g_iptt == 1 && m_iptt0 == 0 && m_config.radio_mode_ready ()) {
      if (!liveEntryMode ())
        {
          beginTxEvidenceSession ();
        }
      m_hamlibTxActive = m_outputRouter && !m_tci_audio && networkTxSelected ();
      if (m_keyedPreparation)
        qInfo () << "Network TX PTT requested" << m_keyedPreparation
                 << "elapsed ms" << m_networkStartClock.elapsed ();
      m_config.transceiver_ptt (true);
      m_tx_when_ready = true;
      if (m_tx_inhibited) startTxAudioAfterPttDelay ();
    }

    m_bCallingCQ = 6 == m_ntx
      || m_currentMessage.contains (cq_or_qrz_message_regexp);
    m_maxPoints=-1;

    if (m_tune) {
      m_currentMessage = "TUNE";
      m_currentMessageType = -1;
    }
    bool const superFoxFoxTx = m_mode=="FT8" && m_config.superFox() && m_specOp==SpecOp::FOX;
    if(m_restart) {
      if(!superFoxFoxTx && !liveEntryMode ()) write_all("Tx",m_currentMessage);
      if (m_config.TX_messages () and m_mode!="Echo" and !superFoxFoxTx) {
        rxFrequencyDisplay ()->displayTransmittedText(m_currentMessage.trimmed(),m_mode,
                     ui->TxFreqSpinBox->value(),m_bFastMode,m_TRperiod,m_config.superFox());
        }
    }

    auto t2 = QDateTime::currentDateTimeUtc ().toString ("hhmm");
    icw[0] = 0;
    auto msg_parts = m_currentMessage.split (' ', SkipEmptyParts);
    if (msg_parts.size () > 2) {
      // clean up short code forms
      msg_parts[0].remove (QChar {'<'});
      msg_parts[0].remove (QChar {'>'});
      msg_parts[1].remove (QChar {'<'});
      msg_parts[1].remove (QChar {'>'});
    }
    auto is_73 = message_is_73 (m_currentMessageType, msg_parts);
    m_sentFirst73 = is_73
      && !message_is_73 (m_lastMessageType, m_lastMessageSent.split (' ', SkipEmptyParts));
    auto const previousCompletion = m_qsoCompletion;
    bool const repeatRr73 = updateRepeatTransmission (msg_parts);
    bool const firstRepeat = repeatRr73 && previousCompletion != m_qsoCompletion;
    if (firstRepeat || m_sentFirst73 || (is_73 && CALLING == m_QSOProgress)) {
      m_qsoStop=t2;
      if(m_config.id_after_73 ()) {
        icw[0] = m_ncw;
      }
      if((m_config.prompt_to_log() or m_config.autoLog()) && !m_tune && CALLING != m_QSOProgress)
        {
        if (m_config.repeat_Tx() && (m_mode=="MSK144" or m_mode=="Q65") && m_ntx != 4) cease_auto_Tx_after_QSO ();
        if (!(m_mode=="FT4" && SpecOp::NA_VHF==m_specOp && m_config.NCCC_Sprint())) scheduleLogQso();
        }
      else
        {
          if (!repeatRr73) cease_auto_Tx_after_QSO ();
        }
    }

    bool b=("FT8"==m_mode or "FT4"==m_mode or "Q65"==m_mode or "JT65"==m_mode or "JT9"==m_mode) and autoSequenceActive ();
    if(is_73 and (m_config.disable_TX_on_73() or b)) {
      m_nextCall="";  //### Temporary: disable use of "TU;" messages;
      if(m_nextCall!="") {
        useNextCall();
      } else {
        if(m_config.repeat_Tx() && (m_mode=="MSK144" or m_mode=="Q65")) {
           if (!repeatRr73) startWaitRetry(true, int(20000.0*m_TRperiod), m_dateTimeSeqStart, false);  // send RR73 up to 10 times
        } else {
          auto_tx_mode (false);
          if(b) {
            m_ntx=6;
            ui->txrb6->setChecked(true);
            m_QSOProgress = CALLING;
          }
        }
      }
    }

    if(m_config.id_interval () >0) {
      int nmin=(m_sec0-m_secID)/60;
      if(m_sec0<m_secID) nmin=m_config.id_interval();
      if(nmin >= m_config.id_interval()) {
        icw[0]=m_ncw;
        m_secID=m_sec0;
      }
    }

    if ((m_currentMessageType < 6 || 7 == m_currentMessageType)
        && msg_parts.length() >= 3
        && (msg_parts[1] == m_config.my_callsign () ||
            msg_parts[1] == m_baseCall))
    {
      int i1;
      bool ok;
      i1 = msg_parts[2].toInt(&ok);
      if(ok and i1>=-50 and i1<50)
      {
        m_rptSent = msg_parts[2];
        m_qsoStart = t2;
      } else {
        if (msg_parts[2].mid (0, 1) == "R")
        {
          i1 = msg_parts[2].mid (1).toInt (&ok);
          if (ok and i1 >= -50 and i1 < 50)
          {
            m_rptSent = msg_parts[2].mid (1);
            m_qsoStart = t2;
          }
        }
      }
    }
    m_restart=false;
//----------------------------------------------------------------------
  } else {
    if (!m_auto && m_sentFirst73) {
      m_sentFirst73 = false;
    }
  }

  if (g_iptt == 1 && m_iptt0 == 0) {
    auto const& current_message = QString::fromLatin1 (msgsent);
    if(m_config.watchdog () && m_mode!="WSPR" && m_mode!="FST4W"
       && current_message != m_msgSent0) {
      tx_watchdog (false);  // in case we are auto sequencing
      m_msgSent0 = current_message;
    }

    if (m_mode != "FST4W" && m_mode != "WSPR" && m_mode!="Echo")
      {
        bool const superFoxFoxTx = m_mode=="FT8" && m_config.superFox() && m_specOp==SpecOp::FOX;
        if(!m_tune && !superFoxFoxTx && !liveEntryMode ()) {
          write_all("Tx",m_currentMessage);
        }
          if (m_config.TX_messages () && !m_tune && SpecOp::FOX!=m_specOp && !liveEntryMode ()) {
              rxFrequencyDisplay ()->displayTransmittedText(current_message.trimmed(),
              m_mode,ui->TxFreqSpinBox->value(),m_bFastMode,m_TRperiod,m_config.superFox());
          }
      }

    switch (m_ntx)
    {
      case 1: m_QSOProgress = REPLYING; break;
      case 2: m_QSOProgress = REPORT; break;
      case 3: m_QSOProgress = ROGER_REPORT; break;
      case 4: m_QSOProgress = ROGERS; break;
      case 5: m_QSOProgress = SIGNOFF; break;
      case 6: m_QSOProgress = CALLING; break;
      default: break;             // determined elsewhere
    }
    m_transmitting = true;
    transmitDisplay (true);
    statusUpdate ();
  }

  if((!m_btxok && m_btxok0 && g_iptt==1)) {
    stopTx();
    if ("1" == m_env.value ("WSJT_TX_BOTH", "0")) {
      m_txFirst = !m_txFirst;
      ui->txFirstCheckBox->setChecked (m_txFirst);
    }
  }

  if(m_startAnother && !m_wav_load_coordinator.isLoading ()) {
    if(m_mode=="MSK144") {
      m_wait++;
    }
    if(m_mode!="MSK144" or m_wait>=4) {
      m_wait=0;
      m_startAnother=false;
      on_actionOpen_next_in_directory_triggered();
    }
  }

  if(m_mode=="FT8" or m_mode=="MSK144" or m_mode=="FT4" or m_mode=="Q65") {
    if(ui->txrb1->isEnabled() and
       (SpecOp::NA_VHF==m_specOp or
        SpecOp::FIELD_DAY==m_specOp or
        SpecOp::RTTY==m_specOp or
        SpecOp::WW_DIGI==m_specOp or
        SpecOp::ARRL_DIGI==m_specOp or
        SpecOp::Q65_PILEUP==m_specOp)) {
      //We're in a contest-like mode other than EU_VHF: start QSO with Tx2.
      ui->tx1->setEnabled(false);
      ui->txb1->setEnabled(false);
    }
    if(!ui->tx1->isEnabled() and SpecOp::EU_VHF==m_specOp) {
      //We're in EU_VHF mode: start QSO with Tx1.
      ui->tx1->setEnabled(true);
      ui->txb1->setEnabled(true);
    }
  }
  if(m_mode=="Echo" and !m_monitoring and !m_auto and !m_diskData) m_echoRunning=false;

  if(m_mode=="Q65") {
    bool qmap_hasDecodes=false;
    bool qmap_batchComplete=false;
    int qmap_requestedKHz=0;
    if (qmap_decoder_region_available && ipc_qmap && mem_qmap.lock ()) {
      int n=0;
      if(decoderBusy ()) n=1;
      ipc_qmap->decodes.nWDecoderBusy=n;
      n=0;
      if(m_transmitting) n=m_TRperiod;
      ipc_qmap->decodes.nWTransmitting=n;
      if(ipc_qmap->decodes.ndecodes > 0) {
        memcpy(&qmapcom, &ipc_qmap->decodes, sizeof(qmapcom));  //Fetch the new decode(s)
        qmap_hasDecodes=true;
      }
      qmap_batchComplete=acknowledgeQMapDecodeBatch(ipc_qmap->decodes);
      if(ipc_qmap->decodes.kHzRequested>0) {
        qmap_requestedKHz=ipc_qmap->decodes.kHzRequested;
        ipc_qmap->decodes.kHzRequested=0;
      }
      mem_qmap.unlock();
    }
    if(qmap_hasDecodes) readWidebandDecodes();
    if(qmap_batchComplete) m_fetched=0;
    if(qmap_requestedKHz>0) {
      requestNominalFrequencyChange (
        (m_operatingFrequency.rx ()/1000000)*1000000 + 1000*qmap_requestedKHz,
        FrequencyRequestOrigin::Automatic);
    }
  } else {
    if (qmap_decoder_region_available && ipc_qmap && mem_qmap.lock ()) {
      ipc_qmap->decodes.kHzRequested=0;
      mem_qmap.unlock ();
    }
  }

  {
    QByteArray qmap_decodeRow;
    QMapClickAction qmap_clickAction=QMapClickAction::None;
    bool qmap_hasClickRequest=false;
    if (qmap_click_mailbox_available && ipc_qmap && mem_qmap.lock ()) {
      if (ipc_qmap->click.action != QMapClickAction::None) {
        qmap_decodeRow = QByteArray {ipc_qmap->click.selectedDecode,
                                    static_cast<int> (QMapDecodeRowSize)};
        qmap_clickAction = ipc_qmap->click.action;
        ipc_qmap->click.action = QMapClickAction::None;
        qmap_hasClickRequest = true;
      }
      mem_qmap.unlock ();
    }
    // UI and rig updates must not hold the shared-memory lock used by QMAP's decoder.
    if (qmap_clickAction == QMapClickAction::Disarm) {
      if(m_mode=="Q65" && SpecOp::NONE==m_specOp && ui->autoButton->isChecked()) {
        ui->autoButton->click();
      }
    } else if (qmap_hasClickRequest) {
      auto const record = parseQMapDecodeRecord (qmap_decodeRow);
      if (record) qmapCallSandP (*record,
        qmap_clickAction == QMapClickAction::SelectAndEnableTx);
    }
  }

//Once per second (onesec)
  if(nsec != m_sec0) {
    if (m_mode == "Q65" && m_specOp == SpecOp::NONE
        && nsec / 30 != m_sec0 / 30 && !m_EMECall.isEmpty()
        && qmapcom.nQDecoderDone != 2) {
      refreshQmapActiveStations(nowUtc);
    }
    logDecoderProgress();
    //    qDebug()   << "AAA" << nsec % 60;
    // Reset duplicate identities between early-decode passes.
    if (m_mode=="FT8" && !m_diskData && ((m_multithreadFT8 && m_ft8DecoderStart<2) or m_operatingFrequency.rx ()>45000000)) {
      QDateTime now = QDateTime::currentDateTimeUtc();
      int s = now.time().toString("ss").toInt();
      if (m_ft8DecoderStart<2 or m_operatingFrequency.rx ()>45000000) {
        if ((s == 7 || s == 22 ||s == 37 || s == 52) && decoderBusy ()) {
          recoverDecoderAtBoundary ("FT8 early-decode boundary", false);
        }
        if (s == 10 || s == 25 ||s == 40 || s == 55) earlyDecodeKeys.clear();
      }
    }

    // reset blank line for MSK144
    if (m_mode=="MSK144") {
      QDateTime now = QDateTime::currentDateTimeUtc();
      int s = now.time().toString("ss").toInt();
      if ((m_TRperiod==5 && (s==0 || s==5 || s==10 || s==15 || s==20 || s==25 || s==30 || s==35 || s==40 || s==45 || s==50 || s==55))
          or (m_TRperiod==10 && (s==0 || s==10 || s==20 || s==30 || s==40 || s==50))
          or (m_TRperiod==15 && (s==0 || s==15 || s==30 || s==45))
          or (m_TRperiod==30 && (s==0 || s==30))) {
        BlankLineInserted = false;
        m_dateTimeSeqStart = qt_truncate_date_time_to (receiveDateTime (), m_TRperiod * 1.e3);
      }
    }

    if (m_tune && !m_footswitchTune && m_config.tune_watchdog() && !(m_mode=="WSPR" || m_mode=="FST4W")) {
        QString remtime;
        remtime = QString::asprintf("%.0f s",tuneATU_Timer.remainingTime()/1000.0);
        ui->tuneButton->setText(remtime);  // display Tune watchdog countdog
    }

    // prevent tuning on top of a SuperFox message
    if (SpecOp::HOUND==m_specOp && m_config.superFox() && m_tune) {
      QDateTime now = QDateTime::currentDateTimeUtc();
      int s = now.time().toString("ss").toInt();
      if ((s >= 0 && s < 15) || (s >= 30 && s < 45)) ui->tuneButton->click ();
    }

    if(m_mode=="FST4") chk_FST4_freq_range();
    if( SpecOp::HOUND == m_specOp ) {
      qint32 tHound=QDateTime::currentMSecsSinceEpoch()/1000 - m_tAutoOn;
      //To keep calling Fox, Hound must reactivate Enable Tx at least once every 2 minutes
      if(m_ntx==1 and m_auto) {
        if(tHound >= 180 and tHound < 240 and !normalWatchdogWarningActive ()) {
          watchdog_label.setText (" HWD:2m ");
        }
        if(tHound >= 240 and tHound < 300) {
          Theme::setState (&watchdog_label, State::Warning);
          watchdog_label.setText (" HWD:1m ");
        }
        if(tHound >= 300) {
          auto_tx_mode(false);
          statusUpdate ();
          Theme::setState (&watchdog_label, State::Error);
          watchdog_label.setText (" HWD:0m ");
        }
      }
    }

    progressBar.setVisible(!liveEntryMode ());
    progressBar.setTransmitProgress (m_config.progressBar_red () && m_transmitting);
    progressBar.setFormat ("%v/%m");
    if(m_mode=="Echo") {
      progressBar.setMaximum(3);
      int n=0;
      if(m_transmitting or m_monitoring) n=int(m_s6)%3;
      progressBar.setValue(n);
    }
    if(m_mode!="Echo" && !liveEntryMode ()) {
      if(m_monitoring or m_transmitting) {
        progressBar.setMaximum(m_TRperiod);
        int isec=int(fmod(tsec,m_TRperiod));
        if(m_TRperiod-int(m_TRperiod)>0.0) {
          QString progBarLabel;
          progBarLabel = progBarLabel.asprintf("%d/%3.1f",isec,m_TRperiod);
          progressBar.setFormat (progBarLabel);
        }
        progressBar.setValue(isec);
      } else {
        progressBar.setValue(0);
      }
    }

    astroUpdate ();

    if(m_transmitting) {
      char s[42];
      if(SpecOp::FOX==m_specOp and ui->tabWidget->currentIndex()==fox_queue_tab_index) {
        snprintf(s,sizeof(s),"Tx:  %d Slots",foxcom_.nslots);
      } else {
        snprintf(s,sizeof(s),"Tx: %s",msgsent);
      }
      m_nsendingsh=0;
      if(s[4]==64) m_nsendingsh=1;
      if(m_nsendingsh==1 or m_currentMessageType==7) {
        Theme::setState (&tx_status_label, State::Information);
      } else if(m_nsendingsh==-1 or m_currentMessageType==6) {
        Theme::setState (&tx_status_label, State::FreeText);
      } else {
        Theme::setState (&tx_status_label, State::Filtered);
      }
      if(m_tune) {
        tx_status_label.setText("Tx: TUNE");
      } else {
        if(m_mode=="Echo") {
          tx_status_label.setText("Tx: ECHO");
        } else {
          s[40]=0;
          QString t{QString::fromLatin1(s)};
          if(SpecOp::FOX==m_specOp and ui->tabWidget->currentIndex()==fox_queue_tab_index and foxcom_.nslots==1) {
              t=m_fm1.trimmed();
          }
          if(m_mode=="FT4" or liveEntryMode ()) t="Tx: "+ m_currentMessage;
          if (liveEntryMode ()) {
            tx_status_label.setToolTip (t);
            tx_status_label.setAccessibleDescription (t);
            t = tx_status_label.fontMetrics ().elidedText (
              t, Qt::ElideRight, qMax (100, statusBar ()->width () / 4));
          }
          tx_status_label.setText(t.trimmed());
        }
      }
    } else if(m_generated_message_error && !m_tx_watchdog) {
      update_generated_message_error ();
    } else if(m_monitoring) {
      if (!m_tx_watchdog && m_config.radio_mode_ready ()) {
        Theme::setState (&tx_status_label, State::Active);
        tx_status_label.setMinimumSize (QSize  {100, 18});
        auto t = tr ("Receiving");
        if(m_mode=="MSK144") {
          int npct=int(100.0*m_fCPUmskrtd/0.298667);
          if(npct>90) Theme::setState (&tx_status_label, State::Error);
          t += QString {"   %1%"}.arg (npct, 2);
        }
        tx_status_label.setText (t);
      }
      transmitDisplay(false);
    } else if (!m_diskData && !m_tx_watchdog && m_config.radio_mode_ready ()) {
      Theme::setState (&tx_status_label, State::Normal);
      tx_status_label.setText(liveEntryMode () ? tr("Stopped") : QString{});
    }
    if (m_tx_inhibited && !m_tx_watchdog && !m_generated_message_error) {
      Theme::setState (&tx_status_label, State::Inhibited);
      tx_status_label.setText (tr ("TX inhibited"));
    }
    updateRadioModeStatus ();

    QDateTime t = QDateTime::currentDateTimeUtc();
    QString utc = t.date().toString("yyyy MMM dd") + "\n " +
      t.time().toString() + " ";
//    QString utc = t.time().toString();      // UR for AL version use this and disable the 2 lines above
    ui->labUTC->setText(utc);
    if (m_bestSP.timeout (t)) setBestSPArmed (false, tr ("Best S+P timed out."));
    if(!m_monitoring and !m_diskData) ui->signal_meter_widget->setValue(0,0);
    resendHeldDial ();                   // what a transmission held back
    m_sec0=nsec;
    displayDialFrequency ();
  }
  m_iptt0=g_iptt;
  m_btxok0=m_btxok;

  if(m_tci_audio) {
      Q_EMIT m_config.transceiver_volume(m_config.volume());
  }

  QString const cqOnlyText = m_config.highlight_73() ? QStringLiteral ("CQ/73") : QStringLiteral ("CQ only");
  if (ui->cbCQonly->text () != cqOnlyText)
    {
      ui->cbCQonly->setText (cqOnlyText);
      updateMainWindowControlSizes ();
    }
  if (m_config.highlight_73()) {
      ui->cbCQonly->setToolTip("CQ or 73 messages only.");
  } else {
      ui->cbCQonly->setToolTip("CQ messages only.");
  }
  check_button_color();
}               //End of guiUpdate

void MainWindow::useNextCall()
{
  ui->dxCallEntry->setText(m_nextCall);
  m_nextCall="";
  if(m_nextGrid.contains(MainWindow::grid_regexp)) {
    ui->dxGridEntry->setText(m_nextGrid);
    m_ntx=2;
    ui->txrb2->setChecked(true);
  } else {
    m_ntx=3;
    ui->txrb3->setChecked(true);
  }
  genStdMsgs(m_nextRpt);
}

bool MainWindow::startTx2()
{
  if (m_closing || networkTxStopping ()) return false;
  if (m_keyedPreparation && !scheduledNetworkTxMode ())
    {
      requestTxStop (TxEvidence::TxStopReason::Error);
      return false;
    }
  if (!m_config.radio_mode_ready ()) return false;
  if (jttyDrainInProgress()) return false;
  bool const jtty = m_jttyTxLifecycle.active () && !m_tune;
  if (liveEntryMode () && !m_tune
      && (!jtty || jttyTxCommittedSamples () <= 0)) {
    return false;
  }
  bool modulator_active;
  bool const tci_active = jtty
      ? m_jttyTxLifecycle.backend () == JttyTxLifecycle::Backend::Tci
      : m_tci_audio;
  if (tci_active) modulator_active=m_tci_mod_active;
  else modulator_active=m_modulator->isActive ();
  if (!modulator_active) { // TODO - not thread safe
    double fSpread=0.0;
    double snr=99.0;
    QString t=ui->tx5->currentText();
    if(t.mid(0,1)=="#") fSpread=t.mid(1,5).toDouble();
    if (tci_active) Q_EMIT m_config.transceiver_spread(fSpread);
    else m_modulator->setSpread(fSpread); // TODO - not thread safe
    t=ui->tx6->text();
    if(t.mid(0,1)=="#") snr=t.mid(1,5).toDouble();
    if(snr>0.0 or snr < -50.0) snr=99.0;
    if((m_ntx==6 or m_ntx==7) and m_config.force_call_1st() and
       autoRespondPolicy () == AutoRespondPolicy::None) {
      ui->cbAutoSeq->setChecked(true);
      ui->respondComboBox->setCurrentIndex (
        ui->respondComboBox->findData (static_cast<int> (AutoRespondPolicy::First)));
    }
    auto const beaconPlanId = m_beaconTxController.txPlanId ();
    auto const beaconMessage = !m_tune
      && m_beaconTxController.txLifecycle () == BeaconTx::TxLifecycle::StartRequested;
    transmit (snr);
    if (!m_tune && m_waitCallTimeoutOwner == WaitCallTimeoutOwner::WaitAndCall
        && m_waitCallTransmissionsRemaining > 0)
      --m_waitCallTransmissionsRemaining;
    if (beaconMessage)
      {
        processBeaconActions (m_beaconTxController.txStartResult (beaconPlanId, true));
      }
    ui->signal_meter_widget->setValue(0,0);
    if (m_mode == "Echo" && !m_tune) m_echoRun.transmitted ();

    if((m_mode=="WSPR" or m_mode=="FST4W") and !m_tune) {
      if (m_config.TX_messages ()) {
        t = " Transmitting " + m_mode + " ----------------------- " +
          m_config.bands ()->find (m_operatingFrequency.rx ());
        t=beacon_start_time (m_TRperiod / 2) + ' ' + t.rightJustified (66, '-');
        bandActivityDisplay ()->insertText(t);
      }
      write_all("Tx",m_currentMessage);
      ui->lh_decodes_widget->restoreHorizontalScroll ();
    }
    return true;
  }
  if (m_beaconTxController.txLifecycle () == BeaconTx::TxLifecycle::StartRequested)
    {
      processBeaconActions (m_beaconTxController.txStartResult (
        m_beaconTxController.txPlanId (), false));
      noteTxStopReason (TxEvidence::TxStopReason::Error);
      if (m_transmitting) stopTx ();
    }
  else if (g_iptt == 1 || m_transmitting || m_tune)
    {
      requestTxStop (TxEvidence::TxStopReason::Error);
    }
  return false;
}

void MainWindow::beginTxEvidenceSession ()
{
  m_txEvidenceSession = TxEvidence::TxPlaybackDiagnostics::allocateSessionId ();
  m_pendingTxStopReason = TxEvidence::TxStopReason::NormalEnd;
}

void MainWindow::beginTxEvidenceGeneration (qint64 committedEndSample, bool targetKnown)
{
  if (!m_txEvidenceSession.isValid ())
    {
      beginTxEvidenceSession ();
    }
  if (m_txEvidenceSourceSession == m_txEvidenceSession &&
      m_txEvidenceGeneration.isValid ())
    {
      m_txPlaybackDiagnostics.stop (m_txEvidenceSourceSession,
                                    m_txEvidenceGeneration,
                                    TxEvidence::TxStopReason::NormalEnd, 0);
    }
  m_txEvidenceSourceSession = m_txEvidenceSession;
  m_txEvidenceGeneration = TxEvidence::TxPlaybackDiagnostics::allocateGeneration ();
  TxEvidence::TxStartSnapshot snapshot;
  snapshot.session_id = m_txEvidenceSourceSession;
  snapshot.generation = m_txEvidenceGeneration;
  snapshot.mode = m_mode;
  snapshot.sample_rate_hz = TX_SAMPLE_RATE;
  snapshot.committed_end_sample = committedEndSample;
  snapshot.target_known = targetKnown;
  snapshot.diagnostic = QStringLiteral ("awaiting backend source commit");
  m_txPlaybackDiagnostics.commitStart (snapshot);
  auto const sessionId = m_txEvidenceSourceSession;
  auto const generation = m_txEvidenceGeneration;
  auto const mode = m_mode;
  auto const tuning = m_tune;
  QTimer::singleShot (0, this, [this, sessionId, generation, mode, tuning] {
    LOG_INFO (QString ("TX playout evidence begin session=%1 generation=%2 mode=%3 tuning=%4\n%5")
              .arg (sessionId.value ()).arg (generation.value ()).arg (mode)
              .arg (tuning)
              .arg (m_txPlaybackDiagnostics.diagnosticDump ()));
  });
}

void MainWindow::recordTxSourceCommit (TxEvidence::TxStartSnapshot const& snapshot)
{
  if (!snapshot.session_id.isValid () || !snapshot.generation.isValid ()) return;
  if (!m_txPlaybackDiagnostics.commitStart (snapshot))
    {
      m_txPlaybackDiagnostics.commitTarget (snapshot.session_id, snapshot.generation,
                                             snapshot.committed_end_sample,
                                             snapshot.target_known,
                                             snapshot.diagnostic);
    }
  if ((snapshot.mode == "WSPR" || snapshot.mode == "FST4W")
      && snapshot.session_id == m_txEvidenceSession
      && snapshot.session_id == m_txEvidenceSourceSession
      && snapshot.generation == m_txEvidenceGeneration)
    {
      processBeaconActions (m_beaconTxController.messageStarted (
        m_beaconTxController.txPlanId ()));
    }
  LOG_INFO (QString ("TX playout evidence source commit session=%1 generation=%2\n%3")
            .arg (snapshot.session_id.value ()).arg (snapshot.generation.value ())
            .arg (m_txPlaybackDiagnostics.diagnosticDump ()));
}

void MainWindow::recordRawTxPlayout (TxEvidence::TxRawPlayoutSnapshot const& snapshot)
{
  m_txPlaybackDiagnostics.observe (snapshot);
}

void MainWindow::noteTxStopReason (TxEvidence::TxStopReason reason)
{
  if (m_pendingTxStopReason == TxEvidence::TxStopReason::NormalEnd &&
      reason != TxEvidence::TxStopReason::NormalEnd)
    {
      m_pendingTxStopReason = reason;
    }
}

void MainWindow::noteTxModeChange (QString const& mode)
{
  if (mode != m_mode) endQsoRepeat (QsoRepeatEnd::Superseded);
  if (m_mode == "JTTY" && mode != m_mode) {
    bool const resume = m_monitoring;
    // Drain the old stream before a timed mode can reuse reference-filter history.
    drainJttyReceive();
    if (resume) QTimer::singleShot(0, this, [this, mode] {
      if (!m_closing && m_mode == mode) monitor(true);
    });
  }
  if (mode != m_mode)
    {
      m_echoRun.reset ();
      cancelWaitAndCallForContextChange ();
      resetReceiveContext ("mode changed");
      setBestSPArmed (false);
    }
  if (mode != m_mode && m_beaconTxController.active ())
    {
      processBeaconActions (m_beaconTxController.exitMode ());
    }
  if (mode != m_mode && (m_transmitting || g_iptt == 1
                         || m_jttyTxLifecycle.active ()
                         || !m_jttyTransmitQueue.empty ()))
    {
      noteTxStopReason (TxEvidence::TxStopReason::ModeChange);
      if (m_jttyTxLifecycle.active () || !m_jttyTransmitQueue.empty ()) stopTx ();
    }
}

void MainWindow::updateModeControlLock ()
{
  bool enabled = !m_modeLocked && !m_transmitting
    && !m_networkTxDrainPending
    && !m_jttyTxLifecycle.active () && m_jttyTransmitQueue.empty ();
#ifdef WIN32
  enabled = enabled && !m_mmttyHandoff.active ();
#endif
  ui->menuMode->setEnabled (enabled);
  for (auto * button : {ui->houndButton, ui->ft8Button, ui->ft4Button,
                        ui->msk144Button, ui->q65Button, ui->jt65Button,
                        ui->echoButton})
    {
      button->setEnabled (enabled);
    }
}

int MainWindow::txStopTailMs (bool tciAudio) const
{
  return TxEvidence::TxPlaybackDiagnostics::decisionFor (
    m_pendingTxStopReason,
    tciAudio || m_hamlibTxActive || m_jttyTxLifecycle.active ()).tail_ms;
}

void MainWindow::stopTxEvidence (int tailMs)
{
  if (!m_txEvidenceSession.isValid ()) return;
  if (!m_txEvidenceGeneration.isValid () ||
      m_txEvidenceSourceSession != m_txEvidenceSession)
    {
      beginTxEvidenceGeneration ();
    }
  m_txPlaybackDiagnostics.stop (m_txEvidenceSession, m_txEvidenceGeneration,
                                m_pendingTxStopReason, tailMs);
  auto const sessionId = m_txEvidenceSession;
  auto const generation = m_txEvidenceGeneration;
  QTimer::singleShot (tailMs + 1, this, [this, sessionId, generation] {
    LOG_INFO (QString ("TX playout evidence stop session=%1 generation=%2\n%3")
              .arg (sessionId.value ()).arg (generation.value ())
              .arg (m_txPlaybackDiagnostics.diagnosticDump ()));
  });
  m_txEvidenceSession = TxEvidence::TxSessionId::invalid ();
}

void MainWindow::captureJttyTxEvidenceTotals (qint64 servedSamples,
                                               qint64 totalSamples,
                                               QString const& diagnostic)
{
  if (!m_txEvidenceSourceSession.isValid () || !m_txEvidenceGeneration.isValid ()) return;
  if (servedSamples >= 0)
    {
      m_txPlaybackDiagnostics.observeSourceProgress (m_txEvidenceSourceSession,
                                                      m_txEvidenceGeneration,
                                                      servedSamples, totalSamples,
                                                      diagnostic);
    }
  m_txPlaybackDiagnostics.commitTarget (m_txEvidenceSourceSession,
                                         m_txEvidenceGeneration,
                                         totalSamples > 0 ? totalSamples - 1 : -1,
                                         totalSamples > 0,
                                         servedSamples < 0 ? diagnostic : QString ());
}

void MainWindow::stopTx()
{
  bool const networkNormalEnd = m_hamlibTxActive
    && m_pendingTxStopReason == TxEvidence::TxStopReason::NormalEnd;
  if (!networkNormalEnd && (m_hamlibTxActive || m_keyedPreparation))
    QMetaObject::invokeMethod (m_soundOutput, &AudioOutputSink::abortTransmit, Qt::QueuedConnection);
  releaseNetworkPreparation (std::exchange (m_keyedPreparation, 0));
  m_tx_when_ready = false;
  ptt1Timer.stop ();
  m_networkTxAudioStartMs = -1;
  m_networkTxLatestStartMs = -1;
  auto const jttyStop = m_jttyTxLifecycle.beginStop ();
  bool const jttyTx = bool (jttyStop);
#ifdef WIN32
  bool const abnormalJttyStop = jttyTx
    && m_pendingTxStopReason != TxEvidence::TxStopReason::NormalEnd;
#endif
  bool const tciAudio = jttyTx
      ? jttyStop->backend == JttyTxLifecycle::Backend::Tci : m_tci_audio;
  int const stopTxDelayMs = txStopTailMs (tciAudio);
  if (jttyTx) {
    m_delayedJttyStopContext = *jttyStop;
    if (networkNormalEnd)
      m_jttyAutoAdvanceIdleTimer.stop ();
    else interruptJttyTx ();
  } else if (!m_jttyTransmitQueue.empty ()) {
    auto const cancelled = m_jttyTransmitQueue.cancel ();
    for (auto requestId : cancelled) {
      Q_EMIT jttyTextRejected (requestId, JttyTxRejectReason::Aborted);
    }
    m_jttyQueueNotice = tr ("JTTY transmission cancelled; some text may already have transmitted.");
    updateJttySendButton ();
    if (!m_transmitting && g_iptt != 1 && !m_networkTxDrainPending) return;
  }
  if (tciAudio) Q_EMIT m_config.transceiver_modulator_stop();
  else Q_EMIT endTransmitMessage (m_hamlibTxActive && !networkNormalEnd);
  m_networkTxDrainPending = networkNormalEnd;
  auto const networkDrainEpoch = ++m_networkTxDrainEpoch;
  if (jttyTx && !tciAudio) {
    if (networkNormalEnd)
      QMetaObject::invokeMethod (m_jttyTxStream, &JttyTxStream::finish, Qt::QueuedConnection);
    else Q_EMIT endJttyStream ();
  }
  if (jttyTx) {
    m_jttyTxWatchdog.stop ();
    m_jttyEnqueueWatchdog.stop ();
    m_jttyTxLifecycle.markBackendStopRouted (*jttyStop);
    m_jttyTxLifecycle.reset ();
    m_pendingJttyMessages.clear ();
  }
  m_btxok = false;
  m_transmitting = false;
  g_iptt=0;
  updateModeControlLock ();
  if (!m_tx_watchdog && !m_generated_message_error) {
    Theme::setState (&tx_status_label, State::Normal);
    tx_status_label.setText("");
    if (!m_tx_inhibited && liveEntryMode ()) {
      tx_status_label.setToolTip ({});
      tx_status_label.setAccessibleDescription ({});
    }
  }
  if (networkNormalEnd) {
    ptt0Timer.stop ();
    auto * sink = m_soundOutput;
    QMetaObject::invokeMethod (sink, [this, sink, networkDrainEpoch] {
      if (sink->isIdle ())
        QMetaObject::invokeMethod (this, [this, networkDrainEpoch] {
          completeNetworkTxDrain (networkDrainEpoch);
        }, Qt::QueuedConnection);
      else
        {
          auto connection = std::make_shared<QMetaObject::Connection> ();
          *connection = connect (sink, &AudioOutputSink::audioOutputIdle, this,
            [this, connection, networkDrainEpoch] {
              disconnect (*connection);
              completeNetworkTxDrain (networkDrainEpoch);
            }, Qt::QueuedConnection);
        }
    }, Qt::QueuedConnection);
    QTimer::singleShot (NetworkAudioTxTiming::finish_timeout_ms, this, [this, networkDrainEpoch] {
      if (expireNetworkTxDrain (networkDrainEpoch))
        showSoundOutMessage (tr ("Hamlib network audio did not finish its transmit tail."));
    });
  } else if (tciAudio) {
    ptt0Timer.start(stopTxDelayMs);
  } else {
    ptt0Timer.start(stopTxDelayMs);
    monitor (true);
    statusUpdate ();
  }
  if (!networkNormalEnd) stopTxEvidence (stopTxDelayMs);
#ifdef WIN32
  if (abnormalJttyStop && !m_preserveMmttyOutputDuringStop) {
    finalizeMmttyExternalAbort ();
  }
#endif
}

bool MainWindow::networkTxStopping () const
{
  return m_closingPreparation || m_networkTxDrainPending || (m_hamlibTxActive && ptt0Timer.isActive ());
}

bool MainWindow::expireNetworkTxDrain (quint64 epoch)
{
  if (m_closing || !m_networkTxDrainPending || epoch != m_networkTxDrainEpoch) return false;
  // Keep the drain pending until stopTx resets the sink, restores RX and schedules PTT release.
  requestTxStop (TxEvidence::TxStopReason::Error);
  return true;
}

void MainWindow::completeNetworkTxDrain (quint64 epoch)
{
  if (m_closing || !m_networkTxDrainPending || epoch != m_networkTxDrainEpoch) return;
  m_networkTxDrainPending = false;
  if (m_networkStartClock.isValid ())
    qInfo () << "Network TX drained after ms" << m_networkStartClock.elapsed ();
  updateModeControlLock ();
  stopTxEvidence (0);
  ptt0Timer.start (0);
  monitor (true);
  statusUpdate ();
}

void MainWindow::stopTx2()
{
  if (m_closing) return;
  if (m_hamlibTxActive && m_networkStartClock.isValid ())
    {
      qInfo () << "Network TX PTT release requested after ms" << m_networkStartClock.elapsed ();
      m_networkStartClock.invalidate ();
    }
  m_hamlibTxActive = false;
  // Preserve the originating plan IDs for delayed PTT-off completion; the live
  // mode may no longer be the mode that started Tx or Tune.
  auto const beaconTxPlanId = m_beaconTxController.txPlanId ();
  auto const beaconTunePlanId = m_beaconTxController.tunePlanId ();
  bool const delayedJtty = m_delayedJttyStopContext.backend
    != JttyTxLifecycle::Backend::None;
  bool const tciAudio = delayedJtty
    ? m_delayedJttyStopContext.backend == JttyTxLifecycle::Backend::Tci
    : m_tci_audio;
  if (tciAudio) {
      Q_EMIT m_config.transceiver_ptt (false);      //Lower PTT
      monitor (true);
      statusUpdate ();
  } else {
    m_config.transceiver_ptt (false); //Lower PTT
  }
  if (m_mode == "JT9" && m_bFast9
      && autoSequenceActive ()
      && m_ntx == 5 && m_nTx73 >= 5) {
    on_stopTxButton_clicked ();
    m_nTx73 = 0;
  }
  processBeaconActions (m_beaconTxController.txStopped (beaconTxPlanId));
  if (m_beaconTxController.tuneKind () != BeaconTx::TuneKind::None)
    {
      processBeaconActions (m_beaconTxController.tuneCompleted (beaconTunePlanId));
    }
  keep_last_tx_label = true;
  QString const lastTx = tr ("Last Tx: %1").arg (m_currentMessage.trimmed());
  last_tx_label.setToolTip (lastTx);
  last_tx_label.setAccessibleDescription (lastTx);
  last_tx_label.setText (liveEntryMode ()
    ? last_tx_label.fontMetrics ().elidedText (
        lastTx, Qt::ElideRight, qMax (150, statusBar ()->width () / 4))
    : lastTx);
#ifdef WIN32
  resumeMmttyHandoff ();
#endif
  m_delayedJttyStopContext = {};
  if (liveEntryMode ()) feedJttyTransmitQueue ();
  if (m_rx_audio_buffer_restart_pending) applyRxAudioBufferSize ();
}

int MainWindow::rxAudioBufferFrames () const
{
  return RxAudioBufferPolicy::select (m_rx_audio_buffer_frames_override,
                                      ui->actionFull_Duplex_Mode->isChecked ());
}

void MainWindow::startSoundcardInputStream ()
{
  m_localInputFailureGeneration.reset ();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#if QT_CONFIG(permissions)
  m_microphonePermissionDenied = false;
  if (!m_automated_test && !m_tci_audio && !m_config.hamlib_audio_rx () && !m_config.audio_input_device ().isNull ())
    {
      QMicrophonePermission permission;
      auto const status = qApp->checkPermission (permission);
      if (status != Qt::PermissionStatus::Granted)
        {
          if (m_splash && m_splash->isVisible ()) m_splash->hide ();
          Q_EMIT stopAudioInputStream ();
          if (m_microphonePermissionPending) return;
          auto const warn = [this] {
            m_microphonePermissionDenied = true;
            if (m_monitoring) monitor (false);
            // A configuration switch constructs a new MainWindow in this process.
            static bool warned = false;
            if (warned) return;
            warned = true;
            MessageBox::warning_message (nullptr, QObject::tr ("Microphone access denied"),
              QObject::tr ("Audio input is unavailable. Allow microphone access in system privacy settings, then restart WSJT-X."));
          };
          if (status == Qt::PermissionStatus::Denied)
            {
              warn ();
              return;
            }
          m_microphonePermissionPending = true;
          qApp->requestPermission (permission, this, [this, warn] (QPermission const& result) {
            m_microphonePermissionPending = false;
            if (m_closing || m_tci_audio || m_config.hamlib_audio_rx () || m_config.audio_input_device ().isNull ()) return;
            if (result.status () != Qt::PermissionStatus::Granted)
              {
                warn ();
                return;
              }
            startSoundcardInputStream ();
            if (m_monitoring) Q_EMIT resumeAudioInputStream ();
            else Q_EMIT suspendAudioInputStream ();
          });
          return;
        }
    }
#endif
#endif
  m_rx_audio_buffer_frames_active = rxAudioBufferFrames ();
  m_rx_audio_buffer_restart_pending = false;
  Q_EMIT startAudioInputStream (m_config.audio_input_device ()
                                , m_rx_audio_buffer_frames_active
                                , m_detector, m_downSampleFactor
                                , m_config.audio_input_channel ());
}

// Full Duplex was toggled: reopen the soundcard capture stream if the
// buffer size it needs has changed. Never while transmitting -- the
// restart is deferred to stopTx2 () -- so a Duplex transmission is not
// interrupted.
void MainWindow::applyRxAudioBufferSize ()
{
  if (rxFromRadio () || m_config.hamlib_audio_rx () || m_closing) return;
  if (rxAudioBufferFrames () == m_rx_audio_buffer_frames_active)
    {
      m_rx_audio_buffer_restart_pending = false;
      return;
    }
  if (m_transmitting || g_iptt == 1)
    {
      m_rx_audio_buffer_restart_pending = true;
      return;
    }
  startSoundcardInputStream ();
  if (!m_monitoring) Q_EMIT suspendAudioInputStream ();
}

QString MainWindow::expandTxMacros(QString const& message) const
{
  auto const parts = message.split (' ', SkipEmptyParts);
  if (parts.isEmpty () ||
      (parts.front ().compare ("$DX", Qt::CaseInsensitive) != 0 &&
       parts.front ().compare ("$DXCALL", Qt::CaseInsensitive) != 0)) {
    return message;
  }

  auto const dxBase = Radio::base_callsign (m_hisCall);
  if (dxBase.isEmpty ()) {
    return message;
  }

  auto const macroIndex = message.indexOf (parts.front ());
  auto const rest = message.mid (macroIndex + parts.front ().size ()).trimmed ();
  return rest.isEmpty () ? dxBase : dxBase + " " + rest;
}

void MainWindow::ba2msg(QByteArray ba, char message[])             //ba2msg()
{
  int iz=ba.length();
  for(int i=0; i<37; i++) {
    if(i<iz) {
      if(int(ba[i])>=97 and int(ba[i])<=122) ba[i]=int(ba[i])-32;
      message[i]=ba[i];
    } else {
      message[i]=32;
    }
  }
  message[37]=0;
}

void MainWindow::on_txFirstCheckBox_stateChanged(int nstate)        //TxFirst
{
  if (m_txFirst != (nstate == 2)) cancelNetworkPreparation (tr ("TX period changed."));
  m_txFirst = (nstate==2);
}

void MainWindow::set_dateTimeQSO(int m_ntx)
{
    // m_ntx = -1 resets to default time
    // Our QSO start time can be fairly well determined from Tx 2 and Tx 3 -- the grid reports
    // If we CQ'd and sending sigrpt then 2 minutes ago n=2
    // If we're on msg 3 then 3 minutes ago n=3 -- might have sat on msg1 for a while
    // If we've already set our time on just return.
    // This should mean that Tx2 or Tx3 has been repeated so don't update the start time
    // We reset it in several places
    if (m_ntx == -1) { // we use a default date to detect change
      m_dateTimeQSOOn = QDateTime {};
    }
    else if (m_dateTimeQSOOn.isValid ()) {
        return;
    }
    else { // we also take of m_TRperiod/2 to allow for late clicks
      auto now = QDateTime::currentDateTimeUtc();
      m_dateTimeQSOOn = now.addSecs (-(m_ntx - 2) * int(m_TRperiod) -
                                     int(fmod(double(now.time().second()),m_TRperiod)));
    }
}

void MainWindow::set_ntx(int n)                                   //set_ntx()
{
  if (n != m_ntx) clear_generated_message_error ();
  m_ntx=n;
}

void MainWindow::selectTxNextMessage(int n)
{
  auto *button = txNextButtons().at(n - 1);
  if (!button->isEnabled()) return;
  button->setChecked(true);
  set_ntx(n);
}

void MainWindow::on_txrb1_toggled (bool status)
{
  if (status) {
    if (ui->tx1->isEnabled ()) {
      clear_generated_message_error ();
      m_ntx = 1;
      set_dateTimeQSO (-1); // we reset here as tx2/tx3 is used for start times
    }
    else {
      QTimer::singleShot (0, this, [this] {selectTxNextMessage(2);});
    }
  }
}

bool MainWindow::elide_tx1_not_allowed () const
{
  auto const& my_callsign = m_config.my_callsign ();
  return
    (m_mode=="FT8" && SpecOp::HOUND == m_specOp)
    || ((m_mode.startsWith ("FT") || "MSK144" == m_mode || "Q65" == m_mode || "FST4" == m_mode)
        && Radio::is_77bit_nonstandard_callsign (my_callsign))
    || (my_callsign != m_baseCall && !shortList (my_callsign));
}

void MainWindow::toggle_tx1_enabled_preference ()
{
  ui->tx1->setEnabled (elide_tx1_not_allowed () || !ui->tx1->isEnabled ());
  m_tx1_enabled_preference = ui->tx1->isEnabled ();
}

void MainWindow::on_txrb1_doubleClicked ()
{
  toggle_tx1_enabled_preference ();
  if (!ui->tx1->isEnabled ()) {
    // leave time for clicks to complete before setting txrb2
    QTimer::singleShot (500, this, [this] {selectTxNextMessage(2);});
  }
}

void MainWindow::on_txrb2_toggled (bool status)
{
  // Tx 2 means we already have CQ'd so good reference
  if (status) {
    clear_generated_message_error ();
    m_ntx=2;
    set_dateTimeQSO (m_ntx);
  }
}

void MainWindow::on_txrb3_toggled(bool status)
{
  // Tx 3 means we should have already have done Tx 1 so good reference
  if (status) {
    clear_generated_message_error ();
    m_ntx=3;
    set_dateTimeQSO(m_ntx);
  }
}

void MainWindow::on_txrb4_toggled (bool status)
{
  if (status) {
    clear_generated_message_error ();
    m_ntx=4;
  }
}

void MainWindow::on_txrb4_doubleClicked ()
{
  set_rr73_tx4 (!send_rr73_for_tx4 ());
}

void MainWindow::on_txrb5_toggled (bool status)
{
  if (status) {
    clear_generated_message_error ();
    m_ntx = 5;
  }
}

void MainWindow::on_txrb5_doubleClicked ()
{
  genStdMsgsForSelection (m_rpt, true);
}

void MainWindow::on_txrb6_toggled(bool status)
{
  if (status) {
    clear_generated_message_error ();
    m_ntx=6;
    if (ui->txrb6->text().contains (cq_or_qrz_message_regexp)) set_dateTimeQSO(-1);
  }
  if(m_mode=="MSK144" && !programStart && !m_band_changed && !keep_msk144_frequency
      && hasMsk144BaseFrequency ()) {
    QScopedValueRollback<bool> qsy {msk144qsy, false};
    if (requestNominalFrequencyChange (m_msk144basefreq, FrequencyRequestOrigin::User))
      {
        qsy.commit ();
      }
  }
}


void MainWindow::on_txb1_doubleClicked()
{
  toggle_tx1_enabled_preference ();
}




void MainWindow::on_txb4_doubleClicked()
{
  set_rr73_tx4 (!send_rr73_for_tx4 ());
}


void MainWindow::on_txb5_doubleClicked()
{
  genStdMsgsForSelection (m_rpt, true);
}


void MainWindow::selectStationWithoutTx (QString const& call, QString const& grid, QString const& mode,
                                         int frequency, int snr, unsigned timeSeconds)
{
  if (mode != m_mode || call.isEmpty ()
      || m_mode == "WSPR" || m_mode == "FST4W" || m_mode == "Echo"
      || m_mode == "FreqCal" || m_mode == "JTTY")
    return;
  // A decode can arrive or Tx can start while the context menu is open.
  if (m_auto || ui->autoButton->isChecked () || m_tune || iqTxKeyed () || m_tx_when_ready
      || ptt1Timer.isActive () || TxAgainTimer.isActive () || m_networkTxDrainPending)
    {
      showStatusMessage (tr ("Stop transmitting and disable Tx before selecting a station."));
      return;
    }
  if (SpecOp::HOUND == m_specOp && timeSeconds % 30 != 0)
    {
      showStatusMessage (tr ("Hound: select a Fox at :00 or :30."));
      return;
    }
  bool updateTxFirst = false;
  bool txFirst = m_txFirst;
  if (operatingControl (ModeUiControl::TxFirst) && m_TRperiod > 0.0)
    {
      int const nmod = std::fmod (double (timeSeconds), 2.0 * m_TRperiod);
      bool const oppositeTxFirst = nmod != 0;
      if (!(m_tx_first_user_enabled && m_tx_first_mode_enabled))
        {
          if (oppositeTxFirst != ui->txFirstCheckBox->isChecked ())
            {
              showStatusMessage (tr ("Tx even/1st is locked to this station's period."));
              return;
            }
        }
      else
        {
          txFirst = oppositeTxFirst;
          if (m_specOp == SpecOp::HOUND) txFirst = false;
          if (m_specOp == SpecOp::FOX) txFirst = true;
          updateTxFirst = true;
        }
    }

  // A double-click can advance the exchange, queue a Hound or request Quick Call.
  QScopedValueRollback<bool> no_tx {m_suppressTxEnable, true};
  setBestSPArmed (false);
  disarmWaitAndCall ();
  if (updateTxFirst)
    {
      m_txFirst = txFirst;
      ui->txFirstCheckBox->setChecked (m_txFirst);
    }
  auto const currentGrid = call == m_hisCall ? ui->dxGridEntry->text () : QString {};
  auto resolvedGrid = grid.isEmpty () ? m_decodedGridHistory.lookup (call, currentGrid) : grid;
  if (!currentGrid.isEmpty () && !resolvedGrid.isEmpty ()
      && currentGrid.size () > resolvedGrid.size ()
      && currentGrid.startsWith (resolvedGrid, Qt::CaseInsensitive))
    resolvedGrid = currentGrid;
  {
    QScopedValueRollback<bool> selection {m_bDoubleClicked, true};
    setDXInfo (call, resolvedGrid);
  }
  lookup ();
  m_hisGrid = ui->dxGridEntry->text ();
  if ((isSuperHoundOperation () || m_superHoundFoxSelection == SuperHoundFoxSelection::AwaitingDecode)
      && !m_hisCall.isEmpty ())
    m_superHoundFoxSelection = SuperHoundFoxSelection::Decoded;
  // Wait & Reply and Hound can otherwise enable Tx on a later decode from this station.
  m_dxSelectedWithoutTx = true;
  m_maxPoints = -1;
  if (ui->RxFreqSpinBox->isEnabled () && m_mode != "MSK144")
    ui->RxFreqSpinBox->setValue (frequency);
  ui->rptSpinBox->setValue (snr);
  genStdMsgsForSelection (QString::number (ui->rptSpinBox->value ()));
  selectTxNextMessage (ui->tx1->isEnabled () ? 1 : 2);
  check_button_color ();
}

void MainWindow::releaseNoTxSelection ()
{
  if (!m_dxSelectedWithoutTx) return;
  m_dxSelectedWithoutTx = false;
  check_button_color ();
}

void MainWindow::doubleClickOnCall2(QString const& line, QString const& word,
                                    Qt::KeyboardModifiers modifiers,
                                    QString const& clicked_token)
{
  Q_UNUSED (word);
  handleDecodeSelection(line, modifiers,
                        DecodedMessageReaction::SelectionOrigin::ManualLeftPane,
                        clicked_token);
}

void MainWindow::doubleClickOnCall(QString const& line, QString const& word,
                                   Qt::KeyboardModifiers modifiers,
                                   QString const& clicked_token)
{
  Q_UNUSED (word);
  handleDecodeSelection(line, modifiers,
                        DecodedMessageReaction::SelectionOrigin::ManualRightPane,
                        clicked_token);
}

void MainWindow::handleDecodeSelection(
  QString const& line, Qt::KeyboardModifiers modifiers,
  DecodedMessageReaction::SelectionOrigin selection_origin, QString const& clicked_token)
{
  // Shift+double-click adds to the received exchange and Ctrl+double-click
  // sets the next call; the QSO in progress is unchanged.
  if (m_mode == "JTTY" && (modifiers & Qt::ShiftModifier)) {
    appendJttyReceivedExchange (Jtty::trimJttyChatPunctuation (clicked_token));
    return;
  }
  if (m_mode == "JTTY" && (modifiers & Qt::ControlModifier)) {
    ui->jttyNextCallEntry->setText (Jtty::trimJttyChatPunctuation (clicked_token).toUpper ());
    return;
  }
  setBestSPArmed (false);
  m_bMyCallStd=stdCall(m_config.my_callsign()); //ft8md
  m_bHisCallStd=stdCall(m_hisCall); //ft8md
  set_dateTimeQSO(-1); // reset our QSO start time
  if(m_mode=="FST4W") {
    MessageBox::information_message (this,
        "Double-click not available for FST4W mode");
    return;
  }
  if(m_mode=="JTTY") {
    m_deCall = Jtty::trimJttyChatPunctuation (clicked_token);
    ui->dxCallEntry->setText(m_deCall);  // clears m_jttyHisCallSnr via on_dxCallEntry_textChanged
    // Capture the SNR of the decode actually selected, not whichever decoded last.
    m_jttyHisCallSnr = jttySnrForSelectedWord(
      m_deCall, selection_origin == DecodedMessageReaction::SelectionOrigin::ManualLeftPane);
    return;
  }
  DecodedText message {line};
  if(SpecOp::HOUND==m_specOp && message.timeInSeconds() % 30 != 0) {
    statusBar()->showMessage(tr("Hound: select a Fox at :00 or :30."), 5000);
    return;
  }
//  if(message.string().contains(";") && message.string().contains("<")) {
//    QVector<qint32> Freq = {1840000,3573000,7074000,10136000,14074000,18100000,21074000,24915000,28074000,50313000,70154000,3575000,7047500,10140000,14080000,18104000,21140000,24919000,28180000,50318000};
//    for(int i=0; i<Freq.length()-1; i++) {
//        int kHzdiff=m_operatingFrequency.rx () - Freq[i];
//        if(qAbs(kHzdiff) < 3000 ) {
//        m_bTxTime=false;
//        if (m_auto) auto_tx_mode (false);
//        if (m_tune) stop_tuning();
//        auto const& msg2 = tr("Double-clicking on combined messages\n"
//                              "not allowed on the standard sub-bands.");
//        QTimer::singleShot (0, [=] {               // don't block guiUpdate
//          MessageBox::warning_message (this, tr ("Potential hash collision"), msg2);
//        });
//        return;
//        }
//    }
//  }
  if(SpecOp::FOX==m_specOp
     && selection_origin == DecodedMessageReaction::SelectionOrigin::ManualLeftPane) {
    if(m_houndQueue.count()<10 and m_nSortedHounds>0) {
      auto const hound_line = modifiers==(Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier)
        ? bandActivityDisplay ()->document()->firstBlock().text()
        : line;
      selectHound(hound_line, modifiers==(Qt::AltModifier));  // alt double-click gets put at top of queue
    }
    return;
  }
  auto const& hiscall = message.fields().sender;
  if (is77BitMode () && modifiers!=Qt::AltModifier
      && Radio::is_77bit_nonstandard_callsign (m_config.my_callsign ())
      && Radio::is_77bit_nonstandard_callsign (hiscall)) {
    auto const& msg = tr ("A QSO between two stations with nonstandard callsigns won't work.\n\n"
                          "Auto Seq would get stuck in an endless loop.");
    MessageBox::information_message (this, msg);
    return;
  }
  int nmod = fmod(double(message.timeInSeconds()),2.0*m_TRperiod);
  if(operatingControl (ModeUiControl::TxFirst) && !(m_tx_first_user_enabled && m_tx_first_mode_enabled) && (
        (nmod!=0 && !ui->txFirstCheckBox->isChecked()) or
        (nmod==0 && ui->txFirstCheckBox->isChecked()))) {
      auto const& msg = tr("This station transmits in the same time slot as you do.\n\n"
                           "You must not start a QSO if both stations Tx even/1st\n"
                           "or Tx odd/2nd, while the Tx even/1st checkbox is disabled.\n\n"
                           "Click the MSK144 mode button to re-enable the Tx even/1st\n"
                           "checkbox, or choose another station.");
      if(m_mode=="MSK144") MessageBox::warning_message (this, msg);
      return;    // don't allow a QSO when both stations Tx 1st or Tx 2nd, and the Tx 1st checkbox is frozen
  } else {
    m_muted = true;  // Don't play alert sounds again
    QScopedValueRollback<bool> selectionContext {m_bDoubleClicked};
    m_bDoubleClicked = true;
    m_hisCall0 = m_hisCall;
    bool const altOnly = SpecOp::FOX != m_specOp && modifiers == Qt::AltModifier;
    QScopedValueRollback<bool> suppressTx {m_suppressTxEnable, m_suppressTxEnable || altOnly};
    processMessage (message, modifiers, selection_origin);
    // pressing ALT while double-clicking on a call only adds the callsign to DX Call Box
    if(altOnly) {
        m_bDoubleClicked = false;
        if (m_auto) auto_tx_mode (false);
    }
    // MSK144 QSY: set RF freq so next received MSK144 signal is at 1500 Hz
    if(m_mode=="MSK144" && hasMsk144BaseFrequency () && message.frequencyOffset() > 0
       && (modifiers==Qt::ControlModifier or modifiers==(Qt::ControlModifier | Qt::AltModifier))) {
      auto const dial = OperatingFrequency::shiftedDial (m_msk144basefreq, message.frequencyOffset () - 1500);
      if (dial && nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User))
        {
          keep_msk144_frequency = true;
          monitor (true);
          QScopedValueRollback<bool> qsy {msk144qsy, true};
          if (requestNominalFrequencyChange (*dial, FrequencyRequestOrigin::User))
            {
              ui->labDialFreq->setText (Radio::pretty_frequency_MHz_string (*dial));
              qsy.commit ();
            }
          keep_msk144_frequency = false;
        }
      if(modifiers==Qt::AltModifier or modifiers==(Qt::ControlModifier | Qt::AltModifier)) {
        m_bDoubleClicked = false;
        if (m_auto) auto_tx_mode (false);
      }
    }
    m_muted = false;
  }
}

DecodedMessageReaction::QsoReactionSnapshot MainWindow::qsoReactionSnapshot(
  Qt::KeyboardModifiers modifiers) const
{
  return qsoReactionSnapshot(modifiers, DecodedMessageReaction::SelectionOrigin::None);
}

DecodedMessageReaction::QsoReactionSnapshot MainWindow::qsoReactionSnapshot(
  Qt::KeyboardModifiers modifiers,
  DecodedMessageReaction::SelectionOrigin selection_origin) const
{
  DecodedMessageReaction::QsoReactionSnapshot snapshot;
  snapshot.mode = m_mode;
  snapshot.specOp = m_specOp;
  snapshot.myCall = m_config.my_callsign();
  snapshot.baseCall = m_baseCall;
  snapshot.dxCall = ui->dxCallEntry->text();
  snapshot.hisCall = m_hisCall;
  snapshot.hisGrid = m_hisGrid;
  snapshot.respondPolicy = autoRespondPolicy ();
  snapshot.trPeriod = m_TRperiod;
  snapshot.txFirst = m_txFirst;
  snapshot.nominalFrequency = m_operatingFrequency.rx ();
  snapshot.rxFrequency = ui->RxFreqSpinBox->value();
  snapshot.txFrequency = ui->TxFreqSpinBox->value();
  snapshot.qsoProgress = m_QSOProgress;
  snapshot.selectedTxMessage = m_ntx;
  snapshot.currentMessageType = m_currentMessageType;
  snapshot.sentReport = m_bSentReport;
  snapshot.shortMessages = m_bShMsgs;
  snapshot.sendRr73 = send_rr73_for_tx4 ();
  snapshot.transmitting = m_transmitting;
  snapshot.tuning = m_tune;
  snapshot.transmittingSignoff = m_transmitting
    && message_is_73(m_currentMessageType, m_currentMessage.split(' ', SkipEmptyParts));
  snapshot.doubleClicked = m_bDoubleClicked
    && selection_origin != DecodedMessageReaction::SelectionOrigin::None
    && selection_origin != DecodedMessageReaction::SelectionOrigin::Synthetic;
  snapshot.doubleClickAfterCqFrequency = m_bDoubleClickAfterCQnnn;
  snapshot.selectionOrigin = selection_origin;
  snapshot.modifiers.shift = modifiers.testFlag(Qt::ShiftModifier);
  snapshot.modifiers.ctrl = modifiers.testFlag(Qt::ControlModifier);
  snapshot.modifiers.alt = modifiers.testFlag(Qt::AltModifier);
  snapshot.fastMode = m_bFastMode;
  snapshot.transceiverOnline = m_config.is_transceiver_online();
  snapshot.nominalQsyAllowed = rigFrequencyChangeDecision (
    RigFrequencyChangePolicy::ChangeKind::NominalQsy).allowed;
  snapshot.enableVhfFeatures = m_config.enable_VHF_features();
  snapshot.holdTxFrequency = ui->cbHoldTxFreq->isChecked();
  snapshot.rxFrequencyEnabled = ui->RxFreqSpinBox->isEnabled();
  snapshot.tx1Enabled = ui->tx1->isEnabled();
  snapshot.houndReplyAvailable = !ui->tx3->text().isEmpty();
  snapshot.autoEnabled = m_auto;
  snapshot.autoButtonChecked = ui->autoButton->isChecked();
  snapshot.autoReply = m_bAutoReply;
  snapshot.callingCq = m_bCallingCQ;
  snapshot.sentFirst73 = m_sentFirst73;
  snapshot.autoSequenceChecked = ui->cbAutoSeq->isChecked();
  snapshot.autoSequenceEnabled = autoSequenceActive ();
  snapshot.quickCall = m_config.quick_call();
  snapshot.repeatTx = m_config.repeat_Tx();
  if (m_qsoCompletion) {
    snapshot.completion.phase = m_qsoCompletion->phase;
    snapshot.completion.call = m_qsoCompletion->call;
    snapshot.completion.confirmed = m_qsoCompletion->confirmedAt.isValid ();
    if ((m_qsoCompletion->waiting () && !repeatIsCurrent (m_qsoCompletion))
        || (m_qsoCompletion->phase == QsoCompletion::Phase::TimedOut
            && !repeatContextIsCurrent (m_qsoCompletion)))
      snapshot.completion.phase = QsoCompletionPhase::Cancelled;
    if (m_qsoCompletion->matches (m_hisCall, m_mode, nominalRxBand (), m_TRperiod))
      snapshot.completion.logRequested = m_qsoCompletion->logState != QsoCompletion::LogState::None;
  }
  snapshot.loggingEnabled = m_config.prompt_to_log() || m_config.autoLog();
  snapshot.contestHintShown = m_contestModeHintShown;
  snapshot.ncccSprint = m_config.NCCC_Sprint();
  snapshot.tx73Count = m_nTx73;
  snapshot.waitFeaturesEnabled = m_config.Wait_features_enabled();
  snapshot.waitAndCall = wait_and_call;
  snapshot.noWaitAndCall = no_wait_and_call;
  snapshot.waitCallTransmissionsRemaining = m_waitCallTransmissionsRemaining;
  snapshot.waitAndCallControlChecked = ui->DX_Call_Button->isChecked();
  snapshot.fullDuplexEnabled = ui->actionFull_Duplex_Mode->isChecked();
  snapshot.txing = m_txing;
  return snapshot;
}

bool MainWindow::applyQsoReactionPlan(DecodedMessageReaction::QsoReactionPlan const& plan,
                                      DecodedText const& message, bool * block_right_display)
{
  bool const selectingFox = m_bDoubleClicked && isSuperHoundOperation () && !message.isTX ();
  bool accepted = true;
  bool contestHintQueued = false;
  DecodedMessageReaction::ContestHint contestHint {};
  for (auto const& effect : plan.effects) {
    if (effect.kind == DecodedMessageReaction::QsoReactionEffect::Kind::QueueContestHint) {
      if (!contestHintQueued) {
        contestHint = effect.contestHint;
        contestHintQueued = true;
      }
      continue;
    }
    if (!applyQsoReactionEffect(effect, message, block_right_display)) accepted = false;
  }
  if (contestHintQueued) {
    QTimer::singleShot(0, this, [this, contestHint] {showContestHint(contestHint);});
    m_contestModeHintShown = true;
  }
  if (selectingFox && accepted && plan.disposition == DecodedMessageReaction::ReactionDisposition::Reacted
      && !m_hisCall.isEmpty () && Radio::base_callsign (message.fields ().sender) == Radio::base_callsign (m_hisCall))
    m_superHoundFoxSelection = SuperHoundFoxSelection::Decoded;
  return accepted;
}

bool MainWindow::applyWaitReactionPlan(DecodedMessageReaction::QsoReactionPlan const& plan,
                                       DecodedText const& message, bool * block_right_display)
{
  using Kind = DecodedMessageReaction::QsoReactionEffect::Kind;
  bool activated = false;
  for (auto const& effect : plan.effects) {
    if (effect.kind == Kind::ProcessAutomaticSelectionNow) {
      if (!tryAutomaticSelection(message, block_right_display)) return false;
      activated = true;
    } else if (effect.kind == Kind::SetAutoEnabled && effect.boolValue) {
      if (!activated) return false;
    } else if (!applyQsoReactionEffect(effect, message, block_right_display)) {
      return false;
    }
  }
  return true;
}

bool MainWindow::applyQsoReactionEffect(DecodedMessageReaction::QsoReactionEffect const& effect,
                                        DecodedText const& message, bool * block_right_display)
{
  using Effect = DecodedMessageReaction::QsoReactionEffect;
  switch (effect.kind) {
  case Effect::Kind::DisarmAutoRespondSelection:
    cancelAutomaticCQSelection ();
    break;
  case Effect::Kind::SetRxFrequency:
    ui->RxFreqSpinBox->setValue(effect.intValue);
    break;
  case Effect::Kind::SetTxFrequency:
    ui->TxFreqSpinBox->setValue(effect.intValue);
    break;
  case Effect::Kind::ApplyFastCqQsy:
    RigFrequencyChangePolicy::commitIfAccepted (
      [this, &effect] {
        return requestNominalFrequencyChange (
          effect.frequency,
          effect.userInitiated ? FrequencyRequestOrigin::User : FrequencyRequestOrigin::Automatic);
      },
      [this, &effect] {
        rxFrequencyDisplay ()->displayQSY (effect.text);
        if (effect.boolValue) m_msk144basefreq = effect.frequency;
      });
    break;
  case Effect::Kind::RejectNominalQsy:
    nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User);
    break;
  case Effect::Kind::SetTxFirst:
    m_txFirst = effect.boolValue;
    ui->txFirstCheckBox->setChecked(m_txFirst);
    break;
  case Effect::Kind::SetTxMessage:
    setTxMsg(effect.intValue);
    break;
  case Effect::Kind::SetTxMessageIndex:
    m_ntx = effect.intValue;
    break;
  case Effect::Kind::CheckTxMessage:
    txNextButtons().at(effect.intValue - 1)->setChecked(true);
    break;
  case Effect::Kind::ClickTxMessage:
    selectTxNextMessage(effect.intValue);
    break;
  case Effect::Kind::SetQsoProgress:
    m_QSOProgress = effect.progress;
    break;
  case Effect::Kind::SetDxCall:
    ui->dxCallEntry->setText(effect.text);
    break;
  case Effect::Kind::ClearDxGrid:
    ui->dxGridEntry->clear();
    break;
  case Effect::Kind::SetDxGrid:
    if (ui->dxGridEntry->text().mid(0, 4) != effect.text) ui->dxGridEntry->setText(effect.text);
    break;
  case Effect::Kind::SetReport:
    ui->rptSpinBox->setValue(effect.intValue);
    break;
  case Effect::Kind::SetReceivedExchange:
    m_xRcvd = effect.text;
    break;
  case Effect::Kind::PrepareHoundReply:
    m_rptRcvd = effect.text;
    m_rptSent = message.report();
    hound_reply(effect.intValue);
    break;
  case Effect::Kind::SetCallingCq:
    m_bCallingCQ = effect.boolValue;
    break;
  case Effect::Kind::SetMaxPoints:
    m_maxPoints = effect.intValue;
    break;
  case Effect::Kind::SetRestart:
    m_restart = effect.boolValue;
    break;
  case Effect::Kind::SetDoubleClicked:
    m_bDoubleClicked = effect.boolValue;
    break;
  case Effect::Kind::SetDoubleClickAfterCqFrequency:
    m_bDoubleClickAfterCQnnn = effect.boolValue;
    break;
  case Effect::Kind::SetTuMessage:
    m_bTUmsg = effect.boolValue;
    break;
  case Effect::Kind::SetNextCall:
    m_nextCall = effect.text;
    break;
  case Effect::Kind::SetNoLogging:
    no_logging = effect.boolValue;
    break;
  case Effect::Kind::SetNoWaitAndCall:
    no_wait_and_call = effect.boolValue;
    break;
  case Effect::Kind::SetBlockRightDisplay:
    if (block_right_display) *block_right_display = effect.boolValue;
    break;
  case Effect::Kind::SetAutoEnabled:
    return setAutoTxEnabled (effect.boolValue, effect.userInitiated
      ? TxControlOrigin::Local : TxControlOrigin::Automatic);
  case Effect::Kind::RefreshQsoPaneIfChanged:
    refreshQsoPane(message);
    break;
  case Effect::Kind::LookupDecodedGrid: {
    auto const currentGrid = ui->dxGridEntry->text();
    auto const grid = m_decodedGridHistory.lookup(ui->dxCallEntry->text(), currentGrid);
    if (grid != currentGrid) ui->dxGridEntry->setText(grid);
    break;
  }
  case Effect::Kind::Lookup:
    lookup();
    break;
  case Effect::Kind::CaptureHisGrid:
    m_hisGrid = ui->dxGridEntry->text();
    break;
  case Effect::Kind::ExtractReceivedReport:
    message.report(m_baseCall, Radio::base_callsign(ui->dxCallEntry->text()), m_rptRcvd);
    break;
  case Effect::Kind::GenerateStandardMessages:
    genStdMsgs(QString::number(ui->rptSpinBox->value()));
    break;
  case Effect::Kind::RecordRr73Received:
    m_dateTimeRcvdRR73 = QDateTime::currentDateTimeUtc();
    break;
  case Effect::Kind::RecordFinalConfirmation:
    recordFinalConfirmation ();
    break;
  case Effect::Kind::RequestLogQso:
    scheduleLogQso();
    break;
  case Effect::Kind::RequestLogQsoUnlessSuppressed:
    if (!no_logging) scheduleLogQso();
    break;
  case Effect::Kind::ScheduleRepeatFinish: {
    auto context = m_qsoCompletion;
    if (repeatIsCurrent (context) && context->waiting ()) {
      context->phase = QsoCompletion::Phase::FinalReplyPending;
      QTimer::singleShot (effect.intValue, this, [this, context] {endQsoRepeat (QsoRepeatEnd::FinalReply, context);});
    }
    break;
  }
  case Effect::Kind::FinishRepeat:
    endQsoRepeat (QsoRepeatEnd::FinalReply);
    break;
  case Effect::Kind::CeaseAutoTx:
    cease_auto_Tx_after_QSO();
    break;
  case Effect::Kind::StopTx:
    on_stopTxButton_clicked();
    break;
  case Effect::Kind::ClickStopTx:
    ui->stopTxButton->click();
    break;
  case Effect::Kind::YieldTxForQrm:
    requestTxStop (TxEvidence::TxStopReason::QrmYield);
    break;
  case Effect::Kind::LogStopped:
    LOG_INFO("STOPPED!");
    break;
  case Effect::Kind::StartTxAgainTimer:
    TxAgainTimer.start(effect.intValue);
    break;
  case Effect::Kind::ResetWatchdog:
    tx_watchdog(false);
    break;
  case Effect::Kind::StopWaitCallTimer:
    cancelWaitRetry(false);
    break;
  case Effect::Kind::DisableWaitAndCallControl:
    if (ui->DX_Call_Button->isChecked()) ui->DX_Call_Button->click();
    break;
  case Effect::Kind::StartWaitReplyTimer:
    startWaitRetry(true, effect.intValue, m_mode == "MSK144" ? m_dateTimeSeqStart : m_activeJt9Decode.context.sequenceStart);
    break;
  case Effect::Kind::StartWaitCallTimer:
    startWaitRetry(false, effect.intValue, m_mode == "MSK144" ? m_dateTimeSeqStart : m_activeJt9Decode.context.sequenceStart);
    break;
  case Effect::Kind::ScheduleStopTx:
    QTimer::singleShot(effect.intValue, this, [this] {on_stopTxButton_clicked();});
    break;
  case Effect::Kind::ScheduleNcccAutoReset:
    QTimer::singleShot(effect.intValue, this, [this] {
      auto_tx_mode(false);
      if (m_auto) ui->autoButton->click();
    });
    break;
  case Effect::Kind::ScheduleNoLoggingReset:
    QTimer::singleShot(effect.intValue, this, [=] {no_logging = false;});
    break;
  case Effect::Kind::ScheduleAutoFlagOff:
    QTimer::singleShot(effect.intValue, this, [this] {endQsoRepeat (QsoRepeatEnd::AutoDisabled); m_auto = false;});
    break;
  case Effect::Kind::QueueContestHint:
    break;
  case Effect::Kind::ProcessSyntheticMessageNow:
    processSyntheticMessage(message);
    break;
  case Effect::Kind::ProcessAutomaticSelectionNow: {
    QScopedValueRollback<bool> selectionContext {m_bDoubleClicked, true};
    auto snapshot = qsoReactionSnapshot(Qt::NoModifier, DecodedMessageReaction::SelectionOrigin::AutomaticSelection);
    snapshot.quickCall = false;
    auto const selection = DecodedMessageReaction::planProcessMessage(message, snapshot);
    if (selection.disposition != DecodedMessageReaction::ReactionDisposition::Reacted) return false;
    return applyQsoReactionPlan(selection, message, block_right_display);
  }
  }
  return true;
}

void MainWindow::showContestHint(DecodedMessageReaction::ContestHint hint)
{
  if (hint == DecodedMessageReaction::ContestHint::EuVhf) {
    MessageBox::information_message(this, tr(
      "Should you switch to EU VHF Contest mode?\n\n"
      "To do so, check 'Special operating activity' and\n"
      "'EU VHF Contest' on the Settings | Advanced tab."));
  } else if (hint == DecodedMessageReaction::ContestHint::FieldDay) {
    MessageBox::information_message(this, tr("Should you switch to ARRL Field Day mode?"));
  } else {
    MessageBox::information_message(this, tr("Should you switch to RTTY contest mode?"));
  }
}

void MainWindow::refreshQsoPane(DecodedText const& message)
{
  QString const previous = m_QSOText.trimmed();
  QString const current = message.clean_string().trimmed();
  if (previous == current || message.isTX()) return;

  if (m_mode == "MSK144" && m_config.insert_blank() && m_band_changed
      && m_currentBandPeriod == nominalRxBand () && !BlankLineInserted) {
    rxFrequencyDisplay ()->insertLineSpacer(
      "------------------- " + m_currentBandPeriod + " -----------------");
    BlankLineInserted = true;
    m_band_changed = false;
  }
  auto const& fields = message.fields();
  if ((Radio::base_callsign(fields.destination) != m_baseCall
       && Radio::base_callsign(fields.sender) != m_baseCall) || m_mode == "MSK144") {
    rxFrequencyDisplay ()->displayDecodedText(
      message, m_config.my_callsign(), m_mode, m_config.DXCC(), m_logBook, nominalRxBand (),
      m_config.ppfx(), false, false, 0.0, false, -99, "", m_muted);
  }
  m_QSOText = current;
}

void MainWindow::processMessage(DecodedText const& message, Qt::KeyboardModifiers modifiers,
                                DecodedMessageReaction::SelectionOrigin selection_origin)
{
  auto const snapshot = qsoReactionSnapshot(modifiers, selection_origin);
  auto const plan = DecodedMessageReaction::planProcessMessage(message, snapshot);
  applyQsoReactionPlan(plan, message);
  if (plan.disposition == DecodedMessageReaction::ReactionDisposition::Reacted
      && !m_suppressTxEnable && modifiers != Qt::AltModifier
      && (selection_origin == DecodedMessageReaction::SelectionOrigin::ManualLeftPane
          || selection_origin == DecodedMessageReaction::SelectionOrigin::ManualRightPane)
      && !m_hisCall.isEmpty ()
      && Radio::base_callsign (message.fields ().sender) == Radio::base_callsign (m_hisCall))
    releaseNoTxSelection ();
}

void MainWindow::processSyntheticMessage(DecodedText const& message)
{
  processSyntheticMessage(message, DecodedMessageReaction::SelectionOrigin::Synthetic);
}

void MainWindow::processSyntheticMessage(DecodedText const& message,
                                         DecodedMessageReaction::SelectionOrigin origin)
{
  auto const snapshot = qsoReactionSnapshot(Qt::NoModifier, origin);
  auto const plan = DecodedMessageReaction::planProcessMessage(message, snapshot);
  if (applyQsoReactionPlan(plan, message) && plan.disposition == DecodedMessageReaction::ReactionDisposition::Reacted
      && origin == DecodedMessageReaction::SelectionOrigin::Synthetic && !m_diskData
      && m_waitCallTimeoutOwner == WaitCallTimeoutOwner::WaitAndCall && m_ntx > (snapshot.tx1Enabled ? 1 : 2)) {
    auto const receivedPeriod = m_mode == "MSK144" ? m_dateTimeSeqStart : m_activeJt9Decode.context.sequenceStart;
    acknowledgeWaitReply(message, receivedPeriod, true);
  }
}
void MainWindow::setTxMsg(int n)
{
  m_ntx=n;
  if(n==1) ui->txrb1->setChecked(true);
  if(n==2) ui->txrb2->setChecked(true);
  if(n==3) ui->txrb3->setChecked(true);
  if(n==4) ui->txrb4->setChecked(true);
  if(n==5) ui->txrb5->setChecked(true);
  if(n==6) ui->txrb6->setChecked(true);
}

void MainWindow::genCQMsg ()
{
  auto const& my_callsign = m_config.my_callsign ();
  auto is_compound = my_callsign != m_baseCall;
  auto is_type_two = !is77BitMode () && is_compound && stdCall (m_baseCall) && !shortList (my_callsign);
  if(my_callsign.size () && m_config.my_grid().size ()) {
    auto const& grid = m_config.my_grid ();
    if (cqTxFrequencyActive ()) {
      if(stdCall (my_callsign)
         || is_type_two) {
        msgtype (QString {"CQ %1 %2 %3"}
               .arg (m_operatingFrequency.rx () / 1000 - m_operatingFrequency.rx () / 1000000 * 1000, 3, 10, QChar {'0'})
               .arg (my_callsign)
               .arg (grid.left (4)),
               ui->tx6);
      } else {
        msgtype (QString {"CQ %1 %2"}
               .arg (m_operatingFrequency.rx () / 1000 - m_operatingFrequency.rx () / 1000000 * 1000, 3, 10, QChar {'0'})
               .arg (my_callsign),
               ui->tx6);
      }
    } else {
      if (stdCall (my_callsign)
          || is_type_two) {
        msgtype (QString {"%1 %2 %3"}.arg(m_CQtype).arg(my_callsign)
                 .arg(grid.left(4)),ui->tx6);
      } else {
        msgtype (QString {"%1 %2"}.arg(m_CQtype).arg(my_callsign),ui->tx6);
      }
    }
    if ((m_mode=="JT4" or m_mode=="Q65") and  ui->cbShMsgs->isChecked()) {
      if (ui->cbTx6->isChecked ()) {
        msgtype ("@1250  (SEND MSGS)", ui->tx6);
      } else {
        msgtype ("@1000  (TUNE)", ui->tx6);
      }
    }

    QString t=ui->tx6->text();
    QStringList tlist=t.split(" ");
    if((m_mode=="FT4" or m_mode=="FT8" or m_mode=="MSK144" || "Q65" == m_mode) and
       SpecOp::NONE != m_specOp and SpecOp::HOUND != m_specOp and SpecOp::Q65_PILEUP != m_specOp and
       ( tlist.at(1)==my_callsign or
         tlist.at(2)==my_callsign ) and
       stdCall(my_callsign)) {
       if(m_config.Individual_Contest_Name() && SpecOp::FOX != m_specOp)  {
            m_cqStr = m_config.Contest_Name();
       } else {
       if(SpecOp::NA_VHF == m_specOp)    m_cqStr="TEST";
       if(SpecOp::EU_VHF == m_specOp)    m_cqStr="TEST";
       if(SpecOp::FIELD_DAY == m_specOp) m_cqStr="FD";
       if(SpecOp::RTTY == m_specOp)      m_cqStr="RU";
       if(SpecOp::WW_DIGI == m_specOp)   m_cqStr="WW";
       if(SpecOp::ARRL_DIGI == m_specOp) m_cqStr="TEST";
       }
      if( tlist.at(1)==my_callsign ) {
         t="CQ " + m_cqStr + " " + tlist.at(1) + " " + tlist.at(2);
      } else {
         t="CQ " + m_cqStr + " " + tlist.at(2) + " " + tlist.at(3);
      }
      ui->tx6->setText(t);
    }
  } else {
    ui->tx6->clear ();
  }
}

void MainWindow::abortQSO()
{
  bool b=m_auto;
  clearDX();
  if(b) auto_tx_mode(false);
  ui->txrb6->setChecked(true);
}

bool MainWindow::stdCall(QString const& w)
{
  return Radio::is_standard_callsign(w);
}

bool MainWindow::is77BitMode () const
{
  return "FT8" == m_mode || "FT4" == m_mode || "MSK144" == m_mode
    || "FST4" == m_mode || "Q65" == m_mode;
}

bool MainWindow::rr73_tx4_allowed () const
{
  return Rr73Policy::tx4AllowsRr73 (m_mode, m_bShMsgs);
}

bool MainWindow::send_rr73_for_tx4 () const
{
  return rr73_tx4_allowed () && ("FT4" == m_mode || m_send_RR73);
}

void MainWindow::set_rr73_tx4 (bool enabled)
{
  if (enabled && !rr73_tx4_allowed ()) {
    auto mode = m_bShMsgs ? tr ("%1 shorthand-message mode").arg (m_mode) : m_mode;
    MessageBox::information_message (this, tr (
        "RR73 is not available in %1. Tx4 uses RRR in this mode.").arg (mode));
    return;
  }

  if (enabled != m_send_RR73) endQsoRepeat (QsoRepeatEnd::ActivityChanged);
  m_send_RR73 = enabled;
  if ("FT4" == m_mode) m_send_RR73 = true;
  genStdMsgs (m_rpt);
}

void MainWindow::genStdMsgsForSelection(QString const& rpt, bool unconditional)
{
  if (!m_hisCall.isEmpty()) cancelAutomaticCQSelection ();
  genStdMsgs(rpt, unconditional);
}

void MainWindow::genStdMsgs(QString rpt, bool unconditional)
{
  genCQMsg ();
  auto const& hisCall=ui->dxCallEntry->text();
  if(!hisCall.size ()) {
    ui->labAz->clear ();
    ui->tx1->clear ();
    ui->tx2->clear ();
    ui->tx3->clear ();
    ui->tx4->clear ();
    if (unconditional && !keepTx5) {
      ui->tx5->lineEdit ()->clear ();
      m_lastCallsign.clear ();
    }
    m_gen_message_is_cq = false;
    return;
  }
  m_hisCall0 = hisCall;
  auto const& my_callsign = m_config.my_callsign ();
  auto is_compound = my_callsign != m_baseCall;
  auto is_type_one = !is77BitMode () && is_compound && shortList (my_callsign);
  auto const& my_grid = m_config.my_grid ().left (4);
  auto const& hisBase = Radio::base_callsign (hisCall);
  auto eme_short_codes = m_config.enable_VHF_features () && ui->cbShMsgs->isChecked ()
      && m_mode == "JT65";

  bool bMyCall=stdCall(my_callsign);
  bool bHisCall=stdCall(hisCall);

  QString t0=hisBase + " " + m_baseCall + " ";
  QString t0s=hisCall + " " + my_callsign + " ";
  QString t0a,t0b;

  if (is77BitMode () && bHisCall && bMyCall) t0=hisCall + " " + my_callsign + " ";
  t0a="<"+hisCall + "> " + my_callsign + " ";
  t0b=hisCall + " <" + my_callsign + "> ";

  QString t00=t0;
  QString t {t0 + my_grid};
  if(!bMyCall) t=t0a;
  msgtype(t, ui->tx1);
  if (eme_short_codes) {
    t=t+" OOO";
    if(!bHisCall) t=hisCall + " " + m_baseCall + " OOO";
    if(!bMyCall) t=hisBase + " " + my_callsign + " OOO";
    msgtype(t, ui->tx2);
    msgtype("RO", ui->tx3);
    msgtype("RRR", ui->tx4);
    msgtype("73", ui->tx5->lineEdit());
  } else {
    int n=rpt.toInt();
    rpt = rpt.asprintf("%+2.2d",n);

    if (is77BitMode ()) {
      QString t2,t3;
      QString sent=rpt;
      QString rs,rst;
      int nn=(n+36)/6;
      if(nn<2) nn=2;
      if(nn>9) nn=9;
      rst = rst.asprintf("5%1d9 ",nn);
      rs=rst.mid(0,2);
      t=t0;
      if(!bMyCall) {
        t=t0b;
        msgtype(t0a, ui->tx1);
      }
      if(!bHisCall) {
        t=t0a;
        msgtype(t0a + my_grid, ui->tx1);
      }
      if(SpecOp::NA_VHF==m_specOp) sent=my_grid;
      if(SpecOp::WW_DIGI==m_specOp) sent=my_grid;
      if(SpecOp::ARRL_DIGI==m_specOp) sent=my_grid;
      if(SpecOp::Q65_PILEUP==m_specOp) sent=my_grid;
      if(SpecOp::FIELD_DAY==m_specOp) sent=m_config.Field_Day_Exchange();
      if(SpecOp::RTTY==m_specOp) {
        sent=rst + m_config.RTTY_Exchange();
        QString t1=m_config.RTTY_Exchange();
        if(t1=="DX" or t1=="#") {
          t1 = t1.asprintf("%4.4d",ui->sbSerialNumber->value());
          sent=rst + t1;
        }
        if(t1.contains(four_digit_regexp)) {
          t1 = m_config.RTTY_Exchange();
        }
      }
      if(SpecOp::EU_VHF==m_specOp) {
        QString a;
        t="<" + t0s.split(" ").at(0) + "> <" + t0s.split(" ").at(1) + "> ";
        a = a.asprintf("%4.4d ",ui->sbSerialNumber->value());
        sent=rs + a + m_config.my_grid();
      }
      msgtype(t + sent, ui->tx2);
      if(sent==rpt) msgtype(t + "R" + sent, ui->tx3);
      if(sent!=rpt) msgtype(t + "R " + sent, ui->tx3);
      if(m_mode=="FT4" and SpecOp::RTTY==m_specOp) {
        QDateTime now=QDateTime::currentDateTimeUtc();
        int sinceTx3 = m_dateTimeSentTx3.secsTo(now);
        int sinceRR73 = m_dateTimeRcvdRR73.secsTo(now);
        if(m_bDoubleClicked and (sinceTx3 < 15) and (sinceRR73 < 3)) {
          t="TU; " + ui->tx3->text();
          ui->tx3->setText(t);
        }
      }
    }

    if(m_mode=="MSK144" and m_bShMsgs) {
      int i=t0s.length()-1;
      t0="<" + t0s.mid(0,i) + "> ";
      if(SpecOp::NA_VHF != m_specOp) {
        if(n<=-2) n=-3;
        if(n>=-1 and n<=1) n=0;
        if(n>=2 and n<=4) n=3;
        if(n>=5 and n<=7) n=6;
        if(n>=8 and n<=11) n=10;
        if(n>=12 and n<=14) n=13;
        if(n>=15) n=16;
        rpt = rpt.asprintf("%+2.2d",n);
      }
    }

    if (!is77BitMode ()) {
      t=(is_type_one ? t0 : t00) + rpt;
      msgtype(t, ui->tx2);
      t=t0 + "R" + rpt;
      msgtype(t, ui->tx3);
    }

    if(m_mode=="MSK144" and m_bShMsgs) {
      if(m_specOp==SpecOp::NONE) {
        t=t0 + "R" + rpt;
        msgtype(t, ui->tx3);
      }
    }

    auto send_rr73 = send_rr73_for_tx4 ();
    t=t0 + (send_rr73 ? "RR73" : "RRR");
    if((m_mode=="MSK144" and !m_bShMsgs) or m_mode=="FT8" or m_mode=="FT4" || m_mode == "FST4" || m_mode == "Q65") {
      if(!bHisCall and bMyCall) t=hisCall + " <" + my_callsign + "> " + (send_rr73 ? "RR73" : "RRR");
      if(bHisCall and !bMyCall) t="<" + hisCall + "> " + my_callsign + " " + (send_rr73 ? "RR73" : "RRR");
    }
    if ((m_mode=="JT4" || m_mode=="Q65") && m_bShMsgs) t="@1500  (RRR)";
    msgtype(t, ui->tx4);

    t=t0 + "73";
    if((m_mode=="MSK144" and !m_bShMsgs) or m_mode=="FT8" or m_mode=="FT4" || m_mode == "FST4" || m_mode == "Q65") {
      if(!bHisCall and bMyCall) t=hisCall + " <" + my_callsign + "> 73";
      if(bHisCall and !bMyCall) t="<" + hisCall + "> " + my_callsign + " 73";
    }
    if (m_mode=="JT4" || m_mode=="Q65") {
      if (m_bShMsgs) t="@1750  (73)";
      if (!keepTx5) msgtype(t, ui->tx5->lineEdit());
    } else if ("MSK144" == m_mode && m_bShMsgs) {
      if (!keepTx5) msgtype(t, ui->tx5->lineEdit());
    } else if(unconditional || hisCall != m_lastCallsign || !m_lastCallsign.size ()) {
      // only update tx5 when forced or  callsign changes
      if (!keepTx5) msgtype(t, ui->tx5->lineEdit());
      m_lastCallsign = hisCall;
    }
  }

  if (is77BitMode ()) return;

  if (is_compound) {
    if (is_type_one) {
      t=hisBase + " " + my_callsign;
      msgtype(t, ui->tx1);
    } else {
      t = "DE " + my_callsign + " ";
      switch (m_config.type_2_msg_gen ())
        {
        case Configuration::type_2_msg_1_full:
          msgtype(t + my_grid, ui->tx1);
          if (!eme_short_codes) {
            if(is77BitMode () && SpecOp::NA_VHF == m_specOp) {
              msgtype(t + "R " + my_grid, ui->tx3); // #### Unreachable code
            } else {
              msgtype(t + "R" + rpt, ui->tx3);
            }
            if ((m_mode != "JT4" && m_mode != "Q65") || !m_bShMsgs) {
              if (!keepTx5) msgtype(t + "73", ui->tx5->lineEdit ());
            }
          }
          break;

        case Configuration::type_2_msg_3_full:
          if (is77BitMode () && SpecOp::NA_VHF == m_specOp) {
            msgtype(t + "R " + my_grid, ui->tx3);
            msgtype(t + "RRR", ui->tx4);
          } else {
            msgtype(t00 + my_grid, ui->tx1);
            msgtype(t + "R" + rpt, ui->tx3);
          }
          if (!eme_short_codes && ((m_mode != "JT4" && m_mode != "Q65") || !m_bShMsgs)) {
            if (!keepTx5) msgtype(t + "73", ui->tx5->lineEdit ());
          }
          break;

        case Configuration::type_2_msg_5_only:
          msgtype(t00 + my_grid, ui->tx1);
          if (!eme_short_codes) {
            if (is77BitMode () && SpecOp::NA_VHF == m_specOp) {
              msgtype(t + "R " + my_grid, ui->tx3); // #### Unreachable code
              msgtype(t + "RRR", ui->tx4);
            } else {
              msgtype(t0 + "R" + rpt, ui->tx3);
            }
          }
          // don't use short codes here as in a sked with a type 2
          // prefix we would never send out prefix/suffix
          if (!keepTx5) msgtype(t + "73", ui->tx5->lineEdit ());
          break;
        }
    }
    if (hisCall != hisBase
        && m_config.type_2_msg_gen () != Configuration::type_2_msg_5_only
        && !eme_short_codes) {
      // cfm we have his full call copied as we could not do this earlier
      t = hisCall + " 73";
      if (!keepTx5) msgtype(t, ui->tx5->lineEdit ());
    }
  } else {
    if (hisCall != hisBase and SpecOp::HOUND != m_specOp) {
      if (shortList(hisCall)) {
        // cfm we know his full call with a type 1 tx1 message
        t = hisCall + " " + my_callsign;
        msgtype(t, ui->tx1);
      }
      else if (!eme_short_codes
               && ("MSK144" != m_mode || !m_bShMsgs)) {
        t=hisCall + " 73";
        if (!keepTx5) msgtype(t, ui->tx5->lineEdit ());
      }
    }
  }
  m_rpt=rpt;
  if(SpecOp::HOUND == m_specOp and is_compound) ui->tx1->setText("DE " + my_callsign);
}

void MainWindow::TxAgain()
{
  auto_tx_mode(true);
}

void MainWindow::clearDX ()
{
  endQsoRepeat (QsoRepeatEnd::Superseded);
  set_dateTimeQSO (-1);
  if (m_QSOProgress != CALLING) {
    auto_tx_mode (false);
  }
  ui->dxCallEntry->clear ();
  if (m_config.clear_DXgrid () or (SpecOp::HOUND == m_specOp && m_config.superFox())) ui->dxGridEntry->clear ();
  if (!keepTx5) ui->tx5->setCurrentText("");   // clear tx5
  if (respondActive ()) {
    m_autoRespondScores.reset();
  }
  m_lastCallsign.clear ();
  m_rptSent.clear ();
  m_rptRcvd.clear ();
  m_qsoStart.clear ();
  m_qsoStop.clear ();
  m_inQSOwith.clear();
  genStdMsgs (QString {});
  if (m_mode=="FT8" and SpecOp::HOUND == m_specOp) {
    m_ntx=1;
    ui->txrb1->setChecked(true);
    m_hisCall = "";
    m_hisCall0 = "";
  } else {
    m_ntx=6;
    ui->txrb6->setChecked(true);
  }
  m_QSOProgress = CALLING;
  refreshHiddenStationPresentation ();
  refreshCallRosterPresentation ();
}

void MainWindow::lookup ()
{
  auto const call = ui->dxCallEntry->text ();
  if (call.isEmpty ()) return;
  auto const current = ui->dxGridEntry->text ();
  auto const grid = Call3::lookup (m_config.writeable_data_dir (), call);
  if (grid.isEmpty ())
    {
      if (!current.contains (grid_regexp)) ui->dxGridEntry->clear ();
    }
  else if (grid != current && (current.isEmpty () || (current.size () == 4 && grid.startsWith (current))))
    ui->dxGridEntry->setText (grid);
}




void MainWindow::setTxMessageStyle (QString const& t, QLineEdit * tx)
{
// Set background colors of the Tx message boxes, depending on message type
  char message[38];
  char msgsent[38];
  QByteArray s=t.toUpper().toLocal8Bit();
  ba2msg(s,message);
  int ichk=1,itype=0;
  gen65(message, &ichk,msgsent, const_cast<int*>(itone0), &itype);
  msgsent[22]=0;
  bool text=false;
  bool shortMsg=false;
  if(itype==6) text=true;

//### Check this stuff ###
  if(itype==7 and m_config.enable_VHF_features() and m_mode=="JT65") shortMsg=true;
  if(m_mode=="MSK144" and t.mid(0,1)=="<") text=false;
  if((m_mode=="MSK144" or m_mode=="FT8" or m_mode=="FT4" || "Q65" == m_mode) and
     SpecOp::NA_VHF==m_specOp) {
    int i0=t.trimmed().length()-7;
    if(t.mid(i0,3)==" R ") text=false;
  }
  text=false;
//### ... to here ...


  auto const messageState = text ? State::FreeText
    : shortMsg || ("MSK144" == m_mode && t.count ('<') == 1) ? State::Information : State::Normal;
  if (tx == ui->tx5->lineEdit ())
    Theme::setState (ui->tx5, keepTx5 ? State::Warning : messageState);
  else
    Theme::setState (tx, messageState);
}

void MainWindow::msgtype (QString t, QLineEdit * tx)
{
  setTxMessageStyle (t, tx);
  auto pos  = tx->cursorPosition ();
  tx->setText(t.toUpper());
  tx->setCursorPosition (pos);
}

void MainWindow::on_tx1_editingFinished()                       //tx1 edited
{
  if (m_ntx==1) clear_generated_message_error ();
  if (SpecOp::HOUND==m_specOp && m_config.superFox() && !m_bDoubleClicked) {
    clearDX();
    return;
  }
  QString t=ui->tx1->text();
  msgtype(t, ui->tx1);
}

void MainWindow::on_tx2_editingFinished()                       //tx2 edited
{
  QString t=ui->tx2->text();
  msgtype(t, ui->tx2);
  if (m_ntx==2) clear_generated_message_error ();
}

void MainWindow::on_tx3_editingFinished()                       //tx3 edited
{
  if (m_ntx==3) clear_generated_message_error ();
  if (SpecOp::HOUND==m_specOp && m_config.superFox() && !m_bDoubleClicked) {
    clearDX();
    return;
  }
  QString t=ui->tx3->text();
  msgtype(t, ui->tx3);
}

void MainWindow::on_tx4_editingFinished()                       //tx4 edited
{
  QString t=ui->tx4->text();
  msgtype(t, ui->tx4);
  if (m_ntx==4) clear_generated_message_error ();
}

void MainWindow::on_tx5_currentTextChanged (QString const& text) //tx5 edited
{
  msgtype(text, ui->tx5->lineEdit ());
  if (m_ntx==5) clear_generated_message_error ();
}

void MainWindow::on_tx6_editingFinished()                       //tx6 edited
{
  QString t=ui->tx6->text().toUpper();
  if(t.indexOf(" ")>0) {
    QString t1=t.split(" ").at(1);
    QRegularExpression AZ4("^[A-Z]{1,4}$");
    QRegularExpression NN3("^[0-9]{1,3}$");
    m_CQtype="CQ";
    if(t1.size()<=4 and t1.contains(AZ4)) m_CQtype="CQ " + t1;
    if(t1.size()<=3 and t1.contains(NN3)) m_CQtype="CQ " + t1;
  }
  msgtype(t, ui->tx6);
  if (m_ntx==6) clear_generated_message_error ();
}

void MainWindow::on_RoundRobin_currentTextChanged(QString)
{
  ui->sbTxPercent->setEnabled (
    configuredRoundRobinPolicy ().kind == BeaconTx::RoundRobinPolicy::Kind::Random);
  m_beaconTxController.setRoundRobinPolicy (beaconRoundRobinPolicy ());
}


void MainWindow::cancelDialSteps ()
{
  m_queuedDialStep.reset ();
  m_dialWheelDelta = 0;
}

void MainWindow::handleDialFreqWheelEvent (QWheelEvent const * event)
{
  auto const phase = event->phase ();
  if (phase == Qt::ScrollBegin || phase == Qt::ScrollEnd || phase == Qt::ScrollMomentum)
    m_dialWheelDelta = 0;
  if (phase == Qt::ScrollEnd || phase == Qt::ScrollMomentum) return;

  auto const delta = event->angleDelta ();
  qint64 const x = delta.x (), y = delta.y ();
  auto const primary = std::abs (y) >= std::abs (x) ? y : x;
  if (!primary) return;
  if ((primary < 0) != (m_dialWheelDelta < 0)) m_dialWheelDelta = 0;
  m_dialWheelDelta += primary;
  constexpr int unitsPerDetent = 120;
  auto const steps = m_dialWheelDelta / unitsPerDetent;
  m_dialWheelDelta %= unitsPerDetent;
  if (!steps) return;

  tx_watchdog (false);
  stepDial (steps * 1000, FrequencyChangeIntent::NominalRequest);
}

void MainWindow::stepDial (FrequencyDelta delta, FrequencyChangeIntent intent)
{
  if (intent == FrequencyChangeIntent::BandSelection) m_dialWheelDelta = 0;
  if (!nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) return;
  auto const pending = m_operatingFrequency.outstandingRxRequest ();
  auto const base = m_queuedDialStep && RigFrequency::same_operation (pending, m_queuedDialStep->pending)
    ? m_queuedDialStep->target : m_operatingFrequency.rx ();
  auto const target = OperatingFrequency::shiftedDial (base, delta);
  if (!target) return;
  if (pending && (!m_config.refused_rx_frequency () || m_operatingFrequency.snapshot ().pendingRx))
    {
      // CAT accepts one RX request at a time. Fold further steps into its successor.
      m_queuedDialStep = DialStep {pending, *target, intent};
      return;
    }
  applyDialStep (*target, intent);
}

void MainWindow::applyDialStep (Frequency target, FrequencyChangeIntent intent)
{
  if (intent == FrequencyChangeIntent::BandSelection)
    requestBandChange (target, FrequencyRequestOrigin::User);
  else if (requestNominalFrequencyChange (target, FrequencyRequestOrigin::User))
    {
      ui->labDialFreq->setText (Radio::pretty_frequency_MHz_string (m_operatingFrequency.correctedRx ()));
      setXIT (ui->TxFreqSpinBox->value ());
    }
}

bool MainWindow::handleDialFreqMousePressEvent (QMouseEvent const * event)
{
  if (event->button () == Qt::RightButton)
    {
      stepDial (1000, FrequencyChangeIntent::BandSelection);
      return true;
    }
  if (event->button () == Qt::LeftButton)
    {
      stepDial (-1000, FrequencyChangeIntent::BandSelection);
      return true;
    }
  return false;
}

void MainWindow::mousePressEvent(QMouseEvent *event)    // mouse press events
{
  if(ui->tuneButton->hasFocus() && (event->button() & Qt::RightButton)) {      // Tune button
    if (rigTuneTimer.isActive () || m_pendingRigTune) cancelRigTune ();
    else if (!m_closing && !blocked && !m_tx_inhibited
             && rigFrequencyChangeDecision (RigFrequencyChangePolicy::ChangeKind::NominalQsy).allowed)
      {
        if (m_auto) auto_tx_mode (false);
        resendHeldDial (true);
        if (!m_config.tx_start_held () && m_config.prepare_radio_mode ())
          {
            m_pendingRigTune = true;
            startPendingRigTune ();
          }
      }
    else if (!m_closing && !blocked && !m_tx_inhibited)
      showStatusWarning (tr ("The tuner cannot be started while the radio is transmitting"));
    ui->tuneButton->clearFocus();
  }
  if(ui->DX_Call_Button->hasFocus() && (event->button() & Qt::RightButton)) {  // DX_Call_Button
    clearDX();                                   // clear dxCallEntry
    ui->dxGridEntry->clear ();                   // clear dxGridEntry
    if (!keepTx5) ui->tx5->setCurrentText("");   // clear tx5
    if (respondActive ()) {
      m_autoRespondScores.reset();
    }
    ui->DX_Call_Button->clearFocus();
  }
  if(m_config.alternate_erase_button() && ui->EraseButton->hasFocus() && (event->button() & Qt::RightButton)) {
     rxFrequencyDisplay ()->erase ();
     ui->EraseButton->clearFocus();
  }
  if(ui->q65Button->hasFocus() && (event->button() & Qt::RightButton)
     && (event->modifiers() & Qt::ControlModifier)) {                          // Ctrl+right-click: switch to Q65_Pileup mode
      if (m_specOp != SpecOp::Q65_PILEUP) {
        m_q65PileupCopiedLastRxCall.clear();
        m_q65PileupCopiedCallers.clear();
      }
      m_config.setSpecial_Q65_Pileup();
      m_specOp=m_config.special_op_id();
      on_actionQ65_triggered();
      ui->q65Button->clearFocus();
  }
  if(ui->jt65Button->hasFocus() && (event->button() & Qt::RightButton)) {      // switch to JT9 mode
      on_actionJT9_triggered();
      ui->jt65Button->clearFocus();
  }
  if(ui->houndButton->hasFocus() && (event->button() & Qt::RightButton)) {     // toggle SuperFox mode

      not_erase = true;         // prevent erasing the decodedTextBrowser
      m_config.toggle_SF();
      QTimer::singleShot (250, this, [=] {

        not_erase = false;
      });
      set_mode("FT8", ModeEntry::RetunePolicy::Preserve);
      ui->houndButton->clearFocus();
  }
  // Search callsign on qrz.com, qrzcq.com or hamqth.com
  if(ui->lookupButton->hasFocus() && (event->button() & Qt::RightButton)) {   // search callsign on QRZ.com
    QString hisCall=ui->dxCallEntry->text();
    if (hisCall !="") QDesktopServices::openUrl (QUrl {"https://www.qrz.com/db/" + hisCall});
    ui->lookupButton->clearFocus();
  }
  if(ui->addButton->hasFocus() && (event->button() & Qt::RightButton)) {      // search callsign on hamqth.com
    QString hisCall=ui->dxCallEntry->text();
    if (hisCall !="") QDesktopServices::openUrl (QUrl {"https://www.hamqth.com/" + hisCall});
    ui->addButton->clearFocus();
  }
  if(ui->ignoreButton->hasFocus() && (event->button() & Qt::RightButton)) {   // search callsign on qrzcq.com
    QString hisCall=ui->dxCallEntry->text();
    if (hisCall !="") QDesktopServices::openUrl (QUrl {"https://www.qrzcq.com/call/" + hisCall});
    ui->ignoreButton->clearFocus();
  }
  // Wait & Pounce
  if(ui->autoButton->hasFocus() && (event->button() & Qt::RightButton)) {
    if (!pounce && autoRespondPolicy () == AutoRespondPolicy::None) {
      auto const message = tr ("Wait & Pounce requires a CQ response mode.\n"
                               "Change CQ: None to another option.");
      ui->respondComboBox->setFocus(Qt::OtherFocusReason);
      QTimer::singleShot (100, this, [this, message] {
        QToolTip::showText(ui->respondComboBox->mapToGlobal(ui->respondComboBox->rect().bottomLeft()),
                           message, ui->respondComboBox, QRect {}, 5000);
      });
    } else {
      if (!pounce && !m_auto && operatingControl (ModeUiControl::Respond)
          && m_config.Wait_features_enabled () && m_specOp != SpecOp::FOX) {
        cancelAutomaticCQSelection ();
        m_autoRespondScores.reset ();
        pounce = true;
        check_button_color();
        cancelBestSPForCQSelection ();
        cancelWaitRetry(true);
        cancelWaitRetry(false);
      } else {
        cancelAutomaticCQSelection ();
        check_button_color();
      }
      ui->autoButton->clearFocus();
    }
  }
  if(ui->DecodeButton->hasFocus() && (event->button() & Qt::RightButton)) {   // Decode button
    clearHungDecoderStatus("Decode button right-click");
    ui->DecodeButton->clearFocus();
  }
  if(ui->ft8Button->hasFocus() && (event->button() & Qt::RightButton)) {     // Switch contest mode on/off

      not_erase = true;  // prevent erasing the decodedTextBrowser
      QTimer::singleShot (350, this, [=] {not_erase = false;});
      m_specOp=m_config.special_op_id();
      if (!m_config.bSpecialOp()) {
        m_config.setSpecial_On();
        if (m_specOp==SpecOp::HOUND) {
        configureHound (true, ModeEntry::RetunePolicy::Preserve);
        }
      } else {
        m_config.setSpecial_None();
        if(ui->txrb1->isChecked()) on_txb2_clicked();
        if (m_specOp==SpecOp::HOUND) {
        ui->houndButton->setChecked(false);
        m_config.setSpecial_None();
        }
        m_specOp=m_config.special_op_id();
        ui->tx1->setEnabled(elide_tx1_not_allowed () || m_tx1_enabled_preference);
        ui->txb1->setEnabled(true);
      }
      m_specOp=m_config.special_op_id();
      SpecOp nContest0=m_specOp;
      if(m_specOp!=nContest0) {
        ui->tx1->setEnabled(true);
        ui->txb1->setEnabled(true);
        set_mode(m_mode, ModeEntry::RetunePolicy::Preserve);
      }
      displayDialFrequency ();
      update_watchdog_label ();
      checkMSK144ContestType();
      chkFT4();
      if(SpecOp::EU_VHF==m_specOp and m_config.my_grid().size()<6) {
        MessageBox::information_message (this,
          "EU VHF Contest messages require a 6-character locator.");
      }
      if((m_specOp==SpecOp::FOX or m_specOp==SpecOp::HOUND) and
          m_mode!="FT8") {
        MessageBox::information_message (this,
          "Fox-and-Hound operation is available only in FT8 mode.\nGo back and change your selection.");
      }
      ui->labDXped->setVisible(SpecOp::NONE != m_specOp);
      if (!isSuperHoundOperation ()) m_houndVerified = false;
      updateHoundVerificationStyle ();
      set_mode(m_mode, ModeEntry::RetunePolicy::Preserve);
      configActiveStations();
      check_button_color();
      ui->ft8Button->clearFocus();
      statusChanged();
  }
  // freeze the Tx5 text
  if(ui->txb5->hasFocus() && (event->button() & Qt::RightButton)) {
      if (!keepTx5) {
        keepTx5 = true;
        Theme::setState (ui->tx5, State::Warning);
      } else {
        keepTx5 = false;
        setTxMessageStyle (ui->tx5->currentText (), ui->tx5->lineEdit ());
      }
      ui->txb5->clearFocus();
  }
  // Toggle FT8 DXp frequencies
  if(ui->pb80->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (3567000);
    ui->pb80->clearFocus();
  }
  if(ui->pb40->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (7056000);
    ui->pb40->clearFocus();
  }
  if(ui->pb30->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (10131000);
    ui->pb30->clearFocus();
  }
  if(ui->pb20->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (14090000);
    ui->pb20->clearFocus();
  }
  if(ui->pb17->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (18095000);
    ui->pb17->clearFocus();
  }
  if(ui->pb15->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (21091000);
    ui->pb15->clearFocus();
  }
  if(ui->pb12->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (24911000);
    ui->pb12->clearFocus();
  }
  if(ui->pb10->hasFocus() && (event->button() & Qt::RightButton) && (m_mode=="FT8" || m_mode=="FT4")) {
    requestAlternateBandFrequency (28091000);
    ui->pb10->clearFocus();
  }
  if(ui->pb6->hasFocus() && (event->button() & Qt::RightButton) && m_mode=="FT8") {
    requestAlternateBandFrequency (50323000);
    ui->pb6->clearFocus();
  }
  if(ui->pb2->hasFocus() && (event->button() & Qt::RightButton)) {
    int f;
    if (m_config.region()==2) {
      f = 222174000;
    } else {
      f = 70154000;
      if (m_mode=="MSK144"
          && nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) {
        ui->sbTR->setValue (m_msk144_tr6);
        programStart = true;
        QTimer::singleShot (250, this, [=] {programStart = false;});
      }
    }
    if (nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) {
      auto const row = m_config.frequencies ()->best_working_frequency (f);
      if (row >= 0) {
        ui->bandComboBox->setCurrentIndex (row);
        on_bandComboBox_activated (row);
      } else {
        requestAlternateBandFrequency (f);
      }
    }
    ui->pb2->clearFocus();
  }
  if(ui->pb70->hasFocus() && (event->button() & Qt::RightButton)) {
    if (nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) {
      auto const row = m_config.frequencies ()->best_working_frequency (1296174000);
      if (row >= 0) {
        ui->bandComboBox->setCurrentIndex (row);
        on_bandComboBox_activated (row);
      } else {
        requestAlternateBandFrequency (1296174000);
      }
    }
    ui->pb70->clearFocus();
  }
  if (ui->pbBandHopping->hasFocus() && event->button() & Qt::RightButton) {  // Band Hopping button
    if(ui->pbBandHopping->isChecked()) {
      bandHopping(true);  // Force band hopping to switch to the next selected frequency
    } else {
      m_config.test_alert_sound (m_config.alert_sound_file ("Testing_long.wav"), this);
    }
    ui->pbBandHopping->clearFocus();
  }
}

void MainWindow::on_dxCallEntry_textChanged (QString const& call)
{
  m_dxSelectedWithoutTx = false;
  if (m_qsoCompletion && call != m_qsoCompletion->call) endQsoRepeat (QsoRepeatEnd::Superseded);
  m_q65PileupCopiedLastRxCall.clear();
  clearCwQsoFields ();   // a different station: a new report and a new name
  if (SpecOp::HOUND==m_specOp && m_config.superFox() && !(m_bDoubleClicked or (m_hisCall0 != ""
       && (call.left(6).contains(m_hisCall0) or call.right(6).contains(m_hisCall0))))
       && !ui->DX_Call_Button->isChecked()) {  // allow Wait & Call
    clearDX();
    return;
  }
  set_dateTimeQSO (-1);  // reset the QSO start time when DXCall changes
  m_hisCall = call;
  bool const awaitingFox = isSuperHoundOperation () && !call.isEmpty ()
    && (ui->DX_Call_Button->isChecked () || m_superHoundFoxSelection == SuperHoundFoxSelection::AwaitingDecode);
  m_superHoundFoxSelection = awaitingFox ? SuperHoundFoxSelection::AwaitingDecode : SuperHoundFoxSelection::None;
  if (ui->jttyCallEntry->text () != call) ui->jttyCallEntry->setText (call);
  if (liveEntryMode ()) m_jttyEnterStep = Jtty::EnterStep::Idle;
  if (m_mode=="JTTY") {
    m_jttyHisCallSnr = -10;  // stale SNR belonged to the previous DX call
    ui->jttyReceivedEntry->clear ();
    updateJttySentExchange ();
  }
  if(m_QSYMessageCreatorWidget) m_QSYMessageCreatorWidget->getDxBase(QString(Radio::base_callsign(call)));
  if (!blocked) ui->dxGridEntry->clear();  // conditional because not always useful with highlightDXCall/DXGrid feature
  if (ui->DX_Call_Button->isChecked() && !(m_mode=="FT8" && SpecOp::HOUND==m_specOp)) ui->DX_Call_Button->click ();
  statusChanged();
  statusUpdate ();
  check_button_color();
}

void MainWindow::on_dxCallEntry_editingFinished()
{
  auto const& dxBase = Radio::base_callsign (m_hisCall);
  if(m_QSYMessageCreatorWidget) m_QSYMessageCreatorWidget->getDxBase(QString(dxBase));
}

void MainWindow::on_dxCallEntry_returnPressed ()
{
  on_lookupButton_clicked();
}

void MainWindow::on_dxGridEntry_textChanged (QString const& grid)
{
  if (ui->dxGridEntry->hasAcceptableInput ()) {
    if (grid != m_hisGrid) {
      m_hisGrid = grid;
      statusUpdate ();
    }
    qint64 nsec = (QDateTime::currentMSecsSinceEpoch()/1000) % 86400;
    double utch=nsec/3600.0;
    int nAz,nEl,nDmiles,nDkm,nHotAz,nHotABetter;
    azdist_(const_cast <char *> ((m_config.my_grid () + "      ").left (6).toLatin1().constData()),
            const_cast <char *> ((m_hisGrid + "      ").left (6).toLatin1().constData()),&utch,
            &nAz,&nEl,&nDmiles,&nDkm,&nHotAz,&nHotABetter,(FCL)6,(FCL)6);
    QString t;
    int nd=nDkm;
    if(m_config.miles()) nd=nDmiles;
    if(m_mode=="MSK144") {
      if(nHotABetter==0)t = t.asprintf("Az: %d   B: %d   El: %d   %d",nAz,nHotAz,nEl,nd);
      if(nHotABetter!=0)t = t.asprintf("Az: %d   A: %d   El: %d   %d",nAz,nHotAz,nEl,nd);
    } else {
      t = t.asprintf("Az: %d        %d",nAz,nd);
    }
    if(m_config.miles()) t += " mi";
    if(!m_config.miles()) t += " km";
    ui->labAz->setText (t);
  } else {
    if (m_hisGrid.size ()) {
      m_hisGrid.clear ();
      ui->labAz->clear ();
      statusUpdate ();
    }
  }
}


void MainWindow::cease_auto_Tx_after_QSO ()
{
  if (SpecOp::FOX != m_specOp
      && autoSequenceActive ())
    {
      // ensure that auto Tx is disabled even if disable Tx
      // on 73 is not checked, unless in Fox mode where it is allowed
      // to be a robot.
      auto_tx_mode (false);
    }
}


void MainWindow::acceptQSO (QDateTime const& QSO_date_off, QString const& call, QString const& grid
                            , Frequency dial_freq, QString const& mode
                            , QString const& rpt_sent, QString const& rpt_received
                            , QString const& tx_power, QString const& comments
                            , QString const& name, QDateTime const& QSO_date_on, QString const& operator_call
                            , QString const& my_call, QString const& my_grid
                            , QString const& exchange_sent, QString const& exchange_rcvd
                            , QString const& propmode, QString const& satellite
                            , QString const& satmode
                            , QString const& freqRx, QByteArray const& ADIF)
{
  auto const request = m_openLogQso;
  if (request) request->context->logState = QsoCompletion::LogState::Accepted;
  QString date = QSO_date_on.toString("yyyyMMdd");
  m_lastloggedcall=call; //ft8md
  auto const loggedBand = m_config.bands ()->find (dial_freq);
  if (!m_logBook.add (call, grid, loggedBand, mode, ADIF))
    {
      MessageBox::warning_message (this, tr ("Log file error"),
                                   tr ("Could not save this QSO to %1. Copy the ADIF record from Details "
                                       "and check the log before adding it manually.").arg (QDir::toNativeSeparators (m_logBook.path ())),
                                   QString::fromUtf8 (ADIF) + " <eor>");
    }
  refreshCallRosterPresentation ();

  m_messageClient->qso_logged (QSO_date_off, call, grid, dial_freq, mode, rpt_sent, rpt_received
                               , tx_power, comments, name, QSO_date_on, operator_call, my_call, my_grid
                               , exchange_sent, exchange_rcvd, propmode, satellite, satmode, freqRx);
  m_messageClient->logged_ADIF (ADIF);

  // Log to N1MM Logger
  if (m_config.broadcast_to_n1mm () && m_config.valid_n1mm_info ())
    {
      QUdpSocket sock;
      if (-1 == sock.writeDatagram (ADIF + " <eor>"
                                    , QHostAddress {m_config.n1mm_server_name ()}
                                    , m_config.n1mm_server_port ()))
        {
          MessageBox::warning_message (this, tr ("Error sending log to N1MM"),
                                       tr ("Write returned \"%1\"").arg (sock.errorString ()));
        }
    }

  // Log to Cloudlog API if enabled
  if (m_config.cloudlog_enabled())
  {
    m_cloudlog.logQso(ADIF);
  }

  // Log to eqsl.cc
  if (m_config.send_to_eqsl()) Eqsl->upload(m_config.eqsl_username(),m_config.eqsl_passwd(),m_config.eqsl_nickname(),call,mode,QSO_date_on,rpt_sent,m_config.bands ()->find (dial_freq),comments);

  if (request && request->context->defersClear ()
      && !(request->context->phase == QsoCompletion::Phase::TimedOut
           ? repeatContextIsCurrent (request->context) : repeatIsCurrent (request->context)))
    endQsoRepeat (QsoRepeatEnd::ActivityChanged, request->context);
  bool const ownsContact = request && ownsQsoContact (*request);
  if (ownsContact) {
    blocked=true;
    request->context->clearDxPending = m_config.clear_DXcall ();
    request->context->clearGridPending = m_config.clear_DXgrid ();
    applyPendingQsoClear (request->context);
    QTimer::singleShot (50, this, [] {blocked = false;});
    m_dateTimeQSOOn = QDateTime {};
  }
  auto const loggedActivity = request ? request->data.specOp : m_specOp;
  auto const operatingMode = request ? request->data.mode : m_mode;
  bool const sameActivity = loggedActivity == m_specOp && operatingMode == m_mode;
  if (sameActivity && loggedActivity != SpecOp::NONE
      && loggedActivity != SpecOp::FOX && loggedActivity != SpecOp::HOUND) {
    ui->sbSerialNumber->setValue(ui->sbSerialNumber->value() + 1);
  }

  if(sameActivity) {
    if (operatingMode == "Q65" && m_ActiveStationsWidget) {
      if(m_specOp==SpecOp::Q65_PILEUP) {
        auto const fname = QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("tsil.3q")).toLatin1();
        rm_q3list_(const_cast<char *>(fname.constData()),
                    const_cast<char *> (call.toLatin1().constData()), fname.size(), call.size());
        refreshPileupList();
      }
      showQ65QsoCount();
    } else if (loggedActivity == SpecOp::ARRL_DIGI && (operatingMode == "FT8" || operatingMode == "FT4")) {
      auto& cached = m_activeCall[call];
      cached.workedBands.insert (loggedBand);
      int points = cached.points;
      if (grid.contains (grid_regexp))
        {
          int az, km;
          if (azimuth_and_km (grid.left (4) + QStringLiteral ("mm"), az, km))
            points = arrlDigiPoints (km);
        }
      else if (points <= 0)
        {
          auto const * entry = m_callRosterModel->entryForCall (call);
          if (entry && entry->reception.band == loggedBand && entry->points > 0)
            points = entry->points;
        }
      m_score += points;
      ARRL_logged al;
      al.time=QDateTime::currentDateTimeUtc();
      al.band=loggedBand;
      al.points=points;
      m_arrl_log.append(al);
      updateRate();
    }
  }

  if (ownsContact) {
    m_xSent.clear ();
    m_xRcvd.clear ();
    if (m_config.set_RXtoTX ()) on_pbT2R_clicked();
  }
}

void MainWindow::updateRate()
{
  if (!m_ActiveStationsWidget) return;
  int iz=m_arrl_log.size();
  int rate=0;
  int nbc=0;
  double hrDiff;

  for(int i=iz-1; i>=0; i--) {
    hrDiff = m_arrl_log[i].time.msecsTo(QDateTime::currentDateTimeUtc())/3600000.0;
    if(hrDiff > 1.0) break;
    rate += m_arrl_log[i].points;
    if(i<iz-1 and m_arrl_log[i].band != m_arrl_log[i+1].band) nbc += 1;
  }
  m_ActiveStationsWidget->setRate(rate);
  m_ActiveStationsWidget->setScore(m_score);
  m_ActiveStationsWidget->setBandChanges(nbc);
}

void MainWindow::applyModeUiState(ModeUiState state)
{
  m_modeControls = std::move (state);
  auto visible = [this] (ModeUiControl control) {
    return m_modeControls.contains (control);
  };
  auto setLabeledControlVisible = [&visible] (ModeUiControl control, QWidget * widget, QLabel * label) {
    auto const show = visible(control);
    widget->setVisible(show);
    label->setVisible(show);
  };

  ui->txFirstCheckBox->setVisible(visible(ModeUiControl::TxFirst));
  setLabeledControlVisible(ModeUiControl::TxFrequency, ui->TxFreqSpinBox, m_txFrequencyLabel);
  setLabeledControlVisible(ModeUiControl::RxFrequency, ui->RxFreqSpinBox, m_rxFrequencyLabel);
  setLabeledControlVisible(ModeUiControl::FrequencyTolerance, ui->sbFtol, m_frequencyToleranceLabel);
  setLabeledControlVisible(ModeUiControl::Report, ui->rptSpinBox, m_reportLabel);
  setTrPeriodVisible(visible(ModeUiControl::TrPeriod));

  auto const showCqTxFrequency = visible(ModeUiControl::CqTxFrequency);
  ui->sbCQTxFreq->setVisible(showCqTxFrequency);
  ui->cbCQTx->setVisible(showCqTxFrequency);
  ui->cbCQTx->setEnabled (cqTxFrequencyAvailable ());

  ui->cbShMsgs->setVisible(visible(ModeUiControl::ShortMessages));
  ui->cbFast9->setVisible(visible(ModeUiControl::Fast9));
  ui->cbAutoSeq->setVisible(visible(ModeUiControl::AutoSequence));
  ui->cbAutoSeq->setEnabled (autoSequenceAvailable ());
  ui->cbTx6->setVisible(visible(ModeUiControl::Tx6));
  ui->pbR2T->setVisible(visible(ModeUiControl::CopyRxToTx));
  ui->pbT2R->setVisible(visible(ModeUiControl::CopyTxToRx));
  ui->cbHoldTxFreq->setVisible(visible(ModeUiControl::HoldTxFrequency));
  setLabeledControlVisible(ModeUiControl::Submode, ui->sbSubmode, m_submodeLabel);
  ui->syncSpinBox->setVisible(visible(ModeUiControl::Sync));
  ui->WSPR_controls_widget->setVisible(visible(ModeUiControl::WsprControls));
  ui->ClrAvgButton->setVisible(visible(ModeUiControl::ClearAverage));

  auto const decodeDepthEnabled = visible(ModeUiControl::DecodeDepth);
  ui->actionQuickDecode->setEnabled(decodeDepthEnabled);
  ui->actionMediumDecode->setEnabled(decodeDepthEnabled);
  ui->actionDeepestDecode->setEnabled(decodeDepthEnabled);
  ui->actionInclude_averaging->setVisible(visible(ModeUiControl::IncludeAveraging));
  ui->actionInclude_correlation->setVisible(visible(ModeUiControl::IncludeCorrelation));
  ui->cbSWL->setVisible(visible(ModeUiControl::Swl));

  auto const showFt8Ap = visible(ModeUiControl::ApFt8);
  ui->actionEnable_AP_FT8->setVisible(showFt8Ap);
  ui->actionHide_AP_info->setVisible(showFt8Ap);
  ui->actionEnable_AP_JT65->setVisible(visible(ModeUiControl::ApJt65));
  ui->actionEnable_AP_DXcall->setVisible(visible(ModeUiControl::ApDxCall));
  setRespondEnabled (autoSequenceAvailable ());
  ui->measure_check_box->setVisible(visible(ModeUiControl::Measure));
  ui->freqcal_range_check_box->setVisible(visible(ModeUiControl::FreqCalRange));
  ui->labDXped->setVisible(visible(ModeUiControl::DxpedLabel));
  ui->cbRxAll->setVisible(visible(ModeUiControl::RxAll));
  ui->cbCQonly->setVisible(visible(ModeUiControl::CqOnly));
  ui->sbTR_FST4W->setVisible(visible(ModeUiControl::Fst4wTrPeriod));

  auto const showLowFrequency = visible(ModeUiControl::LowFrequency);
  auto const showHighFrequency = visible(ModeUiControl::HighFrequency);
  ui->opt_controls_stack->setCurrentIndex(showLowFrequency ? 1 : 0);
  ui->sbF_Low->setVisible(showLowFrequency);
  ui->sbF_High->setVisible(showHighFrequency);
  ui->actionAuto_Clear_Avg->setVisible(visible(ModeUiControl::AutoClearAverage));
  setLabeledControlVisible(ModeUiControl::MaxDrift, ui->sbMaxDrift, m_maxDriftLabel);
  updateFrequencyToleranceRowAlignment ();
  if (visible(ModeUiControl::FoxQueueTab)) ui->tabWidget->setCurrentIndex(fox_queue_tab_index);

  ui->pbBestSP->setVisible(m_mode=="FT4");
  bool b=false;
  if(m_mode=="FT4" or m_mode=="FT8" || "Q65" == m_mode) {
  b=SpecOp::EU_VHF==m_specOp or
    ( SpecOp::RTTY==m_specOp and
      (m_config.RTTY_Exchange()=="DX" or m_config.RTTY_Exchange()=="#") );
  }
  if(m_mode=="MSK144") b=SpecOp::EU_VHF==m_specOp;
  ui->sbEchoAvg->setVisible(m_mode=="Echo");
  ui->sbSerialNumber->setMaximum(SpecOp::EU_VHF==m_specOp ? eu_vhf_type5_serial_max : default_serial_number_max);
  ui->sbSerialNumber->setVisible(b);
  ui->opt_controls_stack->setVisible (b || showLowFrequency || showHighFrequency);
  m_lastCallsign.clear ();     // ensures Tx5 is updated for new modes
  b=m_mode.startsWith("FST4");
  ui->sbNB->setVisible(b);
  updateCentralMinimumWidth ();
  genStdMsgs (m_rpt, true);
  configActiveStations();
  ui->lh_decodes_widget->updateAccessibility ();
  ui->rh_decodes_widget->updateAccessibility ();
}

QString MainWindow::specOpLabel() const
{
  if (m_mode == "MSK144" && m_specOp != SpecOp::EU_VHF
      && !(m_specOp == SpecOp::NA_VHF && !m_config.NCCC_Sprint ())) return {};
  return SpecOpLabel::label (m_specOp, m_config.NCCC_Sprint (), m_config.superFox ());
}

void MainWindow::initializeFFT(int nsps)
{
  m_nsps = nsps;
  m_FFTSize = m_nsps / 2;
  if (rxFromRadio ()) Q_EMIT m_config.transceiver_blocksize(m_FFTSize);
  else Q_EMIT FFTSize(m_FFTSize);
}

void MainWindow::initializeFFT(int nsps, int fftSize)
{
  m_nsps = nsps;
  m_FFTSize = fftSize;
  if (rxFromRadio ()) Q_EMIT m_config.transceiver_blocksize(m_FFTSize);
  else Q_EMIT FFTSize(m_FFTSize);
}

void MainWindow::setTxButtonsEnabled(bool enabled)
{
  ui->txrb2->setEnabled(enabled);
  ui->txrb4->setEnabled(enabled);
  ui->txrb5->setEnabled(enabled);
  ui->txrb6->setEnabled(enabled);
  ui->txb2->setEnabled(enabled);
  ui->txb4->setEnabled(enabled);
  ui->txb5->setEnabled(enabled);
  ui->txb6->setEnabled(enabled);
}

void MainWindow::setDXInfo(QString const& call, QString const& grid)
{
  ui->dxCallEntry->setText(call);
  ui->dxGridEntry->setText(grid);
}

void MainWindow::updateMainWindowAccessibility()
{
  auto const tooltipDescription = [] (QWidget *widget)
    {
      if (widget && widget->accessibleDescription ().isEmpty ()) widget->setAccessibleDescription (widget->toolTip ());
    };

  ui->dxCallEntry->setAccessibleName (tr ("DX call"));
  ui->dxCallEntry->setAccessibleDescription (tr ("Callsign of station to be worked."));
  ui->dxGridEntry->setAccessibleName (tr ("DX grid"));
  ui->dxGridEntry->setAccessibleDescription (tr ("Locator of station to be worked."));
  ui->DX_Call_Button->setAccessibleName (tr ("Wait and Call"));
  ui->DX_Call_Button->setAccessibleDescription (ui->DX_Call_Button->toolTip ());
  ui->lookupButton->setAccessibleName (tr ("Lookup DX call"));
  ui->addButton->setAccessibleName (tr ("Add DX call"));
  ui->ignoreButton->setAccessibleName (tr ("Hide DX call"));

  ui->respondComboBox->setAccessibleName (tr ("CQ response mode"));
  ui->respondComboBox->setAccessibleDescription (tr ("Selects a station automatically from replies to your pending CQ after Enable Tx is armed in the current receive period, or from CQ messages for Wait & Pounce."));
  ui->TxFreqSpinBox->setAccessibleName (tr ("Transmit audio frequency"));
  ui->RxFreqSpinBox->setAccessibleName (tr ("Receive audio frequency"));
  ui->sbFtol->setAccessibleName (tr ("Frequency tolerance"));
  ui->rptSpinBox->setAccessibleName (tr ("Signal report"));
  ui->sbTR->setAccessibleName (tr ("Transmit and receive period"));
  ui->sbSubmode->setAccessibleName (tr ("Submode"));
  ui->sbMaxDrift->setAccessibleName (tr ("Maximum drift"));
  ui->bandComboBox->setAccessibleName (tr ("Operating band"));
  if (ui->bandComboBox->lineEdit ()) ui->bandComboBox->lineEdit ()->setAccessibleName (tr ("Operating band text"));
  ui->outAttenuation->setAccessibleName (tr ("Transmit power attenuation"));
  ui->outAttenuation->setAccessibleDescription (tr ("Adjust transmit drive attenuation."));
  MainWindowHelp::setViewHelp (ui->cbMenus, ui->actionSWL_Mode);
  ui->readFreq->setAccessibleName (tr ("Rig control status"));
  ui->labDialFreq->setAccessibleName (tr ("USB dial frequency"));

  auto const message_selector_name = tr ("Message panel selector");
  auto const message_selector_description = tr ("Switches between standard messages, Fox queue, and band hopping pages. Press 1, 2, or 3 while focused to select a page.");
  ui->tabWidget->setAccessibleName (message_selector_name);
  ui->tabWidget->setAccessibleDescription (message_selector_description);
  if (ui->tabWidget->tabBar ())
    {
      auto *tab_bar = ui->tabWidget->tabBar ();
      tab_bar->setAccessibleName (message_selector_name);
      tab_bar->setAccessibleDescription (message_selector_description);
      tab_bar->setFocusPolicy (Qt::StrongFocus);
    }
  ui->tabWidget->setTabToolTip (0, tr ("Standard messages"));
  ui->tabWidget->setTabToolTip (1, tr ("Fox queue"));
  ui->tabWidget->setTabToolTip (2, tr ("Band hopping"));
  ui->tabWidget->widget (0)->setAccessibleName (tr ("Standard messages page"));
  ui->tabWidget->widget (1)->setAccessibleName (tr ("Fox queue page"));
  ui->tabWidget->widget (2)->setAccessibleName (tr ("Band hopping page"));
  ui->houndQueueTextBrowser->setAccessibleName (tr ("Hound queue"));
  ui->houndQueueTextBrowser->setAccessibleDescription (tr ("Queued Hound callers available for Fox transmissions."));
  ui->foxTxListTextBrowser->setAccessibleName (tr ("Fox transmissions in progress"));
  ui->foxTxListTextBrowser->setAccessibleDescription (tr ("Hound callers currently in progress for Fox transmissions."));
  ui->comboBoxHoundSort->setAccessibleName (tr ("Hound queue sort order"));
  ui->sbNlist->setAccessibleName (tr ("Hound queue list size"));
  ui->sbNslots->setAccessibleName (tr ("Fox transmission slots"));
  ui->comboBoxCQ->setAccessibleName (tr ("Fox CQ message"));
  ui->pbFoxReset->setAccessibleName (tr ("Reset Fox queues"));
  ui->pbFreeText->setAccessibleName (tr ("Fox free text"));
  ui->cbSendMsg->setAccessibleName (tr ("Send Fox free text"));
  ui->pbBandHopping->setAccessibleName (tr ("Band hopping"));
  ui->cbQRG1->setAccessibleName (tr ("Enable FT8 QRG 1"));
  ui->cbQRG2->setAccessibleName (tr ("Enable FT8 QRG 2"));
  ui->cbQRG3->setAccessibleName (tr ("Enable FT8 QRG 3"));
  ui->cbQRG4->setAccessibleName (tr ("Enable FT8 QRG 4"));
  ui->cbQRG5->setAccessibleName (tr ("Enable FT8 QRG 5"));
  ui->cbQRG6->setAccessibleName (tr ("Enable FT8 QRG 6"));
  ui->cbQRG7->setAccessibleName (tr ("Enable FT8 QRG 7"));
  ui->cbQRG8->setAccessibleName (tr ("Enable FT8 QRG 8"));
  ui->sbQRG1->setAccessibleName (tr ("FT8 QRG 1 frequency"));
  ui->sbQRG2->setAccessibleName (tr ("FT8 QRG 2 frequency"));
  ui->sbQRG3->setAccessibleName (tr ("FT8 QRG 3 frequency"));
  ui->sbQRG4->setAccessibleName (tr ("FT8 QRG 4 frequency"));
  ui->sbQRG5->setAccessibleName (tr ("FT8 QRG 5 frequency"));
  ui->sbQRG6->setAccessibleName (tr ("FT8 QRG 6 frequency"));
  ui->sbQRG7->setAccessibleName (tr ("FT8 QRG 7 frequency"));
  ui->sbQRG8->setAccessibleName (tr ("FT8 QRG 8 frequency"));

  ui->tx1->setAccessibleName (tr ("Tx1 message"));
  ui->tx2->setAccessibleName (tr ("Tx2 message"));
  ui->tx3->setAccessibleName (tr ("Tx3 message"));
  ui->tx4->setAccessibleName (tr ("Tx4 message"));
  ui->tx5->setAccessibleName (tr ("Tx5 message macro"));
  ui->tx6->setAccessibleName (tr ("Tx6 message"));
  if (ui->tx5->lineEdit ()) ui->tx5->lineEdit ()->setAccessibleName (tr ("Tx5 message macro text"));

  ui->txrb1->setAccessibleName (tr ("Select Tx1 for next transmission"));
  ui->txrb2->setAccessibleName (tr ("Select Tx2 for next transmission"));
  ui->txrb3->setAccessibleName (tr ("Select Tx3 for next transmission"));
  ui->txrb4->setAccessibleName (tr ("Select Tx4 for next transmission"));
  ui->txrb5->setAccessibleName (tr ("Select Tx5 for next transmission"));
  ui->txrb6->setAccessibleName (tr ("Select Tx6 for next transmission"));
  ui->txb1->setAccessibleName (tr ("Transmit Tx1 now"));
  ui->txb2->setAccessibleName (tr ("Transmit Tx2 now"));
  ui->txb3->setAccessibleName (tr ("Transmit Tx3 now"));
  ui->txb4->setAccessibleName (tr ("Transmit Tx4 now"));
  ui->txb5->setAccessibleName (tr ("Transmit Tx5 now"));
  ui->txb6->setAccessibleName (tr ("Transmit Tx6 now"));

  std::array<QWidget *, 26> const tooltip_widgets {{
    ui->tx1, ui->tx2, ui->tx3, ui->tx4, ui->tx5, ui->tx6,
    ui->txrb1, ui->txrb2, ui->txrb3, ui->txrb4, ui->txrb5, ui->txrb6,
    ui->txb1, ui->txb2, ui->txb3, ui->txb4, ui->txb5, ui->txb6,
    ui->comboBoxHoundSort, ui->sbNlist, ui->sbNslots, ui->comboBoxCQ,
    ui->pbFoxReset, ui->pbFreeText, ui->cbSendMsg, ui->pbBandHopping
  }};
  for (auto *widget : tooltip_widgets)
    {
      tooltipDescription (widget);
    }

}

void MainWindow::registerMainWindowFocusControls()
{
  ui->tabWidget->setFocusProxy (ui->tabWidget->tabBar ());
  QList<QWidget *> const tab_controls {
    bandActivityDisplay (), rxFrequencyDisplay (), ui->cbCQonly, ui->cbBypass,
    ui->logQSOButton, ui->stopButton, ui->monitorButton, ui->EraseButton,
    ui->ClrAvgButton, ui->DecodeButton, ui->autoButton, ui->stopTxButton,
    ui->tuneButton, ui->cbMenus, ui->sbNB, ui->bandComboBox,
    ui->pb160, ui->pb80, ui->pb60, ui->pb40, ui->pb30, ui->pb20,
    ui->pb17, ui->pb15, ui->pb12, ui->pb10, ui->pb8, ui->pb6,
    ui->pb4, ui->pb2, ui->pb70, ui->pb50, ui->pb144, ui->pb220,
    ui->pb432, ui->pb902, ui->pb23, ui->pb13, ui->pb9, ui->pb5G,
    ui->pb10G, ui->pb24G, ui->labDialFreq, ui->readFreq,
    ui->houndButton, ui->ft8Button, ui->ft4Button, ui->msk144Button,
    ui->q65Button, ui->jt65Button, ui->dxCallEntry, ui->dxGridEntry,
    ui->DX_Call_Button, ui->lookupButton, ui->addButton, ui->ignoreButton,
    ui->txFirstCheckBox, ui->cbHoldTxFreq, ui->TxFreqSpinBox, ui->sbSubmode,
    ui->pbR2T, ui->sbFtol, ui->pbT2R, ui->sbMaxDrift,
    ui->RxFreqSpinBox, ui->rptSpinBox, ui->sbSerialNumber,
    ui->sbF_Low, ui->sbF_High, ui->sbTR, ui->syncSpinBox,
    ui->sbCQTxFreq, ui->cbCQTx, ui->cbRxAll,
    ui->cbShMsgs, ui->cbFast9, ui->cbAutoSeq, ui->respondComboBox,
    ui->cbTx6, ui->cbSWL, ui->pbBestSP, ui->measure_check_box,
    ui->freqcal_range_check_box,
    ui->tabWidget->tabBar (),
    ui->genStdMsgsPushButton,
    ui->txb1, ui->txb2, ui->txb3, ui->txb4, ui->txb5, ui->txb6,
    ui->tx1, ui->tx2, ui->tx3, ui->tx4, ui->tx5, ui->tx6,
    ui->houndQueueTextBrowser, ui->foxTxListTextBrowser, ui->comboBoxHoundSort,
    ui->sbNlist, ui->sbNslots, ui->comboBoxCQ, ui->cbWorkDupes, ui->cbMoreCQs,
    ui->pbFoxReset, ui->pbFreeText, ui->cbSendMsg,
    ui->cb160m, ui->cb80m, ui->cb40m, ui->cb30m, ui->cb20m, ui->cb17m,
    ui->cb15m, ui->cb12m, ui->cb10m, ui->cb6m, ui->cb4m, ui->cb2m, ui->cb70cm,
    ui->cb80mFT4, ui->cb40mFT4, ui->cb30mFT4, ui->cb20mFT4, ui->cb17mFT4,
    ui->cb15mFT4, ui->cb12mFT4, ui->cb10mFT4, ui->cb2mMSK,
    ui->cbQRG1, ui->sbQRG1, ui->cbQRG2, ui->sbQRG2, ui->cbQRG3, ui->sbQRG3,
    ui->cbQRG4, ui->sbQRG4, ui->cbQRG5, ui->sbQRG5, ui->cbQRG6, ui->sbQRG6,
    ui->cbQRG7, ui->sbQRG7, ui->cbQRG8, ui->sbQRG8, ui->pbBandHopping,
    ui->WSPRfreqSpinBox, ui->sbFST4W_RxFreq, ui->sbFST4W_FTol,
    ui->RoundRobin, ui->sbTxPercent, ui->sbTR_FST4W,
    ui->band_hopping_group_box, ui->band_hopping_schedule_push_button,
    ui->cbUploadWSPR_Spots, ui->WSPR_prefer_type_1_check_box, ui->cbNoOwnCall,
    ui->pbTxNext, ui->TxPowerComboBox, ui->outAttenuation
  };

  for (auto *widget : tab_controls)
    {
      if (!widget) continue;
      if (widget->focusPolicy () != Qt::WheelFocus)
        {
          widget->setFocusPolicy (Qt::StrongFocus);
        }
    }

  for (auto *widget : focusIndicatorWidgets ())
    {
      widget->installEventFilter (this);
    }

  // A disabled widget never gets its mouse-press event propagated to any
  // ancestor's mousePressEvent() -- Qt swallows it at the widget itself, so
  // this can only be caught by a filter installed directly on the checkbox.
  ui->txFirstCheckBox->installEventFilter (this);

  for (auto *button : txNextButtons ())
    {
      connect (button, &QRadioButton::toggled, this, [this] (bool checked) {
        if (checked) updateTxNextFocusPolicies ();
      });
    }
  updateTxNextFocusPolicies ();
}

bool MainWindow::switchMainWindowTab(QKeyEvent const *key_event)
{
  auto *focus_widget = QApplication::focusWidget ();
  if (focus_widget != ui->tabWidget && focus_widget != ui->tabWidget->tabBar ())
    {
      return false;
    }

  auto const modifiers = key_event->modifiers ()
    & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
  if (modifiers != Qt::NoModifier) return false;

  int next_index = ui->tabWidget->currentIndex ();
  switch (key_event->key ())
    {
    case Qt::Key_1: next_index = 0; break;
    case Qt::Key_2: next_index = 1; break;
    case Qt::Key_3: next_index = 2; break;
    case Qt::Key_Left:
    case Qt::Key_Up:
      next_index = (next_index + ui->tabWidget->count () - 1) % ui->tabWidget->count ();
      break;
    case Qt::Key_Right:
    case Qt::Key_Down:
      next_index = (next_index + 1) % ui->tabWidget->count ();
      break;
    default:
      return false;
    }

  ui->tabWidget->setCurrentIndex (next_index);
  auto *tab_bar = ui->tabWidget->tabBar ();
  QTimer::singleShot (0, tab_bar, [tab_bar] {
    tab_bar->setFocus (Qt::OtherFocusReason);
  });
  return true;
}

std::array<QRadioButton *, 6> MainWindow::txNextButtons() const
{
  return {{qobject_cast<QRadioButton *> (m_tx_message_button_group->button (1)),
           qobject_cast<QRadioButton *> (m_tx_message_button_group->button (2)),
           qobject_cast<QRadioButton *> (m_tx_message_button_group->button (3)),
           qobject_cast<QRadioButton *> (m_tx_message_button_group->button (4)),
           qobject_cast<QRadioButton *> (m_tx_message_button_group->button (5)),
           qobject_cast<QRadioButton *> (m_tx_message_button_group->button (6))}};
}

std::array<QWidget *, 13> MainWindow::focusIndicatorWidgets() const
{
  auto const buttons = txNextButtons ();
  return {{ui->tabWidget->tabBar (),
           buttons[0], buttons[1], buttons[2], buttons[3], buttons[4], buttons[5],
           ui->txb1, ui->txb2, ui->txb3, ui->txb4, ui->txb5, ui->txb6}};
}

void MainWindow::showMainWindowFocusIndicator(QWidget *widget)
{
  if (widget == ui->tabWidget->tabBar ())
    {
      m_message_selector_focus_frame->setGeometry (widget->rect ());
      m_message_selector_focus_frame->raise ();
      m_message_selector_focus_frame->show ();
      return;
    }

  m_main_window_focus_frame->setWidget (widget);
  m_main_window_focus_frame->raise ();
  m_main_window_focus_frame->show ();
}

void MainWindow::hideMainWindowFocusIndicators()
{
  m_message_selector_focus_frame->hide ();
  m_main_window_focus_frame->hide ();
  m_main_window_focus_frame->setWidget (nullptr);
}

void MainWindow::updateTxNextFocusPolicies()
{
  auto const buttons = txNextButtons ();
  QRadioButton *tab_button = nullptr;
  for (auto *button : buttons)
    {
      if (button->isChecked () && button->isEnabled () && !button->isHidden ())
        {
          tab_button = button;
          break;
        }
    }
  if (!tab_button)
    {
      for (auto *button : buttons)
        {
          if (button->isEnabled () && !button->isHidden ())
            {
              tab_button = button;
              break;
            }
        }
    }

  for (auto *button : buttons)
    {
      button->setFocusPolicy (button == tab_button ? Qt::StrongFocus : Qt::ClickFocus);
    }
}

void MainWindow::updateTxFirstEnabledState()
{
  ui->txFirstCheckBox->setEnabled (m_tx_first_user_enabled && m_tx_first_mode_enabled);
}

void MainWindow::setTxFirstModeEnabled(bool enabled)
{
  m_tx_first_mode_enabled = enabled;
  updateTxFirstEnabledState ();
}

bool MainWindow::switchTxNextMessage(QKeyEvent const *key_event)
{
  auto const buttons = txNextButtons ();
  auto *focus_button = qobject_cast<QRadioButton *> (QApplication::focusWidget ());
  auto const current = std::find (buttons.cbegin (), buttons.cend (), focus_button);
  if (current == buttons.cend ()) return false;
  auto const current_index = static_cast<int> (std::distance (buttons.cbegin (), current));

  auto const modifiers = key_event->modifiers ()
    & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
  if (modifiers != Qt::NoModifier) return false;

  int direction = 0;
  switch (key_event->key ())
    {
    case Qt::Key_Left:
    case Qt::Key_Up: direction = -1; break;
    case Qt::Key_Right:
    case Qt::Key_Down: direction = 1; break;
    default: return false;
    }

  auto const button_count = static_cast<int> (buttons.size ());
  for (int offset = 1; offset < button_count; ++offset)
    {
      auto const next_index = (current_index + direction * offset + button_count) % button_count;
      auto *button = buttons[next_index];
      if (button->isEnabledTo (this) && button->isVisibleTo (this))
        {
          button->click ();
          button->setFocus (direction < 0 ? Qt::BacktabFocusReason : Qt::TabFocusReason);
          return true;
        }
    }
  return false;
}

DisplayText * MainWindow::bandActivityDisplay () const
{
  return ui->lh_decodes_widget->display ();
}

DisplayText * MainWindow::rxFrequencyDisplay () const
{
  return ui->rh_decodes_widget->display ();
}

void MainWindow::setDecodeTitles(QString const& lh, QString const& rh)
{
  ui->lh_decodes_widget->setTitle (lh);
  ui->rh_decodes_widget->setTitle (rh);
}

void MainWindow::setDecodeHeadings(QString const& lh, QString const& rh)
{
  ui->lh_decodes_widget->setHeadings (lh);
  ui->rh_decodes_widget->setHeadings (rh);
}

void MainWindow::switch_mode (Mode mode)
{
  clear_generated_message_error ();
  if (m_mode != "Q65" || mode != Modes::Q65) {
    m_q65PileupCopiedLastRxCall.clear();
    m_q65PileupCopiedCallers.clear();
  }
  updateJttyReceivePolicy(m_mode == "JTTY");
  noteJttyWithoutIqReceive ();
  if (m_mode != "Q65" && m_specOp==SpecOp::Q65_PILEUP) {
      m_config.setSpecial_None();
      m_specOp=m_config.special_op_id();
      ui->tx1->setEnabled(elide_tx1_not_allowed () || m_tx1_enabled_preference);
      ui->txb1->setEnabled(true);
   }
  m_fastGraph->setMode(m_mode);
  m_config.frequencies ()->filter (m_config.region (), mode, true); // filter on current time
  ui->rptSpinBox->setSingleStep(1);
  ui->rptSpinBox->setMinimum(-50);
  ui->rptSpinBox->setMaximum(49);
  ui->sbFtol->values ({1, 2, 5, 10, 20, 50, 100, 150, 200, 250, 300, 350, 400, 450, 500, 600, 700, 800, 900, 1000});
  ui->sbFST4W_FTol->values({1, 2, 5, 10, 20, 50, 100});
  if(m_mode=="MSK144") {
    ui->RxFreqSpinBox->setMinimum(1400);
    ui->RxFreqSpinBox->setMaximum(1600);
    ui->RxFreqSpinBox->setSingleStep(25);
  } else {
    ui->RxFreqSpinBox->setMinimum(200);     // UR 200->100
    ui->RxFreqSpinBox->setMaximum(5000);
    ui->RxFreqSpinBox->setSingleStep(1);
  }
  bool b=m_mode=="FreqCal";
  ui->tabWidget->setVisible(!b);
  if(b) {
    ui->DX_controls_widget->setVisible(false);
    m_centralLayout->setRightDecodeVisible (false);
  }
  QTimer::singleShot (500, this, [=] {
    if (!(m_mode=="Echo" or ((m_mode=="Q65" or m_mode=="JT65") && m_config.decode_at_52s()))
        && ui->actionAstronomical_data->isChecked () && m_config.auto_astro()) ui->actionAstronomical_data->setChecked (false);
  });
  updateDecodeControls ();
}

void MainWindow::WSPR_config(bool b)
{
  // Hound mode skips switch_mode() to preserve the operating frequency.
  bool const liveEntry = liveEntryMode ();
  bool const jtty = m_mode == "JTTY";
  bool const cw = m_mode == "CW";
  progressBar.setVisible(!liveEntry);
  m_centralLayout->setDecodeOptionsVisible (liveEntry);
  ui->cbJttyMyCallPrefix->setVisible (jtty);
  // Serial Number and WPM share a cell; each mode shows its own.
  ui->label_6->setVisible (jtty);
  ui->sbSerialNumber_2->setVisible (jtty);
  ui->labelCwWpm->setVisible (cw);
  ui->sbCwWpm->setVisible (cw);
  ui->cbCwRxVfoCw->setVisible (cw);
  updateCwRxVfoCwEnabled ();
  // CW has no Call next and no serial number; it uses those cells for the
  // report and the other operator's name.
  ui->label_3->setVisible (!cw);
  ui->jttyNextCallEntry->setVisible (!cw);
  ui->pbCwClear->setVisible (cw);
  ui->labelCwReport->setVisible (cw);
  ui->cwReportEntry->setVisible (cw);
  ui->labelCwName->setVisible (cw);
  ui->cwNameEntry->setVisible (cw);
  updateJttyQsoFieldsVisibility();
  if (jtty) updateJttySentExchange();
  auto const decoded_font = jttyDisplayFont ();
  if (ui->Tx_Message->styleSheet () != widget_font_stylesheet (ui->Tx_Message, decoded_font)) setDecodedTextFont (decoded_font);
  ui->autoButton->setEnabled(!liveEntry);
  ui->autoButton->setVisible(!liveEntry);
  m_centralLayout->setRightDecodeVisible (!b);
  ui->controls_stack_widget->setCurrentIndex (b && m_mode != "Echo" ? 2 : 0);
  if(m_mode=="Echo") ui->controls_stack_widget->setCurrentIndex(3);
  if (liveEntry) ui->controls_stack_widget->setCurrentIndex(1);
  ui->QSO_controls_widget->setVisible (!b);
  ui->DX_controls_widget->setVisible (!b or (m_mode=="Echo"));
  ui->logQSOButton->setVisible(!b);
  updateDecodeControls ();
  updateCentralMinimumWidth ();
  bool bFST4W=(m_mode=="FST4W");
  ui->sbTxPercent->setEnabled(!bFST4W
                              or configuredRoundRobinPolicy ().kind == BeaconTx::RoundRobinPolicy::Kind::Random);
  ui->band_hopping_group_box->setVisible(true);
  ui->RoundRobin->setVisible(bFST4W);
  ui->sbFST4W_RxFreq->setVisible(bFST4W);
  ui->sbFST4W_FTol->setVisible(bFST4W);
  ui->RoundRobin->lineEdit()->setAlignment(Qt::AlignCenter);
  if(b and m_mode!="Echo" and m_mode!="FST4W") {
    QString t="UTC    dB   DT     Freq     Drift  Call          Grid    dBm    ";
    if(m_config.miles()) t += " mi";
    if(!m_config.miles()) t += " km";
    ui->lh_decodes_widget->setHeadings (t);
    if (m_config.is_transceiver_online ()) {
      m_config.transceiver_tx_frequency (
        0, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection); // turn off split
    }
    m_bSimplex = true;
  } else
    {
      m_bSimplex = false;
    }
  enable_DXCC_entity (m_config.DXCC ());  // sets text window proportions and (re)inits the logbook
}

void MainWindow::setFastModeControls(bool fast)
{
  ui->TxFreqSpinBox->setEnabled(!fast);
  setTrPeriodVisible(fast);
}

void MainWindow::setTrPeriodVisible(bool visible)
{
  if (visible) m_modeControls.insert (ModeUiControl::TrPeriod);
  else m_modeControls.remove (ModeUiControl::TrPeriod);
  ui->sbTR->setVisible(visible);
  m_trPeriodLabel->setVisible(visible);
}

void MainWindow::on_TxFreqSpinBox_valueChanged(int n)
{
  ui->TxFreqSpinBox_2->setValue(n);
  if (m_config.superFox() && m_specOp==SpecOp::FOX && n!=750) {
    ui->TxFreqSpinBox->setValue(750);
    m_wideGraph->setTxFreq(750);
    return;
  }
  m_config.transceiver_tune (false);  // reset rig tuning
  m_wideGraph->setTxFreq(n);
//  if (ui->cbHoldTxFreq->isChecked ()) ui->RxFreqSpinBox->setValue(n);
  if(m_mode!="MSK144") {
    setXIT (n);
  }

  if(m_mode=="Q65") {
    if(((m_nSubMode==5 && m_TRperiod==120.0) || (m_nSubMode==4 && m_TRperiod==60.0) || (m_nSubMode==3 && m_TRperiod==30.0) ||
       (m_nSubMode==2 && m_TRperiod==15.0)) && abs(ui->TxFreqSpinBox->value() - 700) > 15) {
      Theme::setState (ui->TxFreqSpinBox, State::Error);
    } else {
      Theme::setState (ui->TxFreqSpinBox, State::Normal);
    }
  }
  if (m_mode != "MSK144" && m_mode != "FST4W" && m_mode != "WSPR" && m_mode != "Echo" && m_mode != "FreqCal"
      && m_specOp!=SpecOp::FOX) {
      QTimer::singleShot (200, this, [=] {m_settings->setValue("TxFreq_old",ui->TxFreqSpinBox->value());});
  }
  if(m_specOp==SpecOp::FOX && !m_config.superFox()) QTimer::singleShot (50, this, [=] {m_TxFreqFox=n;});

  statusUpdate ();
}

void MainWindow::on_RxFreqSpinBox_valueChanged(int n)
{
  ui->RxFreqSpinBox_2->setValue(n);
  if (m_config.superFox() && m_specOp==SpecOp::HOUND) {
    if (ui->RxFreqSpinBox->value() < 200) {
      ui->RxFreqSpinBox->setValue(200);
      return;
    }
    if (ui->RxFreqSpinBox->value() > 1400) {
      ui->RxFreqSpinBox->setValue(1400);
      return;
    }
  }
  if (m_mode != "FST4W") m_wideGraph->setRxFreq(n);
  if (m_mode == "FreqCal" && !m_modeSetupActive) {
    if (m_frequency_list_fcal_iter != m_config.frequencies ()->end ())
      {
        auto const dial = OperatingBand::calibrationDial (m_frequency_list_fcal_iter->frequency_, n);
        bool const out_of_range = !dial || m_config.rig_cannot_tune (*dial);
        if (dial && out_of_range)
          statusBar ()->showMessage (
            tr ("Rx %1 Hz would put the dial at %2 MHz, outside the radio's range; Rx was not changed (check Ignore range to allow it).")
            .arg (n).arg (*dial / 1.e6, 0, 'f', 6), 10000);
        if (out_of_range
            || !requestNominalFrequencyChange (*dial, FrequencyRequestOrigin::User))
          {
            auto const reference = m_frequency_list_fcal_iter->frequency_;
            auto const dial_now = m_operatingFrequency.rx ();
            if (dial_now && reference > dial_now)
              {
                auto const accepted_rx_frequency = static_cast<int> (reference - dial_now);
                QSignalBlocker const rx_blocker {ui->RxFreqSpinBox};
                QSignalBlocker const rx_copy_blocker {ui->RxFreqSpinBox_2};
                ui->RxFreqSpinBox->setValue (accepted_rx_frequency);
                ui->RxFreqSpinBox_2->setValue (accepted_rx_frequency);
                m_wideGraph->setRxFreq (accepted_rx_frequency);
              }
          }
      }
  }
  if (m_mode != "MSK144" && m_mode != "FST4W" && m_mode != "WSPR" && m_mode != "Echo" && m_mode != "FreqCal"
      && !(SpecOp::HOUND == m_specOp && m_config.superFox())) {
      QTimer::singleShot (200, this, [=] {m_settings->setValue("RxFreq_old",ui->RxFreqSpinBox->value());});
  }
  statusUpdate ();
}

void MainWindow::on_sbF_Low_valueChanged(int n)
{
  m_wideGraph->setFST4_FreqRange(n,ui->sbF_High->value());
  chk_FST4_freq_range();
}

void MainWindow::on_sbF_High_valueChanged(int n)
{
  m_wideGraph->setFST4_FreqRange(ui->sbF_Low->value(),n);
  chk_FST4_freq_range();
}

void MainWindow::chk_FST4_freq_range()
{
  if(!m_bOK_to_chk) return;
  if(ui->sbF_Low->value() < m_wideGraph->nStartFreq()) ui->sbF_Low->setValue(m_wideGraph->nStartFreq());
  if(ui->sbF_High->value() > m_wideGraph->Fmax()) {
    int n=m_wideGraph->Fmax()/100;
    ui->sbF_High->setValue(100*n);
  }
  int maxDiff=2000;
  if(m_TRperiod==120) maxDiff=1000;
  if(m_TRperiod==300) maxDiff=400;
  if(m_TRperiod>=900) maxDiff=200;
  int diff=ui->sbF_High->value() - ui->sbF_Low->value();

  if(diff<100 or diff>maxDiff) {
    Theme::setState (ui->sbF_Low, State::Error);
    Theme::setState (ui->sbF_High, State::Error);
  } else {
    Theme::setState (ui->sbF_Low, State::Normal);
    Theme::setState (ui->sbF_High, State::Normal);
  }
}

//ft8md
void MainWindow::on_actionDecFT8cycles1_triggered() { m_nFT8Cycles=1; ui->actionDecFT8cycles1->setChecked(true); }
void MainWindow::on_actionDecFT8cycles2_triggered() { m_nFT8Cycles=2; ui->actionDecFT8cycles2->setChecked(true); }
void MainWindow::on_actionDecFT8cycles3_triggered() { m_nFT8Cycles=3; ui->actionDecFT8cycles3->setChecked(true); }

void MainWindow::on_actionRXfLow_triggered() { m_nFT8RXfSens=1; ui->actionRXfLow->setChecked(true); }
void MainWindow::on_actionRXfMedium_triggered() { m_nFT8RXfSens=2; ui->actionRXfMedium->setChecked(true); }
void MainWindow::on_actionRXfHigh_triggered() { m_nFT8RXfSens=3; ui->actionRXfHigh->setChecked(true); }

void MainWindow::on_actionMTAuto_triggered() { m_ft8threads=0; }
void MainWindow::on_actionMT1_triggered() { m_ft8threads=1; }
void MainWindow::on_actionMT2_triggered() { m_ft8threads=2; }
void MainWindow::on_actionMT3_triggered() { m_ft8threads=3; }
void MainWindow::on_actionMT4_triggered() { m_ft8threads=4; }
void MainWindow::on_actionMT5_triggered() { m_ft8threads=5; }
void MainWindow::on_actionMT6_triggered() { m_ft8threads=6; }
void MainWindow::on_actionMT7_triggered() { m_ft8threads=7; }
void MainWindow::on_actionMT8_triggered() { m_ft8threads=8; }
void MainWindow::on_actionMT9_triggered() { m_ft8threads=9; }
void MainWindow::on_actionMT10_triggered() { m_ft8threads=10; }
void MainWindow::on_actionMT11_triggered() { m_ft8threads=11; }
void MainWindow::on_actionMT12_triggered() { m_ft8threads=12; }

void MainWindow::on_actionFT8SensMin_toggled(bool checked) { if(checked) m_ft8Sensitivity=1; }
void MainWindow::on_actionlowFT8thresholds_toggled(bool checked) { if(checked) m_ft8Sensitivity=2; }
void MainWindow::on_actionFT8subpass_toggled(bool checked) { if(checked) m_ft8Sensitivity=3; }
void MainWindow::on_actionStartTwoStage_toggled(bool checked) { if(checked) m_ft8DecoderStart=0; }
void MainWindow::on_actionStartThreeStage_toggled(bool checked) { if(checked) m_ft8DecoderStart=1; }
void MainWindow::on_actionStartEarly_toggled(bool checked) { if(checked) m_ft8DecoderStart=2; }
void MainWindow::on_actionStartNormal_toggled(bool checked) { if(checked) m_ft8DecoderStart=3; }
void MainWindow::on_actionStartLate_toggled(bool checked) { if(checked) m_ft8DecoderStart=4; }
void MainWindow::on_actionFT8WidebandDXCallSearch_toggled(bool checked) { m_FT8WideDxCallSearch=checked; }
void MainWindow::on_actionUse_multithreaded_FT8_decoder_triggered(bool checked)
{
  m_multithreadFT8 = checked;
  dec_data.params.lmultift8 = m_multithreadFT8;
//  qDebug() << "m_multithreadFT8 is" << m_multithreadFT8;
//  qDebug() << "dec_data.params.lmultift8 is" << dec_data.params.lmultift8;
  if (checked && !(m_specOp==SpecOp::HOUND && m_config.superFox())) {
    if (m_ft8DecoderStart==0) m_hsymStop=49;
    else if (m_ft8DecoderStart==1) {
      m_hsymStop=50;
      m_earlyDecode2=46;
    }
    else if (m_ft8DecoderStart==2) m_hsymStop=48;
    else if (m_ft8DecoderStart==3) m_hsymStop=49;
    else if (m_ft8DecoderStart==4) m_hsymStop=50;
  } else {
    m_hsymStop=50;
    m_earlyDecode2=47;
  }
}
//ft8md

void MainWindow::on_actionQuickDecode_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000001;
}

void MainWindow::on_actionMediumDecode_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000002;
}

void MainWindow::on_actionDeepestDecode_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000003;
}

void MainWindow::on_actionInclude_averaging_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000010;
  statusChanged();
}

void MainWindow::on_actionInclude_correlation_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000020;
}

void MainWindow::on_actionEnable_AP_DXcall_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000040;
}

void MainWindow::on_actionAuto_Clear_Avg_toggled (bool checked)
{
  m_ndepth ^= (-checked ^ m_ndepth) & 0x00000080;
}

void MainWindow::on_actionErase_ALL_TXT_triggered()          //Erase ALL.TXT
{
  int ret = MessageBox::query_message (this, tr ("Confirm Erase"),
                                         tr ("Are you sure you want to erase file ALL.TXT?"));
  if(ret==MessageBox::Yes) {
    QFile f {m_config.writeable_data_dir ().absoluteFilePath ("ALL.TXT")};
    f.remove();
    m_RxLog=1;
  }
}

void MainWindow::on_actionErase_list_of_Q65_callers_triggered()
{
  int ret = MessageBox::query_message (this, tr ("Confirm Erase"),
          tr ("Are you sure you want to erase the list of Q65 callers?"));
  if(ret==MessageBox::Yes) {
    QFile f {m_config.writeable_data_dir ().absoluteFilePath ("tsil.3q")};
    f.remove();
  }
}

void MainWindow::on_reset_cabrillo_log_action_triggered ()
{
  if (MessageBox::Yes == MessageBox::query_message (this, tr ("Confirm Reset"),
                                                    tr ("Are you sure you want to erase your contest log?"),
                                                    tr ("Doing this will remove all QSO records for the current contest. "
                                                        "They will be kept in the ADIF log file but will not be available "
                                                        "for export in your Cabrillo log.")))
    {
      if(m_config.RTTY_Exchange()!="SCC") ui->sbSerialNumber->setValue(1);
      m_logBook.contest_log ()->reset ();
      m_activeCall.clear();                      //Erase the QMap of active calls
      m_EMECall.clear();                         //ditto for EME calls
      m_score=0;
      m_arrl_log.clear ();
      if (m_ActiveStationsWidget) {
        updateRate ();
        showQ65QsoCount();             // from the ADIF log, which keeps its records
      }
    }
}

void MainWindow::on_actionExport_Cabrillo_log_triggered()
{
  if (QDialog::Accepted == ExportCabrillo {m_settings, m_config.writeable_data_dir (), m_logBook.contest_log ()}.exec())
    {
      MessageBox::information_message (this, tr ("Cabrillo Log saved"));
    }
}

// A Cabrillo log for the ARRL EME contest from the ADIF log, on the
// dialog's own contest days. Active Stations' "on days" are only the first
// suggestion; after that the two are kept apart, so log work never changes
// what is used while operating.
void MainWindow::on_actionExport_EME_Cabrillo_log_triggered()
{
  QSet<QDate> days;
  if (m_ActiveStationsWidget)
    {
      days = m_ActiveStationsWidget->chosenDays ();
    }
  else
    {
      SettingsGroup group {m_settings, "ActiveStations"};
      for (auto const& text : m_settings->value ("WantedDayList").toStringList ())
        {
          auto const day = QDate::fromString (text, Qt::ISODate);
          if (day.isValid ()) days.insert (day);
        }
    }
  auto const adif = m_config.adif_log_file_path ();
  EmeCabrilloDialog dialog {m_settings, adif, m_config.my_callsign (), m_config.my_grid (), days,
                            QFileInfo {adif}.absolutePath (), this};
  dialog.exec ();
}

void MainWindow::on_actionDecoding_margin_triggered()
{
  if (!m_decodeMarginDialog)
    {
      // The settings now in use here, for the tool to start from. It keeps its
      // own copy: nothing changed there comes back.
      auto current = [this] () {
        DecodeMargin::Settings s;
        s.codec = QDir {m_appDir}.filePath ("wsjt-codec");
        s.share_dir = m_decoderDataDir.absolutePath ();
        if ("Q65" == m_mode)
          {
            s.period = static_cast<int> (m_TRperiod);
            s.submode = ui->sbSubmode->value ();
            s.max_drift = ui->sbMaxDrift->value ();
          }
        s.depth = qBound (1, m_ndepth & 3, 3);
        s.rx = ui->RxFreqSpinBox->value ();
        s.tol = ui->sbFtol->value ();
        s.my_call = m_config.my_callsign ();
        s.my_grid = m_config.my_grid ();
        s.dx_call = m_hisCall;
        s.dx_grid = m_hisGrid;
        return s;
      };
      auto busy = [this] () {return m_monitoring || m_transmitting || ui->autoButton->isChecked ();};
      auto quiet = [this] () {
        if (m_transmitting || ui->autoButton->isChecked ()) ui->stopTxButton->click ();
        if (m_monitoring) monitor (false);
      };
      m_decodeMarginDialog.reset (new DecodeMarginDialog {m_settings, current, busy, quiet});
      m_decodeMarginDialog->setAttribute (Qt::WA_QuitOnClose, false);
      connect (this, &MainWindow::finished, m_decodeMarginDialog.data (), &DecodeMarginDialog::close);
    }
  m_decodeMarginDialog->showNormal ();
  m_decodeMarginDialog->raise ();
  m_decodeMarginDialog->activateWindow ();
}

void MainWindow::prepareSunNoise ()
{
  if (!m_sunNoiseDialog)
    {
      // Reuse the recent station ephemeris to avoid disturbing the rate
      // that astrosub keeps between Doppler updates.
      m_sunNoiseDialog.reset (new SunNoiseDialog {m_settings, [this] () {
        SunNoise::MoonNow now;
        auto const utc = QDateTime::currentDateTimeUtc ();
        double distance {0.0}, elevation {0.0};
        QDateTime when;
        if (astroDataEnabled () && m_astroController.moon_distance_elevation (distance, elevation, &when)
            && when.secsTo (utc) <= 5)
          now = SunNoise::MoonNow {true, distance, elevation};
        else if (AstroController::moon_now (utc, m_config.my_grid (),
                                  m_config.has_precise_home_coordinates (), m_config.home_latitude (),
                                  m_config.home_longitude (),
                                  m_config.data_dir ().absoluteFilePath ("JPLEPH"),
                                  distance, elevation))
          now = SunNoise::MoonNow {true, distance, elevation};
        return now;
      }, m_sunNoiseDock->widget ()});
      auto * layout = m_sunNoiseDock->widget ()->layout ();
      layout->addWidget (m_sunNoiseDialog.data ());
      auto * buttons = m_sunNoiseDialog->addCloseButton ();
      auto updateButtons = [this, buttons] { buttons->setVisible (m_sunNoiseDock->isFloating ()); };
      connect (m_sunNoiseDock, &ads::CDockWidget::topLevelChanged, buttons, updateButtons);
      connect (m_sunNoiseDock, &ads::CDockWidget::visibilityChanged, buttons, updateButtons);
      updateButtons ();
      connect (buttons, &QDialogButtonBox::rejected, m_sunNoiseDock, &ads::CDockWidget::closeDockWidget);
    }
}


void MainWindow::on_actionErase_wsjtx_log_adi_triggered()
{
  int ret = MessageBox::query_message (this, tr ("Confirm Erase"),
                                       tr ("Are you sure you want to erase file %1?\n\n"
                                           "If other WSJT-X instances share this log, they lose these contacts too. "
                                           "Contacts still pending on other instances may be added later.")
                                       .arg (QDir::toNativeSeparators (m_config.adif_log_file_path ())));
  if(ret==MessageBox::Yes) {
    if (!m_logBook.erase_log ()) {
      MessageBox::warning_message (this, tr ("Erase Failed"),
                                   tr ("The log file could not be erased. It may be in use or have locally saved contacts awaiting retry or review."));
    }
  }
}

void MainWindow::on_actionErase_WSPR_hashtable_triggered()
{
  int ret = MessageBox::query_message(this, tr ("Confirm Erase"),
            tr ("Are you sure you want to erase the WSPR hashtable?"));
  if(ret==MessageBox::Yes) {
    QFile f {m_config.writeable_data_dir().absoluteFilePath("hashtable.txt")};
    f.remove();
  }
}


void MainWindow::saveToolWindowSettings ()
{
  if (m_msgAvgWidget) m_msgAvgWidget->write_settings ();
  if (m_decodeMarginDialog) m_decodeMarginDialog->write_settings ();
  if (m_QSYMessageCreatorWidget) m_QSYMessageCreatorWidget->write_settings ();
  if (m_QSYMessageWidget) m_QSYMessageWidget->write_settings ();
  if (m_qsymonitorWidget) m_qsymonitorWidget->write_settings ();
  if (m_logDlg && m_logDlg->isVisible ()) m_logDlg->storeSettings ();
}

bool MainWindow::flushSettingsForBackup ()
{
  writeSettings ();
  saveToolWindowSettings ();
  return SettingsBackup::sync_current_settings (*m_settings);
}

void MainWindow::on_actionSettings_backup_triggered ()
{
  SettingsBackupDialog dialog {m_settings, [this] { return flushSettingsForBackup (); }, this};
  dialog.exec ();
}

void MainWindow::on_actionOpen_log_directory_triggered ()
{
  QDesktopServices::openUrl (QUrl::fromLocalFile (m_config.writeable_data_dir ().absolutePath ()));
}

void MainWindow::on_actionOpen_ADIF_log_folder_triggered ()
{
  QDesktopServices::openUrl (QUrl::fromLocalFile (QFileInfo {m_config.adif_log_file_path ()}.absolutePath ()));
}

void MainWindow::on_bandComboBox_currentIndexChanged (int)
{
  updateBandEditor (true);
}

void MainWindow::on_bandComboBox_editTextChanged (QString const& text)
{
  if (text.size () && m_config.bands ()->oob () != text)
    {
      Theme::setState (ui->bandComboBox, State::Normal);
    }
  else
    {
      Theme::setState (ui->bandComboBox, State::OutOfBand);
    }
}

void MainWindow::on_bandComboBox_activated (int index)
{
  auto const& frequencies = m_config.frequencies ();
  auto const& source_index = frequencies->mapToSource (frequencies->index (index, FrequencyList_v2_101::frequency_column));
  Frequency frequency {m_operatingFrequency.rx ()};
  if (source_index.isValid ())
    {
      frequency = listSelectionDial (frequencies->frequency_list ()[source_index.row ()].frequency_);
    }
  requestBandChange (frequency, FrequencyRequestOrigin::User);
//  m_specOp=m_config.special_op_id();
//  if (m_specOp==SpecOp::HOUND) auto_tx_mode(false);  // only required if RETURN intiates TXing
}

bool MainWindow::requestBandChange (Frequency frequency, FrequencyRequestOrigin origin)
{
  if (!nominalFrequencyChangeAllowed (origin))
    {
      restoreOperatingBandSelection ();
      return false;
    }
  if (!tryRequestNominalFrequencyChange (frequency, origin, true))
    {
      restoreOperatingBandSelection ();
      return false;
    }

  noteDialChosen (frequency, origin);
  m_pendingModeRetune.cancel ();
  synchronizeOperatingBandState (FrequencyChangeIntent::BandSelection);
  updateBandEditor (true);
  return true;
}

bool MainWindow::workingFrequencyAt (int row, Frequency& frequency) const
{
  if (row < 0) return false;

  auto const& frequencies = m_config.frequencies ();
  auto const source_index = frequencies->mapToSource (
    frequencies->index (row, FrequencyList_v2_101::frequency_column));
  if (!source_index.isValid ()) return false;

  frequency = frequencies->frequency_list ()[source_index.row ()].frequency_;
  return true;
}

bool MainWindow::requestBandButtonFrequency (Frequency lookup_frequency,
                                             Frequency fallback_frequency,
                                             double msk144_tr_period)
{
  if (!nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) return false;

  if (m_mode == "MSK144")
    {
      ui->sbTR->setValue (msk144_tr_period);
      programStart = true;
      QTimer::singleShot (250, [=] {programStart = false;});
    }

  auto const row = m_config.frequencies ()->best_working_frequency (lookup_frequency);
  if (row >= 0)
    {
      Frequency frequency;
      if (!workingFrequencyAt (row, frequency)) return false;
      ui->bandComboBox->setCurrentIndex (row);
      if (!requestBandChange (listSelectionDial (frequency), FrequencyRequestOrigin::User)) return false;
    }
  else
    {

      if (!requestNominalFrequencyChange (fallback_frequency, FrequencyRequestOrigin::User))
        {

          restoreOperatingBandSelection ();
          return false;
        }
      setXIT (ui->TxFreqSpinBox->value ());
    }
  return true;
}

bool MainWindow::requestAlternateBandFrequency (Frequency frequency)
{
  if (!nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User)) return false;

  if (!requestNominalFrequencyChange (frequency, FrequencyRequestOrigin::User))
    {

      restoreOperatingBandSelection ();
      return false;
    }
  setXIT (ui->TxFreqSpinBox->value ());
  return true;
}

void MainWindow::restoreOperatingBandSelection ()
{
  QSignalBlocker const blocker {ui->bandComboBox};
  updateBandEditor (true);
  displayDialFrequency ();
}

void MainWindow::enable_DXCC_entity (bool on)
{
  if (on and m_mode!="WSPR" and m_mode!="FST4W" and m_mode!="Echo") {
    //m_logBook.init();                        // re-read the log and cty.dat files
//    ui->gridLayout->setColumnStretch(0,55);  // adjust proportions of text displays
//    ui->gridLayout->setColumnStretch(1,45);
  } else {
//    ui->gridLayout->setColumnStretch(0,0);
//    ui->gridLayout->setColumnStretch(1,0);
  }
  updateGeometry ();
}

void MainWindow::on_rptSpinBox_valueChanged(int n)
{
  int step=ui->rptSpinBox->singleStep();
  if(n%step !=0) {
    n++;
    ui->rptSpinBox->setValue(n);
  }
  m_rpt=QString::number(n);
  int ntx0=m_ntx;
  genStdMsgs(m_rpt);
  m_ntx=ntx0;
  if(m_ntx==1) ui->txrb1->setChecked(true);
  if(m_ntx==2) ui->txrb2->setChecked(true);
  if(m_ntx==3) ui->txrb3->setChecked(true);
  if(m_ntx==4) ui->txrb4->setChecked(true);
  if(m_ntx==5) ui->txrb5->setChecked(true);
  if(m_ntx==6) ui->txrb6->setChecked(true);
  statusChanged();
}



void MainWindow::end_tuning ()
{
  // Footswitch TX never switched to the Tune power, so must not record
  // or restore it. Captured here because the stop below clears flags.
  auto const footswitch_tune = m_footswitchPowerBypass;
  m_footswitchPowerBypass = false;
  tuneATU_Timer.stop ();        // stop tune watchdog when stopping Tune manually
  if (m_mode == "WSPR" || m_mode == "FST4W")
    {
      if (m_tune) stop_tuning ();
      reset_transmit_controls_after_stop ();
    }
  else
    {
      on_stopTxButton_clicked ();
    }
  // we're turning off so remember our Tune pwr setting and reset to Tx pwr
  if (!footswitch_tune && (m_config.pwrBandTuneMemory() || m_config.pwrBandTxMemory())) {
    auto const curBand = operatingBandName ();
    m_pwrBandTuneMemory[curBand] = ui->outAttenuation->value(); // remember our Tune pwr
    m_PwrBandSetOK = false;
    ui->outAttenuation->setValue(m_pwrBandTxMemory[curBand].toInt()); // set to Tx pwr
    m_PwrBandSetOK = true;
  }
}

void MainWindow::stop_tuning ()
{
  m_footswitchTune = false;
  tuneATU_Timer.stop ();        // stop tune watchdog when stopping Tune manually
  on_tuneButton_clicked(false);
  ui->tuneButton->setChecked (false);
  m_bTxTime=false;
  m_tune=false;
}

void MainWindow::applyFootswitchSettings ()
{
  stopFootswitchTx ();           // drop any footswitch TX first
  m_footswitch.stop ();
  m_footswitchPortReleased = false;
  if (!m_config.footswitch_enabled ()) return;
  auto const port = m_config.footswitch_port ();
  if (port.isEmpty ())
    {
      statusBar ()->showMessage (tr ("Footswitch: no port selected"));
      return;
    }
  if (m_config.footswitch_port_clash ())
    {
      // Opening it would assert DTR on the CAT or PTT port.
      statusBar ()->showMessage (tr ("Footswitch not started: %1 is also the CAT or PTT port").arg (port));
      return;
    }
  if (m_footswitch.start (port, static_cast<FootswitchInput::Pin> (m_config.footswitch_pin ())))
    {
      showStatusMessage (tr ("Footswitch active on %1").arg (port));
    }
}

void MainWindow::footswitchPressed ()
{
  if (!m_footswitch.isPressed ()) return; // released before a retry fired
  // A previous Tune may still be ending (Tune-off delay, PTT release
  // delay); wait for it to finish so quick re-presses between overs work.
  bool const ending = tuneButtonTimer.isActive () || ptt0Timer.isActive () || networkTxStopping ();
  if (ending && !m_auto && m_footswitchRetries < 40)
    {
      ++m_footswitchRetries;
      QTimer::singleShot (50, this, &MainWindow::footswitchPressed);
      return;
    }
  m_footswitchRetries = 0;
  // Act only when idle; never interrupt a digital transmission or a
  // Tune started from the button.
  if (m_tune || m_auto || m_transmitting || m_tx_when_ready || g_iptt == 1
      || ending || ptt1Timer.isActive ())
    {
      if (!m_tune) showStatusMessage (tr ("Footswitch ignored while WSJT-X is transmitting"));
      return;
    }
  m_footswitchTune = true;
  ui->tuneButton->setChecked (true);
  on_tuneButton_clicked (true); // same path as clicking Tune
  if (m_tune)
    {
      m_footswitchPowerBypass = true;
      ui->tuneButton->setText (tr ("Foot TX"));
      m_footswitchLimitTimer.start ();
    }
  else
    {
      m_footswitchTune = false; // Tune was refused (e.g. Tx blocked)
      ui->tuneButton->setChecked (false);
    }
}

void MainWindow::footswitchReleased ()
{
  stopFootswitchTx ();
  if (m_footswitchLimitReached)
    {
      m_footswitchLimitReached = false;
      showStatusMessage (tr ("Footswitch released: ready"));
    }
}

void MainWindow::stopFootswitchTx ()
{
  m_footswitchLimitTimer.stop ();
  // Decide from our own state, not the button: a rig tune can uncheck the
  // button while footswitch TX is still running.
  if (!(m_footswitchTune && m_tune)) return;
  // Must not be lost: logging a QSO sets 'blocked' for 50 ms, which makes
  // on_tuneButton_clicked() return early, and the 3-minute limit timer is
  // already stopped. Stopping TX overrides it.
  QScopedValueRollback<bool> unblock {blocked, false};
  ui->tuneButton->setChecked (false);
  on_tuneButton_clicked (false); // same path as clicking Tune off
  // A quick tap can press and release between two guiUpdate () ticks, so
  // PTT has not been asserted yet. Tune-off leaves m_tune set for its
  // 250 ms delay, and the next tick would then key the transmitter with
  // the pedal already up, so end it now instead.
  if (0 == g_iptt && tuneButtonTimer.isActive ())
    {
      tuneButtonTimer.stop ();
      end_tuning ();
    }
}

void MainWindow::stopTuneATU()
{
  noteTxStopReason (TxEvidence::TxStopReason::Watchdog);
  tuneATU_Timer.stop ();        // stop tune watchdog when stopping Tune manually
  on_tuneButton_clicked(false);
  m_bTxTime=false;
  ui->tuneButton->setText("Tune");
}


void MainWindow::rigOpen ()
{
  m_config.retry_recovery ();
  Theme::setState (ui->readFreq, State::Warning);
  ui->readFreq->setText ("");
  ui->readFreq->setEnabled (true);
  m_config.transceiver_online ();
  m_operatingFrequency.setConnectionGeneration (m_config.frequency_generation ());
  if (m_frequencyRetryRequested)
    {
      m_operatingFrequency.retry (m_config.frequency_generation ());
      m_frequencyRetryRequested = false;
      reapplyCurrentRigFrequencyCorrection ();
    }
  m_config.sync_transceiver (true, true);
}





// Don't transmit another mode in the 30 m WSPR sub-band
bool MainWindow::wsprGuardBlocksTx ()
{
  if (m_mode == "WSPR" || m_mode == "FST4W") return false;
  Frequency const onAirFreq = transmittedFrequency ();
  if (onAirFreq <= 10139900 || onAirFreq >= 10140320) return false;
  if (onAirFreq != m_onAirFreq0) {
    m_onAirFreq0 = onAirFreq;
    auto const& message = tr ("Please choose another Tx frequency."
                              " WSJT-X will not knowingly transmit another"
                              " mode in the WSPR sub-band on 30m.");
    QTimer::singleShot (0, this, [=] { // don't block guiUpdate
        MessageBox::warning_message (this, tr ("WSPR Guard Band"), message);
      });
  }
  return true;
}

void MainWindow::setXIT(int n, Frequency base)
{
  if (m_modeSetupActive) return;
  if (m_mode == "CW") n = cwTxFreq ();
  if (m_config.radio_mode_yielded ()) return;
  auto const kind = RigFrequencyChangePolicy::ChangeKind::TxPathCorrection;
  if (!rigFrequencyChangeDecision (kind).allowed) return;
  m_operatingFrequency.setConnectionGeneration (
    m_config.frequency_generation (), m_config.is_transceiver_online ());
  // If "CQ nnn ..." feature is active, set the proper Tx frequency
  if (m_config.split_mode () && cqTxFrequencyActive ())
    {
      if (6 == m_ntx || (7 == m_ntx && m_gen_message_is_cq))
        {
          // All conditions are met, use calling frequency
          auto const calling = OperatingFrequency::shiftedDial (
            m_operatingFrequency.rx () / 1000000 * 1000000,
            1000 * ui->sbCQTxFreq->value () + m_operatingFrequency.audioOffset ());
          if (!calling) return;
          base = *calling;
        }
  }
  if (!base) base = m_operatingFrequency.rx ();
  FrequencyDelta requested_xit = 0;
  Frequency requested_tx_nominal = base;
  bool update_tx_nominal = false;
  if (!(m_bSimplex || (SpecOp::FOX==m_specOp && m_config.superFox()))) {
    // m_bSimplex is false, so we can use split mode if requested
    // CW is excluded: the Tx audio frequency is the tone the operator hears,
    // so stepping the dial and compensating in audio would retune it.
    if (m_config.split_mode () && m_mode != "CW"
        && (!m_config.enable_VHF_features () ||
        m_mode=="FT4" || m_mode == "FT8" || m_mode=="FST4" || m_mode=="JTTY")) {
      // Don't use XIT for VHF & up
      requested_xit=(n/500)*500 - 1500;
    }

    // CW places its Tx dial whether or not Monitor is on: the first over
    // after a cold start would otherwise go out on the Rx dial.
    if ((m_monitoring || m_transmitting || cwReceiveModeActive ())
        && m_config.is_transceiver_online ()
        && m_config.split_mode ())
      {
        // All conditions are met, reset the transceiver Tx dial
        // frequency
        auto const dial = OperatingFrequency::shiftedDial (base, requested_xit);
        if (!dial) return;
        requested_tx_nominal = *dial;
        // The Rx VFO's CW dial reads the carrier, with no audio offset built
        // in, so the Tx dial must sit a whole tone below it. Not an xit: that
        // becomes audioOffset, which the tone generator subtracts.
        if (cwReceiveModeActive () && base > Frequency (n)) {
          requested_tx_nominal = base - n;
        }
        update_tx_nominal = true;
      }
  }
  if (SpecOp::FOX==m_specOp && m_config.superFox()
      && (m_monitoring || m_transmitting)
      && m_config.is_transceiver_online ())
      {
        // the transceiver Tx dial frequency must be consistent with
        // zero audio offset for SuperFox
        requested_tx_nominal = base;
        update_tx_nominal = true;
      }

  auto const before = m_operatingFrequency.snapshot ();
  if (!m_operatingFrequency.requestTxPlan ({requested_tx_nominal, requested_xit},
        [this] (RigFrequency::Request const& request) {
          return m_config.request_frequency (request, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection);
        }, update_tx_nominal, update_tx_nominal)) return;
  auto const after = m_operatingFrequency.snapshot ();
  if (before.rx != after.rx || before.tx != after.tx
      || before.correctedRx != after.correctedRx || before.correctedTx != after.correctedTx)
    synchronizeOperatingBandState (FrequencyChangeIntent::NominalRequest);

  //Now set the audio Tx freq
  if (m_tci_audio) Q_EMIT m_config.transceiver_trfrequency(ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ());
  else Q_EMIT transmitFrequency (ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ());
}

void MainWindow::setFreq4(int rxFreq, int txFreq)
{
  if (m_mode=="Q65" && m_config.enable_VHF_features () && ui->actionDisable_clicks_on_waterfall->isChecked()
      && !(Qt::AltModifier & QApplication::keyboardModifiers ())) return;
  if (m_mode == Modes::name(Modes::Echo)) return; // Echo uses a fixed 1500 Hz audio frequency.
  if (m_mode == "FST4W")
    {
      ui->WSPRfreqSpinBox->setValue(txFreq);
      return;
    }
  bool const vhf_dial_adjustment = !ui->TxFreqSpinBox->isEnabled ()
    && m_config.enable_VHF_features ()
    && (Qt::ControlModifier & QApplication::keyboardModifiers ());
  if (!vhf_dial_adjustment && ui->RxFreqSpinBox->isEnabled ()
      && !(SpecOp::HOUND==m_specOp && m_config.superFox() &&
      (rxFreq < 700 or rxFreq > 800))) ui->RxFreqSpinBox->setValue(rxFreq);
  if(m_mode=="WSPR") {
    ui->WSPRfreqSpinBox->setValue(txFreq);
  } else {
    if (ui->TxFreqSpinBox->isEnabled ()) {
      auto const previousTxFreq = ui->TxFreqSpinBox->value ();
      ui->TxFreqSpinBox->setValue(txFreq);
      if (m_transmitting && ui->TxFreqSpinBox->value () != previousTxFreq
          && ("FT8" == m_mode || "FT4" == m_mode || m_mode=="FST4"))
        {
          m_restart = true;
        }
    }
    else if (vhf_dial_adjustment) {
      // for VHF & up we adjust Tx dial frequency to equalize Tx to Rx
      // when user CTRL+clicks on waterfall
      auto temp = ui->TxFreqSpinBox->value ();
      auto const dial = OperatingFrequency::shiftedDial (m_operatingFrequency.rx (), FrequencyDelta {txFreq} - temp);
      if (dial && requestNominalFrequencyChange (*dial, FrequencyRequestOrigin::User))
        {
          ui->RxFreqSpinBox->setValue (temp);
          setXIT (ui->TxFreqSpinBox->value ());
        }
    }
  }
}

void MainWindow::updateRigMeters (Transceiver::TransceiverState const& s)
{
  bool const enabled = m_config.PWR_and_SWR ();
  swr_label.setVisible (enabled && m_mode != "Echo");

  if (enabled && s.online () && s.power () && (s.ptt () || m_transmitting || m_tune))
    {
      auto const power = round (s.power () / 1000.);
      ui->label->setText (tr ("%1 W").arg (power));
      if (power >= 100)
        {
          auto const point_size = m_config.text_font ().pointSizeF ();
          ui->label->setMinimumWidth (2.8 * point_size + 16);
          ui->outAttenuation->setMinimumWidth (2.8 * point_size + 16);
        }
    }
  else
    {
      ui->label->setText (tr ("Pwr"));
    }

  auto const swr = enabled && s.online () ? s.swr () : 0;
  Theme::setState (&swr_label, swr > 200 ? State::Error : swr > 150 ? State::Warning : State::Normal);
  swr_label.setText (swr ? tr ("SWR: %1").arg (swr / 100., 0, 'f', swr < 1000 ? 2 : 1)
                        : QString {});
}

bool MainWindow::stopForHighSWR (Transceiver::TransceiverState const& s)
{
  if (!m_config.PWR_and_SWR () || !m_config.check_SWR () || !s.online ()
      || s.swr () <= 250
      || !(s.ptt () || g_iptt == 1 || m_transmitting || m_tune
           || m_tx_when_ready || ptt1Timer.isActive ()))
    {
      return false;
    }

  requestTxStop (TxEvidence::TxStopReason::Error);
  return true;
}

void MainWindow::showHighSWRWarning (unsigned swr)
{
  if (m_swrWarning) return;

  auto * warning = new MessageBox {MessageBox::Warning,
    tr ("SWR > 2.5 !!!\n\n"
        "Transmission was stopped\n\n"
        "Check your antenna"), MessageBox::Ok, this};
  warning->setInformativeText (tr ("SWR: %1").arg (swr / 100., 0, 'f', 2));
  m_swrWarning = warning;
  warning->setDefaultButton (MessageBox::Ok);
  warning->setWindowModality (Qt::ApplicationModal);
  connect (warning, &QDialog::finished, this, [this, warning] {
      m_swrWarning.clear ();
      warning->deleteLater ();
    });
  warning->show ();
}

void MainWindow::handle_transceiver_update (Transceiver::TransceiverState const& s)
{
  if (!m_startup_rig_reported)
    {
      m_startup_rig_reported = true;
      PerformanceTrace::milestone (
        m_startup_trace_run, "rig.first_update",
        QString {"online=%1"}.arg (s.online () ? "true" : "false"));
    }
  updateCwRxVfoCwEnabled ();
  Transceiver::TransceiverState old_state {m_rigState};
  bool const high_swr = stopForHighSWR (s);
  if (s.ptt () && !high_swr)
    {
      startTxAudioAfterPttDelay ();
    }

  if (!m_rigState.online () && s.online ()) GuiTestTrace::phase ("rig.online");
  m_rigState = s;
  auto const generation = m_config.frequency_generation ();
  m_operatingFrequency.setConnectionGeneration (generation, s.online ());
  if (s.online ()) rigFailed = false;
  auto context = operatingFrequencyContext ();
  // A USB radio can return with its sound card. Retry once on a new CAT
  // connection without applying the old Monitor frequency to the radio.
  bool const retryInput = m_localInputFailureGeneration && *m_localInputFailureGeneration != generation
    && s.online () && !s.ptt () && !m_closing && context.canMonitor () && context.monitorAtStartup && !context.echo;
  if (m_localInputFailureGeneration) context.inputAvailable = false;
  auto const transition = m_operatingFrequency.reconcile (
    {old_state.online (), old_state.ptt (), m_splitMode, old_state.frequency (), old_state.tx_frequency ()},
    {s.online (), s.ptt (), s.split (), s.frequency (), s.tx_frequency ()},
    context, [this] (RigFrequency::Request const& request) {
      return dispatchNominalFrequency (request, FrequencyRequestOrigin::User, true);
    }, m_config.is_transceiver_online ());
  m_splitMode = s.split ();
  if (transition.restoreUnreachable)
    showStatusMessage (tr ("The saved frequency is outside the radio's range (check the "
                           "transverter offset). Following the radio at %1 MHz.")
                       .arg (Radio::pretty_frequency_MHz_string (transition.after.rx)));
  if (m_resumeMonitorAfterRig && !m_resumeMonitorRigOnline && s.online () && s.frequency ())
    {
      if (!m_iq_audio)
        {
          abandonRigRestore ();                              // another radio was chosen meanwhile
        }
      else if (m_config.radio_iq_rig_open ())     // not another rig that Test CAT opened
        {
          m_resumeMonitorRigOnline = true;
          m_resumeMonitorTimer.start (rig_restart_monitor_delay_ms);
        }
    }
  if (transition.restorationAccepted || (!old_state.online () && s.online ()))
    m_pendingModeRetune.follow (m_operatingFrequency.snapshot ().rx);
  synchronizeOperatingBandState ();
  if (m_iqWaterfall) iqBandWatch ();     // a band change must not wait for the half-second timer
  if (retryInput)
    {
      m_localInputFailureGeneration.reset ();
      applyMonitorEffects (true, false);
      if (m_monitoring) m_operatingFrequency.rememberMonitoredDial ();
    }
  else if (transition.monitor)
    {
      applyMonitorEffects (*transition.monitor, transition.restorationAccepted);
    }
  else if (!old_state.online () && s.online ())
    {
      ui->monitorButton->setChecked (false);
    }
  if (s.online () && s.frequency () && !s.ptt ()
      && s.frequency () != old_state.frequency () && !transition.restorationAccepted)
    {
      setXIT (ui->TxFreqSpinBox->value ());
    }
  // ensure frequency display is correct
  if (s.online () && (!old_state.online () || old_state.ptt () != s.ptt ()))
    {
      reapplyCurrentRigFrequencyCorrection ();
      if (!s.ptt ()) setXIT (ui->TxFreqSpinBox->value ());
    }

  bool const recoveryRequired = m_operatingFrequency.recoveryRequired ();
  Theme::setState (ui->readFreq, recoveryRequired ? State::Warning : State::Active);
  ui->readFreq->setEnabled (recoveryRequired);
  ui->readFreq->setText (s.split () ? "S" : "");
  updateRigMeters (s);
  if (high_swr) showHighSWRWarning (s.swr ());
  resumeModeRetune ();
}

void MainWindow::handle_transceiver_closing (bool failed)
{
  // The last report stays until the next connection answers, and can be that of a transmission.
  // Not for other rigs: a PTT that ends at the reconnection makes them send the dial again, which
  // the restore does for this one.
  if (m_iq_audio)
    {
      m_rigState.ptt (false);
      m_rigState.tune (false);
    }
  // A reopened rig starts again at 120 s, so a period sent to the old one is forgotten.
  m_iqPeriodSent = 0.0;
  m_iqRestart.rigClosed ();
  m_iqTxReported = 0;                    // the new session reports its own transmit antenna
  m_iqTxResent = false;
  iqTxAntennaCheck ();
  m_operatingFrequency.disconnect ();
  m_cloudlog.updateRadio ({});
  if (rxFromRadio ())
    {
      m_receiveConsumer.invalidate ();
      m_receiveQueue.clear ();
    }
  if (m_closing || !m_jttyTxLifecycle.active ()
      || m_jttyTxLifecycle.backend () != JttyTxLifecycle::Backend::Tci)
    {
      return;
    }

  noteTxStopReason (failed ? TxEvidence::TxStopReason::Error
                           : TxEvidence::TxStopReason::UserHalt);
  rejectPendingJttyMessages (JttyTxRejectReason::NotAvailable);
  m_jttyTxLifecycle.failAll ();
  m_pendingJttyMessages.clear ();
  m_jttyEnqueueWatchdog.stop ();
  stopTx ();
#ifdef WIN32
  finalizeMmttyExternalAbort ();
#endif
}

void MainWindow::handle_transceiver_failure (QString const& reason)
{
  if (m_operatingFrequency.recoveryRequired ()) m_first_error = false;
  stop_transmit_on_rig_failure (reason);
  rigFailure (reason);
}

void MainWindow::stop_transmit_on_rig_failure (QString const& reason)
{
  noteTxStopReason (TxEvidence::TxStopReason::Error);
  if (m_networkHandoff.id () || m_hamlibTxActive || m_transmitting || m_tune || m_tx_when_ready
      || m_networkTxDrainPending || g_iptt == 1)
    requestTxStop (TxEvidence::TxStopReason::Error);
  m_tx_when_ready = false;
  ptt1Timer.stop ();
  if (m_jttyTxLifecycle.active () || !m_jttyTransmitQueue.empty ()) {
    stopTx ();
    m_jttyQueueNotice = tr ("The audio backend stopped: %1").arg (reason);
    updateJttySendButton ();
  }
  m_beaconTxController.setAutoEnabled (false);
  if (m_beaconTxController.txLifecycle () == BeaconTx::TxLifecycle::Decided
      || m_beaconTxController.txLifecycle () == BeaconTx::TxLifecycle::StartRequested)
    {
      m_tx_when_ready = false;
      ptt1Timer.stop ();
      processBeaconActions (m_beaconTxController.transmitWindowEnded ());
    }
  if (m_beaconTxController.tuneKind () != BeaconTx::TuneKind::None)
    {
      processBeaconActions (m_beaconTxController.tuneCompleted (
        m_beaconTxController.tunePlanId ()));
    }
  Theme::setState (ui->readFreq, State::Error);
  ui->readFreq->setEnabled (true);
  // tune carrier isn't gated by m_btxok, so stop it explicitly; messages self-stop via guiUpdate
  if (m_tune) Q_EMIT tune (false);
  endQsoRepeat (QsoRepeatEnd::Fault);
  m_auto = false;
  reset_transmit_controls_after_stop ();
  rigFailed = true;
#ifdef WIN32
  finalizeMmttyExternalAbort ();
#endif
}

bool MainWindow::configurationsMenuActive () const
{
  return m_configurationsMenuPending || m_configurationsMenuOpen
    || (ui && ui->menuConfig->isVisible ());
}

void MainWindow::scheduleDeferredRigFailureFlush ()
{
  if (!m_deferredRigFailure) return;
  QMetaObject::invokeMethod (this, [this] {
    flushDeferredRigFailure ();
  }, Qt::QueuedConnection);
}

void MainWindow::flushDeferredRigFailure ()
{
  if (!m_deferredRigFailure) return;
  if (m_closing || m_config.is_transceiver_online ())
    {
      m_deferredRigFailure.reset ();
      return;
    }
  if (configurationsMenuActive () || m_rigErrorDialogActive || m_rigErrorMessageBox.isVisible ())
    {
      return;
    }
  if (auto * modal = QApplication::activeModalWidget ())
    {
      if (auto * dialog = qobject_cast<QDialog *> (modal))
        connect (dialog, &QDialog::finished, this,
                 &MainWindow::scheduleDeferredRigFailureFlush, Qt::UniqueConnection);
      else
        connect (modal, &QObject::destroyed, this,
                 &MainWindow::scheduleDeferredRigFailureFlush, Qt::UniqueConnection);
      return;
    }
  auto const deferred = *m_deferredRigFailure;
  m_deferredRigFailure.reset ();
  rigFailure (deferred.reason, deferred.show_reason, deferred.reported_at);
}

void MainWindow::rigFailure (QString const& reason, bool show_reason, QDateTime const& reported_at)
{
  if (m_closing || m_rigErrorDialogActive || m_rigErrorMessageBox.isVisible ()) return;
  if (configurationsMenuActive ())
    {
      bool const preserve_reason = m_deferredRigFailure && m_deferredRigFailure->show_reason;
      m_deferredRigFailure = DeferredRigFailure {reason, show_reason || preserve_reason, reported_at};
      return;
    }
  bool const recovery_required = m_operatingFrequency.recoveryRequired ();
  auto information = recovery_required
    ? tr ("Retry rig control to restore the requested frequency, or choose OK to change the radio settings.")
    : tr ("Do you want to reconfigure the radio interface?");
  if (show_reason)
    {
      for (auto const& line : reason.split (QRegularExpression {"[\\r\\n]+"}, SkipEmptyParts))
        {
          auto summary = line.trimmed ();
          if (summary.isEmpty ()) continue;
          constexpr int maximum_length {500};
          if (summary.size () > maximum_length)
            summary = summary.left (maximum_length - 3) + "...";
          information.prepend (summary + '\n');
          break;
        }
    }
  m_rigErrorMessageBox.setInformativeText (information);
  if (m_first_error)
    {
      // one automatic retry
      QTimer::singleShot (0, this, SLOT (rigOpen ()));
      m_first_error = false;
    }
  else
    {
      QScopedValueRollback<bool> active_dialog {m_rigErrorDialogActive, true};
      if (m_splash && m_splash->isVisible ()) m_splash->hide ();
      m_rigErrorMessageBox.setDetailedText (reason + "\n\nTimestamp: "
#if QT_VERSION >= QT_VERSION_CHECK (5, 8, 0)
                                            + reported_at.toString (Qt::ISODateWithMs)
#else
                                            + reported_at.toString ("yyyy-MM-ddTHH:mm:ss.zzzZ")
#endif
                                            );

      m_rigErrorMessageBox.setDefaultButton (recovery_required ? MessageBox::Retry : MessageBox::Ok);
      if (auto * button = m_rigErrorMessageBox.defaultButton ())
        {
          button->setFocus ();
        }

      // don't call slot functions directly to avoid recursion
      m_rigErrorMessageBox.exec ();
      auto const clicked_button = m_rigErrorMessageBox.clickedButton ();
      if (clicked_button == m_configurations_button)
        {
          auto const position = clicked_button->mapToGlobal (QPoint {0, clicked_button->height ()});
          m_configurationsMenuPending = true;
          // Let the error dialog release modal input before opening the menu.
          QMetaObject::invokeMethod (this, [this, position] {
            m_configurationsMenuPending = false;
            if (!m_closing && !m_rigErrorDialogActive && !m_rigErrorMessageBox.isVisible ())
              ui->menuConfig->popup (position);
            else
              scheduleDeferredRigFailureFlush ();
          }, Qt::QueuedConnection);
        }
      else
        {
          switch (m_rigErrorMessageBox.standardButton (clicked_button))
            {
            case MessageBox::Ok:
              m_config.select_tab (1);
              QTimer::singleShot (0, this, SLOT (on_actionSettings_triggered ()));
              break;

            case MessageBox::Retry:
              m_frequencyRetryRequested = m_operatingFrequency.recoveryRequired ();
              QTimer::singleShot (0, this, SLOT (rigOpen ()));
              break;

            case MessageBox::Cancel:
              QTimer::singleShot (0, this, SLOT (close ()));
              break;

            default: break;     // squashing compile warnings
            }
        }
      m_first_error = true;     // reset
    }
}

void MainWindow::dispatchTxRequest (TxEvidence::TxRequest const& request)
{
  bool const useTciAudio = request.mode == QStringLiteral ("JTTY") && !request.tuning
    ? m_jttyTxLifecycle.backend () == JttyTxLifecycle::Backend::Tci
    : m_tci_audio;
  m_hamlibTxActive = !useTciAudio && m_outputRouter && networkTxSelected ();
  if (useTciAudio)
    {
      if (!request.tuning && rigTuneTimer.isActive ())
        {
          rigTuneTimer.stop ();
          m_config.transceiver_tune (false);
          ui->tuneButton->setChecked (false);
          ui->tuneButton->setText ("Tune");
        }
      Q_EMIT m_config.transceiver_modulator_start (request);
    }
  else if (request.mode == QStringLiteral ("JTTY") && !request.tuning)
    {
      Q_EMIT startJttyStream (request, m_soundOutput);
    }
  else
    {
      auto localRequest = request;
      // The local modulator historically receives an integer period; TCI retains the full value.
      localRequest.tr_period_s = static_cast<int> (localRequest.tr_period_s);
      Q_EMIT sendMessage (localRequest, m_soundOutput);
    }
}

void MainWindow::transmit (double snr)
{
  bool const jttyTx = m_jttyTxLifecycle.active () && !m_tune
    && jttyTxCommittedSamples () > 0;
  qint64 const jttyCommittedSamples = jttyTxCommittedSamples ();
  beginTxEvidenceGeneration (jttyTx
                               ? jttyCommittedSamples - 1 : -1,
                             false);
  auto const txSessionId = m_txEvidenceSourceSession;
  auto const txGeneration = m_txEvidenceGeneration;
  TxEvidence::TxRequest request;
  request.mode = jttyTx ? QStringLiteral ("JTTY") : m_mode;
  request.channel = m_config.audio_output_channel ();
  request.snr_db = snr;
  request.tr_period_s = m_TRperiod;
  request.session_id = txSessionId;
  request.generation = txGeneration;
  request.queue_epoch = jttyTx ? m_jttyTxLifecycle.epoch ()
                               : TxAudioQueueEpoch::invalid ();
  request.tuning = m_tune;
  request.silent = m_tune && m_footswitchTune;
  if (scheduledNetworkTxMode ())
    {
      request.network_preparation_id = std::exchange (m_keyedPreparation, 0);
      if (request.network_preparation_id)
        qInfo () << "Network TX playback requested" << request.network_preparation_id
                 << "elapsed ms" << m_networkStartClock.elapsed () << "generation" << txGeneration.value ();
      request.scheduled_audio_start_ms = m_networkTxAudioStartMs;
      request.scheduled_latest_start_ms = m_networkTxLatestStartMs;
    }
  int const cwSymbols = qBound (0, int (icw[0]), NUM_CW_SYMBOLS - 1);
  request.cw_id.reserve (cwSymbols);
  for (int i = 1; i <= cwSymbols; ++i) request.cw_id.append (int (icw[i]));
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  request.start_window_open_ms = m_liveAudioTestFt8StartWindowOpenMs;
  request.start_window_close_ms = m_liveAudioTestFt8StartWindowCloseMs;
  if (request.start_window_open_ms >= 0)
    {
      m_liveAudioTestFt8StartSessionId = txSessionId.value ();
      m_liveAudioTestFt8StartGeneration = txGeneration.value ();
    }
#endif
  double toneSpacing=0.0;
  if (m_mode == "JT65") {
    if(m_nSubMode==0) toneSpacing=11025.0/4096.0;
    if(m_nSubMode==1) toneSpacing=2*11025.0/4096.0;
    if(m_nSubMode==2) toneSpacing=4*11025.0/4096.0;
    request.symbols_length = NUM_JT65_SYMBOLS;
    request.frames_per_symbol = 4096.0*12000.0/11025.0;
    request.frequency_hz = ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ();
    request.tone_spacing = toneSpacing;
    dispatchTxRequest (request);
  }

  if((m_mode=="FT4" or m_mode=="FT8") and m_maxPoints>0 and SpecOp::ARRL_DIGI==m_specOp) {
    setDXInfo(m_deCall, m_deGrid);
    genStdMsgs("-10");
  }

  if (m_mode == "FT8") {
//    toneSpacing=12000.0/1920.0;
    toneSpacing=-3;
    if(m_config.x2ToneSpacing()) toneSpacing=2*12000.0/1920.0;
    if(m_config.x4ToneSpacing()) toneSpacing=4*12000.0/1920.0;
    if(SpecOp::FOX==m_specOp and !m_tune) toneSpacing=-1;
    if(SpecOp::FOX==m_specOp and m_config.superFox()) {
      request.symbols_length = NUM_SUPERFOX_SYMBOLS;
      request.frames_per_symbol = 1024.0;
    } else {
      request.symbols_length = NUM_FT8_SYMBOLS;
      request.frames_per_symbol = 1920.0;
    }
    request.frequency_hz = ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ();
    request.tone_spacing = toneSpacing;
    dispatchTxRequest (request);
  }

  if (m_mode == "FT4") {
    m_dateTimeSentTx3=QDateTime::currentDateTimeUtc();
    toneSpacing=-2.0;                     //Transmit a pre-computed, filtered waveform.
    request.symbols_length = NUM_FT4_SYMBOLS;
    request.frames_per_symbol = 576.0;
    request.frequency_hz = ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ();
    request.tone_spacing = toneSpacing;
    dispatchTxRequest (request);
  }

  if (request.mode == "JTTY") {
    request.frames_per_symbol = 384.0;
    if (request.tuning) {
      request.symbols_length = 1;
    } else {
      m_jttyTxLifecycle.markTransmitting ();
      m_dateTimeSentTx3=QDateTime::currentDateTimeUtc();
      // CW queues PCM that JTTY's encoder never saw, so m_nsym_jtty says
      // nothing about it: describe the audio committed so far instead.
      auto const symbols = m_mode == "CW"
        ? qint32 ((jttyCommittedSamples + 1535) / 1536) : m_nsym_jtty;
      request.symbols_length = symbols;
      request.tr_period_s = symbols * request.frames_per_symbol / 12000.0;
    }
    request.frequency_hz = ui->TxFreqSpinBox_2->value () - m_operatingFrequency.audioOffset ();
    request.tone_spacing = -2.0;
    request.synchronize = false;
    dispatchTxRequest (request);
  }

  if (request.mode == "CW") {
    // Tune only; CW transmissions go out as PCM above. frames_per_symbol
    // must be non-zero or the tune tone ends on the first block.
    m_dateTimeSentTx3=QDateTime::currentDateTimeUtc();
    request.symbols_length = 1;
    request.frames_per_symbol = 384.0;
    request.frequency_hz = ui->TxFreqSpinBox_2->value ()
      - m_operatingFrequency.audioOffset ();
    request.tone_spacing = 0.0;
    request.synchronize = false;
    dispatchTxRequest (request);
  }

  if (m_mode == "FST4" or m_mode == "FST4W") {
    m_dateTimeSentTx3=QDateTime::currentDateTimeUtc();
    toneSpacing=-2.0;                     //Transmit a pre-computed, filtered waveform.
    int nsps=720;
    if(m_TRperiod==30) nsps=1680;
    if(m_TRperiod==60) nsps=3888;
    if(m_TRperiod==120) nsps=8200;
    if(m_TRperiod==300) nsps=21504;
    if(m_TRperiod==900) nsps=66560;
    if(m_TRperiod==1800) nsps=134400;
    int hmod=1;
    if(m_config.x2ToneSpacing()) hmod=2;
    if(m_config.x4ToneSpacing()) hmod=4;
    double dfreq=hmod*12000.0/nsps;
    double f0=ui->WSPRfreqSpinBox->value() - m_operatingFrequency.audioOffset ();
    if(m_mode=="FST4") f0=ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ();
    if(!m_tune) f0 += 1.5*dfreq;
    request.symbols_length = NUM_FST4_SYMBOLS;
    request.frames_per_symbol = double(nsps);
    request.frequency_hz = f0;
    request.tone_spacing = toneSpacing;
    dispatchTxRequest (request);
  }

  if (m_mode == "Q65") {
    int nsps=1800;
    if(m_TRperiod==30) nsps=3600;
    if(m_TRperiod==60) nsps=7200;
    if(m_TRperiod==120) nsps=16000;
    if(m_TRperiod==300) nsps=41472;
    int mode65=pow(2.0,double(m_nSubMode));
    toneSpacing=mode65*12000.0/nsps;
//    toneSpacing=-4.0;
    request.symbols_length = NUM_Q65_SYMBOLS;
    request.frames_per_symbol = double(nsps);
    request.frequency_hz = ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ();
    request.tone_spacing = toneSpacing;
    dispatchTxRequest (request);
  }

  if (m_mode == "JT9") {
    int nsub=pow(2,m_nSubMode);
    int nsps[]={480,240,120,60};
    double sps=m_nsps;
    m_toneSpacing=nsub*12000.0/6912.0;
    if(m_config.x2ToneSpacing()) m_toneSpacing=2.0*m_toneSpacing;
    if(m_config.x4ToneSpacing()) m_toneSpacing=4.0*m_toneSpacing;
    bool fastmode=false;
    if(m_bFast9 and (m_nSubMode>=4)) {
      fastmode=true;
      sps=nsps[m_nSubMode-4];
      m_toneSpacing=12000.0/sps;
    }
    request.symbols_length = NUM_JT9_SYMBOLS;
    request.frames_per_symbol = sps;
    request.frequency_hz = ui->TxFreqSpinBox->value() - m_operatingFrequency.audioOffset ();
    request.tone_spacing = m_toneSpacing;
    request.fast_mode = fastmode;
    dispatchTxRequest (request);
  }

  if (m_mode == "MSK144") {
    m_nsps=6;
    double f0=1000.0;
    if(!m_bFastMode) {
      m_nsps=192;
      f0=ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset () - 0.5*m_toneSpacing;
    }
    m_toneSpacing=6000.0/m_nsps;
    m_FFTSize = 7 * 512;
    if (rxFromRadio ()) Q_EMIT m_config.transceiver_blocksize (m_FFTSize);
    else Q_EMIT FFTSize (m_FFTSize);
    int nsym;
    nsym=NUM_MSK144_SYMBOLS;
    if(itone[40] < 0) nsym=40;
    request.symbols_length = nsym;
    request.frames_per_symbol = double(m_nsps);
    request.frequency_hz = f0;
    request.tone_spacing = m_toneSpacing;
    request.fast_mode = true;
    dispatchTxRequest (request);
  }

  if (m_mode == "JT4") {
    if(m_nSubMode==0) toneSpacing=4.375;
    if(m_nSubMode==1) toneSpacing=2*4.375;
    if(m_nSubMode==2) toneSpacing=4*4.375;
    if(m_nSubMode==3) toneSpacing=9*4.375;
    if(m_nSubMode==4) toneSpacing=18*4.375;
    if(m_nSubMode==5) toneSpacing=36*4.375;
    if(m_nSubMode==6) toneSpacing=72*4.375;
    request.symbols_length = NUM_JT4_SYMBOLS;
    request.frames_per_symbol = 2520.0*12000.0/11025.0;
    request.frequency_hz = ui->TxFreqSpinBox->value () - m_operatingFrequency.audioOffset ();
    request.tone_spacing = toneSpacing;
    dispatchTxRequest (request);
  }

  if (m_mode=="WSPR") {
    int nToneSpacing=1;
    if(m_config.x2ToneSpacing()) nToneSpacing=2;
    if(m_config.x4ToneSpacing()) nToneSpacing=4;
    request.symbols_length = NUM_WSPR_SYMBOLS;
    request.frames_per_symbol = 8192.0;
    request.frequency_hz = ui->TxFreqSpinBox->value() - 1.5 * 12000 / 8192;
    request.tone_spacing = m_toneSpacing*nToneSpacing;
    dispatchTxRequest (request);
  }

  if(m_mode=="Echo") {
    m_fDither=0.;
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
    if(astroDataEnabled () && m_astroController.dither ()) m_fDither = QRandomGenerator::global()->bounded(20.0) - 10.0; //Dither by +/- 10 Hz
#else
    if(astroDataEnabled () && m_astroController.dither ()) m_fDither = 20.0*(double(qrand())/RAND_MAX) - 10.0; //Dither by +/- 10 Hz
#endif

    unsigned int numEchoSymbols=6;
    double framesPerSymbol=4096;
    double freq=1500.0+m_fDither;
    double toneSpacing=0.0;

    if(!m_tune and (ui->rbEchoMessage->isChecked() or ui->rbEchoCW->isChecked())) {

      if(ui->rbEchoCW->isChecked()) {
        freq=1500.0;
        int ifreq=freq;
        auto const message = ui->leEchoMessage->text().toLatin1();
        gen_cw_wave_(message.constData(), &ifreq, foxcom_.wave, (FCL)message.size());
      } else {
        toneSpacing=ui->sbToneSpacing->value();
        int nsps4=4*framesPerSymbol;                           //48000 Hz sampling
        int nsym=numEchoSymbols;
        float fsample=48000.0;
        int nwave=nsym*nsps4;
        int icmplx=0;
        float f0=freq;
        genwave_(const_cast<int *>(itone),&nsym,&nsps4,&nwave,
             &fsample,&toneSpacing,&f0,&icmplx,foxcom_.wave,foxcom_.wave);
      }
      toneSpacing=-5.0;  //Flag Modulator to use precomputed foxcom_.wave[].
    }

    m_msEchoTxStart=QDateTime::currentMSecsSinceEpoch();
    request.symbols_length = numEchoSymbols;
    request.frames_per_symbol = framesPerSymbol;
    request.frequency_hz = freq;
    request.tone_spacing = toneSpacing;
    request.synchronize = false;
    dispatchTxRequest (request);
  }

// In auto-sequencing mode, stop after 5 transmissions of "73" message.
  if (m_bFastMode || m_bFast9) {
    if (autoSequenceActive ()) {
      if(m_ntx==5) {
        m_nTx73 += 1;
      } else {
        m_nTx73=0;
      }
    }
  }
}

void MainWindow::on_outAttenuation_valueChanged (int a)
{
  QString tt_str;
  qreal dBAttn {a / 10.};
  // Footswitch TX runs at the transmit drive, so slider moves during it
  // must not change the saved Tune power.
  bool const tuneDrive = m_tune && !m_footswitchPowerBypass;
  if (tuneDrive && m_config.pwrBandTuneMemory()) {
    tt_str = tr ("Tune drive ");
  } else {
    tt_str = tr ("Transmit drive ");
  }
  tt_str += (a ? QString::number (-dBAttn, 'f', 1) : "0.0") + " dB";
  if (ui->outAttenuation->hasFocus() && !m_block_pwr_tooltip) {
    QToolTip::showText (QCursor::pos (), tt_str, ui->outAttenuation);
  }
  auto const curBand = operatingBandName ();
  if (m_PwrBandSetOK && !tuneDrive && m_config.pwrBandTxMemory ()) {
    m_pwrBandTxMemory[curBand] = a; // remember our Tx pwr
  }
  if (m_PwrBandSetOK && tuneDrive && m_config.pwrBandTuneMemory()) {
    m_pwrBandTuneMemory[curBand] = a; // remember our Tune pwr
  }
  // Updating attenuation for tuning is done in stop_tuning
  if (m_tci_audio) {
    sync_tci_tx_volume ();
  } else {
    Q_EMIT outAttenuationChanged (dBAttn);
  }
}

void MainWindow::sync_tci_tx_volume (bool force)
{
  if (m_tci_audio) {
    Q_EMIT m_config.transceiver_txvolume (ui->outAttenuation->value () / 10., force);
  }
}

void MainWindow::on_actionShort_list_of_add_on_prefixes_and_suffixes_triggered()
{
  if (!m_prefixes) {
    m_prefixes.reset (new HelpTextWindow {tr ("Prefixes")
                                            , Radio::HelpText::prefixes(), {"Courier", 10}});
  }
  m_prefixes->showNormal();
  m_prefixes->raise ();
}

bool MainWindow::shortList(QString callsign) const
{
  int n=callsign.length();
  int i1=callsign.indexOf("/");
  Q_ASSERT(i1>0 and i1<n);
  QString t1=callsign.mid(0,i1);
  QString t2=callsign.mid(i1+1,n-i1-1);
  bool b=(m_pfx.contains(t1) or m_sfx.contains(t2));
  return b;
}

void MainWindow::pskSetLocal (QString const& rx_band)
{
  if (!m_config.spot_to_psk_reporter ()) return;

  // find the station row, if any, that matches the band we are on
  auto stations = m_config.stations ();
  auto matches = stations->match (stations->index (0, StationList::band_column)
                                  , Qt::DisplayRole
                                  , rx_band
                                  , 1
                                  , Qt::MatchExactly);
  QString antenna_description;
  if (!matches.isEmpty ()) {
    antenna_description = stations->index (matches.first ().row ()
                                           , StationList::description_column).data ().toString ();
  }
  // qDebug() << "To PSKreporter: local station details";
  QString rig_information = m_config.rig_name();
  if (rig_information == "None") rig_information = "No CAT control";
  if (rig_information == "Ham Radio Deluxe") rig_information = "N/A (HRD)";
  if (rig_information == "DX Lab Suite Commander") rig_information = "N/A (DXLab)";
  if (rig_information.contains("OmniRig")) rig_information = "N/A (OmniRig)";
  if (rig_information == "FLRig") rig_information = "N/A (FLRig)";
  if (rig_information.contains("TCI Cli")) rig_information = "N/A (TCI)";
  m_psk_Reporter.setLocalStation(m_config.my_callsign (), m_config.my_grid (), antenna_description, rig_information);
}

void MainWindow::transmitDisplay (bool transmitting)
{
  if (transmitting == m_transmitting) {
    if (transmitting) {
      ui->signal_meter_widget->setValue(0,0);
      if (m_monitoring && !ui->actionFull_Duplex_Mode->isChecked()) monitor (false);
      m_txing=true;
      QTimer::singleShot ((int(1000.0*m_TRperiod)), this, [=] {m_txing=false;});
      m_btxok=true;
    }

    auto QSY_allowed = !transmitting or m_config.tx_frequency_corrections_allowed () or
      !m_config.split_mode ();
    if (ui->cbHoldTxFreq->isChecked ()) {
      ui->TxFreqSpinBox->setEnabled (QSY_allowed);
      ui->pbT2R->setEnabled (QSY_allowed);
    }

    if (m_mode!="WSPR" and m_mode!="FST4W") {
      if(m_config.enable_VHF_features ()) {
        ui->TxFreqSpinBox->setEnabled (true);
      } else {
        ui->TxFreqSpinBox->setEnabled (QSY_allowed and !m_bFastMode);
        ui->pbR2T->setEnabled (QSY_allowed);
        ui->cbHoldTxFreq->setEnabled (QSY_allowed);
      }
    }

    // the following are always disallowed in transmit
    updateModeControlLock ();
  }
}

void MainWindow::on_sbFtol_valueChanged(int value)
{
  if (m_config.superFox() && m_specOp==SpecOp::HOUND && ui->sbFtol->value() > 100) {
    ui->sbFtol->setValue(100);
    return;
  }
  m_wideGraph->setTol (value);
  statusUpdate ();
  // save last used parameters
  QTimer::singleShot (200, this, [=] {
    if (m_mode=="FT8") m_settings->setValue ("Ftol_SF", ui->sbFtol->value());
    if (m_mode=="Q65") m_settings->setValue ("Ftol_Q65", ui->sbFtol->value());
    if (m_mode=="MSK144") m_settings->setValue ("Ftol_MSK144", ui->sbFtol->value());
    if (m_mode=="JT65") m_settings->setValue ("Ftol_JT65", ui->sbFtol->value ());
    if (m_mode=="JT4") m_settings->setValue ("Ftol_JT4", ui->sbFtol->value());
    if (m_mode=="JT9") m_settings->setValue ("Ftol_JT9", ui->sbFtol->value ());
  });
}

void::MainWindow::VHF_features_enabled(bool b)
{
  if(m_mode!="JT4" and m_mode!="JT65" and m_mode!="Q65") b=false;
  if(b and m_mode!="Q65" and (ui->actionInclude_averaging->isChecked() or
             ui->actionInclude_correlation->isChecked())) {
    ui->actionDeepestDecode->setChecked (true);
  }
  ui->actionInclude_averaging->setVisible (b);
  ui->actionInclude_correlation->setVisible (b && m_mode!="Q65");
  ui->actionMessage_averaging->setEnabled(b && (m_mode=="JT4" or m_mode=="JT65"));
  ui->actionEnable_AP_JT65->setVisible (b && m_mode=="JT65");

  if(!b && m_msgAvgWidget and (SpecOp::FOX != m_specOp) and !m_config.autoLog()) {
    if(m_msgAvgWidget->isVisible() and m_mode!="JT4" and m_mode!="JT9" and m_mode!="JT65") {
      m_msgAvgWidget->close();
    }
  }
}

void MainWindow::on_sbTR_valueChanged(int value)
{
  if (value != m_TRperiod) endQsoRepeat (QsoRepeatEnd::Superseded);
  //  if(!m_bFastMode and n>m_nSubMode) m_MinW=m_nSubMode;
  if(m_bFastMode or m_mode=="FreqCal" or m_mode=="FST4" or m_mode=="FST4W" or m_mode=="Q65") {
    if (value != m_TRperiod) cancelWaitAndCallForContextChange ();
    m_TRperiod = value;
    if (m_mode == "FST4" || m_mode == "FST4W" || m_mode=="Q65")
      {
        if (m_TRperiod < 60)
          {
            ui->lh_decodes_widget->setHeadings ("  UTC   dB   DT Freq    " + tr ("Message"));
            if (m_mode != "FST4W")
              {
                ui->rh_decodes_widget->setHeadings ("  UTC   dB   DT Freq    " + tr ("Message"));
              }
          }
        else
          {
            ui->lh_decodes_widget->setHeadings ("UTC   dB   DT Freq    " + tr ("Message"));
            if (m_mode != "FST4W")
              {
                ui->rh_decodes_widget->setHeadings ("UTC   dB   DT Freq    " + tr ("Message"));
              }
          }

       if ("Q65" == m_mode)
         {
           ui->sbSubmode->setMaximum (q65HighestSubmode (value));
         }
       }
    m_fastGraph->setTRPeriod (value);
    if (!m_modeSetupActive && rxFromRadio ())
      Q_EMIT m_config.transceiver_period(m_TRperiod);
    if (!m_tci_audio) {
      m_modulator->setTRPeriod(m_TRperiod); // TODO - not thread safe
      m_detector->setTRPeriod(m_TRperiod); // marshals to the audio thread
    }
    m_wideGraph->setPeriod (value, m_nsps);
    progressBar.setMaximum (value);
    if (m_mode == "FST4" || m_mode == "FST4W" || m_mode == "Q65" || m_mode == "FreqCal")
      fixStop ();
  }
  //  if(m_transmitting) on_stopTxButton_clicked();      //### Is this needed or desirable? ###
  if (m_mode=="FST4") chk_FST4_freq_range();
  on_sbSubmode_valueChanged(ui->sbSubmode->value());
  if (!m_modeSetupActive) synchronizeOperatingBandState (FrequencyChangeIntent::Observation);
  statusUpdate ();
  check_button_color();
  if (!programStart) QTimer::singleShot (1000, this, [=] {
    if (m_mode=="Q65") m_settings->setValue ("TRPeriod_Q65", ui->sbTR->value ());
    if (m_mode=="MSK144") {
      if (nominalRxBand ()=="2m") {
        m_msk144_tr2=ui->sbTR->value ();
        m_settings->setValue ("TRPeriod_MSK144_2m", ui->sbTR->value ());
      } else if (nominalRxBand ()=="6m" or nominalRxBand ()=="4m") {
        m_msk144_tr6=ui->sbTR->value ();
        m_settings->setValue ("TRPeriod_MSK144_6m", ui->sbTR->value ());
      } else {
        m_msk144_tr=ui->sbTR->value ();
        m_settings->setValue ("TRPeriod_MSK144", ui->sbTR->value ());
      }
    }
    if (m_mode=="FST4") m_settings->setValue ("TRPeriod_FST4", ui->sbTR->value ());
    if (m_mode=="JT9") m_settings->setValue ("TRPeriod", ui->sbTR->value ());
  });
}

void MainWindow::on_sbTR_FST4W_valueChanged(int value)
{
  on_sbTR_valueChanged(value);
  if (m_mode == "FST4W")
    {
      if (m_beaconTxController.active ())
        {
          processBeaconActions (m_beaconTxController.setPeriod (
            qRound64 (1000.0 * m_TRperiod)));
        }
      else
        {
          enterBeaconMode ();
        }
    }
}

QChar MainWindow::current_submode () const
{
  QChar submode {0};
  if (m_mode.contains (QRegularExpression {R"(^(JT65|JT9|JT4|Q65)$)"})
      && (m_config.enable_VHF_features () || "JT4" == m_mode || "Q65" == m_mode))
    {
      submode = QChar {static_cast<ushort> (m_nSubMode + 'A')};
    }
  return submode;
}

void MainWindow::on_sbSubmode_valueChanged(int n)
{
  m_nSubMode=n;
  m_wideGraph->setSubMode(m_nSubMode);
  auto submode = current_submode ();
  if (submode != QChar::Null) {
    QString t{m_mode + " " + submode};
    if(m_mode=="Q65") t=m_mode + "-" + QString::number(m_TRperiod) + submode;
    mode_label.setText (t);
  } else {
    mode_label.setText (m_mode);
  }
  if(m_mode=="Q65") {
    if(((m_nSubMode==5 && m_TRperiod==120.0) || (m_nSubMode==4 && m_TRperiod==60.0) || (m_nSubMode==3 && m_TRperiod==30.0) ||
        (m_nSubMode==2 && m_TRperiod==15.0)) && abs(ui->TxFreqSpinBox->value() - 700) > 15) {
      Theme::setState (ui->TxFreqSpinBox, State::Error);
    } else {
      Theme::setState (ui->TxFreqSpinBox, State::Normal);
    }
  }
  if(m_mode=="JT9") {
    if(m_nSubMode<4) {
      ui->cbFast9->setChecked(false);
      on_cbFast9_clicked(false);
      ui->cbFast9->setEnabled(false);
      setTrPeriodVisible(false);
      m_TRperiod=60.0;
    } else {
      if(!blocked) ui->cbFast9->setEnabled(true);
    }
    setTrPeriodVisible(m_bFast9);
    if(m_bFast9) ui->TxFreqSpinBox->setValue(700);
  }
  if(m_transmitting and m_bFast9 and m_nSubMode>=4) transmit (99.0);
  if (m_mode !="Q65") Theme::setState (ui->TxFreqSpinBox, State::Normal);
  statusUpdate ();
  check_button_color();
  // save last used parameters
  QTimer::singleShot (200, this, [=] {
    if (m_mode=="Q65") m_settings->setValue("SubMode_Q65",ui->sbSubmode->value());
    if (m_mode=="JT65") m_settings->setValue("SubMode_JT65",ui->sbSubmode->value());
    if (m_mode=="JT4") m_settings->setValue("SubMode_JT4",ui->sbSubmode->value());
    if (m_mode=="JT9") m_settings->setValue("SubMode",ui->sbSubmode->value());
  });
}


void MainWindow::on_cbSendMsg_toggled(bool b)
{
  if (!(m_config.superFox() && m_specOp==SpecOp::FOX))
    return; // don't do anything with slot values unless SuperFox mode
  if(b) {
    ui->sbNslots->setValue(2);
    m_Nslots=2;
  } else {
    ui->sbNslots->setValue(5);
    m_Nslots=5;
  }
}

void MainWindow::on_cbShMsgs_toggled(bool b)
{
  ui->cbTx6->setEnabled(b);
  m_bShMsgs=b;
  if(b) ui->cbSWL->setChecked(false);
  if(m_bShMsgs and (m_mode=="MSK144")) ui->rptSpinBox->setValue(1);
  int it0=itone[0];
  int ntx=m_ntx;
  m_lastCallsign.clear ();      // ensure Tx5 gets updated
  genStdMsgs(m_rpt);
  itone[0]=it0;
  if(ntx==1) ui->txrb1->setChecked(true);
  if(ntx==2) ui->txrb2->setChecked(true);
  if(ntx==3) ui->txrb3->setChecked(true);
  if(ntx==4) ui->txrb4->setChecked(true);
  if(ntx==5) ui->txrb5->setChecked(true);
  if(ntx==6) ui->txrb6->setChecked(true);
  QTimer::singleShot (200, this, [=] {
    if(m_mode=="MSK144") m_settings->setValue("ShMsgs_MSK144",m_bShMsgs);
    if(m_mode=="Q65") m_settings->setValue("ShMsgs_Q65",m_bShMsgs);
    if(m_mode=="JT65") m_settings->setValue("ShMsgs_JT65",m_bShMsgs);
    if(m_mode=="JT4") m_settings->setValue("ShMsgs_JT4",m_bShMsgs);
  });
}

void MainWindow::on_cbSWL_toggled(bool b)
{
  if(b) ui->cbShMsgs->setChecked(false);
}

void MainWindow::on_cbTx6_toggled(bool)
{
  genCQMsg ();
}

void MainWindow::on_rbFixedTone_toggled(bool b)
{
  ui->leEchoMessage->setEnabled(!b);
  ui->sbToneSpacing->setEnabled(!b);
}

void MainWindow::on_rbEchoMessage_toggled(bool b)
{
  ui->sbToneSpacing->setEnabled(b);
}

void MainWindow::on_rbEchoCW_toggled(bool b)
{
  ui->sbToneSpacing->setEnabled(!b);
}

void MainWindow::on_leEchoMessage_textChanged()
{
  QString t=ui->leEchoMessage->text().toUpper();
  ui->leEchoMessage->setText(t);
}


void MainWindow::notifyAcceptedUdpRequest ()
{
  notifyUdpWindow (*this, m_config.udpWindowToFront (), m_config.udpWindowRestore (),
                   [this] { QApplication::alert (this); });
}

// Takes a decoded CQ line and sets it up for reply
void MainWindow::replyToCQ (QTime time, qint32 snr, float delta_time, quint32 delta_frequency
                            , QString const& mode, QString const& message_text
                            , bool low_confidence, quint8 modifiers)
{
  QScopedValueRollback<bool> selectionContext {m_bDoubleClicked, false};
  auto const& time_string = time.toString ("~" == mode || "&" == mode || "+" == mode
                                           || (m_TRperiod < 60. && ("`" == mode || ":" == mode))
                                           ? "hhmmss" : "hhmm");
  auto message_line = QString {"%1 %2 %3 %4 %5 %6"}
    .arg (time_string)
    .arg (snr, 3)
    .arg (delta_time, 4, 'f', 1)
    .arg (delta_frequency, 4)
    .arg (mode, -2)
    .arg (message_text);
  DecodedText message {message_line, m_mode};
  auto const& fields = message.fields();
  if (fields.cq || fields.destination.section (' ', 0, 0) == "QRZ" || fields.exchange == "73"
      || fields.exchange == "RR73" || ui->cbHoldTxFreq->isChecked ()) {
    // a message we are willing to accept and auto reply to
    m_bDoubleClicked = true;
    }
  Qt::KeyboardModifiers kbmod {modifiers << 24};
  auto const snapshot = qsoReactionSnapshot (kbmod, DecodedMessageReaction::SelectionOrigin::Udp);
  auto const plan = DecodedMessageReaction::planProcessMessage (message, snapshot);
  auto const reacted = plan.disposition == DecodedMessageReaction::ReactionDisposition::Reacted;
  if (reacted)
    setBestSPArmed (false);
  else
    {
      LOG_DEBUG ("UDP Reply refused: " << plan.reason
                 << " time: " << time.toString ("hh:mm:ss.zzz") << " snr: " << snr
                 << " dt: " << delta_time << " df: " << delta_frequency
                 << " mode: " << mode << " message: \"" << message_text << '"'
                 << " low confidence: " << low_confidence << " modifiers: " << unsigned (modifiers));
    }
  auto const accepted = applyQsoReactionPlan (plan, message);
  if (reacted && accepted && kbmod != Qt::AltModifier && !m_hisCall.isEmpty ()
      && Radio::base_callsign (message.fields ().sender) == Radio::base_callsign (m_hisCall))
    releaseNoTxSelection ();
  tx_watchdog (false);
  if (reacted && accepted) notifyAcceptedUdpRequest ();
}

void MainWindow::locationChange (QString const& location)
{
  QString grid {location.trimmed ()};
  int len;

  // string 6 chars or fewer, interpret as a grid, or use with a 'GRID:' prefix
  if (grid.size () > 6) {
    if (grid.toUpper ().startsWith ("GRID:")) {
      grid = grid.mid (5).trimmed ();
    }
    else {
      // TODO - support any other formats, e.g. latlong? Or have that conversion done external to wsjtx
      return;
    }
  }
  if (MaidenheadLocatorValidator::Acceptable == MaidenheadLocatorValidator ().validate (grid, len)) {
//    qDebug() << "locationChange: Grid supplied is " << grid;
    if (m_config.my_grid () != grid) {
      m_config.set_location (grid);
      genStdMsgs (m_rpt, false);
      pskSetLocal (nominalRxBand ());
      statusUpdate ();
    }
  } else {
    qDebug() << "locationChange: Invalid grid " << grid;
  }
}

void MainWindow::replayDecodes ()
{
  // we accept this request even if the setting to accept UDP requests
  // is not checked

  if (!m_messageClient->begin_replay ())
    {
      return;
    }

  // attempt to parse the decoded text
  for (QTextBlock block = bandActivityDisplay ()->document ()->firstBlock (); block.isValid (); block = block.next ())
    {
      if (JttyReceiveLine::isJttyBlock (block)) continue;
      auto message = block.text ();
      message = message.left (message.indexOf (QChar::Nbsp)); // discard
                                                              // any
                                                              // appended info
      if (message.size() >= 4 && message.left (4) != "----")
        {
          auto const& parts = message.split (' ', SkipEmptyParts);
          if (parts.size () >= 5 && parts[3].contains ('.')) {
            postWSPRDecode (false, parts, m_diskData);
          } else {
            postDecode (false, message);
          }
      }
  }
  statusChanged ();
  m_messageClient->end_replay ();
}

void MainWindow::postDecode (bool is_new, QString const& message)
{
  if (no_decodes_to_UDP) return;  // Don't send decoded messages to messageClient after a band change
  if (filtered) return;           // Don't send filtered messages to messageClient
  if (message.contains("$VERIFY$")) return;   // Don't send SuperFox OTP messages to messageClient
  auto const& decode = message.trimmed ();
  auto const& parts = decode.left (22).split (' ', SkipEmptyParts);
  if (parts.size () >= 5)
    {
      auto has_seconds = parts[0].size () > 4;
      m_messageClient->decode (is_new
                               , QTime::fromString (parts[0], has_seconds ? "hhmmss" : "hhmm")
                               , parts[1].toInt ()
                               , parts[2].toFloat (), parts[3].toUInt (), parts[4]
                               , decode.mid (has_seconds ? 24 : 22)
                               , QChar {'?'} == decode.mid (has_seconds ? 24 + 36 : 22 + 36, 1)
                               , m_diskData);
    }
}

void MainWindow::postJttyText (qint64 message_id, QDateTime const& start, quint32 delta_frequency, qint32 snr
                              , QString const& text, bool complete, bool off_air)
{
  // Not gated on no_decodes_to_UDP: the receive controller sends only text heard on the current dial frequency.
  m_messageClient->jtty_text (message_id, start, delta_frequency, snr, text, complete, off_air);
}

void MainWindow::postWSPRDecode (bool is_new, QStringList parts, bool off_air)
{
  if (parts.size () < 8)
    {
      parts.insert (6, "");
    }
  m_messageClient->WSPR_decode (is_new, QTime::fromString (parts[0], "hhmm"), parts[1].toInt ()
                                , parts[2].toFloat (), Radio::frequency (parts[3].toDouble (), 6)
                                , parts[4].toInt (), parts[5], parts[6], parts[7].toInt ()
                                , off_air);
}

void MainWindow::networkError (QString const& e)
{
  if (m_splash && m_splash->isVisible ()) m_splash->hide ();
  if (MessageBox::Retry == MessageBox::warning_message (this, tr ("Network Error")
                                                        , tr ("Error: %1\nUDP server %2:%3")
                                                        .arg (e)
                                                        .arg (m_config.udp_server_name ())
                                                        .arg (m_config.udp_server_port ())
                                                        , QString {}
                                                        , MessageBox::Cancel | MessageBox::Retry
                                                        , MessageBox::Cancel))
    {
      // retry server lookup
      m_messageClient->set_server (m_config.udp_server_name (), m_config.udp_interface_names ());
    }
}

void MainWindow::on_syncSpinBox_valueChanged(int n)
{
  m_minSync=n;
}

void MainWindow::p1ReadFromStdout()                        //p1readFromStdout
{
  QString t1;
  while(p1.canReadLine()) {
    QString t(p1.readLine());
    if(ui->cbNoOwnCall->isChecked()) {
      if(t.contains(" " + m_config.my_callsign() + " ")) continue;
      if(t.contains(" <" + m_config.my_callsign() + "> ")) continue;
    }
    if(t.indexOf("<DecodeFinished>") >= 0) {
      if (m_wsprRecording) {
        WSPR_history(m_dialFreqRxWSPR, m_nWSPRdecodes);
        if(m_nWSPRdecodes==0 and ui->band_hopping_group_box->isChecked()) {
          t = " " + tr ("Receiving") + " " + m_mode + " ----------------------- " +
              m_config.bands ()->find (m_dialFreqRxWSPR);
          t=beacon_start_time (-m_TRperiod / 2) + ' ' + t.rightJustified (66, '-');
          bandActivityDisplay ()->insertText(t);
        }
        auto const result = m_nWSPRdecodes > 0 ? WsprRecording::Result::Decoded
                                               : WsprRecording::Result::NoDecodes;
        m_wsprRecording->finish (result);
      }
      ndecodes_label.setText(QString::number(m_nWSPRdecodes));
      m_nWSPRdecodes=0;
      ui->DecodeButton->setChecked (false);
      // Replayed spots must never reach WSPRnet.
      if(m_uploadWSPRSpots && m_config.is_transceiver_online() && m_wsprRecording) { // need working rig control
        // A replay rewrites wspr_spots.txt, so the timer uploads its own copy.
        auto const& dataDir = m_config.writeable_data_dir ();
        QFile::remove (dataDir.absoluteFilePath ("wspr_spots_pending.txt"));
        QFile::rename (dataDir.absoluteFilePath ("wspr_spots.txt"),
                       dataDir.absoluteFilePath ("wspr_spots_pending.txt"));
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        uploadTimer.start(QRandomGenerator::global ()->bounded (0, 20000)); // Upload delay
#else
        uploadTimer.start(20000 * qrand()/((double)RAND_MAX + 1.0)); // Upload delay
#endif
      } else {
        QFile f {QDir::toNativeSeparators (m_config.writeable_data_dir ().absoluteFilePath ("wspr_spots.txt"))};
        if (f.exists ()) f.remove ();
      }
      m_RxLog=0;
      m_startAnother=m_loopall;
      m_wsprRecording.reset ();
      endDecode (DecodeOwner::Wsprd);
    } else {
      int n=t.length();
      t=t.mid(0,n-2) + "                                                  ";
      t.remove(QRegularExpression("\\s+$", QRegularExpression::UseUnicodePropertiesOption));
      QStringList rxFields = t.split(QRegularExpression("\\s+", QRegularExpression::UseUnicodePropertiesOption));
      QString rxLine;
      QString grid="";
      QString wsprCall;
      if ( rxFields.count() == 8 ) {
          wsprCall = rxFields.at (5);
          rxLine = QString("%1 %2 %3 %4 %5   %6  %7  %8")
                  .arg(rxFields.at(0), 4)
                  .arg(rxFields.at(1), 4)
                  .arg(rxFields.at(2), 5)
                  .arg(rxFields.at(3), 11)
                  .arg(rxFields.at(4), 4)
                  .arg(rxFields.at(5).leftJustified (12))
                  .arg(rxFields.at(6), -6)
                  .arg(rxFields.at(7), 3);
          postWSPRDecode (true, rxFields, !m_wsprRecording);
          grid = rxFields.at(6);
      } else if ( rxFields.count() == 7 ) { // Type 2 message
          wsprCall = rxFields.at (5);
          rxLine = QString("%1 %2 %3 %4 %5   %6  %7  %8")
                  .arg(rxFields.at(0), 4)
                  .arg(rxFields.at(1), 4)
                  .arg(rxFields.at(2), 5)
                  .arg(rxFields.at(3), 11)
                  .arg(rxFields.at(4), 4)
                  .arg(rxFields.at(5).leftJustified (12))
                  .arg("", -6)
                  .arg(rxFields.at(6), 3);
          postWSPRDecode (true, rxFields, !m_wsprRecording);
      } else {
          rxLine = t;
      }
      if (!wsprCall.isEmpty () && isStationHidden (wsprCall)
          && !isActiveQsoPartner (wsprCall) && !ui->cbBypass->isChecked ()) {
        continue;
      }
      if(grid!="") {
        double utch=0.0;
        int nAz,nEl,nDmiles,nDkm,nHotAz,nHotABetter;
        azdist_(const_cast <char *> ((m_config.my_grid () + "      ").left (6).toLatin1 ().constData ()),
                const_cast <char *> ((grid + "      ").left (6).toLatin1 ().constData ()),&utch,
                &nAz,&nEl,&nDmiles,&nDkm,&nHotAz,&nHotABetter,(FCL)6,(FCL)6);
        QString t1;
        if(m_config.miles()) {
          t1 = t1.asprintf("%7d",nDmiles);
        } else {
          t1 = t1.asprintf("%7d",nDkm);
        }
        rxLine += t1;
      }

      if (rxLine.left (4) != m_wsprPeriod) {
        bandActivityDisplay ()->new_period ();
        if (m_config.insert_blank ()) {
          QString band;
          Frequency f=1000000.0*rxFields.at(3).toDouble()+0.5;
          band = ' ' + m_config.bands ()->find (f);
          m_dateTimeSeqStart = qt_truncate_date_time_to (QDateTime::currentDateTimeUtc (), m_TRperiod * 1.e3);
          if (m_config.detailed_blank()) {
            if (m_config.DXCC()) {
              bandActivityDisplay ()->insertLineSpacer ("------------ " + m_dateTimeSeqStart.toString("yyyy-MM-dd - hh:mm:ss' UTC - '") + band + " - " + m_mode + " --------------");
            } else {
              bandActivityDisplay ()->insertLineSpacer ("------------ " + m_dateTimeSeqStart.toString("yyyy-MM-dd - hh:mm:ss' UTC - '") + band + " - " + m_mode);
            }
          } else {
            bandActivityDisplay ()->insertLineSpacer (band.rightJustified  (71, '-'));
          }
        }
        m_wsprPeriod = rxLine.left(4);
      }
      m_nWSPRdecodes += 1;
      bandActivityDisplay ()->insertText(rxLine);
    }
  ui->lh_decodes_widget->restoreHorizontalScroll ();
  }
}

QString MainWindow::beacon_start_time (int n)
{
  auto bt = qt_truncate_date_time_to (QDateTime::currentDateTimeUtc ().addSecs (n), m_TRperiod * 1.e3);
  if (m_TRperiod < 60.)
    {
      return bt.toString ("HHmmss");
    }
  else
    {
      return bt.toString ("HHmm");
    }
}

void MainWindow::WSPR_history(Frequency dialFreq, int ndecodes)
{
  QDateTime t=QDateTime::currentDateTimeUtc().addSecs(-60);
  QString t1=t.toString("yyMMdd");
  QString t2=beacon_start_time (-m_TRperiod / 2);
  QString t3;
  t3 = t3.asprintf("%13.6f",0.000001*dialFreq);
  if(ndecodes<0) {
    t1=t1 + " " + t2 + t3 + "  T";
  } else {
    QString t4;
    t4 = t4.asprintf("%4d",ndecodes);
    t1=t1 + " " + t2 + t3 + "  R" + t4;
  }
  QFile f {m_config.writeable_data_dir ().absoluteFilePath ("WSPR_history.txt")};
  if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
    QTextStream out(&f);
    out << t1
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        << Qt::endl
#else
        << endl
#endif
      ;
    f.close();
  } else {
    MessageBox::warning_message (this, tr ("File Error")
                                 , tr ("Cannot open \"%1\" for append: %2")
                                 .arg (f.fileName ()).arg (f.errorString ()));
  }
}

void MainWindow::uploadWSPRSpots (bool direct_post, QString const& decode_text)
{
  // do not spot if disabled, replays, or if rig control not working
  if(!m_uploadWSPRSpots || m_diskData || !m_config.is_transceiver_online ()) return;
  QString rfreq = QString("%1").arg((m_dialFreqRxWSPR + 1500) / 1e6, 0, 'f', 6);
  QString tfreq = QString("%1").arg((m_dialFreqRxWSPR +
                        ui->TxFreqSpinBox->value()) / 1e6, 0, 'f', 6);
  auto pct = QString::number (ui->autoButton->isChecked () ? ui->sbTxPercent->value () : 0);
  if (direct_post)
    {
      // Queue an FST4W spot, or flush queued FST4W spots after the decode cycle.
      wsprNet->post (m_config.my_callsign (), m_config.my_grid (), rfreq, tfreq,
                     m_mode, m_TRperiod, pct,
                     QString::number (m_dBm), version (), decode_text);
    }
  else
    {
      // queues spots for each decode in the batch set aside at <DecodeFinished>
      wsprNet->upload (m_config.my_callsign (), m_config.my_grid (), rfreq, tfreq,
                       m_mode, m_TRperiod, pct,
                       QString::number (m_dBm), version (),
                       m_config.writeable_data_dir ().absoluteFilePath ("wspr_spots_pending.txt"));
    }
}

void MainWindow::uploadResponse(QString const& response)
{
  if (response != "done") {
    qDebug () << "WSPRnet.org status:" << response;
  }
}

void MainWindow::on_TxPowerComboBox_currentIndexChanged(int index)
{
  m_dBm = ui->TxPowerComboBox->itemData (index).toInt ();
}

void MainWindow::on_cbUploadWSPR_Spots_toggled(bool b)
{
  m_uploadWSPRSpots=b;
}

void MainWindow::on_WSPRfreqSpinBox_valueChanged(int n)
{
  ui->TxFreqSpinBox->setValue(n);
}

void MainWindow::on_sbFST4W_RxFreq_valueChanged(int n)
{
  if (m_mode == "FST4W") m_wideGraph->setRxFreq(n);
  statusUpdate ();
}

void MainWindow::on_sbFST4W_FTol_valueChanged(int n)
{
  ui->sbFST4W_RxFreq->setSingleStep(n);
  m_wideGraph->setTol(n);
  statusUpdate ();
}


BeaconTx::RoundRobinPolicy MainWindow::beaconRoundRobinPolicy () const
{
  if (m_mode != "FST4W") return BeaconTx::RoundRobinPolicy::random ();
  return configuredRoundRobinPolicy ();
}

BeaconTx::RoundRobinPolicy MainWindow::configuredRoundRobinPolicy () const
{
  return RoundRobinSelection::policy (*ui->RoundRobin);
}

void MainWindow::enterBeaconMode ()
{
  processBeaconActions (m_beaconTxController.enterMode (
    qRound64 (1000.0 * m_TRperiod), beaconRoundRobinPolicy ()));
  m_beaconTxController.setAutoEnabled (m_auto, false);
  processBeaconActions (m_beaconTxController.setTxNext (
    ui->pbTxNext->isEnabled () && ui->pbTxNext->isChecked ()));
}

BeaconTx::ScheduleProposal MainWindow::beaconScheduleProposal ()
{
  auto const bandHopping = m_config.is_transceiver_online ()
    && !m_config.is_dummy_rig () && ui->band_hopping_group_box->isChecked ();
  if (bandHopping)
    {
      BeaconTx::ScheduleProposal proposal;
      auto const hop = m_WSPR_band_hopping.next_hop (m_auto);
      proposal.disposition = hop.tx_next_
        ? BeaconTx::Disposition::Transmit : BeaconTx::Disposition::Receive;
      proposal.source = BeaconTx::PlanSource::BandHop;
      proposal.hasHoppingProposal = true;
      proposal.hopping.frequenciesIndex = hop.frequencies_index_;
      proposal.hopping.tuneRequired = hop.tune_required_;
      proposal.hopping.periodName = hop.period_name_.toStdString ();
      return proposal;
    }
  BeaconTx::ScheduleProposal proposal;
  proposal.disposition = m_WSPR_band_hopping.next_is_tx (m_mode=="FST4W")
    ? BeaconTx::Disposition::Transmit : BeaconTx::Disposition::Receive;
  proposal.source = BeaconTx::PlanSource::Percentage;
  return proposal;
}

bool MainWindow::applyBeaconBandChange (BeaconTx::HoppingProposal const& proposal)
{
  band_hopping_label.setText (QString::fromStdString (proposal.periodName));
  if (proposal.frequenciesIndex < 0) return true;
  if (!nominalFrequencyChangeAllowed (FrequencyRequestOrigin::Automatic)) return false;

  Frequency frequency;
  if (!workingFrequencyAt (proposal.frequenciesIndex, frequency)) return false;
  ui->bandComboBox->setCurrentIndex (proposal.frequenciesIndex);
  if (!requestBandChange (frequency, FrequencyRequestOrigin::Automatic)) return false;

  setXIT (ui->TxFreqSpinBox->value ());
  m_wideGraph->setRxBand (m_config.bands ()->find (frequency));
  auto band = m_config.bands ()->find (m_operatingFrequency.rx ()).remove ('m');
#if defined(Q_OS_WIN)
  p3.start("CMD", QStringList {"/C", "user_hardware", band});
#else
  p3.start("/bin/sh", QStringList {"-c", "user_hardware \"$1\"", "sh", band});
#endif
  return true;
}

// Applies controller intents at the UI/rig boundary. Follow-up actions are
// appended so each external result re-enters the controller before another
// effect is applied.
void MainWindow::processBeaconActions (BeaconTx::Controller::Actions actions)
{
  for (std::size_t index = 0; index < actions.size (); ++index)
    {
      auto const action = actions[index];
      BeaconTx::Controller::Actions followup;
      switch (action.kind)
        {
        case BeaconTx::ActionKind::SetTransmitWindow:
          m_bTxTime = action.enabled;
          break;
        case BeaconTx::ActionKind::RequestScheduleProposal:
          followup = m_beaconTxController.proposalDelivered (
            action.planId, beaconScheduleProposal ());
          break;
        case BeaconTx::ActionKind::ApplyBandChange:
          followup = m_beaconTxController.bandChangeOutcome (
            action.planId, applyBeaconBandChange (action.hopping));
          break;
        case BeaconTx::ActionKind::StartAutomaticTune:
          // Nothing starts the tune while Tx is refused, so the controller must not wait for it.
          if (m_config.radio_mode_yielded () || m_config.tx_start_held ()) break;
          followup = m_beaconTxController.tuneStarted (
            BeaconTx::TuneKind::Automatic, action.planId);
          if (m_beaconTxController.tuneKind () == BeaconTx::TuneKind::Automatic
              && m_beaconTxController.tunePlanId () == action.planId)
            {
              setTuneEnabled (true, TxControlOrigin::Automatic);
              tuneATU_Timer.start (2500);
            }
          break;
        case BeaconTx::ActionKind::RestoreAuto:
          {
            if (m_config.radio_mode_yielded ()) break;
            QSignalBlocker const blocker {ui->autoButton};
            ui->autoButton->setChecked (true);
            m_auto = true;
          }
          break;
        case BeaconTx::ActionKind::ClearTxNextUi:
          {
            QSignalBlocker const blocker {ui->pbTxNext};
            ui->pbTxNext->setChecked (false);
          }
          break;
        case BeaconTx::ActionKind::RecordBeaconTransmission:
          WSPR_history (m_operatingFrequency.rx (), -1);
          m_wideGraph->setWSPRtransmitted ();
          break;
        }
      actions.insert (actions.end (), followup.begin (), followup.end ());
    }
}

void MainWindow::astroUpdate ()
{
  if (astroDataEnabled ()) {
    // no Doppler correction while CTRL pressed allows manual tuning
    if (Qt::ControlModifier & QApplication::queryKeyboardModifiers ()) return;
    if (m_tci && (operatingBand ().isEmpty ())) {
      qDebug() << "TCI Mode and OOB so rig-frequency correction is skipped\n";
      return;
    }

    bool const echoMode = m_mode == "Echo";
    bool const useOwnPath = echoMode && !m_diskData ? m_echoRun.useOwnPath (m_auto) : m_auto;
    auto correction = m_astroController.astroUpdate(guiUtcNow (),
         m_config.my_grid(), m_hisGrid, m_config.has_precise_home_coordinates (),
         m_config.home_latitude (), m_config.home_longitude (),
         m_operatingFrequency.rx (), echoMode, m_transmitting, useOwnPath,
         !m_config.tx_frequency_corrections_allowed (),m_TRperiod);
    m_fDop=correction.dop;
    m_fSpread=correction.width;
    m_tEcho=correction.techo;

    bool const audioCorrectionAllowed = !m_transmitting || m_config.tx_frequency_corrections_allowed ();
    if (!m_astroController.doppler_tracking ()) {
      // We are not using RF Doppler correction
      if (audioCorrectionAllowed) m_fAudioShift=m_fDop;
      m_operatingFrequency.setDesiredCorrection (0, 0);
      reapplyCurrentRigFrequencyCorrection ();
      return;
    } else if (m_astroController.DopplerMethod ()==10) {  // else if added for enableShift fx
      // We are not using RF Doppler correction
      if (audioCorrectionAllowed) m_fAudioShift=m_fDop;
    }

    if ((m_monitoring || m_transmitting)
        && m_operatingFrequency.rx () >= 21000000          // No Doppler correction below 15m
        && m_config.split_mode ())            // Doppler correcion needs split mode
      {
        // adjust for rig resolution
        if (m_config.transceiver_resolution () > 2)
          {
            correction.rx = (correction.rx + 50) / 100 * 100;
            correction.tx = (correction.tx + 50) / 100 * 100;
          }
        else if (m_config.transceiver_resolution () > 1)
          {
            correction.rx = (correction.rx + 10) / 20 * 20;
            correction.tx = (correction.tx + 10) / 20 * 20;
          }
        else if (m_config.transceiver_resolution () > 0)
          {
            correction.rx = (correction.rx + 5) / 10 * 10;
            correction.tx = (correction.tx + 5) / 10 * 10;
          }
        else if (m_config.transceiver_resolution () < -2)
          {
            correction.rx = correction.rx / 100 * 100;
            correction.tx = correction.tx / 100 * 100;
          }
        else if (m_config.transceiver_resolution () < -1)
          {
            correction.rx = correction.rx / 20 * 20;
            correction.tx = correction.tx / 20 * 20;
          }
        else if (m_config.transceiver_resolution () < 0)
          {
            correction.rx = correction.rx / 10 * 10;
            correction.tx = correction.tx / 10 * 10;
          }
        auto desired = correction;
        if (m_reverse_Doppler) desired.reverse ();
        m_operatingFrequency.setDesiredCorrection (desired.rx, desired.tx);
      } else {
        m_operatingFrequency.setDesiredCorrection (0, 0);
      }
    if(!(m_tci && inSettings)) reapplyCurrentRigFrequencyCorrection ();
    if (audioCorrectionAllowed) m_fAudioShift=m_fDop - correction.rx;
  }
}

RigFrequencyChangePolicy::Activity MainWindow::rigFrequencyActivity () const
{
  return {
    g_iptt == 1,
    m_tx_when_ready,
    m_transmitting,
    m_tune,
    m_jttyTxLifecycle.active (),
    ptt1Timer.isActive (),
    ptt0Timer.isActive (),
    m_rigState.ptt (),
    m_rigState.tune ()
  };
}

RigFrequencyChangePolicy::Decision MainWindow::rigFrequencyChangeDecision (
  RigFrequencyChangePolicy::ChangeKind kind) const
{
  return RigFrequencyChangePolicy::evaluate (
    kind, rigFrequencyActivity (), m_config.tx_frequency_corrections_allowed ());
}

bool MainWindow::nominalFrequencyChangeAllowed (FrequencyRequestOrigin origin)
{
  auto const decision = rigFrequencyChangeDecision (
    RigFrequencyChangePolicy::ChangeKind::NominalQsy);
  if (!decision.allowed && origin == FrequencyRequestOrigin::User)
    {
      statusBar ()->showMessage (
        tr ("Stop transmitting or tuning before changing the dial frequency."), 5000);
    }
  return decision.allowed;
}

OperatingFrequency::Context MainWindow::operatingFrequencyContext () const
{
  // Restoring a dial the radio's reported ranges exclude would only be refused,
  // and a refusal closes rig control: do not send it.
  bool const reachable = !m_config.rig_cannot_tune (m_operatingFrequency.rx ())
    && !m_config.rig_cannot_tune (m_operatingFrequency.remembered ());
  return {m_monitoring, !m_transmitting && !m_wav_load_coordinator.isLoading (),
          !m_config.monitor_off_at_startup (), m_config.monitor_last_used (), m_mode == "Echo",
          m_rigState.ptt (), m_rigState.split (), reachable, monitorInputAvailable (), m_config.is_dummy_rig (), m_config.iq_audio ()};
}

bool MainWindow::dispatchNominalFrequency (RigFrequency::Request const& request,
                                           FrequencyRequestOrigin origin,
                                           bool monitoring)
{
  if (!nominalFrequencyChangeAllowed (origin)) return false;
  auto const accepted = !((monitoring || m_transmitting) && m_config.transceiver_online ())
    || m_config.request_frequency (request, RigFrequencyChangePolicy::ChangeKind::NominalQsy);
  if (!accepted && origin == FrequencyRequestOrigin::User)
    {
      statusBar ()->showMessage (
        tr ("Stop transmitting or tuning before changing the dial frequency."), 5000);
    }
  return accepted;
}

bool MainWindow::requestNominalFrequencyChange (Frequency frequency,
                                                FrequencyRequestOrigin origin)
{
  if (!tryRequestNominalFrequencyChange (frequency, origin, m_monitoring)) return false;
  noteDialChosen (frequency, origin);
  m_pendingModeRetune.cancel ();
  synchronizeOperatingBandState (FrequencyChangeIntent::NominalRequest);
  iqCenterFollowDial ();                 // an IQ center the new dial leaves uncovered follows it now, not at the next tick
  return true;
}

bool MainWindow::tryRequestNominalFrequencyChange (Frequency frequency,
                                                   FrequencyRequestOrigin origin, bool monitoring)
{
  if (!nominalFrequencyChangeAllowed (origin)) return false;
  if (origin == FrequencyRequestOrigin::User && m_config.radio_mode_yielded ()
      && !m_config.prepare_radio_mode ()) return false;
  auto const dispatch = (monitoring || m_transmitting) && m_config.transceiver_online ();
  m_operatingFrequency.setConnectionGeneration (m_config.frequency_generation (), dispatch);
  if (!m_operatingFrequency.requestNominal (frequency,
        [this, origin, monitoring] (RigFrequency::Request const& request) {
          return dispatchNominalFrequency (request, origin, monitoring);
        }, dispatch)) return false;

  genCQMsg ();
  return true;
}

bool MainWindow::stationOffsetChanged (StationList const& stations_before) const
{
  auto const dial = m_operatingFrequency.rx ();
  return dial && m_config.stations ()->offset (dial) != stations_before.offset (dial);
}

bool MainWindow::reapplyDialAfterStationOffsetChange (StationList const& stations_before)
{
  if (!stationOffsetChanged (stations_before)) return false;
  m_config.hold_tx_for_station_offset ();
  auto const sent = resendHeldDial ();
  updateRadioModeStatus ();
  return sent;
}

// Without Monitor the radio is left alone until the operator wants to transmit. Echo never monitors
// but its dial drives the radio all the same, and a request that is being retried is replaced.
bool MainWindow::resendHeldDial (bool transmitting_requested)
{
  bool const other_dial = m_config.refused_rx_frequency () && m_operatingFrequency.outstandingRxOutdated ();
  if (!(m_config.dial_resend_needed () || other_dial) || m_config.rig_restore_hold ()
      || !(transmitting_requested ? m_config.transceiver_online () : m_config.is_transceiver_online ())
      || !(transmitting_requested || m_monitoring || m_mode == "Echo" || other_dial || m_config.replaces_retry ())) return false;
  if (m_config.radio_mode_yielded () && !(transmitting_requested && m_config.prepare_radio_mode ())) return false;
  m_operatingFrequency.setConnectionGeneration (m_config.frequency_generation ());
  if (!m_operatingFrequency.reapplyRx ([this] (RigFrequency::Request const& request) {
        return dispatchNominalFrequency (request, FrequencyRequestOrigin::Automatic, true);
      })) return false;
  m_config.resend_tx_frequency ();
  if (transmitting_requested)
    showStatusWarning (tr ("The frequency is being sent to the radio. Try again in a moment."));
  return true;
}

bool MainWindow::reapplyCurrentRigFrequencyCorrection ()
{
  if (m_config.radio_mode_yielded ()) return false;
  auto const kind = RigFrequencyChangePolicy::ChangeKind::TxPathCorrection;
  auto const activity = rigFrequencyActivity ();
  if (!RigFrequencyChangePolicy::evaluate (
        kind, activity, m_config.tx_frequency_corrections_allowed ()).allowed) return false;
  if ((m_monitoring || m_transmitting) && m_config.is_transceiver_online ()) {
    m_operatingFrequency.setConnectionGeneration (m_config.frequency_generation ());
    auto const path = m_transmitting && m_config.split_mode ()
      && !(m_config.superFox () && m_specOp == SpecOp::FOX)
      ? RigFrequency::Path::Tx : RigFrequency::Path::Rx;
    return m_operatingFrequency.applyCorrection (
      path, activity, m_config.tx_frequency_corrections_allowed (),
      [this] (RigFrequency::Request const& request) {
        return m_config.request_frequency (request, kind);
      });
  }
  return true;
}

void MainWindow::fastPick(int x0, int x1, int y)
{
  float pixPerSecond=12000.0/512.0;
  if(m_TRperiod<30.0) pixPerSecond=12000.0/256.0;
  if(m_mode!="MSK144") return;
  if(!decoderBusy ()) {
    dec_data.params.newdat=0;
    dec_data.params.nagain=1;
    m_nPick=1;
    if(y > 120) m_nPick=2;
    m_t0Pick=x0/pixPerSecond;
    m_t1Pick=x1/pixPerSecond;
    m_dataAvailable=true;
    decode();
  }
}

void MainWindow::on_actionMeasure_reference_spectrum_triggered()
{
  if(!m_monitoring) setMonitorEnabled (true);
  m_bRefSpec=true;
  m_refSpecSecondsRemaining=ReferenceSpectrumMeasureSeconds;
  statusBar()->showMessage(tr("Measuring reference spectrum: %1 s remaining")
                           .arg(m_refSpecSecondsRemaining));
  m_refSpecTimer.start();
}

void MainWindow::finishReferenceSpectrumMeasurement(bool notify)
{
  if(!m_bRefSpec) return;

  m_refSpecTimer.stop();
  m_refSpecSecondsRemaining=0;
  bool const refspec_available {
    QFile::exists(m_config.writeable_data_dir ().absoluteFilePath ("refspec.dat"))};
  m_wideGraph->setReferenceSpectrumAvailable(refspec_available);
  m_bRefSpec=false;

  QString const message {
    refspec_available
      ? (notify
          ? tr("Reference spectrum measurement stopped; Ref Spec is available")
          : tr("Reference spectrum saved; Ref Spec is available"))
      : tr("Reference spectrum measurement stopped; no reference spectrum is available")};
  statusBar()->showMessage(message, 5000);

  if(notify) {
    MessageBox::information_message (this, message);
  }
}

void MainWindow::updateReferenceSpectrumCountdown()
{
  if(!m_bRefSpec) {
    m_refSpecTimer.stop();
    m_refSpecSecondsRemaining=0;
    return;
  }

  --m_refSpecSecondsRemaining;
  if(m_refSpecSecondsRemaining <= 0) {
    finishReferenceSpectrumMeasurement(false);
    return;
  }

  statusBar()->showMessage(tr("Measuring reference spectrum: %1 s remaining")
                           .arg(m_refSpecSecondsRemaining));
}

void MainWindow::on_actionMeasure_phase_response_triggered()
{
  if(m_bTrain) {
    m_bTrain=false;
    MessageBox::information_message (this, tr ("Phase Training Disabled"));
  } else {
    m_bTrain=true;
    MessageBox::information_message (this, tr ("Phase Training Enabled"));
  }
}

void MainWindow::on_actionErase_reference_spectrum_triggered()
{
  QFile refspec_file {m_config.writeable_data_dir ().absoluteFilePath ("refspec.dat")};
  bool refspec_available {false};
  if (refspec_file.exists () and !refspec_file.remove ()) {
    refspec_available = refspec_file.exists ();
    MessageBox::warning_message (this, tr ("File Error"),
                                 tr ("Cannot remove \"%1\": %2")
                                 .arg (refspec_file.fileName (), refspec_file.errorString ()));
  }
  if (m_wideGraph) m_wideGraph->clearReferenceSpectrum (refspec_available);
  m_bUseRef=false;
  m_bClearRefSpec=true;
}

void MainWindow::freqCalStep()
{
  auto const frequencies = m_config.frequencies ();
  auto const audio = ui->RxFreqSpinBox->value ();
  // At most one pass over the list, so out-of-range references cannot loop.
  int entries = 0;
  for (auto entry = frequencies->begin (); entry != frequencies->end (); ++entry) ++entries;

  auto next = m_frequency_list_fcal_iter;
  for (; entries > 0; --entries) {
    if (next == frequencies->end () || ++next == frequencies->end ()) {
      next = frequencies->begin ();
    }
    auto const dial = OperatingBand::calibrationDial (next->frequency_, audio);
    if (!dial || m_config.rig_cannot_tune (*dial)) continue;
    if (requestNominalFrequencyChange (*dial, FrequencyRequestOrigin::Automatic)) {
      m_frequency_list_fcal_iter = next;
    }
    return;
  }
  if (next != frequencies->end ()) {
    statusBar ()->showMessage (tr ("No FreqCal reference is within the radio's range (check Ignore range to use them)."), 10000);
  }
}

void MainWindow::on_sbCQTxFreq_valueChanged(int)
{
  setXIT (ui->TxFreqSpinBox->value ());
}

void MainWindow::on_cbCQTx_toggled(bool b)
{
  ui->sbCQTxFreq->setEnabled(b);
  genCQMsg();
  if(b) {
    ui->txrb6->setChecked(true);
    m_ntx=6;
    m_QSOProgress = CALLING;
  }
  reapplyCurrentRigFrequencyCorrection ();
  setXIT (ui->TxFreqSpinBox->value ());
}

void MainWindow::statusUpdate () const
{
  if (!ui || m_block_udp_status_updates) return;
  auto submode = current_submode ();
  auto ftol = ui->sbFtol->value ();
  if ("FST4W" == m_mode)
    {
      ftol = ui->sbFST4W_FTol->value ();
    }
  else if (!(operatingControl (ModeUiControl::FrequencyTolerance) && ui->sbFtol->isEnabled ()))
    {
      ftol = quint32_max;
    }
  auto tr_period = ui->sbTR->value ();
  auto rx_frequency = ui->RxFreqSpinBox->value ();
  if ("FST4W" == m_mode)
    {
      tr_period = ui->sbTR_FST4W->value ();
      rx_frequency = ui->sbFST4W_RxFreq->value ();
    }
  else if (!(operatingControl (ModeUiControl::TrPeriod) && ui->sbTR->isEnabled ()))
    {
      tr_period = quint32_max;
    }
  m_messageClient->status_update (m_operatingFrequency.rx (), m_mode, m_hisCall,
                                  QString::number (ui->rptSpinBox->value ()),
                                  m_mode, ui->autoButton->isChecked (),
                                  m_transmitting, decoderBusy (),
                                  rx_frequency, ui->TxFreqSpinBox->value (),
                                  m_config.my_callsign (), m_config.my_grid (),
                                  m_hisGrid, m_tx_watchdog,
                                  submode != QChar::Null ? QString {submode} : QString {}, m_bFastMode,
                                  static_cast<quint8> (m_specOp),
                                  ftol, tr_period, m_multi_settings->configuration_name (),
                                  m_currentMessage);
}

void MainWindow::childEvent (QChildEvent * e)
{
  if (e->child ()->isWidgetType ())
    {
      switch (e->type ())
        {
        case QEvent::ChildAdded: add_child_to_event_filter (e->child ()); break;
        case QEvent::ChildRemoved: remove_child_from_event_filter (e->child ()); break;
        default: break;
        }
    }
  QMainWindow::childEvent (e);
}

// add widget and any child widgets to our event filter so that we can
// take action on key press ad mouse press events anywhere in the main window
void MainWindow::add_child_to_event_filter (QObject * target)
{
  if (target && target->isWidgetType ())
    {
      target->installEventFilter (this);
    }
  auto const& children = target->children ();
  for (auto iter = children.begin (); iter != children.end (); ++iter)
    {
      add_child_to_event_filter (*iter);
    }
}

// recursively remove widget and any child widgets from our event filter
void MainWindow::remove_child_from_event_filter (QObject * target)
{
  auto const& children = target->children ();
  for (auto iter = children.begin (); iter != children.end (); ++iter)
    {
      remove_child_from_event_filter (*iter);
    }
  if (target && target->isWidgetType ())
    {
      target->removeEventFilter (this);
    }
}

void MainWindow::tx_watchdog (bool triggered)
{
  auto prior = m_tx_watchdog;
  m_tx_watchdog = triggered;
  if (triggered)
    {
      noteTxStopReason (TxEvidence::TxStopReason::Watchdog);
      m_bTxTime=false;
      if (m_tune) stop_tuning ();
      if (!prior && wait_and_call) disarmWaitAndCall ();
      if (m_auto) auto_tx_mode (false);
      // Highlight watchdog label red when watchdog stops TXing, and keep the value
      if ((m_config.watchdog () && m_mode!="WSPR" && m_mode!="FST4W") && !m_config.button_coloring_disabled()) {
        Theme::setState (&watchdog_label, State::Error);
        watchdog_label.setText (tr (" WD:0m "));
      }
      Theme::setState (&tx_status_label, State::Error);
      tx_status_label.setText (tr (" Runaway Tx watchdog "));
      QApplication::alert (this);
      if (SpecOp::HOUND == m_specOp) selectTxNextMessage(1);
      if (m_jttyTxLifecycle.active ()) stopTx ();
#ifdef WIN32
      finalizeMmttyExternalAbort ();
#endif
    }
  else
    {
      m_idleMinutes = 0;
      update_watchdog_label ();
    }
  if (prior != triggered) statusUpdate ();
}

void MainWindow::update_watchdog_label ()
{
  if (!m_auto) m_idleMinutes = 0;   // No countdown unless Enable Tx is active (important for Wait & Call)
  if (m_config.watchdog () && m_mode!="WSPR" && m_mode!="FST4W")
    {
      watchdog_label.setText (tr (" WD:%1m ").arg (m_config.watchdog () - m_idleMinutes));
      watchdog_label.setVisible (true);
      // Highlight watchdog label yellow when there is less than one minute left
      if (normalWatchdogWarningActive ())
        Theme::setState (&watchdog_label, State::Warning);
      if (m_config.watchdog() - m_idleMinutes > 1) Theme::setState (&watchdog_label, State::Normal);
    }
  else
    {
      watchdog_label.setText (QString {});
      watchdog_label.setVisible (false);
    }
}

bool MainWindow::normalWatchdogWarningActive () const
{
  return m_config.watchdog () && m_mode != "WSPR" && m_mode != "FST4W"
    && m_config.watchdog () - m_idleMinutes == 1 && (m_auto || m_tune);
}

bool MainWindow::isHoundOperation () const
{
  return SpecOp::HOUND == m_specOp;
}

bool MainWindow::isSuperHoundOperation () const
{
  return isHoundOperation () && m_config.superFox ();
}

void MainWindow::updateHoundVerificationStyle ()
{
  if (isHoundOperation () && m_houndVerified)
    {
      Theme::setState (ui->labDXped, State::Active);
    }
  else
    {
      Theme::setState (ui->labDXped, State::Error);
    }
}

void MainWindow::on_cbMenus_toggled(bool b)
{
  select_geometry (!b ? 2 : ui->actionSWL_Mode->isChecked () ? 1 : 0, hasDockedPanels ());
}

void MainWindow::on_cbAutoSeq_toggled(bool b)
{
  if (!b) m_autoRespondPeriodState.disarm();
  // JT4 offers Respond on mode entry only. Toggling Auto Seq leaves it off.
  setRespondEnabled (b && m_mode != "JT4" && autoSequenceAvailable ());
  check_button_color();
  cancelBestSPForCQSelection ();
}

void MainWindow::on_measure_check_box_stateChanged (int state)
{
  if (!nominalFrequencyChangeAllowed (FrequencyRequestOrigin::User))
    {
      QSignalBlocker const blocker {ui->measure_check_box};
      ui->measure_check_box->setCheckState (
        Qt::Checked == state ? Qt::Unchecked : Qt::Checked);
      return;
    }
  m_config.enable_calibration (Qt::Checked != state);
}

void MainWindow::write_transmit_entry (QString const& file_name)
{
  QFile f {m_config.writeable_data_dir ().absoluteFilePath (file_name)};
  if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append))
    {
      QTextStream out(&f);
      auto time = QDateTime::currentDateTimeUtc ();
      time = time.addSecs (-fmod(double(time.time().second()),m_TRperiod));
      out << time.toString("yyMMdd_hhmmss")
          << "  Transmitting " << qSetRealNumberPrecision (12) << (m_operatingFrequency.rx () / 1.e6)
          << " MHz  " << m_mode
          << ":  " << m_currentMessage
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
          << Qt::endl
#else
          << endl
#endif
        ;
      f.close();
    }
  else
    {
      auto const& message = tr ("Cannot open \"%1\" for append: %2")
        .arg (f.fileName ()).arg (f.errorString ());
      QTimer::singleShot (0, this, [=] {                   // don't block guiUpdate
          MessageBox::warning_message (this, tr ("Log File Error"), message);
        });
    }
}

void MainWindow::readWidebandDecodes()
{
  auto const nowUtc = QDateTime::currentDateTimeUtc();
  int nsnr=0;
  int const max_qmap_decodes = sizeof qmapcom.result / sizeof qmapcom.result[0];
  int const qmap_decodes = qBound(0, qmapcom.ndecodes, max_qmap_decodes);
  while(m_fetched < qmap_decodes) {
    // Recover and parse each decoded line.
    auto const& row=qmapcom.result[m_fetched];
    QString line=QString::fromLatin1(row,
      static_cast<int>(qmap_decode_ipc::text_length(row)));
    m_fetched++;
    auto const record = parseQMapDecodeRecord (
      QByteArray {row, static_cast<int> (QMapDecodeRowSize)});
    if (!record) continue;
    auto const qSpotTime = DecodedTime::spotTime(
      line.left(6), nowUtc, record->submode.startsWith("30") ? 30 : 60);
    if (!qSpotTime.isValid()) continue;
    double frx=record->receiveFrequencyKHz;
    double fsked=record->scheduledFrequencyKHz;
    QString const& submode=record->submode;
    QString const& dxcall=record->callsign;
    if(stdCall (dxcall)) {
      nsnr=record->snr;
      m_EMECall[dxcall].frx=frx;
      m_EMECall[dxcall].fsked=fsked;
      m_EMECall[dxcall].nsnr=nsnr;
      m_EMECall[dxcall].lastHeard=qSpotTime;
      m_EMECall[dxcall].submode=submode;
      if(!record->grid.isEmpty ()) m_EMECall[dxcall].grid4=record->grid;
      bool bCQ=record->cq;
//      m_EMECall[dxcall].ready2call=(bCQ or line.contains(" 73") or line.contains(" RR73"));
      m_EMECall[dxcall].ready2call=(bCQ);
      Frequency frequency = (m_operatingFrequency.rx ()/1000000) * 1000000 + int(fsked*1000.0);
      bool bFromDisk=qmapcom.nQDecoderDone==2;
      if(!bFromDisk && m_config.spot_to_psk_reporter ()
          && (m_EMECall[dxcall].grid4.contains(MainWindow::grid_regexp)  or bCQ)) {
        qDebug() << "To PSKreporter:" << dxcall << m_EMECall[dxcall].grid4 << frequency << m_mode << nsnr;
        if (!m_psk_Reporter.addRemoteStation (dxcall, m_EMECall[dxcall].grid4, frequency, m_mode, nsnr, qSpotTime)) {
          showStatusMessage (tr ("PSK Reporter spot queue full; oldest spot dropped"));
        }
      }
    }
  }

  if (m_config.spot_to_psk_reporter ()) {
    m_psk_Reporter.sendReport();                // Upload any queued spots
  }

  auto displayTime = nowUtc;
  if (qmapcom.nQDecoderDone == 2 && qmap_decodes > 0) {
    // File playback uses the recording clock, even if its rows were already consumed.
    auto const recordedTime = DecodedTime::spotTime(
      QString::fromLatin1(qmapcom.result[qmap_decodes - 1], 6), nowUtc, 60);
    if (recordedTime.isValid()) displayTime = recordedTime;
  }
  m_qmapDisplayTime = displayTime;
  refreshQmapActiveStations(displayTime);
}

// Redraw only; rereading qmapcom here would leave m_fetched past the next batch.
void MainWindow::refreshQmapActiveStations(QDateTime const& nowUtc)
{
  if (!m_ActiveStationsWidget) return;

// Displayed row numbers index m_ready2call, so the rendered QMAP list must
// stay within the same capacity as its click-target storage.
  // Worked = in the ADIF log (and history sources) on the current band, any
  // mode, and only on the chosen days (UTC) if any. With no known band,
  // nothing counts as worked (an empty band would match every band).
  QString const band = activeStationsBand ();
  auto const days = m_ActiveStationsWidget->wantedDays ();
  auto const worked = [&] (QString const& call) {
    return !band.isEmpty () && m_logBook.call_worked_on_band (call, band, days);
  };

  QVector<Q65ActiveStation> stations;
  for(auto i=m_EMECall.cbegin(); i!=m_EMECall.cend(); ++i) {
    if (isStationHidden (i.key ()) && !isActiveQsoPartner (i.key ()) && !ui->cbBypass->isChecked ()) continue;
    stations.append({i.key(), i->grid4, i->frx, i->fsked, i->nsnr, i->lastHeard,
                     i->submode, i->ready2call, worked(i.key())});
  }
  Q65ActiveStationFilter const filter {nowUtc,
                                       m_ActiveStationsWidget->maxAge(),
                                       m_ActiveStationsWidget->wantedOnly(),
                                       m_ActiveStationsWidget->readyOnly()};

  m_ActiveStationsWidget->setClickOK(false);
  auto const rows=sorted_limited_active_station_items(
    q65_active_station_items(stations, filter), MaxActiveStationRows, false);
  std::fill(m_ready2call.begin(), m_ready2call.end(), QString {});
  QString t;
  for(int k=0; k<rows.size(); k++) {
    m_ready2call[k]=rows[k].text;
    t+=QString::asprintf("%2d. ",k+1) + rows[k].text;
  }

  m_ActiveStationsWidget->erase();
  m_ActiveStationsWidget->displayRecentStations(ActiveStations::DisplayMode::Q65,t);
  m_ActiveStationsWidget->setClickOK(true);
  showQ65QsoCount();
}

// Redraw only, without rereading qmapcom (so m_fetched isn't disturbed and the
// batch's PSK Reporter spots aren't queued again). File playback's stations
// are timestamped on the recording's clock, so reuse readWidebandDecodes()'s
// last "now" rather than the real current time, or every station reads as
// hours old and the list goes blank.
void MainWindow::displayQ65ActiveStations()
{
  refreshQmapActiveStations(qmapcom.nQDecoderDone==2 ? m_qmapDisplayTime : QDateTime::currentDateTimeUtc());
}

// Use the nominal RX band for Q65 Active Stations worked checks.
QString MainWindow::activeStationsBand() const
{
  return nominalRxBand ();
}

// Q65 "QSOs:" = different stations worked on this band (ADIF log and history
// sources, any mode), only on the Active Stations' chosen days if any; 0 with
// no known band.
void MainWindow::showQ65QsoCount()
{
  if (!m_ActiveStationsWidget || m_mode != "Q65") return;
  auto const band = activeStationsBand ();
  m_ActiveStationsWidget->setRate (band.isEmpty () ? 0
    : m_logBook.calls_worked_on_band (band, m_ActiveStationsWidget->wantedDays ()));
}

// -------------------------- Code for FT8 DXpedition Mode ---------------------------

void MainWindow::hound_reply (int foxFrequency)
{
  HoundTransmissionPolicy::ReplyInput input;
  input.protocol = m_config.superFox () ? HoundTransmissionPolicy::Protocol::SuperFox
    : HoundTransmissionPolicy::Protocol::Classic;
  input.tune = m_tune;
  input.autoEnabled = m_auto;
  input.sentReport = m_rptSent.toInt ();
  input.decodedFoxFrequency = foxFrequency;
  input.trPeriod = m_TRperiod;
  auto const plan = HoundTransmissionPolicy::planFoxReportReply (
    m_houndTransmissionState, input);
  if (!plan.applyReply)
    {
      m_houndTransmissionState = plan.nextState;
      return;
    }

  if (HoundTransmissionPolicy::TxMessage::Tx3 == plan.txMessage)
    {
      ui->txrb3->setChecked (true);
    }
  m_houndTransmissionState = plan.nextState;
  ui->rptSpinBox->setValue (plan.report);
  if (plan.enableAuto) auto_tx_mode (true);
  if (HoundTransmissionPolicy::FrequencyAction::Set == plan.frequencyDecision.action)
    {
      ui->TxFreqSpinBox->setValue (plan.frequencyDecision.frequency);
    }
  startWaitRetry(true, plan.timeoutMilliseconds, m_dateTimeSeqStart, false);
}

void MainWindow::on_sbNlist_valueChanged(int n)
{
  m_Nlist=n;
}

void MainWindow::on_sbNslots_valueChanged(int n)
{
  if(m_specOp!=SpecOp::FOX) return;
  if(m_config.superFox()) return;  // Don't allow setting m_Nslots manually in SF mode
  m_Nslots=n;
  if(m_specOp!=SpecOp::FOX) return;
  QString t;
  t = t.asprintf(" NSlots %d",m_Nslots);
  writeFoxQSO(t);
  if(!m_config.superFox()) m_Nslots0=n;
}

void MainWindow::FoxReset(QString reason="")
{
  QFile f(m_config.temp_dir().absoluteFilePath("houndcallers.txt"));
  f.remove();
  bandActivityDisplay ()->clear();
  ui->houndQueueTextBrowser->clear();
  ui->foxTxListTextBrowser->clear();

  m_houndQueue.clear();
  m_rawHoundCallers.clear();
  m_houndCallers.clear();
  m_nSortedHounds = 0;
  m_foxQSO.clear();
  m_foxQSOinProgress.clear();
  m_discard_decoded_hounds_this_cycle = true;     // discard decoded messages until the next cycle
  if (reason != "") writeFoxQSO(" " + reason);
  writeFoxQSO(" Reset");
}



void MainWindow::on_comboBoxHoundSort_activated(int index)
{
  if(index!=-99) houndCallers();            //Silence compiler warning
}

void MainWindow::on_comboBoxCQ_activated()
{
  if(m_config.superFox()) {
    ui->comboBoxCQ->setCurrentIndex(0);    // No directional calls supported yet for SuperFox mode
    QTimer::singleShot (0, this, [=] {           // don't block guiUpdate
      MessageBox::information_message(this, tr ("Directional calls not yet supported in SuperFox mode"));
    });
  }
}

#ifdef FOX_OTP
QString MainWindow::foxOTPcode()
{
  QString code;
  if (!m_config.OTPSeed().isEmpty())
  {

    OTPGenerator totp;
    QDateTime dateTime = dateTime.currentDateTime();
    code = totp.generateTOTP(m_config.OTPSeed(), dateTime, 6);
    LOG_INFO(QString("foxOTPcode: code is %1").arg(code));
  } else
  {
    code = "000000";
    showStatusMessage(tr("TOTP: No seed entered in fox configuration to generate verification code."));
    LOG_INFO(QString("foxOTPcode: No seed entered in fox configuration to generate verification code."));
  }
  return code;
}
#endif

//------------------------------------------------------------------------------
QString MainWindow::sortHoundCalls(QString t, int isort, int max_dB)
{
/* Called from "houndCallers()" to sort the list of calling stations by
 * specified criteria.
 *
 * QString "t" contains a list of Hound callers read from file "houndcallers.txt".
 *    isort=0: random    (shuffled order)
 *          1: Call
 *          2: Grid
 *          3: SNR       (reverse order)
 *          4: Distance  (reverse order)
 *          5: Age       (reverse order)
 *          6: Continent
 *          7: User defined (reverse order)
 *
*/

  QMap<QString,QString> map;
  QStringList lines,lines2;
  QString msg,houndCall,t1;
  QString ABC{"ABCDEFGHIJKLMNOPQRSTUVWXYZ _"};
  QList<int> reverse_sorted{3,4,5,6};
  QString Continents{" AF AN AS EU NA OC SA UN "}; // matches what we get from AD1C's country list
  QList<int> list;
  int i,j,k,n,nlines;
  bool bReverse = reverse_sorted.contains(isort);

  isort=qAbs(isort);
// Save only the most recent transmission from each caller.
  lines = t.split("\n");
  nlines=lines.length()-1;
  for(i=0; i<nlines; i++) {
    msg=lines.at(i);                        //key = callsign
    if(msg.mid(13,1)==" ") msg=msg.mid(0,13) + "...." + msg.mid(17);
    houndCall=msg.split(" ").at(0);         //value = "call grid snr freq dist age continent user-defined
    map[houndCall]=msg;
  }

  j=0;
  t="";
  for(auto a: map.keys()) {
    t1=map[a].split(" ",SkipEmptyParts).at(2);
    // add the user-defined value to the end of the line. Example:
    // JJ0NCC       PM97   15  2724   7580  2  AS        67
    // PY7ZZ        HI21  -13  1673  10549  1  SA        -

    QString annotated_value_s{"   -  "}; // default
    qint32 annotated_value = 0;

    if (m_annotated_callsigns.contains(a)) {
      annotated_value = m_annotated_callsigns.value(a);
      annotated_value_s = QString::number(annotated_value);
    }

    map[a] += QString(" %1").arg(annotated_value_s, 8);
    int nsnr=t1.toInt();                         // get snr
    if(nsnr <= max_dB) {                         // keep only if snr in specified range
      if(isort==1) t += map[a] + "\n";
      if (isort==3 or isort==4 or isort==5) {     // numeric ones: snr, distance, age
        if (isort==3)
          i=2;                                   // sort Hound calls by snr
        else
          i=isort;                               // part of the line that we want
        t1=map[a].split(" ",SkipEmptyParts).at(i);
        int isort_value = t1.toInt();
        if (isort==5) {                           // sort by age ascending
          isort_value = (100 < isort_value ? 100 : 100-isort_value);
        }
        n=1000*(isort_value+100) + j;                   // pack (snr or dist or age) and index j into n
        list.insert(j,n);                              // add n to list at [j]
      }
      if (isort == 6) { //  sort by continent
        i = 6;
        QStringList parts = map[a].split(" ", SkipEmptyParts);
        if (parts.size() <= i + 1) {
          n = j;
        } else {
          QString cont = map[a].split(" ", SkipEmptyParts).at(i);
          int cont_n = Continents.indexOf(" " + cont + " ");
          n = 1000 + 1000 * cont_n + j; // index may return -1, so add 1000 to make it positive
        }
        list.insert(j, n);
      }

      if(isort==2) {                                   // sort Hound calls by grid
        t1=map[a].split(" ",SkipEmptyParts).at(1);
        if(t1=="....") t1="ZZ99";
        int i1=ABC.indexOf(t1.mid(0,1));
        int i2=ABC.indexOf(t1.mid(1,1));
        n=100*(26*i1+i2)+t1.mid(2,2).toInt();
        n=1000*n + j;                                 // pack ngrid and index j into n
        list.insert(j,n);                             // add n to list at [j]
      }

      if(isort==7) {                                   // annotated value provided by external app
        n = 1000 + 1000 * std::max((qint32) 0, annotated_value) + j;
        list.insert(j, n);
      }

      lines2.insert(j,map[a]);                        // add map[a] to lines2 at [j]
      j++;
    }
  }

  if(isort>1) {
    if(bReverse) {
      std::sort (list.begin (), list.end (), std::greater<int> ());
    } else {
      std::sort (list.begin (), list.end ());
    }
  }

  if(isort>1) {
    for(i=0; i<j; i++) {
      k=list[i]%1000;
      n=list[i]/1000 - 100;
      t += lines2.at(k) + "\n";
    }
  }

  int nn=lines2.length();
  if(isort==0) {                                      // shuffle Hound calls to random order
    int *a = new int[nn];
    for(i=0; i<nn; i++) {
      a[i]=i;
    }
    for(i=nn-1; i>-1; i--) {
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
      j = (i + 1) * QRandomGenerator::global ()->generateDouble ();
#else
      j=(i+1)*double(qrand())/RAND_MAX;
#endif
      std::swap (a[j], a[i]);
      t += lines2.at(a[i]) + "\n";
    }
    delete [] a;
    a = NULL;
  }

  m_rawHoundCallers = t;
  rebuildDisplayedHoundCallers ();
  return m_houndCallers;
}

void MainWindow::removeHoundFromCallingList(QString callsign)
{
  QString text = m_rawHoundCallers;
  QRegularExpression re = QRegularExpression("^" + QRegularExpression::escape (callsign) + " [^\\n]+\\n",
                                             QRegularExpression::MultilineOption);
  text.remove(re);
  if (text != m_rawHoundCallers) {
    m_rawHoundCallers = text;
    rebuildDisplayedHoundCallers ();
    showHoundCallers ();
  }
}
//------------------------------------------------------------------------------
void MainWindow::selectHound(QString line, bool bTopQueue)
{
/* Called from doubleClickOnCall() in DXpedition Fox mode.
 * QString "line" is a user-selected line from left text window.
 * The line may be selected by double-clicking; alternatively, hitting
 * <Enter> is equivalent to double-clicking on the top-most line.
*/
  if(line.simplified().isEmpty()) return;
  if(line.length() < 6) return;
  QStringList houndFields = line.split(" ",SkipEmptyParts);
  if(houndFields.size() < 3) return;
  QString houndCall=houndFields.at(0);
  if (suppressHoundCaller (houndCall)) return;

// Don't add a call already enqueued or in QSO
  if(ui->houndQueueTextBrowser->toPlainText().indexOf(houndCall) >= 0) return;

  QString houndGrid=houndFields.at(1);  // Hound caller's grid
  QString rpt=houndFields.at(2);        // Hound SNR
  QString t1=houndCall + "          ";
  QString t2=m_config.superFox() ? superFoxTxReport(rpt) : rpt;
  QString t1_with_grid;
  if(!m_config.superFox()) {
    bool ok=false;
    int snr=rpt.toInt(&ok);
    if(ok) {
      snr=qBound(-30,snr,32);
      snr=2*((snr+30)/2)-30;
      t2=QString::asprintf("%+03d",snr);
    } else {
      if(t2.mid(0,1) != "-" and t2.mid(0,1) != "+") t2="+" + t2;
      if(t2.length()==2) t2=t2.mid(0,1) + "0" + t2.mid(1,1);
    }
  }
  if(m_config.superFox() && !superFoxQueueableHound(m_baseCall,houndCall,t2))
  {
    removeHoundFromCallingList(houndCall);
    showStatusMessage(tr("SuperFox cannot queue %1: unsupported callsign.")
                      .arg(houndCall));
    writeFoxQSO(" Reject: " + houndCall + " unsupported SuperFox callsign");
    return;
  }

  m_rawHoundCallers.remove (line + "\n");
  rebuildDisplayedHoundCallers ();
  showHoundCallers ();
  t1=t1.mid(0,12) + t2;
  // display the callers, highlighting calls if necessary
  ui->houndQueueTextBrowser->insertText(bTopQueue ? t1 + "\n" : t1, QColor{}, QColor{}, houndCall, "", bTopQueue ? QTextCursor::Start : QTextCursor::End);
  t1_with_grid=t1 + " " + houndGrid;                    // Append the grid
  if (bTopQueue) {
    m_houndQueue.prepend(t1_with_grid);     // Put this hound into the queue at the top
  } else {
    m_houndQueue.enqueue(t1_with_grid);      // Put this hound into the queue
  }
  writeFoxQSO(" Sel:  " + t1_with_grid);
  QTextCursor cursor = ui->houndQueueTextBrowser->textCursor();
  cursor.setPosition(0);                                 // Scroll to top of list
  ui->houndQueueTextBrowser->setTextCursor(cursor);
  cursor = bandActivityDisplay ()->textCursor();
  cursor.setPosition(0);                                 // Highlighting happens in the forward direction
  bandActivityDisplay ()->setTextCursor(cursor);
}

//------------------------------------------------------------------------------
void MainWindow::houndCallers()
{
/* Called from finishDecodeUi(), in DXpedition Fox mode.  Reads decodes from file
 * "houndcallers.txt", ignoring any that are not addressed to MyCall, are already
 * in the stack, or with whom a QSO has been started.  Others are considered to
 * be Hounds eager for a QSO.  We add caller information (Call, Grid, SNR, Freq,
 * Distance, Age, and Continent) to a list, sort the list by specified criteria,
 * and display the top N_Hounds entries in the left text window.
*/
  //  if frequency was changed in the middle of an interval, there's a flag set to ignore the decodes. Reset it here
  //

  if (m_discard_decoded_hounds_this_cycle)
  {
    m_discard_decoded_hounds_this_cycle = false;             //
    return; // don't use these decodes
  }

// Read decodes of the current period
  QFile d(m_config.temp_dir().absoluteFilePath("decoded.txt"));
  QTextStream ds(&d);
  QString decoded="";
  if(d.open(QIODevice::ReadOnly | QIODevice::Text)) {
    while (!ds.atEnd()) {
      decoded = ds.readAll();
    }
    ds.flush();
    d.close();
  }

  QFile f(m_config.temp_dir().absoluteFilePath("houndcallers.txt"));
  if(f.open(QIODevice::ReadOnly | QIODevice::Text)) {
    QTextStream s(&f);
    QString t="";
    QString line,houndCall,paddedHoundCall;
    m_nHoundsCalling=0;
    int nTotal=0;  //Total number of decoded Hounds calling Fox in 4 most recent Rx sequences

// Read and process the file of Hound callers.
    while(!s.atEnd()) {
      line=s.readLine();
      nTotal++;
      int i0=line.indexOf(" ");
      houndCall=line.mid(0,i0);
      paddedHoundCall=houndCall + " ";
      //Don't list a hound already in the queue
      if(!ui->houndQueueTextBrowser->toPlainText().contains(paddedHoundCall)) {
        if(ui->cbWorkDupes->isChecked()) {
           if(m_loggedByFox[houndCall].contains(processedOperatingBand ())
              and !decoded.contains(paddedHoundCall)) continue;        // don't display old messages again of stations already logged
        }
        if(m_foxQSOinProgress.contains(houndCall) || m_foxQSO.contains(houndCall))
        {
          continue;
        }                      // still in the QSO map, or was (very) recently worked

        if(m_foxQSO.contains(houndCall) && !ui->cbRxAll->isChecked()) {
          continue;
        }                      // already worked
        auto const& entity = m_logBook.countries ()->lookup (houndCall);
        auto const& continent = AD1CCty::continent (entity.continent);

// If we are using a directed CQ, ignore Hound calls that do not comply.
        QString CQtext=ui->comboBoxCQ->currentText();
        if(CQtext.length()==5 and (continent!=CQtext.mid(3,2))) continue;
        int nCallArea=-1;
        if(CQtext.length()==4) {
          for(int i=houndCall.length()-1; i>0; i--) {
            if(houndCall.mid(i,1).toInt() > 0) nCallArea=houndCall.mid(i,1).toInt();
            if(houndCall.mid(i,1)=="0") nCallArea=0;
            if(nCallArea>=0) break;
          }
          if(nCallArea!=CQtext.mid(3,1).toInt()) continue;
        }
// This houndCall passes all tests, add it to the list.
        t = t + line + "  " + continent + "\n";
        m_nHoundsCalling++;                // Number of accepted Hounds to be sorted
      }
    }
    if(m_foxLogWindow) m_foxLogWindow->callers (nTotal);

// Sort and display accumulated list of Hound callers
    if(t.length()>30) {
      m_isort=ui->comboBoxHoundSort->currentIndex();
      sortHoundCalls(t,m_isort,m_max_dB);
    }
    else {
      m_rawHoundCallers.clear ();
      m_houndCallers.clear ();
      m_nSortedHounds = 0;
    }
    showHoundCallers ();
    QTextCursor cursor = bandActivityDisplay ()->textCursor();
    cursor.setPosition(0);                                 // Set scroll at top, in preparation for highlighting messages
    bandActivityDisplay ()->setTextCursor(cursor);
    f.close();
  }
}

void MainWindow::foxRxSequencer(DecodedText const& message)
{
  auto const decision = DecodeOutputPlan::decideFoxReport(
    message, {m_config.my_callsign(), m_foxQSO.keys()});
  if (decision.houndCall.isEmpty()) return;
  auto qso = m_foxQSO.find(decision.houndCall);
  if (qso == m_foxQSO.end()) return;
  qso->rcvd = decision.report;
  qso->tFoxRrpt = m_tFoxTx;
  writeFoxQSO(" Rx:   " + message.string().trimmed());
}

void MainWindow::updateFoxQSOsInProgressDisplay()
{

  ui->foxTxListTextBrowser->clear();
  for (int i = 0; i < m_foxQSOinProgress.count(); i++)
    {
      //First do those for QSOs in progress
      QString hc = m_foxQSOinProgress.at(i);
      QString status = m_foxQSO[hc].ncall > m_maxStrikes ? QString(" (rx) ") : QString(" ");
      QString str = (hc + "             ").left(13) + QString::number(m_foxQSO[hc].ncall) + status;
      ui->foxTxListTextBrowser->insertText(str, QColor{}, QColor{}, hc, "", QTextCursor::End);
    }
}

void MainWindow::clearSuperFoxPreparedTx()
{
  clearFoxTxMessages();
  std::memset(foxcom_.wave, 0, sizeof foxcom_.wave);
}

void MainWindow::abortSuperFoxTxStart()
{
  clearSuperFoxPreparedTx();
  m_btxok = false;
  m_tx_when_ready = false;
  if (g_iptt == 1 || m_transmitting) stopTx();
  auto_tx_mode(false);
}

bool MainWindow::foxTxSequencer()
{
/* Called from guiUpdate at the point where an FT8 Fox-mode transmission
 * is to be started.
 *
 * Determine what the Tx message(s) will be for each active slot, call
 * foxgen() to generate and accumulate the corresponding waveform.
*/

  qint64 now=QDateTime::currentMSecsSinceEpoch()/1000;
  QStringList list1;                        //Up to NSlots Hound calls to be sent RR73
  QStringList list2;                        //Up to NSlots Hound calls to be sent a report
  QString fm;                               //Fox message to be transmitted
  QString hc,hc1,hc2;                       //Hound calls
  QString t,rpt;
  qint32  islot=0;
  qint32  ncalls_sent=0;
  qint32  n1,n2,n3;
  int nMaxRemainingSlots=0;
  static unsigned int m_tFoxTxSinceOTP=99;

  m_tFoxTxSinceOTP++;
  m_tFoxTx++;                               //Increment Fox Tx cycle counter
  clearFoxTxMessages();
  pruneHiddenHoundQueue ();

  if (m_config.superFox()) {
    qint32 const previousFoxTx0 = m_tFoxTx0;
    qint32 const previousFoxTxSinceCQ = m_tFoxTxSinceCQ;
    qint64 const previousFullFoxCallTime = m_fullFoxCallTime;
    QString const previousFirstMessage = m_fm1;
    bool const sendFreeText = ui->cbSendMsg->isChecked();
    QVector<SuperFoxTxPlanner::QsoState> qsos;
    qsos.reserve(m_foxQSO.size());
    for (auto it = m_foxQSO.constBegin(); it != m_foxQSO.constEnd(); ++it) {
      auto const& call = it.key();
      auto const& foxQSO = it.value();
      SuperFoxTxPlanner::QsoState qso;
      qso.call = call;
      qso.grid = foxQSO.grid;
      qso.sent = foxQSO.sent;
      qso.rcvd = foxQSO.rcvd;
      qso.ncall = foxQSO.ncall;
      qso.nRR73 = foxQSO.nRR73;
      qso.tFoxRrpt = foxQSO.tFoxRrpt;
      qso.tFoxTxRR73 = foxQSO.tFoxTxRR73;
      qsos.push_back(qso);
    }

    QVector<SuperFoxTxPlanner::QueuedHound> queuedHounds;
    queuedHounds.reserve(m_houndQueue.size());
    for (auto const& line : m_houndQueue) {
      queuedHounds.push_back(SuperFoxTxPlanner::parseQueuedHound(line));
    }

    auto const plan = SuperFoxTxPlanner::plan(qsos, m_foxQSOinProgress,
                                              queuedHounds, m_maxStrikes,
                                              sendFreeText);
    QVector<SuperFoxTxPlanner::Record> rr73Records;
    QVector<SuperFoxTxPlanner::Record> reportRecords;
    for (auto const& record : plan.records) {
      if (record.kind == SuperFoxTxPlanner::RecordKind::RR73) {
        rr73Records.push_back(record);
      } else {
        reportRecords.push_back(record);
      }
    }

    auto logCompletedQSO = [this] (QString const& houndCall) {
      auto alreadyLogged = m_loggedByFox[houndCall].contains(processedOperatingBand () + " ");
      auto const& qso = m_foxQSO[houndCall];
      if (!alreadyLogged) {
        auto QSO_time = QDateTime::currentDateTimeUtc();
        m_hisCall = houndCall;
        m_hisGrid = qso.grid;
        m_rptSent = qso.sent;
        m_rptRcvd = qso.rcvd;
        if (!m_foxLogWindow) setCompanionOpen (m_foxLogDock, true, false);
        if (m_logBook.fox_log()->add_QSO(QSO_time, m_hisCall, m_hisGrid,
                                         m_rptSent, m_rptRcvd, processedOperatingBand ())) {
          writeFoxQSO(QString {" Log:  %1 %2 %3 %4 %5"}.arg(m_hisCall).arg(m_hisGrid)
                      .arg(m_rptSent).arg(m_rptRcvd).arg(processedOperatingBand ()));
          on_logQSOButton_clicked();
          QTimer::singleShot(13000, this, [=] {
            m_foxQSOinProgress.removeOne(houndCall);
            updateFoxQSOsInProgressDisplay();
            refreshHiddenStationPresentation ();
          });
        }
        m_loggedByFox[houndCall] += (processedOperatingBand () + " ");
      } else {
        writeFoxQSO(QString {" Dup:  %1 %2 %3 %4 %5"}.arg(houndCall)
                    .arg(qso.grid).arg(qso.sent)
                    .arg(qso.rcvd).arg(processedOperatingBand ()));
      }
    };

    auto commitPlan = [this, &rr73Records, &reportRecords, &logCompletedQSO] {
      for (auto const& record : rr73Records) {
        auto& qso = m_foxQSO[record.call];
        qso.tFoxTxRR73 = m_tFoxTx;
        qso.nRR73++;
        logCompletedQSO(record.call);
      }

      int queuedReportsToRemove = 0;
      for (auto const& record : reportRecords) {
        auto& qso = m_foxQSO[record.call];
        if (record.fromQueue) {
          m_foxQSOinProgress.enqueue(record.call);
          qso.grid = record.grid;
          qso.sent = record.report;
          qso.ncall = 0;
          qso.nRR73 = 0;
          qso.rcvd = QChar {static_cast<ushort> (-99)};
          qso.tFoxRrpt = -1;
          qso.tFoxTxRR73 = -1;
          queuedReportsToRemove++;
        }
        qso.ncall++;
      }

      for (int i = 0; i < queuedReportsToRemove && !m_houndQueue.isEmpty(); ++i) {
        m_houndQueue.dequeue();
      }
      if (queuedReportsToRemove > 0) refreshHoundQueueDisplay();
    };

    int const maxRows = sendFreeText ? 4 : 5;
    int const rowCount = qMin(maxRows, qMax(rr73Records.size(), reportRecords.size()));
    for (int i = 0; i < rowCount; ++i) {
      bool const hasRR73 = i < rr73Records.size();
      bool const hasReport = i < reportRecords.size();
      fm.clear();
      if (hasRR73 && hasReport) {
        auto const& rr73 = rr73Records.at(i);
        auto const& report = reportRecords.at(i);
        fm = Radio::base_callsign(rr73.call) + " RR73; " +
            Radio::base_callsign(report.call) + " <" + m_config.my_callsign() + "> " +
            report.report;
      } else if (hasRR73) {
        auto const& rr73 = rr73Records.at(i);
        fm = Radio::base_callsign(rr73.call) + " " + m_baseCall + " RR73";
      } else if (hasReport) {
        auto const& report = reportRecords.at(i);
        fm = Radio::base_callsign(report.call) + " " + m_baseCall + " " + report.report;
      }
      islot++;
      foxGenWaveform(islot - 1, fm);
    }

    if (islot == 0) {
      fm = ui->comboBoxCQ->currentText() + " " + m_config.my_callsign();
      if (!fm.contains("/")) {
        fm += " " + m_config.my_grid().mid(0, 4);
        m_fullFoxCallTime = now;
      }
      m_tFoxTx0 = m_tFoxTx;
      islot++;
      foxGenWaveform(islot - 1, fm);
    }

    foxcom_.nslots = islot;
    foxcom_.nfreq = ui->TxFreqSpinBox->value();
    if (m_config.split_mode()) foxcom_.nfreq = foxcom_.nfreq - m_operatingFrequency.audioOffset ();
    QString foxCall = m_config.my_callsign() + "         ";
    ::memcpy(foxcom_.mycall, foxCall.toLatin1(), sizeof foxcom_.mycall);
    bool bSuperFox = true;
    foxcom_.bMoreCQs = ui->cbMoreCQs->isChecked();
    foxcom_.bSendMsg = sendFreeText;
    ::memcpy(foxcom_.textMsg, m_freeTextMsg0.leftJustified(26, ' ').toLatin1(), 26);
    auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("sfox_1.dat")).toLocal8Bit()};
    foxgen_(&bSuperFox, fname.constData(), (FCL)fname.size());
    if (!sfox_tx()) {
      --m_tFoxTx;
      --m_tFoxTxSinceOTP;
      m_tFoxTx0 = previousFoxTx0;
      m_tFoxTxSinceCQ = previousFoxTxSinceCQ;
      m_fullFoxCallTime = previousFullFoxCallTime;
      m_fm1 = previousFirstMessage;
      abortSuperFoxTxStart();
      return false;
    }

    commitPlan();
    displayFoxTxMsgs();
    writeFoxTxMsgs();
    m_tFoxTxSinceCQ++;

    for (QString houndCall: m_foxQSO.keys()) {
      auto& qso = m_foxQSO[houndCall];
      if (qso.ncall >= m_maxStrikes) qso.ncall++;
      bool b1 = ((m_tFoxTx - qso.tFoxRrpt) > 2 * m_maxFoxWait) &&
          (qso.tFoxRrpt > 0);
      bool b2 = ((m_tFoxTx - qso.tFoxTxRR73) > m_maxFoxWait) &&
          (qso.tFoxTxRR73 > 0);
      bool b3 = (qso.ncall >= m_maxStrikes + m_maxFoxWait);
      bool b4 = (qso.nRR73 >= m_maxStrikes);
      if (b1 or b2 or b3 or b4) {
        m_foxQSO.remove(houndCall);
        m_foxQSOinProgress.removeOne(houndCall);
      }
    }
    refreshHiddenStationPresentation ();

    if (m_foxLogWindow) {
      update_foxLogWindow_rate();
      m_foxLogWindow->queued(m_foxQSOinProgress.count());
    }
    updateFoxQSOsInProgressDisplay();
    return true;
  }

  // Is it time for a stand-alone CQ?
  if(m_tFoxTxSinceCQ >= m_foxCQtime and ui->cbMoreCQs->isChecked()) {
    fm=ui->comboBoxCQ->currentText() + " " + m_config.my_callsign();
    if(!fm.contains("/")) {
      //If Fox is not a compound callsign, add grid to the CQ message.
      fm += " " + m_config.my_grid().mid(0,4);
      m_fullFoxCallTime=now;
    }
    m_tFoxTx0=m_tFoxTx;                     //Remember when we sent a CQ
    islot++;
    foxGenWaveform(islot-1,fm);
    goto Transmit;
  }

  // Maybe send out the freetext message?
  if (!m_config.superFox() && ui->cbSendMsg->isChecked() && (islot < m_Nslots)) {
    fm = m_freeTextMsg;
    islot++;
    foxGenWaveform(islot - 1, fm);
  }

#ifdef FOX_OTP
  // Send OTP message maybe for regular fox mode
  if (!m_config.superFox() && m_config.OTPEnabled() && (islot < m_Nslots) && (m_tFoxTxSinceOTP >= m_config.OTPinterval()))
  {
      // truncated callsign + OTP code (to be under 13 character limit of free text)
      QString trunc_call=m_config.my_callsign().left(6).split("/").at(0); // truncate callsign to 6 characters
      fm = trunc_call + "." + foxOTPcode(); // N5J-> N5J.123456, W1AW/7 -> W1AW.123456, 4U1IARU -> 4U1IAR.123456
      m_tFoxTxSinceOTP = 0;                     //Remember when we sent a Tx5
      islot++;
      foxGenWaveform(islot - 1, fm);
  }
#endif

//Compile list1: up to NSLots Hound calls to be sent RR73
  for(QString hc: m_foxQSO.keys()) {           //Check all Hound calls: First priority
    if(m_foxQSO[hc].tFoxRrpt<0) continue;
    if(m_foxQSO[hc].tFoxRrpt - m_foxQSO[hc].tFoxTxRR73 > 3) {
      //Has been a long time since we sent RR73
      if(list1.size()>=(m_Nslots - islot)) goto list1Done;
      list1 << hc;                          //Add to list1
      m_foxQSO[hc].tFoxTxRR73 = m_tFoxTx;   //Time RR73 is sent
      m_foxQSO[hc].nRR73++;                 //Increment RR73 counter
    }
  }

  for(QString hc: m_foxQSO.keys()) {           //Check all Hound calls: Second priority
    if(m_foxQSO[hc].tFoxRrpt<0) continue;
    if(m_foxQSO[hc].tFoxTxRR73 < 0) {
      //Have not yet sent RR73
      if(list1.size()>=(m_Nslots - islot)) goto list1Done;
      list1 << hc;                          //Add to list1
      m_foxQSO[hc].tFoxTxRR73 = m_tFoxTx;   //Time RR73 is sent
      m_foxQSO[hc].nRR73++;                 //Increment RR73 counter
    }
  }

  for(QString hc: m_foxQSO.keys()) {           //Check all Hound calls: Third priority
    if(m_foxQSO[hc].tFoxRrpt<0) continue;
    if(m_foxQSO[hc].tFoxTxRR73 <= m_foxQSO[hc].tFoxRrpt) {
      //We received R+rpt more recently than we sent RR73
      if(list1.size()>=(m_Nslots - islot)) goto list1Done;
      list1 << hc;                          //Add to list1
      m_foxQSO[hc].tFoxTxRR73 = m_tFoxTx;   //Time RR73 is sent
      m_foxQSO[hc].nRR73++;                 //Increment RR73 counter
    }
  }

list1Done:
//Compile list2: Up to Nslots Hound calls to be sent a report.
// For Superfox, up to 5 RR73, but only 4 callsigns with reports. m_NSlots should be 5 for SF.
  nMaxRemainingSlots = (m_config.superFox()) ? m_Nslots - 1 : m_Nslots;
  if(m_config.superFox() and ui->cbSendMsg->isChecked()) nMaxRemainingSlots=4;
  for(int i=0; i<m_foxQSOinProgress.count(); i++) {
    //First do those for QSOs in progress
    hc=m_foxQSOinProgress.at(i);
    if((m_foxQSO[hc].tFoxRrpt < 0) and (m_foxQSO[hc].ncall < m_maxStrikes)) {
      //Sent him a report and have not received R+rpt: call him again
      if(list2.size()>=(nMaxRemainingSlots - islot)) goto list2Done;
      list2 << hc;                          //Add to list2
      if(list2.size() == nMaxRemainingSlots) goto list2Done;
    }
  }

  while(!m_houndQueue.isEmpty()) {
    //Start QSO with a new Hound
    if (list2.size() == (nMaxRemainingSlots - islot))
    {
      break;
    }
    t=m_houndQueue.dequeue();             //Fetch new hound from queue
    int i0=t.indexOf(" ");
    hc=t.mid(0,i0);                       //hound call
    list2 << hc;                          //Add new Hound to list2
    m_foxQSOinProgress.enqueue(hc);       //Put him in the QSO queue
    m_foxQSO[hc].grid=t.mid(16,4);        //Hound grid
    rpt=t.mid(12,3);                      //report to send Hound
    m_foxQSO[hc].sent=rpt;                //Report to send him
    m_foxQSO[hc].ncall=0;                 //Start a new Hound
    m_foxQSO[hc].nRR73 = 0;               //Have not sent RR73
    m_foxQSO[hc].rcvd = QChar {static_cast<ushort> (-99)}; //Have not received R+rpt
    m_foxQSO[hc].tFoxRrpt = -1;           //Have not received R+rpt
    m_foxQSO[hc].tFoxTxRR73 = -1;         //Have not sent RR73
    refreshHoundQueueDisplay();
  }

list2Done:

  n1=list1.size();
  n2=list2.size();
  n3=qMax(n1,n2);
  if(n3>m_Nslots) n3=m_Nslots;
  for(int i=0; i<n3; i++) {
    hc1="";
    fm="";
    if(i<n1 and i<n2) {
      hc1=list1.at(i);
      hc2=list2.at(i);
      m_foxQSO[hc2].ncall++;
      fm = Radio::base_callsign(hc1) + " RR73; " + Radio::base_callsign(hc2) +
          " <" + m_config.my_callsign() + "> " + m_foxQSO[hc2].sent;
    }
    if(i<n1 and i>=n2) {
      hc1=list1.at(i);
      fm = Radio::base_callsign(hc1) + " " + m_baseCall + " RR73";                 //Standard FT8 message
    }

    if(hc1!="") {
      auto already_logged = m_loggedByFox[hc1].contains(processedOperatingBand () + " ");   // already logged this call on this band?

      if (!already_logged) { // Log this QSO!
        auto QSO_time = QDateTime::currentDateTimeUtc ();
        m_hisCall=hc1;
        m_hisGrid=m_foxQSO[hc1].grid;
        m_rptSent=m_foxQSO[hc1].sent;
        m_rptRcvd=m_foxQSO[hc1].rcvd;
        if (!m_foxLogWindow) setCompanionOpen (m_foxLogDock, true, false);
        if (m_logBook.fox_log ()->add_QSO (QSO_time, m_hisCall, m_hisGrid, m_rptSent, m_rptRcvd, processedOperatingBand ()))
          {
            writeFoxQSO (QString {" Log:  %1 %2 %3 %4 %5"}.arg (m_hisCall).arg (m_hisGrid)
                         .arg (m_rptSent).arg (m_rptRcvd).arg (processedOperatingBand ()));
            on_logQSOButton_clicked ();
            QTimer::singleShot (13000, this, [=] {
                m_foxQSOinProgress.removeOne(hc1); //Remove from In Progress window
                updateFoxQSOsInProgressDisplay();  //Update InProgress display after Tx is complete
                refreshHiddenStationPresentation ();
            });
          }
          m_loggedByFox[hc1] += (processedOperatingBand () + " ");
        }
      else
        {
          // note that this is a duplicate
          writeFoxQSO(QString{" Dup:  %1 %2 %3 %4 %5"}.arg(m_hisCall).arg(m_hisGrid)
                              .arg(m_rptSent).arg(m_rptRcvd).arg(processedOperatingBand ()));
        }
    }

    if(i<n2 and fm=="") {
      hc2=list2.at(i);
      m_foxQSO[hc2].ncall++;
      fm = Radio::base_callsign(hc2) + " " + m_baseCall + " " + m_foxQSO[hc2].sent; //Standard FT8 message
    }
    islot++;
    ncalls_sent++;
    foxGenWaveform(islot-1,fm);                             //Generate tx waveform
  }

  if(islot < m_Nslots) {
    //At least one slot is still open
    if(ncalls_sent==0 or ((m_tFoxTx-m_tFoxTx0>=4) and ui->cbMoreCQs->isChecked())) {
      //Roughly every 4th Tx sequence, put a CQ message in an otherwise empty slot
      fm=ui->comboBoxCQ->currentText() + " " + m_config.my_callsign();
      if(!fm.contains("/")) {
        fm += " " + m_config.my_grid().mid(0,4);
        m_tFoxTx0=m_tFoxTx;                                //Remember when we send a CQ
        m_fullFoxCallTime=now;
      }
      islot++;
      foxGenWaveform(islot-1,fm);
    }
  }

Transmit:
  foxcom_.nslots=islot;
  foxcom_.nfreq=ui->TxFreqSpinBox->value();
  if(m_config.split_mode()) foxcom_.nfreq = foxcom_.nfreq - m_operatingFrequency.audioOffset ();  //Fox Tx freq
  QString foxCall=m_config.my_callsign() + "         ";
  ::memcpy(foxcom_.mycall, foxCall.toLatin1(),sizeof foxcom_.mycall);   //Copy Fox callsign into foxcom_
  bool bSuperFox=m_config.superFox();
  foxcom_.bMoreCQs=ui->cbMoreCQs->isChecked();
  foxcom_.bSendMsg=ui->cbSendMsg->isChecked();
  ::memcpy(foxcom_.textMsg, m_freeTextMsg0.leftJustified(26,' ').toLatin1(),26);
  auto fname {QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("sfox_1.dat")).toLocal8Bit()};
  foxgen_(&bSuperFox, fname.constData(), (FCL)fname.size());
  if(bSuperFox) {
    if(sfox_tx()) {
      displayFoxTxMsgs();
      writeFoxTxMsgs();
    }
  }
  m_tFoxTxSinceCQ++;

  for(QString hc: m_foxQSO.keys()) {               //Check for strikeout or timeout
    if(m_foxQSO[hc].ncall>=m_maxStrikes) m_foxQSO[hc].ncall++;
    bool b1=((m_tFoxTx - m_foxQSO[hc].tFoxRrpt) > 2*m_maxFoxWait) and
        (m_foxQSO[hc].tFoxRrpt > 0);
    bool b2=((m_tFoxTx - m_foxQSO[hc].tFoxTxRR73) > m_maxFoxWait) and
        (m_foxQSO[hc].tFoxTxRR73>0);
    bool b3=(m_foxQSO[hc].ncall >= m_maxStrikes+m_maxFoxWait);
    bool b4=(m_foxQSO[hc].nRR73 >= m_maxStrikes);
    if(b1 or b2 or b3 or b4) {
      m_foxQSO.remove(hc);
      m_foxQSOinProgress.removeOne(hc);
    }
  }
  refreshHiddenStationPresentation ();

  if (m_foxLogWindow)
    {
      update_foxLogWindow_rate();
      m_foxLogWindow->queued (m_foxQSOinProgress.count ());
    }
  updateFoxQSOsInProgressDisplay();
  return true;
}

void MainWindow::update_foxLogWindow_rate()
{
  if (m_foxLogWindow) {
    m_foxLogWindow->rate(m_logBook.fox_log()->rate());
  }
}

void MainWindow::refreshHoundQueueDisplay()
{
  ui->houndQueueTextBrowser->clear();
  for (QString line: m_houndQueue) {
    auto hc = line.mid(0, 12).trimmed();
    ui->houndQueueTextBrowser->insertText(line, QColor{}, QColor{}, hc, "", QTextCursor::End);
  }
}

void MainWindow::doubleClickOnFoxQueue(QString const& houndLine, QString const&, Qt::KeyboardModifiers modifiers)
{
  QString houndCall=houndLine.mid(0,12).trimmed();

  if (modifiers == (Qt::AltModifier))
    {
      //Alt-click on a Fox queue entry - put on top of queue
      if (FoxOperatorActions::moveQueuedHoundToFront (m_houndQueue, houndLine))
        {
          refreshHoundQueueDisplay();
        }
    } else
    {
      if (FoxOperatorActions::removeQueuedHound (m_houndQueue, houndLine))
        {
          writeFoxQSO(" Del:  " + houndCall);
          refreshHoundQueueDisplay();
        }
    }
}

void MainWindow::doubleClickOnFoxInProgress(QString const& houndLine, QString const&, Qt::KeyboardModifiers modifiers)
{
  if (modifiers == 0)
    {
      if (FoxOperatorActions::timeoutIfActive (m_foxQSOinProgress, m_foxQSO, houndLine,
                                                m_maxStrikes + 1))
        {
          updateFoxQSOsInProgressDisplay();
        }
    }
}

void MainWindow::foxQueueTopCallCommand()
{
  if(SpecOp::FOX==m_specOp && m_houndQueue.count() < MAX_HOUNDS_IN_QUEUE)
    {

      QTextCursor cursor = bandActivityDisplay ()->textCursor();
      cursor.setPosition(cursor.selectionStart());
      QString houndCallLine = cursor.block().text();

      writeFoxQSO(" QTop:  " + houndCallLine);
      selectHound(houndCallLine, true);  // alt double-click gets put at top of queue
    }
}

void MainWindow::foxGenWaveform(int i,QString fm)
{
//Generate and accumulate the Tx waveform
  fm += "                                        ";
  fm=fm.mid(0,40);
  if(fm.mid(0,3)=="CQ ") m_tFoxTxSinceCQ=-1;

  QString txModeArg;
  txModeArg = txModeArg.asprintf("FT8fox %d",i+1);
  int nfreq=ui->TxFreqSpinBox->value()+60*i;
  bool const superFoxTx = m_config.superFox() && SpecOp::FOX==m_specOp;

  foxcom_.i3bit[i]=0;
  if(fm.indexOf("<")>0) foxcom_.i3bit[i]=1;
  strncpy(&foxcom_.cmsg[i][0],fm.toLatin1(),40);   //Copy this message into cmsg[i]
  if(i==0) m_fm1=fm;

  if(superFoxTx) return;

  rxFrequencyDisplay ()->displayTransmittedText(fm.trimmed(), txModeArg,
        nfreq,m_bFastMode,m_TRperiod,m_config.superFox());
  QString t;
  t = t.asprintf(" Tx%d:  ",i+1);
  writeFoxQSO(t + fm.trimmed());
}

void MainWindow::displayFoxTxMsgs()
{
  for(auto const& message: superFoxTxMessages()) {
    QString txModeArg;
    txModeArg = txModeArg.asprintf("FT8fox %d",message.slot);
    if(message.slot==1 && foxcom_.bSendMsg) {
      QString const freeText = QString::fromLatin1(foxcom_.textMsg,
          sizeof foxcom_.textMsg).trimmed();
      rxFrequencyDisplay ()->displayTransmittedText(freeText, txModeArg,
             750,m_bFastMode,m_TRperiod,m_config.superFox());
    }
    rxFrequencyDisplay ()->displayTransmittedText(message.text, txModeArg,
          750,m_bFastMode,m_TRperiod,m_config.superFox());

    QString prefix;
    prefix = prefix.asprintf(" Tx%d:  ",message.slot);
    writeFoxQSO(prefix + message.text);
  }
}

void MainWindow::writeFoxTxMsgs() {
  for(auto const& message: superFoxTxMessages()) {
    write_all("Tx", message.text);
  }
  QString const t = QString::fromLatin1(foxcom_.textMsg, sizeof foxcom_.textMsg).trimmed();
  if (foxcom_.bSendMsg) {
    write_all("Tx", "-Free Text- "+t);
  }
  if (foxcom_.bMoreCQs) {
    write_all("Tx", "-MoreCQs- ");
  }
}
  void MainWindow::writeFoxQSO(QString const& msg)
{
  QString t;
  t = QString {"%1%2%3"}.arg (m_houndQueue.count (), 3)
    .arg (m_foxQSOinProgress.count (), 3).arg (m_foxQSO.count (), 3);
  QFile f {m_config.writeable_data_dir ().absoluteFilePath ("FoxQSO.txt")};
  if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
    QTextStream out(&f);
    out << QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd hh:mm:ss") << "  "
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        << Qt::fixed
#else
        << fixed
#endif
        << qSetRealNumberPrecision (3) << (m_operatingFrequency.rx ()/1.e6)
        << t << msg
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        << Qt::endl
#else
        << endl
#endif
      ;
    f.close();
  } else {
    MessageBox::warning_message (this, tr("File Open Error"),
      tr("Cannot open \"%1\" for append: %2").arg(f.fileName()).arg(f.errorString()));
  }
}

/*################################################################################### */
void MainWindow::foxTest()
{
  QString curdir = QDir::currentPath();
  bool b_hounds_written = false;

  QFile fdiag(m_config.writeable_data_dir ().absoluteFilePath("diag.txt"));
  if(!fdiag.open(QIODevice::WriteOnly | QIODevice::Text)) return;

  QFile f(m_config.writeable_data_dir ().absoluteFilePath("steps.txt"));
  if(!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
    fdiag.write("Cannot open steps.txt");
    return;
  }

  QTextStream s(&f);
  QTextStream sdiag(&fdiag);

  QFile fhounds(m_config.temp_dir().absoluteFilePath("houndcallers.txt"));
  if(!fhounds.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
      sdiag << "can't write to houndcallers.txt";
      return;
    }
  QTextStream houndstream(&fhounds);

  QString line;
  QString t;
  QString msg;
  QString hc1;
  qint32 n=0;

  while(!s.atEnd()) {
    line=s.readLine();
    if(line.length()==0) continue;
    if(line.mid(0,4).toInt()==0) line="                                     " + line;
    if(line.contains("NSlots")) {
      n=line.mid(44,1).toInt();
      ui->sbNslots->setValue(n);
    }
    if(line.contains("Sel:")) {
      t=line.mid(43,6) + "       " + line.mid(54,4) + "   " + line.mid(50,3);
      selectHound(t, false);
    }
    auto line_trimmed = line.trimmed();
    if(line_trimmed.startsWith("Hound:")) {
      t=line_trimmed.mid(6,-1).trimmed();
      b_hounds_written = true;
      houndstream << t
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        << Qt::endl
#else
        << endl
#endif
      ;
    }

    if(line.contains("Del:")) {
      int i0=line.indexOf("Del:");
      hc1=line.mid(i0+6);
      int i1=hc1.indexOf(" ");
      hc1=hc1.mid(0,i1);

      writeFoxQSO(" Del:  " + hc1);
      QQueue<QString> tmpQueue;
      while(!m_houndQueue.isEmpty()) {
        t=m_houndQueue.dequeue();
        QString hc=t.mid(0,6).trimmed();
        if(hc != hc1) tmpQueue.enqueue(t);
      }
      m_houndQueue.swap(tmpQueue);
      refreshHoundQueueDisplay();
    }
    if(line.contains("Rx:"))  {
      msg=line.mid(37+6);
      foxRxSequencer(DecodedText {msg});
    }
    if(line.contains("Tx1:")) {
      if (!foxTxSequencer()) return;
    } else {
      t = QString {"%1 %2 %3 %4 %5   "}.arg (m_houndQueue.count (), 3)
        .arg (m_foxQSOinProgress.count (), 3).arg (m_foxQSO.count (), 3)
        .arg (m_loggedByFox.count (), 3).arg (m_tFoxTx, 5);
      sdiag << t << line.mid(37).trimmed() << "\n";
    }
  }
  if (b_hounds_written)
    {
      fhounds.close();
      houndCallers();
    }
}

void MainWindow::write_all(QString txRx, QString message,
                           DecodeOperatingContext const * context)
{
  if (!(ui->actionDisable_writing_of_ALL_TXT->isChecked())) {
  QString line;
  QString t;
  QString msg;
  QString mode_string;
  QString file_name="ALL.TXT";
  auto const mode = context ? context->mode : m_mode;
  auto const specOp = context ? context->specOp : m_specOp;
  auto const superFox = context ? context->superFox : m_config.superFox ();
  auto const diskData = context ? context->diskData : m_diskData;
  auto const periodFrequency = context ? context->periodFrequency : m_freqNominalPeriod;
  auto const sequenceStart = context ? context->sequenceStart : m_dateTimeSeqStart;
  QRegularExpression verified_call_regex {"[A-Z0-9/]+\\sverified\\s*"};

  if(mode!="Echo") {
    if (message.size () > 5 && message[4]==' ') {
      msg=message.mid(4,-1);
    } else {
      msg=message.mid(6,-1);
    }

    if (message.size () > 19 && message[19]=='#') {
      mode_string="JT65  ";
    } else if (message.size () > 19 && message[19]=='@') {
      mode_string="JT9   ";
    } else if(mode=="Q65") {
      auto const period = context ? context->trPeriod : m_TRperiod;
      auto const submode = context ? context->submode : m_nSubMode;
      mode_string = "Q65-" + QString::number(period) + QChar {static_cast<ushort> ('A' + submode)};
    } else {
      mode_string=mode.leftJustified(6,' ');
    }

    if(mode_string=="FT8   " and txRx=="Tx" and superFox and
       specOp==SpecOp::FOX) mode_string="FT8_SF";

    if(mode_string=="FT8   " and superFox and
       specOp==SpecOp::HOUND) mode_string="FT8_SH";

    if (mode_string == "FT8_SH" && verified_call_regex.match(message).hasMatch()) {
      msg = "               "+message;
    } else {
      msg = msg.mid(0, 15) + msg.mid(18, -1);
    }

    int const txFrequency = mode=="JTTY"
      ? ui->TxFreqSpinBox_2->value() : ui->TxFreqSpinBox->value();
    t = t.asprintf("%5d",txFrequency);
    if (txRx=="Tx") msg="   0  0.0" + t + " " + message;
    if (mode=="JTTY" and txRx=="Rx") {
      auto const decoded = Jtty::parseDecodeLine(message, true);
      int const frequency = decoded.valid
        ? decoded.frequency : ui->RxFreqSpinBox_2->value();
      t = t.asprintf("%5d", frequency);
      msg=QStringLiteral("%1  0.0").arg(decoded.snr, 4) + t + " " + decoded.message;
    }
    auto time = QDateTime::currentDateTimeUtc ();
    if( (txRx=="Rx" || txRx=="Ck") && (context || !m_bFastMode) ) time=sequenceStart;

  if (txRx=="Rx") {
     t = t.asprintf("%10.3f ",periodFrequency/1.e6);
  } else {
     t = t.asprintf("%10.3f ",m_operatingFrequency.rx ()/1.e6);
  }
    if (diskData and !(mode=="JTTY" and txRx=="Tx")) {
      if (m_fileDateTime.size()==11) {
        line=m_fileDateTime + "  " + t + txRx + " " + mode_string + msg;
      } else {
        line=m_fileDateTime + t + txRx + " " + mode_string + msg;
      }
    } else {
      line=time.toString("yyMMdd_hhmmss") + t + txRx + " " + mode_string + msg;
    }

    if (ui->actionSplit_ALL_TXT_yearly->isChecked()) file_name=(time.toString("yyyy") + "-" + "ALL.TXT");
    if (ui->actionSplit_ALL_TXT_monthly->isChecked()) file_name=(time.toString("yyyy-MM") + "-" + "ALL.TXT");
    if (mode=="WSPR") file_name="ALL_WSPR.TXT";
  } else {
    file_name="all_echo.txt";
    line=message;
  }

  QFile f{m_config.writeable_data_dir().absoluteFilePath(file_name)};
  if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append)) {
    QTextStream out(&f);
    out << line.trimmed()
#if QT_VERSION >= QT_VERSION_CHECK (5, 15, 0)
        << Qt::endl
#else
        << endl
#endif
      ;
    f.close();
  } else {
    auto const& message2 = tr ("Cannot open \"%1\" for append: %2")
        .arg (f.fileName ()).arg (f.errorString ());
    QTimer::singleShot (0, this, [=] {                   // don't block guiUpdate
      MessageBox::warning_message(this, tr ("Log File Error"), message2); });
  }
 }
}

void MainWindow::chkFT4()
{
  if(m_mode!="FT4") return;
  ui->cbAutoSeq->setEnabled (autoSequenceAvailable ());
  ui->respondComboBox->setEnabled(true);
  ui->labDXped->setVisible(m_specOp!=SpecOp::NONE);
  setRespondEnabled (ui->cbAutoSeq->isChecked ());

  m_specOp=m_config.special_op_id();
  if(m_specOp!=SpecOp::NONE and m_specOp!=SpecOp::FOX and m_specOp!=SpecOp::HOUND) {
    QString t0 = specOpLabel();
    if(t0.isEmpty()) {
      ui->labDXped->setVisible(false);
    } else {
      ui->labDXped->setVisible(true);
      ui->labDXped->setText(t0);
    }
    if(m_specOp!=SpecOp::Q65_PILEUP) setCompanionOpen (m_contestLogDock, true, false);
  }
  if (SpecOp::HOUND == m_specOp or SpecOp::FOX == m_specOp) {
    ui->labDXped->setVisible(false);
  }

}


void MainWindow::set_mode (QString const& mode, ModeEntry::RetunePolicy policy)
{
  requestModeChange ({mode, policy});
}

void MainWindow::configActiveStations()
{
  syncActiveStationsContext ();
  if (m_ActiveStationsWidget) {
    auto displayMode = ActiveStations::DisplayMode::Standard;
    if (m_mode == "Q65") {
      displayMode = m_specOp == SpecOp::Q65_PILEUP
        ? ActiveStations::DisplayMode::Q65Pileup : ActiveStations::DisplayMode::Q65;
    } else if (m_mode == "FT8" && m_specOp == SpecOp::FOX) {
      displayMode = ActiveStations::DisplayMode::Fox;
    }
    m_ActiveStationsWidget->displayRecentStations(displayMode, "");
    updateCompanionActivity ();
  }
}

void MainWindow::updateCallRosterVisibility (CallRosterEntry& entry, DecodedText const& decoded,
                                             DecodeOutputPlan::KeywordFilterDecision const& filter,
                                             bool hiddenByRule) const
{
  auto const& rules = m_config.builtin_decode_rules ();
  auto const& reception = entry.reception;
  auto const hidden = hiddenDecodePresentation (decoded, entry.call, reception.receiveCall ());
  if (hidden.suppress)
    {
      entry.keepCallerVisible = false;
      entry.visibleByDecodeRules = false;
      return;
    }
  bool const cq_only = cqOnlyActive ();
  bool const cq_visible = !cq_only || DisplayText::isCQRow (decoded, m_config.highlight_73 ());
  entry.keepCallerVisible = !entry.filteredBeforeRules && (hidden.revealCaller || keepCallerVisible (
    rules, decoded, reception.receiveCall (), reception.specOp, reception.diskData,
    ui->cbBypass->isChecked (), filter.ruleKey));
  entry.visibleByDecodeRules = filter.continueProcessing && (entry.keepCallerVisible
    || (!hiddenByRule && cq_visible && (!filter.filtered || m_config.filters_for_Wait_and_Pounce_only ())));
}

void MainWindow::remote_configure (QString const& mode, quint32 frequency_tolerance
                                   , QString const& submode, bool fast_mode, quint32 tr_period, quint32 rx_df
                                   , QString const& dx_call, QString const& dx_grid, bool generate_messages)
{
  auto apply = [this, frequency_tolerance, submode, fast_mode, tr_period, rx_df,
                dx_call, dx_grid, generate_messages] {
    applyRemoteConfiguration (frequency_tolerance, submode, fast_mode, tr_period,
                              rx_df, dx_call, dx_grid, generate_messages);
  };
  if (m_modeEntries.active () || (!mode.isEmpty () && mode != m_mode))
    {
      auto const target = mode.isEmpty () ? m_mode : mode;
      auto const policy = mode.isEmpty () ? ModeEntry::RetunePolicy::Preserve : ModeEntry::RetunePolicy::Working;
      requestModeChange ({target, policy}, std::move (apply));
      return;
    }
  apply ();
}

void MainWindow::applyRemoteConfiguration (quint32 frequency_tolerance
                                   , QString const& submode, bool fast_mode, quint32 tr_period, quint32 rx_df
                                   , QString const& dx_call, QString const& dx_grid, bool generate_messages)
{
  auto is_FST4W = "FST4W" == m_mode;
  if (frequency_tolerance != quint32_max && (operatingControl (ModeUiControl::FrequencyTolerance) || is_FST4W))
    {
      m_block_udp_status_updates = true;
      if (is_FST4W)
        {
          ui->sbFST4W_FTol->setValue (frequency_tolerance);
        }
      else
        {
          ui->sbFtol->setValue (frequency_tolerance);
        }
      m_block_udp_status_updates = false;
    }
  if (submode.size () && operatingControl (ModeUiControl::Submode))
    {
      ui->sbSubmode->setValue (submode.toUpper ().at (0).toLatin1 () - 'A');
    }
  if (operatingControl (ModeUiControl::Fast9) && ui->cbFast9->isChecked () != fast_mode)
    {
      if (m_modeSetupActive && m_mode == "JT9")
        {
          ui->cbFast9->setChecked (fast_mode);
          m_bFast9 = fast_mode;
          QScopedValueRollback<bool> const preserve_parameters {blocked, true};
          setupJT9 ();
        }
      else ui->cbFast9->click ();
    }
  if (tr_period != quint32_max && operatingControl (ModeUiControl::TrPeriod))
    {
      if (is_FST4W)
        {
          ui->sbTR_FST4W->setValue (tr_period);
          ui->sbTR_FST4W->interpretText ();
        }
      else
        {
          ui->sbTR->setValue (tr_period);
          ui->sbTR->interpretText ();
        }
    }
  if (rx_df != quint32_max && operatingControl (ModeUiControl::RxFrequency))
    {
      m_block_udp_status_updates = true;
      if (is_FST4W)
        {
          ui->sbFST4W_RxFreq->setValue (rx_df);
          ui->sbFST4W_RxFreq->interpretText ();
        }
      else
        {
          ui->RxFreqSpinBox->setValue (rx_df);
          ui->RxFreqSpinBox->interpretText ();
        }
      m_block_udp_status_updates = false;
    }
  bool const dxFields = !m_swlView && !m_modeControls.contains (ModeUiControl::WsprControls)
    && m_mode != "FreqCal";
  if (dx_call.size () && dxFields)
    {
      ui->dxCallEntry->setText (dx_call);
    }
  if (dx_grid.size () && dxFields)
    {
      ui->dxGridEntry->setText (dx_grid);
    }
  if (generate_messages && dxFields && !liveEntryMode () && m_mode != "Echo"
      && ui->tabWidget->currentIndex () == standard_messages_tab_index)
    {
      ui->genStdMsgsPushButton->click ();
    }
  tx_watchdog (false);
  notifyAcceptedUdpRequest ();
}

// AnnotationInfo from a UDP server: a value per Hound callsign, shown in the Score column of the Fox
// "Stations calling" list and used by its "User defined" sort. A sort_order of 0xFFFFFFFF removes the
// callsign's value; the callsign "CLEARALL!" removes them all.
void MainWindow::annotate_callsign(QString const &callsign, bool sort_order_provided, quint32 sort_order) {
  // if callsign is CLEARALL! clear the list
  if (callsign == "CLEARALL!") {
    m_annotated_callsigns.clear();
    return;
  }
  if (sort_order_provided) {
    if (sort_order == quint32_max)
      m_annotated_callsigns.remove(callsign);
    else
      m_annotated_callsigns[callsign] = sort_order;
  }
}

QString MainWindow::WSPR_message()
{
  QString sdBm,msg0,msg1,msg2;
  sdBm = sdBm.asprintf(" %d",m_dBm);
  m_tx=1-m_tx;
  int i2=m_config.my_callsign().indexOf("/");
  if(i2>0
     || (6 == m_config.my_grid ().size ()
         && !ui->WSPR_prefer_type_1_check_box->isChecked ())) {
    if(i2<0) {                                                 // "Type 2" WSPR message
      msg1=m_config.my_callsign() + " " + m_config.my_grid().mid(0,4) + sdBm;
    } else {
      msg1=m_config.my_callsign() + sdBm;
    }
    msg0="<" + m_config.my_callsign() + "> " + m_config.my_grid();
    if(m_mode=="WSPR") msg0 += sdBm;
    if(m_tx==0) msg2=msg0;
    if(m_tx==1) msg2=msg1;
  } else {
    msg2=m_config.my_callsign() + " " + m_config.my_grid().mid(0,4) + sdBm; // Normal WSPR message
  }
  return msg2;
}









bool MainWindow::sfox_tx() {
  auto fname{QDir::toNativeSeparators(m_config.writeable_data_dir().absoluteFilePath("sfox_1.dat")).toLocal8Bit()};
  QString ckey{"OTP:000000"};
  int pack_error {0};
  LOG_INFO(QString("sfox_tx: OTP code is %1").arg(foxOTPcode()));
#ifdef FOX_OTP
  qint32 otp_key = 0;
  if (m_config.OTPEnabled())
  {
    LOG_INFO(QString("TOTP: Generating OTP key with %1").arg(m_config.OTPSeed()));
      if (m_config.OTPSeed().length() == 16) {
        QString output=foxOTPcode();
        if (6 == output.length())
        {
          otp_key = QString(output).toInt();
          LOG_INFO(QString("TOTP SF: %1 [%2]").arg(output).arg(otp_key).toStdString());
        } else
        {
          otp_key = 0;
          LOG_INFO(QString("TOTP SF: Incorrect length"));
        }
        ckey=(QString("OTP:%1").arg(otp_key));
      } else
      {
        showStatusMessage (tr ("TOTP SF: seed not long enough."));
        LOG_INFO(QString("TOTP SF: seed not long enough"));
      }
  }
#endif
  sftx_sub_(ckey.toLatin1().constData(), &pack_error, (FCL)ckey.size());
  if(pack_error != 0) {
    QString message;
    switch(pack_error) {
    case SuperFoxPackBadToken:
      message = tr ("SuperFox Tx stopped: invalid message tokens.");
      break;
    case SuperFoxPackBadOtp:
      message = tr ("SuperFox Tx stopped: invalid verification code.");
      break;
    case SuperFoxPackBadCq:
      message = tr ("SuperFox Tx stopped: invalid CQ call or grid.");
      break;
    case SuperFoxPackBadCall:
      message = tr ("SuperFox Tx stopped: invalid callsign.");
      break;
    case SuperFoxPackBadReport:
      message = tr ("SuperFox Tx stopped: report is outside the "
                    "SuperFox range.");
      break;
    case SuperFoxPackBadFreeText:
      message = tr ("SuperFox Tx stopped: free text contains unsupported "
                    "characters.");
      break;
    default:
      message = tr ("SuperFox Tx stopped: message could not be packed.");
      break;
    }
    showStatusMessage (message);
    LOG_WARN(QString("%1 Error code: %2").arg(message).arg(pack_error));
    return false;
  }
  sfox_wave_gfsk_();
  return true;
}








void MainWindow::on_actionDefault_event_logging_triggered()
{
#if defined(Q_OS_WIN)
    QFile::remove (QDir {ApplicationPaths::data ()}.absoluteFilePath ("wsjtx_log_config.ini"));
#else
    QFile::remove (QDir {ApplicationPaths::config ()}.absoluteFilePath ("wsjtx_log_config.ini"));
#endif
}

void MainWindow::on_actionDiagnostic_mode_triggered()
{
#if defined(Q_OS_WIN)
    static QFile f {QDir {ApplicationPaths::data ()}.absoluteFilePath ("wsjtx_log_config.ini")};
#else
    static QFile f {QDir {ApplicationPaths::config ()}.absoluteFilePath ("wsjtx_log_config.ini")};
#endif
    if(!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
      QMessageBox mb;
      mb.setText("Cannot write wsjtx_log_config.ini file");
      mb.exec();
      return;
    }
    QString instance = "";
    QString path = ApplicationPaths::data ();
    QStringList tw;
    if (path.contains("/WSJT-X")) tw=path.split("/WSJT-X");
    if (tw.size () > 1 && tw[1].remove(" - ") != "") instance = tw[1].remove(" - ") + "/";
    QString EventConfig = (
            "\[Sinks.SYSLOG]\n"
            "Destination=TextFile\n"
            "Asynchronous=true\n"
            "AutoFlush=true\n"
            "FileName=\"${DesktopLocation}/logs/" + instance + "wsjtx_syslog.log\"\n"
            "Append=true\n"
            "Format=\"[%Channel%][%TimeStamp(format=\\\"%Y-%m-%d %H:%M:%S.%f\\\")%][%Uptime(format=\\\"%O:%M:%S.%f\\\")%][%Severity%] %Message%\"\n"
            "Filter=\"%Channel% matches \\\"SYSLOG\\\" & %Severity% >= info\"\n"
            "\n"
            "\[Sinks.RIGCTRL]\n"
            "Destination=TextFile\n"
            "Asynchronous=true\n"
            "AutoFlush=true\n"
            "FileName=\"${DesktopLocation}/logs/" + instance + "WSJT-X_RigControl.log\"\n"
            "Append=true\n"
            "Format=\"[%TimeStamp(format=\\\"%Y-%m-%d %H:%M:%S.%f\\\")%][%Uptime(format=\\\"%O:%M:%S.%f\\\")%][%Channel%:%Severity%] %Message%\"\n"
            "Filter=\"%Channel% matches \\\"RIGCTRL\\\" & %Severity% >= info\""
            );
    QTextStream out(&f);
    out << EventConfig;
    f.close();
    MessageBox::critical_message (this,
            "                                     DIAGNOSTIC MODE\n"
            "\n"
            "You have switched to diagnostic mode. It allows you to collect data to\n"
            "troubleshoot problems with WSJT-X, or its communication with your rig.\n"
            "\n"
            "The diagnostic mode is active after closing and restarting WSJT-X,\n"
            "and is then automatically deactivated when the program is next closed.\n"
            "In the diagnostic mode a new \"logs\" folder appears on your screen, and\n"
            "in it two files are created: \"wsjtx_syslog.log\" and \"WSJT-X_RigControl.log\".\n"
            "Open these files with a text editor and look for error messages,\n"
            "or send these files to the development team for further analysis.\n"
            "\n"
            "In dagnostic mode, you should close the program as soon as the fault\n"
            "has appeared, because the two log files grow to large sizes quickly.\n"
            "\n"
            "If you have accidentally switched to diagnostic mode, simply click\n"
            "\"Default event logging\" again.");
}

void MainWindow::on_actionDisable_event_logging_triggered()
{
#if defined(Q_OS_WIN)
    static QFile f {QDir {ApplicationPaths::data ()}.absoluteFilePath ("wsjtx_log_config.ini")};
#else
    static QFile f {QDir {ApplicationPaths::config ()}.absoluteFilePath ("wsjtx_log_config.ini")};
#endif
    if(!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
      QMessageBox mb;
      mb.setText("Cannot write wsjtx_log_config.ini file");
      mb.exec();
      return;
    }
    QString EventConfig = (
            "\[Core]\n"
            "DisableLogging=\"true\""
            );
    QTextStream out(&f);
    out << EventConfig;
    f.close();
    QFile::remove (QDir {ApplicationPaths::data ()}.absoluteFilePath ("wsjtx_syslog.log"));
}

void MainWindow:: on_actionBand_Buttons_triggered ()
{
  if (ui->actionBand_Buttons->isChecked()) {
    ui->actionVHF_UHF_Buttons->setVisible(true);
  } else {
    ui->actionVHF_UHF_Buttons->setVisible(false);
  }
}

void MainWindow:: on_actionVHF_UHF_Buttons_triggered ()
{
  check_button_color();
}

void MainWindow::refreshWaitFeatureControls()
{
  check_button_color();
}

void MainWindow::check_button_color()
{
    WaitFeatureContext const waitContext {
      m_mode,
      m_specOp,
      m_config.Wait_features_enabled(),
      ui->cbAutoSeq->isChecked(),
      !m_hisCall.isEmpty(),
      m_config.NCCC_Sprint()
    };
    auto const waitAndCallEligible = wait_and_call_arming_eligible (waitContext);
    auto const enableTxWarning = m_dxSelectedWithoutTx ? EnableTxWarning::NONE : enable_tx_warning (waitContext);
    auto expiredContext = [this] (std::optional<WaitRetryContext> const& attempt) {
      return attempt && (!isWaitStation (attempt->call)
        || attempt->mode != m_mode || attempt->band != nominalRxBand () || attempt->period != m_TRperiod);
    };
    if (expiredContext(m_waitReplyAttempt)) cancelWaitRetry(true);
    if (expiredContext(m_waitCallAttempt)
        || (m_waitCallTimeoutOwner == WaitCallTimeoutOwner::WaitAndCall
            && m_config.Wait_features_enabled() && !waitAndCallEligible))
      cancelWaitRetry(false);

    if (!m_config.Wait_features_enabled()) {
      pounce = false;
      m_pounceSelectionTimer.stop();
      m_autoRespondSelectionLatch.clear();
    }
    if (!waitAndCallEligible) {
      ui->DX_Call_Button->setChecked (false);
      wait_and_call = false;
    } else if (!ui->DX_Call_Button->isChecked()) {
      wait_and_call = false;
    }

    auto const callState = wait_and_call ? State::Transmit
      : wait_and_call_warning_eligible (waitContext) ? State::Warning : State::Idle;
    Theme::setState (ui->DX_Call_Button, callState);

    auto const respondMode = ui->respondComboBox->currentText();
    auto const respondPolicy = autoRespondPolicy ();
    if (m_config.Wait_features_enabled()) {
        if (waitAndCallEligible) {
            ui->DX_Call_Button->setToolTip("Toggle Wait & Call On/Off.\n"
                                           "Right-click to clear the DX Call box.");
        } else if (!ui->cbAutoSeq->isChecked()) {
            ui->DX_Call_Button->setToolTip("Wait & Call requires Auto-Seq.\n"
                                           "Right-click to clear the DX Call box.");
        } else if (!wait_and_call_mode_supported (m_mode)
                   || (SpecOp::HOUND == m_specOp && "FT8" != m_mode)) {
            ui->DX_Call_Button->setToolTip("Wait & Call is unavailable in this mode.\n"
                                           "Right-click to clear the DX Call box.");
        } else if (SpecOp::NONE != m_specOp && SpecOp::HOUND != m_specOp) {
            ui->DX_Call_Button->setToolTip("Wait & Call is unavailable for this special operation.\n"
                                           "Right-click to clear the DX Call box.");
        } else {
            ui->DX_Call_Button->setToolTip("Enter a DX call to enable Wait & Call.\n"
                                           "Right-click to clear the DX Call box.");
        }
    } else {
        ui->DX_Call_Button->setToolTip("Right-click to clear the DX Call box");
    }

    QString autoButtonToolTip {"Toggle Auto-Tx On/Off"};
    if (pounce && (!respondActive () || respondPolicy == AutoRespondPolicy::None)) {
        autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                            "Wait & Pounce is armed but paused.\n"
                            "Right-click to turn Wait & Pounce Off.";
    } else if (pounce) {
        autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                            "Wait & Pounce is On.\n"
                            "Right-click to turn Wait & Pounce Off.";
    } else if (!m_auto && EnableTxWarning::HOUND_AUTO_REPLY == enableTxWarning) {
        autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                            "Hound mode can enable Auto-Tx when the selected Fox replies.";
    } else if (!m_auto && EnableTxWarning::NCCC_SPRINT == enableTxWarning) {
        autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                            "NCCC Sprint can enable Auto-Tx when the selected station replies.";
    } else if (!m_auto && EnableTxWarning::WAIT_AND_REPLY == enableTxWarning) {
        autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                            "Wait & Reply can enable Auto-Tx when the selected station replies.";
    } else if (m_config.Wait_features_enabled()) {
        if (respondPolicy == AutoRespondPolicy::None) {
            autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                                "Wait & Pounce requires a CQ response mode.\n"
                                "Change CQ: None to another option.";
        } else if (m_auto) {
            autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                                "Turn Auto-Tx Off before enabling Wait & Pounce.";
        } else if (SpecOp::FOX==m_specOp) {
            autoButtonToolTip = "Toggle Auto-Tx On/Off.\n"
                                "Wait & Pounce is unavailable in Fox mode.";
        } else {
            autoButtonToolTip = QString {"Toggle Auto-Tx On/Off.\n"
                                         "Right-click to enable Wait & Pounce using %1."}.arg(respondMode);
        }
    }
    if (autoSequenceActive () && respondActive () && respondPolicy != AutoRespondPolicy::None) {
        autoButtonToolTip += "\nA direct caller may replace a pending CQ or QRZ.";
    }
    ui->autoButton->setToolTip(autoButtonToolTip);
    ui->DX_Call_Button->setAccessibleDescription(ui->DX_Call_Button->toolTip());
    ui->autoButton->setAccessibleDescription(ui->autoButton->toolTip());
    if (m_config.alternate_erase_button()) {
        ui->EraseButton->setToolTip("Left-click to erase left window.\n"
                                    "Right-click to erase right window.");
    } else {
        ui->EraseButton->setToolTip("Erase right window.\n"
                                    "Double-click to erase both windows.");
    }
    auto const autoState = m_auto ? State::Transmit : pounce ? State::Waiting
      : EnableTxWarning::NONE != enableTxWarning ? State::Warning
      : Theme::idleAutoButtonState ();
    auto const show_state = Theme::systemContrast () || Theme::nightRendering () || Theme::activeId () == Theme::Id::ColorblindSafe;
    auto const auto_text = show_state && autoState == State::Waiting ? tr ("Wait && Pounce")
      : show_state && autoState == State::Warning ? tr ("E&nable Tx (warning)") : tr ("E&nable Tx");
    if (ui->autoButton->text () != auto_text) ui->autoButton->setText (auto_text);
    ui->autoButton->setAccessibleName (show_state ? tr ("Enable Tx") : QString {});
    Theme::setState (ui->autoButton, autoState);
    if (pounce && !m_auto) {
        ui->autoButton->setChecked(false);  // ensure auoButton is unchecked
    }
    if (m_config.Territory1()=="") {
      ui->actionHideTerritory1->setText("Hide stations from Territory 1");
      ui->actionHighlightTerritory1->setText("Highlight stations from Territory 1");
    } else {
      ui->actionHideTerritory1->setText("Hide stations from " + m_config.Territory1());
      ui->actionHighlightTerritory1->setText("Highlight stations from " + m_config.Territory1());
    }
    if (m_config.Territory2()=="") {
      ui->actionHideTerritory2->setText("Hide stations from Territory 2");
      ui->actionHighlightTerritory2->setText("Highlight stations from Territory 2");
    } else {
      ui->actionHideTerritory2->setText("Hide stations from " + m_config.Territory2());
      ui->actionHighlightTerritory2->setText("Highlight stations from " + m_config.Territory2());
    }
    if (m_config.Territory3()=="") {
      ui->actionHideTerritory3->setText("Hide stations from Territory 3");
      ui->actionHighlightTerritory3->setText("Highlight stations from Territory 3");
    } else {
      ui->actionHideTerritory3->setText("Hide stations from " + m_config.Territory3());
      ui->actionHighlightTerritory3->setText("Highlight stations from " + m_config.Territory3());
    }
    if (m_config.Territory4()=="") {
      ui->actionHideTerritory4->setText("Hide stations from Territory 4");
      ui->actionHighlightTerritory4->setText("Highlight stations from Territory 4");
    } else {
      ui->actionHideTerritory4->setText("Hide stations from " + m_config.Territory4());
      ui->actionHighlightTerritory4->setText("Highlight stations from " + m_config.Territory4());
    }

    if (m_config.twoDays()) {
      ui->actionHideToday->setText(tr ("Hide stations worked today or yesterday"));
      ui->actionIgnoreToday->setText(tr ("Skip worked today or yesterday (auto-calling)"));
      ui->actionHighlightToday->setText(tr ("Highlight callsigns worked today or yesterday"));
    } else {
      ui->actionHideToday->setText(tr ("Hide stations worked today"));
      ui->actionIgnoreToday->setText(tr ("Skip worked today (auto-calling)"));
      ui->actionHighlightToday->setText(tr ("Highlight callsigns worked today"));
    }

    auto const set_button_state = [less_coloring = m_config.button_coloring_disabled ()] (QPushButton * button, State state) {
      Theme::setState (button, less_coloring ? State::Normal : state);
    };
    set_button_state (ui->pb15A, (m_mode=="Q65" && m_config.enable_VHF_features() && m_TRperiod==15 && m_nSubMode==0) ? State::Active : State::Idle);
    set_button_state (ui->pb15C, (m_mode=="Q65" && m_config.enable_VHF_features() && m_TRperiod==15 && m_nSubMode==2) ? State::Active : State::Idle);
    set_button_state (ui->pb30B, (m_mode=="Q65" && m_config.enable_VHF_features() && m_TRperiod==30 && m_nSubMode==1) ? State::Active : State::Idle);
    set_button_state (ui->pb60C, (m_mode=="Q65" && m_config.enable_VHF_features() && m_TRperiod==60 && m_nSubMode==2) ? State::Active : State::Idle);
    set_button_state (ui->pb60D, (m_mode=="Q65" && m_config.enable_VHF_features() && m_TRperiod==60 && m_nSubMode==3) ? State::Active : State::Idle);
    set_button_state (ui->pb60E, (m_mode=="Q65" && m_config.enable_VHF_features() && m_TRperiod==60 && m_nSubMode==4) ? State::Active : State::Idle);
    set_button_state (ui->houndButton, ui->houndButton->isChecked () ? State::Transmit
                      : SpecOp::FOX == m_specOp ? State::Warning : State::Idle);
    set_button_state (ui->ft8Button, (m_mode=="FT8") ? State::Active : State::Idle);
    set_button_state (ui->ft4Button, (m_mode=="FT4") ? State::Active : State::Idle);
    set_button_state (ui->msk144Button, (m_mode=="MSK144") ? State::Active : State::Idle);
    set_button_state (ui->q65Button, (m_mode=="Q65") ? State::Active : State::Idle);
    set_button_state (ui->jt65Button, (m_mode=="JT65") ? State::Active : State::Idle);
    set_button_state (ui->echoButton, (m_mode=="Echo" && ui->echoButton->isVisible()) ? State::Active : State::Idle);
    if (m_config.enable_VHF_features() && m_config.decode_at_52s()) {
        ui->echoButton->setVisible (true);
    } else {
        ui->echoButton->setVisible (false);
    }
    auto const shorthand = m_mode == "JT65" && m_config.enable_VHF_features () && ui->cbShMsgs->isChecked ();
    for (QLineEdit * editor : {ui->tx3, ui->tx4})
      {
        update_dynamic_property (editor, "wsjtxShorthand", shorthand);
      }
    update_dynamic_property (ui->tx5, "wsjtxShorthand", shorthand);
    if (ui->actionBand_Buttons->isChecked()) {
      QString band=m_config.bands()->find(m_operatingFrequency.rx ());
      if (ui->actionVHF_UHF_Buttons->isChecked()) {
          ui->pb160->setVisible(false);
          ui->pb80->setVisible(false);
          ui->pb60->setVisible(false);
          ui->pb40->setVisible(false);
          ui->pb30->setVisible(false);
          ui->pb20->setVisible(false);
          ui->pb17->setVisible(false);
          ui->pb15->setVisible(false);
          ui->pb12->setVisible(false);
          ui->pb10->setVisible(false);
          ui->pb8->setVisible(true);
          ui->pb6->setVisible(false);
          ui->pb2->setVisible(false);
          ui->pb70->setVisible(false);
          ui->pb50->setVisible(true);
          ui->pb4->setVisible(true);
          ui->pb144->setVisible(true);
          ui->pb220->setVisible(true);
          ui->pb432->setVisible(true);
          ui->pb902->setVisible(true);
          ui->pb23->setVisible(true);
          ui->pb13->setVisible(true);
          ui->pb9->setVisible(true);
          ui->pb5G->setVisible(true);
          ui->pb10G->setVisible(true);
          ui->pb24G->setVisible(true);
          Theme::setState (ui->pb8, (band=="8m") ? State::Active : State::Idle);
          Theme::setState (ui->pb50, (band=="6m") ? State::Active : State::Idle);
          Theme::setState (ui->pb4, (band=="4m") ? State::Active : State::Idle);
          Theme::setState (ui->pb144, (band=="2m") ? State::Active : State::Idle);
          Theme::setState (ui->pb220, (band=="1.25m") ? State::Active : State::Idle);
          Theme::setState (ui->pb432, (band=="70cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb902, (band=="33cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb23, (band=="23cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb13, (band=="13cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb9, (band=="9cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb5G, (band=="6cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb10G, (band=="3cm") ? State::Active : State::Idle);
          Theme::setState (ui->pb24G, (band=="1.25cm") ? State::Active : State::Idle);
      } else {
        ui->pb160->setVisible(true);
        ui->pb80->setVisible(true);
        ui->pb60->setVisible(true);
        ui->pb40->setVisible(true);
        ui->pb30->setVisible(true);
        ui->pb20->setVisible(true);
        ui->pb17->setVisible(true);
        ui->pb15->setVisible(true);
        ui->pb12->setVisible(true);
        ui->pb10->setVisible(true);
        ui->pb8->setVisible(false);
        ui->pb6->setVisible(true);
        ui->pb2->setVisible(true);
        ui->pb70->setVisible(true);
        ui->pb50->setVisible(false);
        ui->pb4->setVisible(false);
        ui->pb144->setVisible(false);
        ui->pb220->setVisible(false);
        ui->pb432->setVisible(false);
        ui->pb902->setVisible(false);
        ui->pb23->setVisible(false);
        ui->pb13->setVisible(false);
        ui->pb9->setVisible(false);
        ui->pb5G->setVisible(false);
        ui->pb10G->setVisible(false);
        ui->pb24G->setVisible(false);
        Theme::setState (ui->pb160, (band=="160m") ? State::Active : State::Idle);
        Theme::setState (ui->pb80, (band=="80m") ? State::Active : State::Idle);
        Theme::setState (ui->pb60, (band=="60m") ? State::Active : State::Idle);
        Theme::setState (ui->pb40, (band=="40m") ? State::Active : State::Idle);
        Theme::setState (ui->pb30, (band=="30m") ? State::Active : State::Idle);
        Theme::setState (ui->pb20, (band=="20m") ? State::Active : State::Idle);
        Theme::setState (ui->pb17, (band=="17m") ? State::Active : State::Idle);
        Theme::setState (ui->pb15, (band=="15m") ? State::Active : State::Idle);
        Theme::setState (ui->pb12, (band=="12m") ? State::Active : State::Idle);
        Theme::setState (ui->pb10, (band=="10m") ? State::Active : State::Idle);
        Theme::setState (ui->pb6, (band=="6m") ? State::Active : State::Idle);
        if (band=="4m" or band=="1.25m" ) {
            Theme::setState (ui->pb2, State::Warning);
        } else {
            Theme::setState (ui->pb2, band == "2m" ? State::Active : State::Idle);
        }
        if (band=="23cm") {
            Theme::setState (ui->pb70, State::Warning);
        } else {
            Theme::setState (ui->pb70, band == "70cm" ? State::Active : State::Idle);
        }
      }
    } else {
      ui->pb160->setVisible(false);
      ui->pb80->setVisible(false);
      ui->pb60->setVisible(false);
      ui->pb40->setVisible(false);
      ui->pb30->setVisible(false);
      ui->pb20->setVisible(false);
      ui->pb17->setVisible(false);
      ui->pb15->setVisible(false);
      ui->pb12->setVisible(false);
      ui->pb10->setVisible(false);
      ui->pb8->setVisible(false);
      ui->pb6->setVisible(false);
      ui->pb2->setVisible(false);
      ui->pb70->setVisible(false);
      ui->pb50->setVisible(false);
      ui->pb4->setVisible(false);
      ui->pb144->setVisible(false);
      ui->pb220->setVisible(false);
      ui->pb432->setVisible(false);
      ui->pb902->setVisible(false);
      ui->pb23->setVisible(false);
      ui->pb13->setVisible(false);
      ui->pb9->setVisible(false);
      ui->pb5G->setVisible(false);
      ui->pb10G->setVisible(false);
      ui->pb24G->setVisible(false);
    }
    Theme::setState (ui->monitorButton,
      ui->monitorButton->isChecked () ? (m_saveAll || m_saveDecoded ? State::Warning : State::Active)
                                      : State::Idle);
    if (ui->pbBandHopping->isChecked()) {
      keep_last_tx_label = false;
      Theme::setState (ui->pbBandHopping, State::Transmit);
      last_tx_label.setText(" Band Hopping On ");
      Theme::setState (&last_tx_label, State::Transmit);
      Theme::setState (ui->genStdMsgsPushButton, State::Warning);
    } else {
      Theme::setState (ui->pbBandHopping, State::Normal);
      if (!keep_last_tx_label) last_tx_label.setText ("");
      Theme::setState (&last_tx_label, State::Normal);
      Theme::setState (ui->genStdMsgsPushButton, State::Normal);
    }
}



























void MainWindow::read_txLog()
{
    QFile logfile {writable_file_path (m_config.writeable_data_dir (), "wsjtx.log")};
    QString text;
    if (logfile.open (QIODevice::ReadOnly | QIODevice::Text)) {
        auto loaded = read_qso_text (logfile);
        if (!loaded) return;
        text = std::move (*loaded);
        logfile.close ();
    } else if (logfile.exists ()) return;
    if (!txLog.replaceText (std::move (text))) return;
    if (ui->actionIgnoreToday->isChecked () || ui->actionHideToday->isChecked ()
        || ui->actionHighlightToday->isChecked ())
      txLog.prepare (QDateTime::currentDateTimeUtc ().date ());
    refreshCallRosterPresentation ();
}

void MainWindow::on_actionErase_Tx_Log_triggered()
{
  int ret = MessageBox::query_message (this, tr ("Confirm Erase"),
          tr ("Are you sure you want to erase the Tx Log?"));
  if(ret==MessageBox::Yes) {
    QFile logFile {writable_file_path (m_config.writeable_data_dir (), "wsjtx.log")};
    logFile.remove();
    txLog.clear ();
    refreshCallRosterPresentation ();
  }
}

void MainWindow::openDecodeRulesEditor ()
{
  if (!m_config.unified_decode_rules_available ())
    {
      m_config.select_decode_rules_page ();
      on_actionSettings_triggered ();
    }
  else if (m_config.edit_decode_rules (this))
    {
      cancelBestSPForCQSelection ();
      check_button_color ();
    }
}

void MainWindow::updateHiddenStationsActionLabel ()
{
  if (!m_hiddenStationsAction) return;
  auto const active = m_config.builtin_decode_rules ().active_hidden_station_count ();
  m_hiddenStationsAction->setText (active > 0
    ? tr ("Hidden Stations (%1)…").arg (active)
    : tr ("Hidden Stations…"));
}

void MainWindow::hideStation (QString const& callsign, bool includePortable)
{
  auto const normalized = Radio::normalize_callsign (callsign);
  if (normalized.isEmpty ()) return;
  if (!DecodeRules::is_valid_hidden_station_callsign (normalized))
    {
      showStatusMessage (tr ("\"%1\" is not a valid callsign to hide.").arg (normalized));
      return;
    }
  if (m_config.decode_rule_editor_active ())
    {
      m_config.raise_active_decode_rule_editor ();
      return;
    }
  auto const resolve_portable_base = [this] (QString const& call) {
    auto const base = Radio::suggested_portable_base (call, [this] (QString const& token) {
      return isKnownDxccPrefix (token);
    });
    return (!base.isEmpty () && base != call && !base.contains (QLatin1Char ('/'))) ? base : QString {};
  };
  auto const prior_list = m_config.builtin_decode_rules ().hidden_stations;
  DecodeRules::HiddenStationEntry saved_entry;
  bool limit_reached {false};
  bool list_changed {false};
  bool added_only {false};
  bool const saved = m_config.mutate_hidden_stations ([&] (auto& list) {
    auto it = std::find_if (list.begin (), list.end (), [&normalized] (auto const& e) {
      return Radio::normalize_callsign (e.callsign_) == normalized;
    });
    if (it != list.end ())
      {
        auto updated = *it;
        updated.enabled_ = true;
        updated.skip_only_ = false;
        updated.include_portable_ = updated.include_portable_ || includePortable;
        if (updated.include_portable_ && updated.portable_base_.isEmpty ())
          updated.portable_base_ = resolve_portable_base (updated.callsign_);
        saved_entry = updated;
        if (!(*it == updated))
          {
            *it = updated;
            list_changed = true;
          }
      }
    else
      {
        saved_entry = {normalized, includePortable, true, false,
                       includePortable ? resolve_portable_base (normalized) : QString {}};
        bool collapsed_any {false};
        // Replacing redundant exact entries covered by a new portable entry keeps the count accurate.
        if (includePortable)
          {
            auto const before_collapse = list.size ();
            list.erase (std::remove_if (list.begin (), list.end (), [&saved_entry] (auto const& existing) {
              return existing.enabled_ && !existing.skip_only_ && !existing.include_portable_
                && saved_entry.matches (existing.callsign_);
            }), list.end ());
            collapsed_any = list.size () != before_collapse;
          }
        if (list.size () >= DecodeRules::maximum_hidden_stations)
          {
            limit_reached = true;
            return;
          }
        list.append (saved_entry);
        list_changed = true;
        added_only = !collapsed_any;
      }
    if (includePortable && saved_entry.include_portable_)
      {
        auto const before_size = list.size ();
        list.erase (std::remove_if (list.begin (), list.end (), [&saved_entry] (auto const& existing) {
          return existing.callsign_ != saved_entry.callsign_
            && existing.enabled_ && !existing.skip_only_ && !existing.include_portable_
            && saved_entry.matches (existing.callsign_);
        }), list.end ());
        if (list.size () != before_size)
          {
            list_changed = true;
            added_only = false;
          }
      }
  });
  if (limit_reached)
    {
      if (m_filterStatusPopup) m_filterStatusPopup->hide ();
      MessageBox::warning_message (this, tr ("Could not save Hidden Stations"),
                                   tr ("Hidden Stations is limited to %1 entries.").arg (DecodeRules::maximum_hidden_stations));
      return;
    }
  if (!saved)
    {
      if (m_filterStatusPopup) m_filterStatusPopup->hide ();
      MessageBox::warning_message (this, tr ("Could not save Hidden Stations"),
                                   tr ("The hidden station list could not be written to this profile."));
      return;
    }
  check_button_color ();
  if (!list_changed)
    {
      showStatusMessage (tr ("%1 is already hidden.").arg (normalized));
      return;
    }

  auto const after_list = m_config.builtin_decode_rules ().hidden_stations;
  auto const undo = [this, prior_list, after_list, saved_entry, added_only] {
    if (m_config.decode_rule_editor_active ())
      {
        m_config.raise_active_decode_rule_editor ();
        return;
      }
    if (!m_config.mutate_hidden_stations ([&] (auto& list) {
      if (list == after_list)
        {
          list = prior_list;
        }
      else if (added_only)
        {
          auto it = std::find (list.begin (), list.end (), saved_entry);
          if (it != list.end ()) list.erase (it);
        }
    }))
      {
        MessageBox::warning_message (this, tr ("Could not save Hidden Stations"),
                                     tr ("The hidden station list could not be written to this profile."));
        return;
      }
    check_button_color ();
  };
  if (isActiveQsoPartner (normalized))
    {
      bandActivityDisplay ()->showHideConfirmation (
        tr ("Active QSO with %1 continues; hidden afterward").arg (normalized), {}, {}, undo);
    }
  else if (!saved_entry.include_portable_ && normalized.contains (QLatin1Char ('/')))
    {
      auto const base = resolve_portable_base (normalized);
      if (!base.isEmpty () && base != normalized)
        {
          bandActivityDisplay ()->showHideConfirmation (
            tr ("%1 hidden").arg (normalized),
            tr ("Hide all %1 portable").arg (base),
            [this, base] { hideStation (base, true); },
            undo);
        }
      else
        {
          bandActivityDisplay ()->showHideConfirmation (
            tr ("%1 hidden").arg (normalized),
            tr ("Include portable"),
            [this, normalized] { hideStation (normalized, true); },
            undo);
        }
    }
  else if (!saved_entry.include_portable_)
    {
      bandActivityDisplay ()->showHideConfirmation (
        tr ("%1 hidden").arg (normalized),
        tr ("Include portable"),
        [this, normalized] { hideStation (normalized, true); },
        undo);
    }
  else
    {
      bandActivityDisplay ()->showHideConfirmation (
        tr ("%1 (incl. portable) hidden").arg (normalized), {}, {}, undo);
    }
}

void MainWindow::unhideStation (QString const& callsign)
{
  auto const normalized = Radio::normalize_callsign (callsign);
  if (normalized.isEmpty ()) return;
  if (m_config.decode_rule_editor_active ())
    {
      m_config.raise_active_decode_rule_editor ();
      return;
    }
  auto const prior_list = m_config.builtin_decode_rules ().hidden_stations;
  QList<DecodeRules::HiddenStationEntry> removed;
  if (!m_config.mutate_hidden_stations ([&normalized, &removed] (auto& list) {
    auto it = std::remove_if (list.begin (), list.end (), [&normalized, &removed] (auto const& entry) {
      bool const hit = entry.enabled_ && !entry.skip_only_ && entry.matches (normalized);
      if (hit) removed.append (entry);
      return hit;
    });
    list.erase (it, list.end ());
  }))
    {
      if (m_filterStatusPopup) m_filterStatusPopup->hide ();
      MessageBox::warning_message (this, tr ("Could not save Hidden Stations"),
                                   tr ("The hidden station list could not be written to this profile."));
      return;
    }
  check_button_color ();
  if (removed.isEmpty ()) return;

  auto const after_list = m_config.builtin_decode_rules ().hidden_stations;
  auto const undo = [this, prior_list, after_list] {
    if (m_config.decode_rule_editor_active ())
      {
        m_config.raise_active_decode_rule_editor ();
        return;
      }
    if (!m_config.mutate_hidden_stations ([&] (auto& list) {
      if (list == after_list) list = prior_list;
    }))
      {
        MessageBox::warning_message (this, tr ("Could not save Hidden Stations"),
                                     tr ("The hidden station list could not be written to this profile."));
        return;
      }
    check_button_color ();
  };
  bool const removed_portable = std::any_of (removed.cbegin (), removed.cend (), [] (auto const& e) {
    return e.include_portable_;
  });
  auto const message = removed_portable
    ? tr ("%1 unhidden (removed portable hide rule)").arg (normalized)
    : tr ("%1 unhidden").arg (normalized);
  bandActivityDisplay ()->showHideConfirmation (message, {}, {}, undo);
}

QString MainWindow::plainFilterReason (QString const& ruleKey, QString const& band) const
{
  if (ruleKey == QLatin1String ("HideB4"))
    return band.isEmpty () ? tr ("Worked before on this band") : tr ("Worked before on %1").arg (band);
  if (ruleKey == QLatin1String ("HideToday"))
    return m_config.twoDays () ? tr ("Worked today or yesterday") : tr ("Worked today");
  if (ruleKey == QLatin1String ("Blacklisted")) return tr ("Blacklist matched");
  if (ruleKey == QLatin1String ("Whitelisted")) return tr ("Not in Whitelist");
  if (ruleKey == QLatin1String ("HideEU")) return tr ("Continent: Europe");
  if (ruleKey == QLatin1String ("HideNA")) return tr ("Continent: North America");
  if (ruleKey == QLatin1String ("HideSA")) return tr ("Continent: South America");
  if (ruleKey == QLatin1String ("HideAS")) return tr ("Continent: Asia");
  if (ruleKey == QLatin1String ("HideAF")) return tr ("Continent: Africa");
  if (ruleKey == QLatin1String ("HideOC")) return tr ("Continent: Oceania");
  if (ruleKey == QLatin1String ("HideAN")) return tr ("Continent: Antarctica");
  if (ruleKey == QLatin1String ("HideTerritory1"))
    return tr ("Country: %1").arg (m_config.Territory1 ().isEmpty () ? tr ("Territory 1") : m_config.Territory1 ());
  if (ruleKey == QLatin1String ("HideTerritory2"))
    return tr ("Country: %1").arg (m_config.Territory2 ().isEmpty () ? tr ("Territory 2") : m_config.Territory2 ());
  if (ruleKey == QLatin1String ("HideTerritory3"))
    return tr ("Country: %1").arg (m_config.Territory3 ().isEmpty () ? tr ("Territory 3") : m_config.Territory3 ());
  if (ruleKey == QLatin1String ("HideTerritory4"))
    return tr ("Country: %1").arg (m_config.Territory4 ().isEmpty () ? tr ("Territory 4") : m_config.Territory4 ());
  return ruleKey.isEmpty () ? tr ("Filtered") : ruleKey;
}

void MainWindow::recordHiddenDecode (DecodedText const& message, QString const& band, QString const& mode,
                                     QString const& reason, bool fromHiddenStation, bool hiddenCaller,
                                     bool playback)
{
  if (playback || m_diskData) return;
  auto const utc = QDateTime::currentDateTimeUtc ().toString (QStringLiteral ("hh:mm"));
  auto const sender = message.fields ().sender;
  auto const payload = message.payload ().trimmed ();
  auto const id = m_recentHiddenDecodes.isEmpty () ? 1 : m_recentHiddenDecodes.first ().id + 1;
  m_recentHiddenDecodes.prepend (RecentHiddenDecode {
    id, utc, band, mode, sender, payload.isEmpty () ? message.string ().trimmed () : payload,
    reason, fromHiddenStation
  });
  while (m_recentHiddenDecodes.size () > 15) m_recentHiddenDecodes.removeLast ();

  if (hiddenCaller && !sender.isEmpty ())
    {
      auto const normalized = Radio::normalize_callsign (sender);
      m_hiddenCallers.erase (std::remove_if (m_hiddenCallers.begin (), m_hiddenCallers.end (),
        [&normalized] (auto const& existing) {
          return Radio::normalize_callsign (existing.callsign) == normalized;
        }), m_hiddenCallers.end ());
      m_hiddenCallers.prepend (HiddenCallerEntry {
        sender, utc, payload.isEmpty () ? message.string ().trimmed () : payload
      });
      while (m_hiddenCallers.size () > 10) m_hiddenCallers.removeLast ();
      updateFilterStatusButton ();
    }
  else if (m_filterStatusPopup && m_filterStatusPopup->isVisible ())
    {
      m_filterStatusPopup->queueSnapshot ([this] { return buildFilterStatusSnapshot (); });
    }
}

FilterStatusSnapshot MainWindow::buildFilterStatusSnapshot (bool includeRecent)
{
  FilterStatusSnapshot snap;
  snap.bypass = ui->cbBypass->isChecked ();
  bool const unified_available = m_config.unified_decode_rules_available ();
  snap.hiddenCallers = m_hiddenCallers;
  for (auto& caller : snap.hiddenCallers) caller.canUnhide = unified_available;
  auto const& builtins = m_config.builtin_decode_rules ();
  if (includeRecent)
    {
      snap.recentHidden = m_recentHiddenDecodes;
      for (auto& record : snap.recentHidden)
        record.canUnhide = unified_available && record.fromHiddenStation
          && builtins.matches_hidden_station (record.sender);
    }

  auto const toggle_off = [this] (QString const& key) {
    return [this, key] {
      if (m_config.decode_rule_editor_active ())
        {
          if (m_filterStatusPopup) m_filterStatusPopup->hide ();
          m_config.raise_active_decode_rule_editor ();
          return;
        }
      if (!m_config.set_decode_rule_menu_switch (key, false))
        {
          if (m_filterStatusPopup) m_filterStatusPopup->hide ();
          MessageBox::warning_message (this, tr ("Could not save filter setting"),
                                       tr ("The filter setting could not be written to this profile."));
        }
      check_button_color ();
      updateFilterStatusButton ();
    };
  };

  auto const toggle_worked_off = [this] (QString const& hide_key, QString const& skip_key) {
    return [this, hide_key, skip_key] {
      if (m_config.decode_rule_editor_active ())
        {
          if (m_filterStatusPopup) m_filterStatusPopup->hide ();
          m_config.raise_active_decode_rule_editor ();
          return;
        }
      if (!m_config.set_worked_filter_mode (hide_key, skip_key, false, false))
        {
          if (m_filterStatusPopup) m_filterStatusPopup->hide ();
          MessageBox::warning_message (this, tr ("Could not save filter setting"),
                                       tr ("The filter setting could not be written to this profile."));
        }
      check_button_color ();
      updateFilterStatusButton ();
    };
  };

  bool const wait_pounce_only = m_config.filters_for_Wait_and_Pounce_only ();
  auto const scope_suffix = wait_pounce_only ? tr (" (auto-calling only)") : QString {};

  auto const active_hidden = builtins.active_hidden_station_count ();
  auto const skip_only = builtins.active_skip_only_station_count ();
  if (active_hidden > 0 || skip_only > 0)
    {
      auto title = active_hidden > 0 ? tr ("Hidden stations (%1 active)").arg (active_hidden) : QString {};
      if (skip_only > 0)
        {
          if (!title.isEmpty ()) title += QStringLiteral (" · ");
          title += tr ("Auto-calling only (%1 skipped)").arg (skip_only);
        }
      snap.activeFilters.append ({
        QStringLiteral ("HiddenStations"), title,
        tr ("Edit…"),
        [this] {
          if (m_filterStatusPopup) m_filterStatusPopup->hide ();
          if (!m_config.unified_decode_rules_available ())
            {
              m_config.select_decode_rules_page ();
              on_actionSettings_triggered ();
            }
          else if (m_config.edit_hidden_stations (this))
            {
              cancelBestSPForCQSelection ();
              check_button_color ();
            }
        }
      });
    }
  if (ui->actionHideB4->isChecked ())
    snap.activeFilters.append ({QStringLiteral ("HideB4"),
                                wait_pounce_only ? tr ("Worked before on band (auto-calling only)")
                                                 : tr ("Worked before on band (Hide)"),
                                tr ("Off"), toggle_worked_off (QStringLiteral ("HideB4"), QStringLiteral ("IgnoreB4"))});
  else if (ui->actionIgnoreB4->isChecked ())
    snap.activeFilters.append ({QStringLiteral ("IgnoreB4"),
                                tr ("Worked before on band (skip auto-calling)"),
                                tr ("Off"), toggle_worked_off (QStringLiteral ("HideB4"), QStringLiteral ("IgnoreB4"))});
  if (ui->actionHideToday->isChecked ())
    snap.activeFilters.append ({
      QStringLiteral ("HideToday"),
      wait_pounce_only
        ? (m_config.twoDays () ? tr ("Worked today or yesterday (auto-calling only)")
                               : tr ("Worked today (auto-calling only)"))
        : (m_config.twoDays () ? tr ("Worked today or yesterday (Hide)")
                               : tr ("Worked today (Hide)")),
      tr ("Off"), toggle_worked_off (QStringLiteral ("HideToday"), QStringLiteral ("IgnoreToday"))
    });
  else if (ui->actionIgnoreToday->isChecked ())
    snap.activeFilters.append ({
      QStringLiteral ("IgnoreToday"),
      m_config.twoDays () ? tr ("Worked today or yesterday (skip auto-calling)")
                          : tr ("Worked today (skip auto-calling)"),
      tr ("Off"), toggle_worked_off (QStringLiteral ("HideToday"), QStringLiteral ("IgnoreToday"))
    });
  if (cqOnlyActive ())
    {
      snap.activeFilters.append ({
        QStringLiteral ("CQOnly"), tr ("CQ only"), tr ("Off"),
        [this] { ui->cbCQonly->setChecked (false); }
      });
    }

  QStringList continents;
  struct ContItem { QAction * action; char const * key; char const * code; };
  ContItem const cont_items[] = {
    {ui->actionHideEU, "HideEU", "EU"}, {ui->actionHideNA, "HideNA", "NA"},
    {ui->actionHideSA, "HideSA", "SA"}, {ui->actionHideAS, "HideAS", "AS"},
    {ui->actionHideAF, "HideAF", "AF"}, {ui->actionHideOC, "HideOC", "OC"},
    {ui->actionHideAN, "HideAN", "AN"},
  };
  for (auto const& c : cont_items)
    if (c.action->isChecked ()) continents << QString::fromLatin1 (c.code);
  if (!continents.isEmpty ())
    {
      snap.activeFilters.append ({
        QStringLiteral ("Continents"),
        (wait_pounce_only ? tr ("Continents filtered (auto-calling only): %1")
                          : tr ("Continents hidden: %1")).arg (continents.join (QStringLiteral (", "))),
        tr ("Off"),
        [this] {
          if (m_config.decode_rule_editor_active ())
            {
              if (m_filterStatusPopup) m_filterStatusPopup->hide ();
              m_config.raise_active_decode_rule_editor ();
              return;
            }
          QVector<QPair<QString, bool>> const clear_all {
            {QStringLiteral ("HideEU"), false}, {QStringLiteral ("HideNA"), false},
            {QStringLiteral ("HideSA"), false}, {QStringLiteral ("HideAS"), false},
            {QStringLiteral ("HideAF"), false}, {QStringLiteral ("HideOC"), false},
            {QStringLiteral ("HideAN"), false},
          };
          if (!m_config.set_decode_rule_menu_switches (clear_all))
            {
              if (m_filterStatusPopup) m_filterStatusPopup->hide ();
              MessageBox::warning_message (this, tr ("Could not save filter setting"),
                                           tr ("The filter setting could not be written to this profile."));
            }
          check_button_color ();
          updateFilterStatusButton ();
        }
      });
    }

  auto add_territory = [&] (QAction * act, QString const& key, QString const& name, int idx) {
    if (act->isChecked ())
      snap.activeFilters.append ({
        key,
        (wait_pounce_only ? tr ("Country filtered (auto-calling only): %1")
                          : tr ("Country hidden: %1")).arg (name.isEmpty () ? tr ("Territory %1").arg (idx) : name),
        tr ("Off"), toggle_off (key)
      });
  };
  add_territory (ui->actionHideTerritory1, QStringLiteral ("HideTerritory1"), m_config.Territory1 (), 1);
  add_territory (ui->actionHideTerritory2, QStringLiteral ("HideTerritory2"), m_config.Territory2 (), 2);
  add_territory (ui->actionHideTerritory3, QStringLiteral ("HideTerritory3"), m_config.Territory3 (), 3);
  add_territory (ui->actionHideTerritory4, QStringLiteral ("HideTerritory4"), m_config.Territory4 (), 4);

  if (m_specOp == SpecOp::NONE || m_specOp == SpecOp::HOUND)
    {
      auto count_non_empty = [] (QStringList const& list) {
        int count {0};
        for (auto const& s : list)
          if (!s.trimmed ().isEmpty ()) ++count;
        return count;
      };
      if (m_config.Blacklisted ())
        snap.activeFilters.append ({
          QStringLiteral ("Blacklisted"),
          tr ("Hide messages containing (%1)").arg (count_non_empty (m_config.blacklist_keywords ())) + scope_suffix,
          tr ("Off"), toggle_off (QStringLiteral ("Blacklisted"))
        });
      if (m_config.Whitelisted ())
        snap.activeFilters.append ({
          QStringLiteral ("Whitelisted"),
          tr ("Show only messages containing (%1)").arg (count_non_empty (m_config.whitelist_keywords ())) + scope_suffix,
          tr ("Off"), toggle_off (QStringLiteral ("Whitelisted"))
        });
    }
  if (m_specOp == SpecOp::NONE && m_mode != "JTTY" && m_mode != "WSPR" && m_mode != "Echo" && m_mode != "FreqCal"
      && m_config.decode_rule_filters_enabled ())
    {
      snap.activeFilters.append ({
        QStringLiteral ("CustomHide"), tr ("Custom Hide rules"), tr ("Edit…"),
        [this] {
          if (m_filterStatusPopup) m_filterStatusPopup->hide ();
          if (!m_config.unified_decode_rules_available ())
            {
              m_config.select_decode_rules_page ();
              on_actionSettings_triggered ();
            }
          else if (m_config.edit_advanced_decode_rules (this))
            {
              cancelBestSPForCQSelection ();
              check_button_color ();
            }
        }
      });
    }
  return snap;
}

void MainWindow::updateFilterStatusButton ()
{
  if (!m_filterStatusButton) return;
  auto const snap = buildFilterStatusSnapshot (false);
  int const count = snap.activeFilters.size ();
  bool const bypass = snap.bypass;
  bool const cq_only = cqOnlyActive ();
  bool const has_callers = !snap.hiddenCallers.isEmpty ();
  bool const show_btn = count > 0 || has_callers || bypass;
  m_filterStatusButton->setVisible (show_btn);
  if (show_btn)
    {
      QString text;
      State state = State::Information;
      if (bypass && cq_only)
        {
          text = tr ("Filters bypassed · CQ only");
          state = State::Information;
        }
      else if (bypass)
        {
          text = tr ("Filters bypassed (BP)");
          state = State::Active;
        }
      else if (count > 0)
        {
          text = tr ("Filters On (%1)").arg (count);
          state = State::Information;
        }
      else
        {
          text = tr ("Hidden callers");
          state = State::Information;
        }
      if (has_callers)
        text += snap.hiddenCallers.size () == 1
          ? tr (" · 1 hidden caller")
          : tr (" · %1 hidden callers").arg (snap.hiddenCallers.size ());
      m_filterStatusButton->setText (text);
      m_filterStatusButton->setAccessibleName (text);
      Theme::setState (m_filterStatusButton, state);
    }
  else
    {
      m_filterStatusButton->setAccessibleName (tr ("Filter status"));
    }
  if (m_filterStatusPopup && m_filterStatusPopup->isVisible ())
    m_filterStatusPopup->queueSnapshot ([this] { return buildFilterStatusSnapshot (); });
}

void MainWindow::showFilterStatusPopup ()
{
  if (!m_filterStatusPopup)
    {
      m_filterStatusPopup = new FilterStatusPopup {this};
      connect (m_filterStatusPopup, &FilterStatusPopup::bypassToggled, ui->cbBypass, &QCheckBox::setChecked);
      connect (m_filterStatusPopup, &FilterStatusPopup::unhideStationRequested, this, &MainWindow::unhideStation);
      connect (m_filterStatusPopup, &FilterStatusPopup::dismissHiddenCallersRequested, this, [this] {
        m_hiddenCallers.clear ();
        updateFilterStatusButton ();
      });
      connect (m_filterStatusPopup, &FilterStatusPopup::editFiltersRequested, this, &MainWindow::openDecodeRulesEditor);
      connect (m_filterStatusPopup, &FilterStatusPopup::openAdvancedRulesRequested, this, [this] {
        if (!m_config.unified_decode_rules_available ())
          {
            m_config.select_decode_rules_page ();
            on_actionSettings_triggered ();
          }
        else if (m_config.edit_advanced_decode_rules (this))
          {
            cancelBestSPForCQSelection ();
            check_button_color ();
          }
      });
    }
  m_filterStatusPopup->setSnapshot (buildFilterStatusSnapshot ());
  m_filterStatusPopup->popupAbove (m_filterStatusButton);
}

void MainWindow::read_ALLCALL7()
{
  static QFile AllCall7File {m_decoderDataDir.absoluteFilePath ("ALLCALL7.TXT")};
  QTextStream AllCall7Stream(&AllCall7File);
  if(AllCall7File.open(QIODevice::ReadOnly | QIODevice::Text)) {
    while (!AllCall7Stream.atEnd()) {
      ALLCALL7 = AllCall7Stream.readAll();
    }
    AllCall7Stream.flush();
    AllCall7File.close();
  }
}

void MainWindow::remove_old_files(const QString &directoryPath, int daysOld)
{
    QDir dir(directoryPath);
    if (!dir.exists()) {
        qWarning() << "Directory does not exist:" << directoryPath;
        return;
    }
    dir.setFilter(QDir::Files);
    QDateTime timeThreshold = QDateTime::currentDateTime().addDays(-daysOld);
    QFileInfoList fileList = dir.entryInfoList();
    foreach(QFileInfo fileInfo, fileList) {
        if(fileInfo.lastModified() < timeThreshold) {
            if(!QFile::remove(fileInfo.absoluteFilePath())) {
              qWarning() << "Could not delete file:" << fileInfo.absoluteFilePath();
            } else {
              qDebug() << "Deleted old file:" << fileInfo.absoluteFilePath();
            }
        }
    }
}

void MainWindow::alertQSYmessage ()
{
  playAlertSound (m_config.alert_sound_file ("Message.wav"), this,
                  m_config.alert_audio_output ());
}

DecodeOutputPlan::ExperimentalFilterDecision MainWindow::experimentalFT8Filter (DecodedText const& decodedtext, bool filtered) const
{
  DecodeOutputPlan::ExperimentalFilterContext context;
  context.mode = m_mode;
  context.multithreadFt8 = m_multithreadFT8;
  context.reduceFalseDecodes = ui->actionReduce_false_decodes->isChecked();
  context.allCallsigns = ALLCALL7;
  context.alreadyFiltered = filtered;
  return DecodeOutputPlan::decideExperimentalFilter (decodedtext, context);
}

void MainWindow::processFoxSignals(const DecodedText& decodedtext)
{
  if (m_mode == "FT8" && m_specOp == SpecOp::FOX) foxRxSequencer(decodedtext);
}

void MainWindow::processSFoxVerification(const DecodedText& decodedtext0, bool& filtered)
{
#ifdef FOX_OTP
          if (SpecOp::HOUND == m_specOp)
          {
            // Payload formats (from column 24 onward):
            //   Standard:  CALL.OTP        e.g. "K8R.920749"
            //   SuperFox:  $VERIFY$ CALL OTP  e.g. "$VERIFY$ VP2X/K1JT 920749"
            // Callsigns may include '/' and decoder output may contain variable spacing.
            static const QRegularExpression stdPayloadRe{
                QStringLiteral("^([A-Z0-9]{2,6})\\.([0-9]{6})$")};
            static const QRegularExpression verifyPayloadRe{
                QStringLiteral("^\\$VERIFY\\$\\s+([A-Z0-9/]{2,13})\\s+([0-9]{6})$")};

            QString const payload = decodedtext0.mid(24, -1).trimmed();
            QString callsign, otp;
            unsigned int hz = 0;

            QRegularExpressionMatch payloadMatch = stdPayloadRe.match(payload);
            if (payloadMatch.hasMatch()) {
              callsign = payloadMatch.captured(1);
              otp = payloadMatch.captured(2);
              hz = static_cast<unsigned int>(decodedtext0.frequencyOffset());
            } else if (m_config.superFox() &&
                       (payloadMatch = verifyPayloadRe.match(payload)).hasMatch()) {
              callsign = payloadMatch.captured(1);
              otp = payloadMatch.captured(2);
              hz = 750;
            }

            if (!callsign.isEmpty()) {
              if (!m_config.ShowOTP() || otp == QLatin1String("000000"))
                filtered = true;

              QDateTime verifyDateTime;
              if (m_diskData) {
                verifyDateTime = m_UTCdiskDateTime;
              } else {
                verifyDateTime = QDateTime(QDateTime::currentDateTimeUtc().date(),
                                           QTime::fromString(decodedtext0.left(6), "hhmmss"));
              }
              if (otp != QLatin1String("000000")) {
                // Automatic checks must never open the interactive certificate prompt.
                if (!m_foxNetwork) m_foxNetwork = new QNetworkAccessManager {this};
                FoxVerifier *fv = new FoxVerifier(http_user_agent (),
                                                  m_foxNetwork,
                                                  m_config.OTPUrl(),
                                                  callsign,
                                                  verifyDateTime,
                                                  otp,
                                                  hz);
                fv->setParent(m_foxNetwork);
                connect(fv, &FoxVerifier::verifyComplete, this, &MainWindow::handleVerifyMsg);
                connect(fv, &FoxVerifier::verifyError, this,
                        [this] (int, QDateTime, QString const& call, QString const&, unsigned, QString const& reason) {
                  if (isHoundOperation ())
                    showStatusMessage (tr ("Could not verify %1: %2").arg (call, reason));
                });
                connect(fv, &FoxVerifier::verifyComplete, fv, &QObject::deleteLater);
                connect(fv, &FoxVerifier::verifyError, fv, &QObject::deleteLater);
              }
            }
          }
#endif
}

MainWindow::WaitReaction MainWindow::processWaitReplyCall(
  DecodedText const& message, DecodedMessageReaction::WaitDecodeSource source,
  bool * block_right_display)
{
  if (m_hisCall.isEmpty() || m_diskData) return WaitReaction::NoReaction;
  auto const receivedPeriod = source == DecodedMessageReaction::WaitDecodeSource::SlowDecoder
    ? m_activeJt9Decode.context.sequenceStart : m_dateTimeSeqStart;
  auto stale = [this] (std::optional<WaitRetryContext> const& attempt) {
    return attempt && (!isWaitStation (attempt->call)
      || attempt->mode != m_mode || attempt->band != nominalRxBand () || attempt->period != m_TRperiod);
  };
  if (stale(m_waitReplyAttempt)) cancelWaitRetry(true);
  if (stale(m_waitCallAttempt)) cancelWaitRetry(false);
  acknowledgeWaitReply(message, receivedPeriod);

  if (!waitDecodeEligible (source, m_mode, m_specOp)) return DecodedMessageReaction::ReactionDisposition::NoReaction;
  auto snapshot = qsoReactionSnapshot();
  snapshot.waitStationIgnored = m_config.builtin_decode_rules ().skips_station (message.fields ().sender, true)
    && !isActiveQsoPartner (message.fields ().sender);
  auto const plan = DecodedMessageReaction::planWaitReplyCall(message, snapshot, source);
  if (!applyWaitReactionPlan(plan, message, block_right_display))
    return DecodedMessageReaction::ReactionDisposition::NoReaction;
  return plan.disposition;
}

bool MainWindow::waitDecodeEligible (DecodedMessageReaction::WaitDecodeSource source, QString const& mode,
                                    SpecialOperatingActivity activity) const
{
  if (m_dxSelectedWithoutTx) return false;
  bool const waitFeaturesEnabled = m_config.Wait_features_enabled();
  WaitFeatureContext const waitContext {
    mode,
    activity,
    waitFeaturesEnabled,
    ui->cbAutoSeq->isChecked(),
    !m_hisCall.isEmpty(),
    m_config.NCCC_Sprint()
  };
  bool const waitReply = waitFeaturesEnabled && !ui->autoButton->isChecked();
  bool const waitCall = wait_and_call && wait_and_call_arming_eligible (waitContext);
  if (source == DecodedMessageReaction::WaitDecodeSource::SlowDecoder) {
    return slow_wait_feature_mode_supported (mode)
      && (nccc_sprint_auto_reply (waitContext) || waitReply || (waitCall && !no_wait_and_call));
  }
  return mode == QLatin1String ("MSK144") && (waitReply || waitCall || ui->DX_Call_Button->isChecked());
}
DecodeOutputPlan::KeywordFilterContext MainWindow::keywordFilterContext (
  DecodeRules::BuiltinRuleSettings const& rules, QString const& mode, SpecialOperatingActivity activity) const
{
  DecodeOutputPlan::KeywordFilterContext context;
  context.mode = mode;
  context.specOp = activity;
  context.filterBySecondWord = rules.enabled (QStringLiteral ("FiltersForWord2"));
  context.alwaysPass = rules.enabled (QStringLiteral ("AlwaysPass"));
  context.passKeywords = rules.entries (QStringLiteral ("Pass"));
  context.blacklistEnabled = rules.enabled (QStringLiteral ("Blacklisted"));
  context.blacklistKeywords = rules.entries (QStringLiteral ("Blacklist"));
  context.whitelistEnabled = rules.enabled (QStringLiteral ("Whitelisted"));
  context.whitelistKeywords = rules.entries (QStringLiteral ("Whitelist"));
  context.waitAndPounceOnly = rules.enabled (QStringLiteral ("FiltersForWaitAndPounceOnly"));
  context.bypass = ui->cbBypass->isChecked ();
  context.pounce = pounce;
  context.respondPolicy = autoRespondPolicy ();
  return context;
}

DecodeOutputPlan::VisibilityFilterContext MainWindow::visibilityFilterContext (DecodeRules::BuiltinRuleSettings const * draft) const
{
  auto const enabled = [draft] (QAction const * action, QString const& key) {
    return draft ? draft->enabled (key) : action->isChecked ();
  };
  auto const& rules = draft ? *draft : m_config.builtin_decode_rules ();
  DecodeOutputPlan::VisibilityFilterContext visibility;
  visibility.bypass = ui->cbBypass->isChecked ();
  visibility.hideTerritory1 = enabled (ui->actionHideTerritory1, QStringLiteral ("HideTerritory1"));
  visibility.hideTerritory2 = enabled (ui->actionHideTerritory2, QStringLiteral ("HideTerritory2"));
  visibility.hideTerritory3 = enabled (ui->actionHideTerritory3, QStringLiteral ("HideTerritory3"));
  visibility.hideTerritory4 = enabled (ui->actionHideTerritory4, QStringLiteral ("HideTerritory4"));
  visibility.territory1 = rules.text (QStringLiteral ("Territory1"));
  visibility.territory2 = rules.text (QStringLiteral ("Territory2"));
  visibility.territory3 = rules.text (QStringLiteral ("Territory3"));
  visibility.territory4 = rules.text (QStringLiteral ("Territory4"));
  visibility.hideWorkedBefore = enabled (ui->actionHideB4, QStringLiteral ("HideB4"));
  visibility.hideEurope = enabled (ui->actionHideEU, QStringLiteral ("HideEU"));
  visibility.hideAsia = enabled (ui->actionHideAS, QStringLiteral ("HideAS"));
  visibility.hideNorthAmerica = enabled (ui->actionHideNA, QStringLiteral ("HideNA"));
  visibility.hideSouthAmerica = enabled (ui->actionHideSA, QStringLiteral ("HideSA"));
  visibility.hideAfrica = enabled (ui->actionHideAF, QStringLiteral ("HideAF"));
  visibility.hideOceania = enabled (ui->actionHideOC, QStringLiteral ("HideOC"));
  visibility.hideAntarctica = enabled (ui->actionHideAN, QStringLiteral ("HideAN"));
  visibility.hideIgnored = false;
  visibility.hideWorkedToday = enabled (ui->actionHideToday, QStringLiteral ("HideToday"));
  return visibility;
}

MessageFilterLogic::FilterContext MainWindow::msk144FilterContext (
  DecodeRules::BuiltinRuleSettings const * draft, DecodeRules::EditorSample const * sample) const
{
  auto const& rules = draft ? *draft : m_config.builtin_decode_rules ();
  auto const activity = sample ? sample->special_activity : m_specOp;
  auto const keyword = keywordFilterContext (rules, QStringLiteral ("MSK144"), activity);
  auto const visibility = visibilityFilterContext (draft);
  MessageFilterLogic::FilterContext context;
  context.entityView = m_config.include_WAE_entities () ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC;
  context.specOp = activity;
  context.bypass = keyword.bypass;
  context.filtersForWord2 = keyword.filterBySecondWord;
  context.filtersForWaitAndPounceOnly = keyword.waitAndPounceOnly;
  context.alwaysPass = keyword.alwaysPass;
  context.blacklisted = keyword.blacklistEnabled;
  context.whitelisted = keyword.whitelistEnabled;
  context.passKeywords = keyword.passKeywords;
  context.blacklistKeywords = keyword.blacklistKeywords;
  context.whitelistKeywords = keyword.whitelistKeywords;
  context.hideTerritory1 = visibility.hideTerritory1;
  context.hideTerritory2 = visibility.hideTerritory2;
  context.hideTerritory3 = visibility.hideTerritory3;
  context.hideTerritory4 = visibility.hideTerritory4;
  context.hideB4 = visibility.hideWorkedBefore;
  context.hideEU = visibility.hideEurope;
  context.hideAS = visibility.hideAsia;
  context.hideNA = visibility.hideNorthAmerica;
  context.hideSA = visibility.hideSouthAmerica;
  context.hideAF = visibility.hideAfrica;
  context.hideOC = visibility.hideOceania;
  context.hideAN = visibility.hideAntarctica;
  context.territory1 = visibility.territory1;
  context.territory2 = visibility.territory2;
  context.territory3 = visibility.territory3;
  context.territory4 = visibility.territory4;
  context.currentBand = sample ? sample->context.band_ : nominalRxBand ();
  context.mode = QStringLiteral ("MSK144");
  context.pounce = keyword.pounce;
  context.respondPolicy = keyword.respondPolicy;
  return context;
}

bool MainWindow::isActiveQsoPartner (QString const& sender) const
{
  if (sender.isEmpty ()) return false;
  auto const normalizedSender = Radio::normalize_callsign (sender);
  if (m_mode == QLatin1String ("FT8") && m_specOp == SpecOp::FOX)
    {
      if (m_foxQSOinProgress.contains (normalizedSender)) return true;
      if (!normalizedSender.contains (QLatin1Char ('/')))
        {
          QString matched;
          for (auto const& hound : m_foxQSOinProgress)
            {
              auto const normalizedHound = Radio::normalize_callsign (hound);
              if (normalizedHound.contains (QLatin1Char ('/'))
                  && Radio::base_callsign (normalizedHound) == normalizedSender)
                {
                  if (!matched.isEmpty ()) return false;
                  matched = normalizedHound;
                }
            }
          if (!matched.isEmpty ()) return true;
        }
      return false;
    }
  if (m_hisCall.isEmpty () || m_bCallingCQ) return false;
  if (!m_auto && !m_transmitting) return false;
  if (m_QSOProgress == CALLING) return false;
  return DecodedMessageReaction::isSelectedStation (
    normalizedSender, m_hisCall, m_mode, m_specOp, m_config.superFox ());
}

bool MainWindow::isStationHidden (QString const& sender) const
{
  return m_config.builtin_decode_rules ().matches_hidden_station (sender);
}

bool MainWindow::isStationHiddenPortable (QString const& base) const
{
  auto const normalized = Radio::normalize_callsign (base);
  if (normalized.isEmpty ()) return false;
  auto const& entries = m_config.builtin_decode_rules ().hidden_stations;
  return std::any_of (entries.cbegin (), entries.cend (), [&normalized] (auto const& entry) {
    return entry.enabled_ && !entry.skip_only_ && entry.include_portable_ && entry.matches (normalized);
  });
}

MainWindow::HiddenDecodePresentation MainWindow::hiddenDecodePresentation (
  DecodedText const& decoded, QString const& sender, QString const& operatorCall,
  DecodeRules::BuiltinRuleSettings const * draft) const
{
  auto const& rules = draft ? *draft : m_config.builtin_decode_rules ();
  HiddenDecodePresentation result;
  bool const matched = rules.matches_hidden_station (sender, &result.entry);
  result.muteAlerts = matched;
  result.hidden = matched && !isActiveQsoPartner (sender);
  if (result.hidden)
    {
      result.caller = DecodeRules::addressed_to_operator (decoded, operatorCall);
      result.revealCaller = result.caller && rules.enabled (QStringLiteral ("ShowHiddenCallers"));
      result.suppress = !result.revealCaller && !ui->cbBypass->isChecked ();
    }
  return result;
}

QString MainWindow::hiddenStationReason (DecodeRules::HiddenStationEntry const& entry) const
{
  return entry.include_portable_ ? tr ("Hidden station (%1 + portable)").arg (entry.callsign_)
                                 : tr ("Hidden station (%1)").arg (entry.callsign_);
}

void MainWindow::rebuildDisplayedHoundCallers ()
{
  QStringList visible;
  if (!m_rawHoundCallers.isEmpty ())
    {
      for (auto const& line : m_rawHoundCallers.split (QLatin1Char ('\n'), Qt::SkipEmptyParts))
        {
          if (suppressHoundCaller (line.section (QLatin1Char (' '), 0, 0))) continue;
          visible << line;
          if (m_Nlist > 0 && visible.size () >= m_Nlist) break;
        }
    }
  m_nSortedHounds = visible.size ();
  m_houndCallers = visible.isEmpty () ? QString {} : visible.join (QLatin1Char ('\n')) + QLatin1Char ('\n');
}

void MainWindow::pruneHiddenHoundQueue ()
{
  if (m_mode != QLatin1String ("FT8") || m_specOp != SpecOp::FOX || m_houndQueue.isEmpty ()) return;
  bool changed {false};
  for (auto it = m_houndQueue.begin (); it != m_houndQueue.end ();)
    {
      auto const hc = it->mid (0, 12).trimmed ();
      if (isStationHidden (hc) && !isActiveQsoPartner (hc))
        {
          it = m_houndQueue.erase (it);
          changed = true;
        }
      else ++it;
    }
  if (changed) refreshHoundQueueDisplay ();
}

void MainWindow::refreshHiddenStationPresentation ()
{
  auto const& rules = m_config.builtin_decode_rules ();
  if (!ui->cbBypass->isChecked () && rules.active_hidden_station_count () > 0)
    {
      bool const revealCallers = rules.enabled (QStringLiteral ("ShowHiddenCallers"));
      auto const myCall = m_config.my_callsign ();
      auto const remove = [this, &rules, revealCallers, &myCall] (
        QString const& call, WaterfallCalls::Kind kind, QString const& line) {
        bool isCaller = kind == WaterfallCalls::Kind::Me;
        if (revealCallers && !line.isEmpty () && !line.startsWith (QLatin1String ("WSPR ")))
          isCaller = DecodeRules::addressed_to_operator (DecodedText {line, m_mode}, myCall);
        return !(revealCallers && isCaller)
          && rules.matches_hidden_station (call) && !isActiveQsoPartner (call);
      };
      if (m_wideGraph) m_wideGraph->removeCallLabelsWhere (remove);
      if (m_iqWaterfall) m_iqWaterfall->removeCallLabelsWhere (remove);
    }
  if (m_mode == QLatin1String ("Q65") && m_ActiveStationsWidget)
    {
      if (m_specOp == SpecOp::Q65_PILEUP || m_specOp == SpecOp::NA_VHF
          || m_specOp == SpecOp::ARRL_DIGI || m_specOp == SpecOp::WW_DIGI)
        refreshPileupList ();
      else
        displayQ65ActiveStations ();
    }
  if (m_mode != QLatin1String ("FT8") || m_specOp != SpecOp::FOX) return;
  pruneHiddenHoundQueue ();
  if (m_rawHoundCallers.isEmpty ()) return;
  rebuildDisplayedHoundCallers ();
  showHoundCallers ();
}

bool MainWindow::suppressHoundCaller (QString const& call) const
{
  auto const& rules = m_config.builtin_decode_rules ();
  return !ui->cbBypass->isChecked () && !rules.enabled (QStringLiteral ("ShowHiddenCallers"))
    && rules.matches_hidden_station (call) && !isActiveQsoPartner (call);
}

void MainWindow::showHoundCallers ()
{
  auto * pane = bandActivityDisplay ();
  pane->setHighlightedHoundText (m_houndCallers);
  for (auto const& line : m_houndCallers.split (QLatin1Char ('\n'), Qt::SkipEmptyParts))
    {
      auto const call = line.section (QLatin1Char (' '), 0, 0);
      if (isStationHidden (call) && !isActiveQsoPartner (call))
        pane->highlight_displayed_callsign (call, Theme::Text::Blocked);
    }
}

bool MainWindow::isKnownDxccPrefix (QString const& token, std::optional<bool> includeWae) const
{
  if (!m_logBook.countries ()) return false;
  bool const useWae = includeWae.value_or (m_config.include_WAE_entities ());
  return m_logBook.countries ()->is_known_prefix (
    token, useWae ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC);
}

DecodeOutputPlan::SelectionExclusions MainWindow::selectionExclusions (
  DecodeClassification const& facts, QDate const& todayUtc, DecodeRules::BuiltinRuleSettings const * draft,
  bool example) const
{
  auto const enabled = [draft] (QAction const * action, QString const& key) {
    return draft ? draft->enabled (key) : action->isChecked ();
  };
  DecodeOutputPlan::SelectionFilterContext context;
  context.bypass = ui->cbBypass->isChecked ();
  auto const& rules = draft ? *draft : m_config.builtin_decode_rules ();
  context.hiddenStation = !example && rules.skips_station (facts.sender) && !isActiveQsoPartner (facts.sender);
  context.ignoreWorkedOnBand = enabled (ui->actionIgnoreB4, QStringLiteral ("IgnoreB4"))
    || enabled (ui->actionHideB4, QStringLiteral ("HideB4"));
  bool const skipToday = enabled (ui->actionIgnoreToday, QStringLiteral ("IgnoreToday"))
    || enabled (ui->actionHideToday, QStringLiteral ("HideToday"));
  if (!example && skipToday)
    context.ignoreWorkedToday = recentLookup (todayUtc, draft ? draft->enabled (QStringLiteral ("TwoDays")) : m_config.twoDays ());
  return DecodeOutputPlan::selectionExclusions (facts.sender, facts.workedOnBand && facts.workedOnBand->call, context);
}

DecodeOutputPlan::KeywordFilterDecision MainWindow::decodeFilterDecision (
  DecodedText const& decodedtext, bool initiallyFiltered, DecodeClassification const * classification,
  DecodeRules::BuiltinRuleSettings const * draft, DecodeRules::EditorSample const * sample) const
{
  auto const& rules = draft ? *draft : m_config.builtin_decode_rules ();
  auto const& mode = sample ? sample->context.mode_ : m_mode;
  auto const specOp = sample ? sample->special_activity : m_specOp;
  auto keywordContext = keywordFilterContext (rules, mode, specOp);
  keywordContext.alreadyFiltered = initiallyFiltered;
  auto keywordDecision = DecodeOutputPlan::decideKeywordFilter (decodedtext, keywordContext);
  if (!keywordDecision.continueProcessing) return keywordDecision;

  auto visibility = visibilityFilterContext (draft);
  visibility.alreadyFiltered = keywordDecision.filtered;
  visibility.alwaysPassed = keywordDecision.alwaysPassed;
  if (visibility.hideWorkedToday)
    visibility.workedRecently = recentLookup (QDateTime::currentDateTimeUtc ().date (),
                                              rules.enabled (QStringLiteral ("TwoDays")), sample && sample->example);
  visibility.countryName = [this, classification, sample] (QString const& deCall) {
    auto const entity_view = m_config.include_WAE_entities () ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC;
    if (classification && classification->sender == deCall && classification->entity)
      return classification->entity->identity (entity_view).abbreviated_name;
    if (sample && sample->example) return QString {};
    return m_logBook.countries ()->lookup (deCall).identity (entity_view).abbreviated_name;
  };
  visibility.continent = [this, classification, sample] (QString const& deCall) -> QString {
    if (classification && classification->sender == deCall && classification->entity)
      return AD1CCty::continent (classification->entity->continent);
    if (sample && sample->example) return QString {};
    return AD1CCty::continent (m_logBook.countries ()->lookup (deCall).continent);
  };
  visibility.workedBeforeOnBand = [this, classification, &mode, sample] (QString const& deCall, QString const& deGrid) {
    if (classification && classification->sender == deCall)
      return classification->workedOnBand && classification->workedOnBand->call;
    if (sample && sample->example) return false;
    bool callWorked {false};
    bool countryWorked, gridWorked, continentWorked, cqZoneWorked, ituZoneWorked;
    auto const& lookedUp = m_logBook.countries ()->lookup (deCall);
    m_logBook.match (deCall, mode, deGrid, lookedUp, callWorked, countryWorked,
                     gridWorked, continentWorked, cqZoneWorked, ituZoneWorked,
                     sample ? sample->context.band_ : nominalRxBand ());
    return callWorked;
  };
  auto const decision = DecodeOutputPlan::decideVisibilityFilter (decodedtext, visibility);
  keywordDecision.filtered = decision.filtered;
  if (keywordDecision.ruleKey.isEmpty ()) {
    keywordDecision.ruleKey = decision.ruleKey;
    keywordDecision.reason = decision.reason;
  }
  return keywordDecision;
}

void MainWindow::completeBestSP (quint64 backendRequest)
{
  auto const now = QDateTime::currentDateTimeUtc ();
  if (m_bestSP.timeout (now))
    {
      setBestSPArmed (false, tr ("Best S+P timed out."));
      return;
    }
  if (m_bestSP.armed () && (m_mode != "FT4" || CALLING != m_QSOProgress
      || m_transmitting || m_txing || g_iptt || m_tx_when_ready || ptt1Timer.isActive ()
      || !activeDecodeOperatingContextMatchesCurrent ()))
    {
      setBestSPArmed (false);
      return;
    }
  auto const& context = m_activeJt9Decode.context;
  BestSPController::Policy const policy {m_config.best_sp_new_dxcc (), m_config.best_sp_new_call_on_band ()};
  auto const selected = m_bestSP.complete (
    {m_decodeCycleGeneration, backendRequest, context}, now, policy,
    [this, &context, &now] (DecodedText const& message, BestSPController::Policy const& currentPolicy)
      -> std::optional<BestSPController::Reason> {
      auto const facts = classifyDecode (message, context.mode, context.band, m_logBook);
      if (!facts.worked || facts.sender == m_config.my_callsign ()) return {};
      auto const filters = decodeFilterDecision (message, false, &facts);
      if (!filters.continueProcessing || filters.filtered) return {};
      if (selectionExclusions (facts, now.date ()).excluded ()) return {};
      if (currentPolicy.newDxcc && !facts.worked->entity) return BestSPController::Reason::NewDXCC;
      if (currentPolicy.newCallOnBand && facts.workedOnBand && !facts.workedOnBand->call)
        return BestSPController::Reason::CallBand;
      return {};
    });
  if (!selected) return;
  auto const reason = selected->reason == BestSPController::Reason::NewDXCC
    ? tr ("new DXCC entity") : tr ("callsign not worked on this band");
  setBestSPArmed (false, tr ("Best S+P selected %1: %2.")
    .arg (selected->message.fields().sender, reason));
  QScopedValueRollback<bool> selectionContext {m_bDoubleClicked, true};
  processSyntheticMessage (selected->message, DecodedMessageReaction::SelectionOrigin::AutomaticSelection);
}


DecodeRules::DecodeContext MainWindow::decodeRuleContext (DecodedText const& decodedtext,
                                                          DecodeOperatingContext const * operatingContext,
                                                          DecodeClassification const * classification,
                                                          RuleSampleEvidence const * evidence)
{
  auto const operating = operatingContext ? *operatingContext : currentDecodeOperatingContext ();
  auto const& builtins = m_config.builtin_decode_rules ();
  DecodeRules::ContextInputs inputs;
  inputs.receiver_id_ = QStringLiteral ("main-receiver");
  inputs.session_id_ = m_ruleSession;
  inputs.evaluation_utc_ = evidence && evidence->evaluated.isValid () ? evidence->evaluated : QDateTime::currentDateTimeUtc ();
  inputs.lazy_geography_ = true;
  if (!builtins.subdivisions.isEmpty ())
    {
      inputs.subdivision_ = [&builtins, utc = inputs.evaluation_utc_] (QString const& call) {
        return DecodeRules::find_subdivision (builtins.subdivisions, call, utc);
      };
      inputs.subdivision_source_ = QStringLiteral ("Decode Rules");
    }
  auto context = DecodeRules::build_context (decodedtext, operating,
    [this, sender = classification ? classification->sender : QString {},
     record = classification ? classification->entity : std::optional<AD1CCty::Record> {}] (QString const& call) {
      return record && sender == call ? *record : m_logBook.countries ()->lookup (call);
    },
    m_config.include_WAE_entities () ? AD1CCty::EntityView::WAE : AD1CCty::EntityView::DXCC, inputs);
  context.watchlists_ = builtins.watchlists;
  if (evidence && !evidence->recent_grid.isEmpty ())
    for (auto& candidate : context.calls_)
      if (candidate.is_target_)
        {
          candidate.recent_grid_ = evidence->recent_grid;
          candidate.recent_grid_provenance_ = evidence->grid_provenance;
        }
  auto const history = m_logBook.history_snapshot ();
  context.history_ = history.query_;
  context.history_revision_ = history.revision_;
  context.confirmation_ = history.confirmation_;
  context.confirmation_revision_ = history.revision_;
  context.lotw_activity_ = [snapshot = m_config.lotw_users ().snapshot ()] (QString const& call) {
    auto const activity = snapshot.lookup (call);
    DecodeRules::LotWActivity fact;
    fact.available_ = activity.available;
    fact.listed_ = activity.listed;
    fact.last_upload_ = activity.last_upload_utc;
    fact.revision_ = activity.revision;
    fact.source_id_ = activity.source_id;
    fact.snapshot_utc_ = activity.directory_modified_utc;
    fact.refreshing_ = activity.refreshing;
    fact.error_ = activity.error;
    return fact;
  };

  QMap<QPair<QString, QString>, bool> workedBefore;
  if (classification && classification->workedOnBand)
    workedBefore.insert (qMakePair (classification->sender, classification->grid), classification->workedOnBand->call);
  context.worked_before_ = [this, operating, cache = std::move (workedBefore)]
    (QString const& call, QString const& grid) mutable {
      auto const key = qMakePair (call, grid);
      auto const cached = cache.constFind (key);
      if (cached != cache.cend ()) return cached.value ();
      bool callB4onBand {false}, countryB4onBand {false}, gridB4onBand {false};
      bool continentB4onBand {false}, cqZoneB4onBand {false}, ituZoneB4onBand {false};
      auto const& looked_up = m_logBook.countries ()->lookup (call);
      m_logBook.match (call, operating.mode, grid, looked_up, callB4onBand, countryB4onBand, gridB4onBand,
                       continentB4onBand, cqZoneB4onBand, ituZoneB4onBand, operating.band);
      cache.insert (key, callB4onBand);
      return callB4onBand;
    };
  context.worked_today_ = recentLookup (QDateTime::currentDateTimeUtc ().date (), m_config.twoDays ());
  context.ignored_ = [this, cache = QMap<QString, bool> {}] (QString const& call) mutable {
    auto const cached = cache.constFind (call);
    if (cached != cache.cend ()) return cached.value ();
    bool const hidden = isStationHidden (call);
    cache.insert (call, hidden);
    return hidden;
  };

  return context;
}

std::shared_ptr<MainWindow::RuleSampleEvidence> MainWindow::rememberDecodeRuleSample (DecodedText const& message,
                                           DecodeOperatingContext const& reception,
                                           bool averaged, DecodedText const * displayed,
                                           bool haveFSpread, float fSpread)
{
  auto const& visible = displayed ? *displayed : message;
  if (!m_recentRuleDecodes.isEmpty ())
    {
      auto& recent = m_recentRuleDecodes.front ();
      if (recent.reception.sequenceStart == reception.sequenceStart
          && recent.reception.hasSameDecodeIdentity (reception)
          && recent.message.string () == message.string ()
          && recent.displayed.string () == visible.string ()
          && recent.averaged == averaged
          && recent.haveFSpread == haveFSpread
          && recent.reception.myGrid == reception.myGrid
          && recent.reception.receiveCall () == reception.receiveCall ()
          && (!haveFSpread || recent.fSpread == fSpread))
        {
          recent.evidence = std::make_shared<RuleSampleEvidence> (*recent.evidence);
          recent.evidence->routing = {};
          return recent.evidence;
        }
    }
  // Routing finishes after callbacks that may insert or evict other samples.
  auto evidence = std::make_shared<RuleSampleEvidence> ();
  evidence->evaluated = QDateTime::currentDateTimeUtc ();
  if (!reception.diskData && reception.receptionEnd.isValid ())
    {
      DecodeRules::ContextInputs inputs;
      inputs.receiver_id_ = QStringLiteral ("main-receiver");
      inputs.session_id_ = m_ruleSession;
      inputs.evaluation_utc_ = evidence->evaluated;
      auto observation = DecodeRules::build_observation (message, reception, inputs);
      m_recentRuleGrids.enrich (observation);
      if (!observation.calls_.isEmpty ())
        {
          auto const& sender = observation.calls_.first ();
          evidence->recent_grid = sender.recent_grid_;
          evidence->grid_provenance = sender.recent_grid_provenance_;
        }
    }
  constexpr int maximum_samples = 32;
  if (m_recentRuleDecodes.size () >= maximum_samples) m_recentRuleDecodes.removeLast ();
  m_recentRuleDecodes.prepend ({message, visible, reception, averaged, haveFSpread, fSpread, evidence});
  return evidence;
}

QList<DecodeRules::EditorSample> MainWindow::decodeRuleSamples ()
{
  QList<DecodeRules::EditorSample> samples;
  for (auto const& decode : m_recentRuleDecodes)
    {
      auto const& reception = decode.reception;
      auto const text = QStringLiteral ("%1 %2 %3 %4: %5")
        .arg (reception.sequenceStart.toUTC ().time ().toString (QStringLiteral ("HH:mm:ss")),
              reception.band, reception.mode, reception.diskData ? tr ("Playback") : tr ("Received"),
              decode.displayed.payload ());
      samples << DecodeRules::EditorSample {text, decodeRuleContext (decode.message, &reception, nullptr, decode.evidence.get ()),
                                            decode.message.string (),
                                            reception.specOp, decode.averaged, reception.myCall, {},
                                            decode.displayed.string (), decode.haveFSpread, decode.fSpread, decode.evidence->routing};
    }
  return samples;
}

DecodeRules::BuiltinRulePreview MainWindow::previewBuiltinDecodeRules (
  DecodeRules::BuiltinRuleSettings const& draft, DecodeRules::EditorSample const& sample) const
{
  DecodeRules::BuiltinRulePreview result;
  result.bypass = ui->cbBypass->isChecked ();
  auto const enabled = [&draft] (char const * key) {return draft.enabled (QLatin1String (key));};
  auto const& mode = sample.context.mode_;
  DecodedText const message {sample.decoded_line, mode};
  if (!message.hasValidHeader () || message.payload ().isEmpty ())
    {
      result.details << tr ("Built-in rules need a decoded message.");
      return result;
    }
  auto const display_message = bandActivityMessage (
    DecodedText {sample.displayed_line.isEmpty () ? sample.decoded_line : sample.displayed_line, mode}, mode);

  auto const& fields = message.fields ();
  auto const& sender = fields.sender;
  auto const classification = [&] {
    if (!sample.example) return classifyDecode (message, mode, sample.context.band_, m_logBook, &m_config.lotw_users ());
    DecodeClassification facts;
    facts.sender = sender;
    facts.grid = fields.grid;
    facts.entity = sample.example->entity;
    if (auto const worked = sample.example->worked)
      facts.workedOnBand = facts.worked = DecodeClassification::WorkedBefore {
        *worked, *worked, *worked || facts.grid.isEmpty (), *worked, *worked, *worked};
    facts.addHighlights (false);
    return facts;
  } ();
  bool const msk144 = mode == QLatin1String ("MSK144");
  bool const band_activity_route = !sample.averaged && !(mode == QLatin1String ("FT8") && sample.special_activity == SpecOp::FOX);
  bool const selection_only = enabled ("FiltersForWaitAndPounceOnly");
  bool const include_yesterday = enabled ("TwoDays");
  bool continue_processing {true};
  bool filtered_by_builtin {false};
  bool always_passed {false};
  bool whitelist_matched {false};
  QString winning_filter;
  if (msk144)
    {
      auto const filter = MessageFilterLogic::evaluateMSK144 (message, msk144FilterContext (&draft, &sample), &m_logBook);
      continue_processing = !filter.shouldReturn;
      filtered_by_builtin = filter.filtered;
      winning_filter = filter.ruleKey;
      always_passed = filter.alwaysPassed;
      whitelist_matched = filter.whitelistMatched;
      if (continue_processing && !sample.example)
        {
          auto const additional = msk144AdditionalFilterRule (sender, result.bypass,
                                                              enabled ("HideToday"), include_yesterday);
          if (!additional.isEmpty ())
            {
              filtered_by_builtin = true;
              if (winning_filter.isEmpty ()) winning_filter = additional;
            }
        }
    }
  else if (band_activity_route)
    {
      auto const filter = decodeFilterDecision (message, sample.routing.filtered_before_rules, &classification, &draft, &sample);
      if (sample.routing.filtered_before_rules)
        result.details << (sample.routing.filter_reason.isEmpty () ? tr ("Filtered before Decode Rules.")
                          : tr ("Reduce false decodes filtered this message (%1).").arg (sample.routing.filter_reason));
      continue_processing = filter.continueProcessing;
      filtered_by_builtin = filter.filtered;
      winning_filter = filter.ruleKey;
      always_passed = filter.alwaysPassed;
      whitelist_matched = filter.whitelistMatched;
    }
  result.hides_band_activity = band_activity_route && filtered_by_builtin && !selection_only;
  result.filters_automatic_selection = filtered_by_builtin;
  if (sample.example && !sample.example->worked && (m_config.DXCC () || enabled ("HideB4") || enabled ("HighlightB4")))
    result.details << tr ("Worked-before history is unavailable for this example.");
  if (result.bypass) result.details << tr ("BP bypasses the display filters and automatic-selection filters that honor it.");
  if (always_passed) result.details << tr ("Always Pass matched and took priority over keyword and geography filters.");
  if (whitelist_matched) result.details << tr ("Whitelist matched the filter list.");
  if (!winning_filter.isEmpty ())
    {
      struct FilterLabel {char const * key; char const * label;};
      static FilterLabel const labels[] = {
        {"Blacklisted", QT_TR_NOOP ("Blacklist matched")},
        {"Whitelisted", QT_TR_NOOP ("Whitelist did not match")},
        {"HideB4", QT_TR_NOOP ("Worked before on this band")},
        {"HideToday", QT_TR_NOOP ("Worked recently")},
        {"HideIgnored", QT_TR_NOOP ("Hidden stations")},
        {"HideEU", QT_TR_NOOP ("Europe")}, {"HideAS", QT_TR_NOOP ("Asia")},
        {"HideNA", QT_TR_NOOP ("North America")}, {"HideSA", QT_TR_NOOP ("South America")},
        {"HideAF", QT_TR_NOOP ("Africa")}, {"HideOC", QT_TR_NOOP ("Oceania")},
        {"HideAN", QT_TR_NOOP ("Antarctica")},
      };
      QString name;
      if (winning_filter.startsWith (QLatin1String ("HideTerritory")))
        name = tr ("Territory %1").arg (winning_filter.right (1));
      else
        for (auto const& entry : labels)
          if (winning_filter == QLatin1String (entry.key)) {name = tr (entry.label); break;}
      if (filtered_by_builtin) result.details << tr ("Filter result from %1.").arg (name);
      else result.details << tr ("%1 would filter this decode with BP off.").arg (name);
    }

  auto const hidden = sample.example ? HiddenDecodePresentation {}
    : hiddenDecodePresentation (message, sender, sample.context.operator_call_, &draft);
  bool const effective_hidden = hidden.hidden;
  bool const hidden_for_alerts = hidden.muteAlerts;
  bool const hide_station_row = hidden.suppress;
  if (hide_station_row)
    {
      result.hides_band_activity = true;
      result.details << tr ("Hidden station removes this decode from Band Activity and Rx Frequency, mutes alerts, and skips automatic calling.");
    }
  else if (effective_hidden)
    {
      result.details << (result.bypass
        ? tr ("BP shows this hidden station on screen, but keeps it muted and skipped for automatic calling.")
        : tr ("Still show hidden stations when they call me shows this decode on screen, but keeps it muted and skipped for automatic calling."));
    }

  auto const exclusions = selectionExclusions (classification, QDateTime::currentDateTimeUtc ().date (),
                                                &draft, sample.example.has_value ());
  if (continue_processing)
    {
      result.filters_automatic_selection |= exclusions.excluded ();
      if (exclusions.listed) result.details << tr ("The station list excludes this station from automatic selection.");
      if (exclusions.workedRecently) result.details << tr ("Worked Today excludes this station from automatic selection.");
      if (exclusions.workedOnBand) result.details << tr ("Worked Before on Band excludes this station from automatic selection.");
    }
  bool const runtime_muted = DecodeOutputPlan::shouldMuteAlerts (
    exclusions, pounce || m_auto, result.bypass, hidden_for_alerts);
  using namespace DecodedMessageReaction;
  auto const waitSource = msk144 ? WaitDecodeSource::Msk144FastDecoder : WaitDecodeSource::SlowDecoder;
  if (mode == m_mode && !sample.example && !sample.context.playback_
      && draft.skips_station (sender, true)
      && !isActiveQsoPartner (sender)
      && waitDecodeEligible (waitSource, mode, sample.special_activity))
    {
      auto snapshot = qsoReactionSnapshot ();
      snapshot.mode = mode;
      snapshot.specOp = sample.special_activity;
      if (!sample.my_call.isEmpty ()) snapshot.myCall = sample.my_call;
      auto const reaction = planWaitReplyCall (message, snapshot, waitSource).disposition;
      if (reaction == ReactionDisposition::Reacted || reaction == ReactionDisposition::WaitCallOpening)
        {
          result.filters_automatic_selection = true;
          result.details << tr ("The station list blocks Wait & Reply/Call for this decode.");
        }
    }

  auto const call = sample.my_call.isEmpty () ? m_config.my_callsign () : sample.my_call;
  DisplayText::FormatDecodeRowOptions format_options;
  format_options.my_call = call;
  format_options.mode = mode;
  format_options.display_dxcc_entity = m_config.DXCC ();
  format_options.principal_prefix = m_config.ppfx ();
  format_options.cq_only = cqOnlyActive ();
  format_options.have_fspread = sample.have_fspread;
  format_options.fspread = sample.fspread;
  format_options.distance = calculateDistanceAndBearing (message);
  format_options.special_activity = sample.special_activity;
  format_options.highlight_items = &draft.colors;
  format_options.allow_unknown_worked = sample.example.has_value ();
  auto const formatted = DisplayText::formatDecodedRow (&m_config, display_message, classification,
                                                        m_logBook, format_options);
  result.display_line = formatted.text;
  result.payload_start = formatted.payload_start;
  result.payload_end = formatted.payload_end;
  result.row_highlight = formatted.colors;

  bool const reaches_row_formatter = band_activity_route && continue_processing && !result.hides_band_activity;
  bool const visible_row = reaches_row_formatter && formatted.visible_under_cq_only;
  result.keeps_caller_visible = band_activity_route && continue_processing && !sample.routing.filtered_before_rules && !hide_station_row
    && (hidden.revealCaller || keepCallerVisible (draft, message, sample.context.operator_call_, sample.special_activity,
                                sample.context.playback_, result.bypass, winning_filter));
  result.hides_band_activity &= !result.keeps_caller_visible;
  result.other_band_activity_suppression = !band_activity_route
    || (reaches_row_formatter && !visible_row && !result.keeps_caller_visible);
  if (sample.averaged) result.details << tr ("This decode is routed to the averaged messages.");
  else if (!band_activity_route) result.details << tr ("FT8 Fox uses its dedicated decode display.");
  else if (result.keeps_caller_visible) result.details << tr ("Keep callers visible applies to this decode.");
  else if (reaches_row_formatter && !visible_row) result.details << tr ("CQ-only hides the Band Activity row.");
  result.suppresses_custom_alert = suppressCustomDecodeAlert (sample.context.playback_, runtime_muted);
  result.custom_alert_preview = [this] (DecodeRules::EditorRuleEffects const& effects, DecodeRules::DecodeContext const& context) {
    auto const key = DecodeRules::alert_cooldown_key (effects, context);
    switch (m_customAlertCooldown.state (key, effects.cooldown_seconds))
      {
      case DecodeRules::AlertCooldown::State::Pending: return tr ("A matching custom alert is already pending.");
      case DecodeRules::AlertCooldown::State::CoolingDown: return tr ("The custom alert cooldown is active for this receive band and mode.");
      case DecodeRules::AlertCooldown::State::Ready: break;
      }
    auto const sound = effects.alert == QStringLiteral ("DXcall") ? DecodeAlertSound::DXcall : DecodeAlertSound::Wanted;
    QFileInfo const file {decodeAlertFile (sound)};
    return file.isFile () && file.isReadable () ? QString {} : tr ("The custom alert sound file is unavailable.");
  };

  bool const field_highlighting = formatted.field_highlighting;
  if (visible_row && field_highlighting && m_config.DXCC () && (!classification.entity || classification.entity->dxcc.name.isEmpty ()))
    result.details << tr ("Entity rules need a known sender and country.");

  std::optional<DisplayText::FormattedDecodeRow> rx_row;
  if (sample.routing.rx_frequency && continue_processing && !hide_station_row && (!msk144 || reaches_row_formatter))
    {
      auto rx_options = format_options;
      rx_options.cq_only = false;
      rx_options.have_fspread = false;
      rx_options.distance.clear ();
      DecodedText const original {sample.displayed_line.isEmpty () ? sample.decoded_line : sample.displayed_line, mode};
      rx_row = DisplayText::formatDecodedRow (&m_config, original, classification, m_logBook, rx_options);
    }
  auto const row_alerts = DisplayText::previewDecodeAlerts (draft, message, classification,
    {reaches_row_formatter ? &formatted : nullptr, rx_row ? &*rx_row : nullptr}, m_config.DXCC (), runtime_muted,
    hidden_for_alerts);
  result.queued_alerts = row_alerts.queued;
  if (!row_alerts.coalesced.isEmpty ())
    result.details << tr ("Combined with higher-priority queued alerts: %1.").arg (row_alerts.coalesced.join (QStringLiteral (", ")));

  auto add_span = [&] (int start, int length, Theme::Text role, QString const& source) {
    result.spans << DecodeRules::BuiltinRulePreview::Span {start, length, Theme::TextStyle {{}, role}, source};
  };
  auto highlight_token = [&] (QString const& token, Theme::Text role, QString const& source) {
    auto const pattern = QStringLiteral (R"((?<![\p{L}\p{N}/])<?%1>?(?![\p{L}\p{N}/]))").arg (QRegularExpression::escape (token));
    auto const regex = QRegularExpression {pattern, QRegularExpression::CaseInsensitiveOption};
    auto matches = regex.globalMatch (sample.context.message_);
    while (matches.hasNext ())
      {
        auto const match = matches.next ();
        add_span (match.capturedStart (), match.capturedLength (), role, source);
      }
  };
  {
    using namespace DecodeRules;
    HighlightingRuleItems rules;
    if (enabled ("HighlightBlue") || enabled ("WantedBlue"))
      rules.append (parseLegacyEntries (draft.text (QStringLiteral ("HighlightBlueCallsigns")),
        enabled ("HighlightBlue") ? Color::Blue : Color::None, enabled ("WantedBlue")));
    if (enabled ("HighlightOrange") || enabled ("WantedOrange"))
      rules.append (parseLegacyEntries (draft.text (QStringLiteral ("HighlightOrangeCallsigns")),
        enabled ("HighlightOrange") ? Color::Orange : Color::None, enabled ("WantedOrange")));
    auto const matches = RuleSet {definitions_for (rules)}.evaluate (sample.context, false);
    auto const applied = apply_highlighting (rules, matches, enabled ("HighlightOrange"), enabled ("HighlightBlue"));
    bool const whitelist_sender_match = sender.size () > 2
      && MessageFilter::containsAny (sender, draft.entries (QStringLiteral ("Whitelist")));
    bool const whitelist_highlight = enabled ("HighlightWhitelistEntries") && whitelist_sender_match;
    auto paint_lists = [&] {
      for (auto const& match : applied.matches_)
        if (match.color_ != Color::None)
          add_span (match.start_, match.length_,
                    match.color_ == Color::Orange ? Theme::Text::Match : Theme::Text::GridMatch,
                    match.color_ == Color::Orange ? tr ("Highlight Orange") : tr ("Highlight Blue"));
      if (whitelist_highlight) highlight_token (sender, Theme::Text::Whitelist, tr ("Whitelist"));
    };
    auto paint_worked_status = [&] {
      HighlightPolicies::WorkedStatusOptions status;
      status.worked_before_ = enabled ("HighlightB4");
      status.worked_today_ = enabled ("HighlightToday");
      status.ignored_ = false;
      status.bypass_ = result.bypass;
      status.territory1_ = enabled ("HighlightTerritory1") ? draft.text (QStringLiteral ("Territory1")) : QString {};
      status.territory2_ = enabled ("HighlightTerritory2") ? draft.text (QStringLiteral ("Territory2")) : QString {};
      status.territory3_ = enabled ("HighlightTerritory3") ? draft.text (QStringLiteral ("Territory3")) : QString {};
      status.territory4_ = enabled ("HighlightTerritory4") ? draft.text (QStringLiteral ("Territory4")) : QString {};
      auto context = sample.context;
      context.worked_before_ = [&classification] (QString const&, QString const&) {
        return classification.workedOnBand && classification.workedOnBand->call;
      };
      context.worked_today_ = recentLookup (QDateTime::currentDateTimeUtc ().date (), include_yesterday,
                                            sample.example.has_value ());
      HighlightPolicies::WorkedStatusHighlighter highlighter;
      for (auto const& match : highlighter.evaluate (status, context))
        {
          switch (match.field_)
            {
            case Field::WorkedBefore: highlight_token (match.callsign_, Theme::Text::Worked, tr ("Worked Before")); break;
            case Field::WorkedToday: highlight_token (match.callsign_, Theme::Text::Ignored, tr ("Worked Recently")); break;
            case Field::CountryName: highlight_token (match.callsign_, Theme::Text::Territory, tr ("Territory")); break;
            default: break;
            }
        }
    };
    if (msk144)
      {
        paint_lists ();
        paint_worked_status ();
      }
    else
      {
        paint_worked_status ();
        paint_lists ();
      }
    bool const dx_call = !pounce && !m_hisCall.isEmpty () && sender == m_hisCall;
    bool const dx_grid = !pounce && !m_hisGrid.isEmpty () && fields.grid.left (4) == m_hisGrid.left (4);
    if (dx_call && enabled ("highlight_DXcall") && !effective_hidden) highlight_token (m_hisCall, Theme::Text::DxCall, tr ("DX Call"));
    if (dx_grid && enabled ("highlight_DXgrid")) highlight_token (m_hisGrid.left (4), Theme::Text::DxGrid, tr ("DX Grid"));
    if (effective_hidden && !hide_station_row)
      highlight_token (sender, Theme::Text::Blocked, tr ("Hidden station"));
    if (band_activity_route && continue_processing && !runtime_muted)
      {
        bool const wanted = applied.wanted_ || (whitelist_sender_match && enabled ("WantedWhitelist"));
        auto const sound = selectDecodeAlertSound (true, enabled ("alert_DXcall"), true,
          wanted, dx_call || dx_grid, !m_hisCall.isEmpty ());
        if (sound == DecodeAlertSound::DXcall)
          {
            result.immediate_alert = tr ("DX Call");
            if (wanted) result.details << tr ("DX Call takes priority over the Wanted alert.");
          }
        else if (sound == DecodeAlertSound::Wanted) result.immediate_alert = tr ("Wanted");
      }
  }
  auto alert_names = result.queued_alerts + row_alerts.coalesced;
  if (!result.immediate_alert.isEmpty ()) alert_names << result.immediate_alert;
  if (!alert_names.isEmpty ())
    {
      result.details << tr ("Built-in alert matches for %1.").arg (alert_names.join (QStringLiteral (", ")));
      if (sample.context.playback_ && !result.queued_alerts.isEmpty ())
        result.details << tr ("Queued legacy alerts depend on the playback timer state.");
    }
  return result;
}

void MainWindow::highlight_rule_sender (DisplayText& pane, DecodeRules::DecodeContext const& context,
                                        QColor const& background, QColor const& foreground)
{
  if (!background.isValid () && !foreground.isValid ()) return;
  auto const sender = std::find_if (context.calls_.cbegin (), context.calls_.cend (), [] (DecodeRules::CallCandidate const& call) {
    return call.is_target_;
  });
  if (sender != context.calls_.cend ())
    pane.highlight_decoded_sender (context.message_, sender->call_start_, sender->call_length_, background, foreground);
}

bool MainWindow::hideByDecodeRule (DecodeRules::EditorRuleEffects const& effects, DecodeOperatingContext const& reception) const
{
  return effects.hide && reception.specOp == SpecOp::NONE && !ui->cbBypass->isChecked ();
}

MainWindow::CustomDecodeAlert MainWindow::decodeRuleAlert (DecodeRules::EditorRuleEffects const& effects,
                                                           DecodedText const& message,
                                                           DecodeOperatingContext const& reception,
                                                           DecodeRules::DecodeContext const * context) const
{
  if (effects.alert.isEmpty () || !m_config.alert_Enabled ()) return {};
  auto const& sender = message.fields ().sender;
  if (!sender.isEmpty () && isStationHidden (sender)) return {};
  if (suppressCustomDecodeAlert (reception.diskData, m_muted)) return {};
  auto const sound = effects.alert == QStringLiteral ("DXcall") ? DecodeAlertSound::DXcall : DecodeAlertSound::Wanted;
  return {sound, context ? DecodeRules::alert_cooldown_key (effects, *context) : std::nullopt, effects.cooldown_seconds};
}

bool MainWindow::workedStatusHighlightingEnabled () const
{
  return ui->actionHighlightB4->isChecked () || ui->actionHighlightToday->isChecked ()
    || ui->actionHighlightTerritory1->isChecked ()
    || ui->actionHighlightTerritory2->isChecked () || ui->actionHighlightTerritory3->isChecked ()
    || ui->actionHighlightTerritory4->isChecked ();
}

bool MainWindow::ruleHighlightingEnabled () const
{
  return workedStatusHighlightingEnabled () || userRuleHighlightingEnabled ();
}

bool MainWindow::userRuleHighlightingEnabled () const
{
  auto const& builtins = m_config.builtin_decode_rules ();
  return (m_config.highlight_orange () || m_config.highlight_blue ()
          || builtins.enabled (QStringLiteral ("WantedOrange"))
          || builtins.enabled (QStringLiteral ("WantedBlue")))
    && !m_config.highlighting_rule_items ().isEmpty ();
}

QList<QPair<QString, Theme::Text>> MainWindow::workedStatusHighlights (DecodeRules::DecodeContext const& context)
{
  bool const highlightB4 = ui->actionHighlightB4->isChecked ();
  bool const highlightToday = ui->actionHighlightToday->isChecked ();
  bool const highlightTerritory1 = ui->actionHighlightTerritory1->isChecked ();
  bool const highlightTerritory2 = ui->actionHighlightTerritory2->isChecked ();
  bool const highlightTerritory3 = ui->actionHighlightTerritory3->isChecked ();
  bool const highlightTerritory4 = ui->actionHighlightTerritory4->isChecked ();
  HighlightPolicies::WorkedStatusOptions options;
  options.worked_before_ = highlightB4;
  options.worked_today_ = highlightToday;
  options.ignored_ = false;
  options.bypass_ = ui->cbBypass->isChecked ();
  options.territory1_ = highlightTerritory1 ? m_config.Territory1 () : QString {};
  options.territory2_ = highlightTerritory2 ? m_config.Territory2 () : QString {};
  options.territory3_ = highlightTerritory3 ? m_config.Territory3 () : QString {};
  options.territory4_ = highlightTerritory4 ? m_config.Territory4 () : QString {};
  QList<QPair<QString, Theme::Text>> roles;
  auto const highlights = m_workedStatusHighlighter.evaluate (options, context);
  for (auto const& match : highlights)
    {
      Theme::Text role;
      switch (match.field_)
        {
        case DecodeRules::Field::WorkedBefore: role = Theme::Text::Worked; break;
        case DecodeRules::Field::WorkedToday: role = Theme::Text::Ignored; break;
        case DecodeRules::Field::Ignored: role = Theme::Text::Blocked; break;
        case DecodeRules::Field::CountryName: role = Theme::Text::Territory; break;
        default: continue;
        }
      roles.append ({match.callsign_, role});
    }
  return roles;
}

void MainWindow::highlightWorkedStatus (DecodeRules::DecodeContext const& context, DisplayText * decodePane)
{
  if (decodePane)
    for (auto const& [call, role] : workedStatusHighlights (context))
      decodePane->highlight_callsign (call, role, true);
}

HighlightingRules::HighlightEvaluation MainWindow::userHighlights (DecodeRules::DecodeContext const& context) const
{
  auto const evaluation = m_config.highlighting_rules ().evaluate (context, false);
  return HighlightingRules::apply_highlighting (m_config.highlighting_rule_items (), evaluation,
                                               m_config.highlight_orange (), m_config.highlight_blue ());
}

MainWindow::LegacyDecodeHighlights MainWindow::evaluateLegacyDecodeHighlights (DecodeRules::DecodeContext const& context)
{
  LegacyDecodeHighlights highlights;
  if (workedStatusHighlightingEnabled ()) highlights.worked = workedStatusHighlights (context);
  if (userRuleHighlightingEnabled ())
    {
      highlights.user = userHighlights (context);
      highlights.userMessage = context.message_;
    }
  return highlights;
}

bool MainWindow::matchesHighlightWhitelist (QString const& call) const
{
  return call.size () > 2 && MessageFilter::containsAny (call, m_config.whitelist_keywords ());
}

void MainWindow::applyUserHighlighting(DecodeRules::DecodeContext const& context, DisplayText * decodePane,
                                       bool updateAlertState, bool& play_Wanted)
{
  if (!userRuleHighlightingEnabled ()) return;

  auto const highlighting = userHighlights (context);
  if (decodePane) decodePane->highlight_decoded_matches (context.message_, highlighting.matches_);

  if (updateAlertState && highlighting.wanted_ && m_config.alert_Enabled ()
      && m_config.alert_Wanted () && !m_muted)
    {
      play_Wanted = true;
    }
}

void MainWindow::applyHighlighting(const DecodedText& decodedtext, DisplayText * decodePane, bool updateAlertState,
                                   bool& play_Wanted, bool& play_DXcall, DecodeOperatingContext const * operatingContext,
                                   DecodeRules::DecodeContext const * ruleContext, LegacyDecodeHighlights const * legacyHighlights)
{
  if (!decodePane && (!updateAlertState || !m_config.alert_Enabled() || m_muted)) return;

  std::optional<DecodeRules::DecodeContext> ownedContext;
  auto context = [&] () -> DecodeRules::DecodeContext const& {
    if (ruleContext) return *ruleContext;
    if (!ownedContext) ownedContext = decodeRuleContext (decodedtext, operatingContext);
    return *ownedContext;
  };
  if (decodePane && workedStatusHighlightingEnabled ())
    {
      if (legacyHighlights)
        for (auto const& [call, role] : legacyHighlights->worked)
          decodePane->highlight_callsign (call, role, true);
      else
        highlightWorkedStatus (context (), decodePane);
    }

  // highlight user-defined rules and Whitelist entries
  bool const whitelist_wanted = updateAlertState && m_config.alert_Enabled ()
    && m_config.builtin_decode_rules ().enabled (QStringLiteral ("WantedWhitelist")) && !m_muted;
  if (userRuleHighlightingEnabled () || ui->actionHighlight_Whitelist_entries->isChecked () || whitelist_wanted) {
    if (userRuleHighlightingEnabled ())
      {
        if (legacyHighlights)
          {
            if (decodePane) decodePane->highlight_decoded_matches (legacyHighlights->userMessage, legacyHighlights->user.matches_);
            if (updateAlertState && legacyHighlights->user.wanted_ && m_config.alert_Enabled ()
                && m_config.alert_Wanted () && !m_muted)
              play_Wanted = true;
          }
        else
          applyUserHighlighting (context (), decodePane, updateAlertState, play_Wanted);
      }
    auto const& deCall = decodedtext.fields().sender;
    if ((ui->actionHighlight_Whitelist_entries->isChecked () || whitelist_wanted)
        && matchesHighlightWhitelist (deCall)) {
      if (decodePane && ui->actionHighlight_Whitelist_entries->isChecked ())
        decodePane->highlight_callsign (deCall, Theme::Text::Whitelist, true);
      if (whitelist_wanted) play_Wanted = true;
    }
  }

  // Highlight DX Call/Grid
  if (!pounce && (m_config.highlight_DXcall() or (updateAlertState && m_config.alert_Enabled()))
      && !m_hisCall.isEmpty() && decodedtext.fields().sender == m_hisCall) {
    if (updateAlertState && m_config.alert_Enabled() && m_config.alert_DXcall() && !m_muted) play_DXcall = true;
    if (decodePane && m_config.highlight_DXcall()
        && (!isStationHidden (m_hisCall) || isActiveQsoPartner (m_hisCall))) {
      auto pane = QPointer<DisplayText> {decodePane};
      auto const highlightDxCall = [this, pane, call = m_hisCall] {
        if (pane && m_hisCall == call && (!isStationHidden (call) || isActiveQsoPartner (call)))
          pane->highlight_callsign (call, Theme::Text::DxCall, true);
      };
      highlightDxCall ();
      if (updateAlertState) {
        // Repeated highlighting keeps the Band Activity marking visible when external clients update it.
        QTimer::singleShot (500, this, highlightDxCall);
        QTimer::singleShot (1000, this, highlightDxCall);
        QTimer::singleShot (2500, this, highlightDxCall);
      }
    }
  }
  if (!pounce && (m_config.highlight_DXgrid () or (updateAlertState && m_config.alert_Enabled()))
      && !m_hisGrid.isEmpty() && decodedtext.fields().grid.left(4) == m_hisGrid.left(4)) {
    if (decodePane && m_config.highlight_DXgrid()) decodePane->highlight_callsign(m_hisGrid.left(4), Theme::Text::DxGrid, true);
    if (updateAlertState && m_config.alert_Enabled() && m_config.alert_DXcall() && !m_muted) play_DXcall = true;
  }
}

void MainWindow::playDecodeAlertSound (bool play_Wanted, bool play_DXcall, CustomDecodeAlert preferred)
{
  if (!play_Wanted && !play_DXcall && preferred.sound == DecodeAlertSound::None) return;
  QTimer::singleShot (100, this, [this, play_Wanted, play_DXcall, preferred = std::move (preferred)] {
    if (!m_config.alert_Enabled ()) return;
    auto play_builtin = [this, play_Wanted, play_DXcall] {
      auto const sound = selectDecodeAlertSound (m_config.alert_Enabled (),
                                                 m_config.alert_DXcall (), m_config.alert_Wanted (),
                                                 play_Wanted, play_DXcall, !m_hisCall.isEmpty ());
      if (sound != DecodeAlertSound::None)
        playAlertSound (decodeAlertFile (sound), this, m_config.alert_audio_output ());
    };
    // The mute decision belongs to the decoded row; another decode can have arrived by now.
    if (preferred.sound == DecodeAlertSound::None || !m_customAlertCooldown.begin (preferred.key, preferred.cooldown_seconds))
      {
        play_builtin ();
        return;
      }
    playAlertSound (decodeAlertFile (preferred.sound), this, m_config.alert_audio_output (),
                    [this, preferred, play_builtin] (bool accepted) {
      m_customAlertCooldown.finish (preferred.key, accepted);
      if (!accepted) play_builtin ();
    });
  });
}

QString MainWindow::decodeAlertFile (DecodeAlertSound sound) const
{
  return m_config.alert_sound_file (
    sound == DecodeAlertSound::DXcall ? QStringLiteral ("DXcall.wav") : QStringLiteral ("Wanted.wav"));
}

MainWindow::DecodeAlertSound MainWindow::selectDecodeAlertSound(bool alertsEnabled, bool dxCallAlertEnabled,
                                                                bool wantedAlertEnabled, bool play_Wanted,
                                                                bool play_DXcall, bool hasDXCall)
{
  if (!alertsEnabled) return DecodeAlertSound::None;
  if (dxCallAlertEnabled && play_DXcall && hasDXCall) return DecodeAlertSound::DXcall;
  if (wantedAlertEnabled && play_Wanted) return DecodeAlertSound::Wanted;
  return DecodeAlertSound::None;
}

bool MainWindow::tryAutomaticSelection(DecodedText const& message, bool * block_right_display)
{
  auto snapshot = qsoReactionSnapshot(Qt::NoModifier, DecodedMessageReaction::SelectionOrigin::AutomaticSelection);
  snapshot.doubleClicked = true;
  snapshot.quickCall = false;
  auto const selection = DecodedMessageReaction::planProcessMessage(message, snapshot);
  if (selection.disposition != DecodedMessageReaction::ReactionDisposition::Reacted
      || !prepareAutoTxEnable(TxControlOrigin::Automatic, TxEnableIntent::DecodedSelection)) return false;
  {
    QScopedValueRollback<bool> selectionContext {m_bDoubleClicked, true};
    if (!applyQsoReactionPlan(selection, message, block_right_display)) return false;
  }
  if (!canEnableAutoTx(TxControlOrigin::Automatic, TxEnableIntent::DecodedSelection)) return false;
  return installAutoTxEnabled(true);
}

void MainWindow::updateRespondTarget(const DecodedText& decodedtext, bool pounce,
                                     QDateTime const& decodePeriodStart, bool diskData, bool selectionBlocked)
{
  if (selectionBlocked) return;
  bool const fullDuplexBlocked = ui->actionFull_Duplex_Mode->isChecked() && m_txing;
  bool const currentPeriodCaller = !diskData
    && !fullDuplexBlocked
    && m_autoRespondPeriodState.accepts(decodePeriodStart)
    && isDirectAutoRespondCandidate(decodedtext, m_config.my_callsign());
  auto const periodPolicy = m_autoRespondPeriodState.policy();
  auto const pouncePolicy = autoRespondPolicy ();
  bool const pounceCq = pounce
    && respondActive ()
    && decodedtext.fields().cq
    && m_config.Wait_features_enabled();

  bool const selectPounceFirst = pounceCq
    && !fullDuplexBlocked
    && !m_autoRespondSelectionLatch.isSelected()
    && pouncePolicy == AutoRespondPolicy::First;
  bool const selectCurrentFirst = currentPeriodCaller
    && AutoRespondPolicy::First == periodPolicy
    && m_autoRespondPeriodState.canClaimFirst(decodePeriodStart);
  if (selectPounceFirst || selectCurrentFirst) {
    if (!tryAutomaticSelection(decodedtext)) return;
    if (selectPounceFirst) m_autoRespondSelectionLatch.selectFor();
    if (selectCurrentFirst) m_autoRespondPeriodState.claimFirst(decodePeriodStart);
    auto now = QDateTime::currentDateTimeUtc();
    m_dateTimeQSOOn = now.addSecs (-(m_ntx - 1) * int(m_TRperiod) - int(fmod(double(now.time().second()),m_TRperiod)));
    if (pounce) {
      startWaitRetry(false, int(6200.0*m_TRperiod), decodePeriodStart, true, WaitCallTimeoutOwner::Pounce);
    }
  }

  auto const& deCall = decodedtext.fields().sender;
  auto const& deGrid = decodedtext.fields().grid;

  bool const selectPounceDistance = pounceCq
    && !fullDuplexBlocked
    && pouncePolicy == AutoRespondPolicy::MaxDistance
    && deGrid.contains(MainWindow::grid_regexp)
    && !txLog.containsText (deCall);
  bool const selectCurrentDistance = currentPeriodCaller
    && AutoRespondPolicy::MaxDistance == periodPolicy;
  if (selectPounceDistance || selectCurrentDistance) {
    double utch=0.0;
    int nAz,nEl,nDmiles,nDkm,nHotAz,nHotABetter;
    azdist_(const_cast <char *> ((m_config.my_grid () + "      ").left (6).toLatin1().constData()),
            const_cast <char *> ((deGrid + "      ").left (6).toLatin1().constData()),&utch,
            &nAz,&nEl,&nDmiles,&nDkm,&nHotAz,&nHotABetter,6,6);
    int distancePoints=nDkm;
    if (!deGrid.contains(MainWindow::grid_regexp)) distancePoints=1;
    if(m_autoRespondScores.wouldImproveDistance(distancePoints)) {
      if (!tryAutomaticSelection(decodedtext)) return;
      m_autoRespondScores.considerDistance(distancePoints);
      m_deCall=deCall;
      if (pounce) {
        startWaitRetry(false, int(6200.0*m_TRperiod), decodePeriodStart, true, WaitCallTimeoutOwner::Pounce);
      }
      ui->dxCallEntry->setText(deCall);
      genStdMsgs(QString::number(decodedtext.snr()));
      ui->RxFreqSpinBox->setValue(decodedtext.frequencyOffset());
      setTxMsg(m_ntx);
      m_currentMessageType=m_ntx;
      auto now = QDateTime::currentDateTimeUtc();
      m_dateTimeQSOOn = now.addSecs (-(m_ntx - 1) * int(m_TRperiod) - int(fmod(double(now.time().second()),m_TRperiod)));
    }
  }

  bool const selectPounceMaximum = pounceCq
    && !fullDuplexBlocked
    && pouncePolicy == AutoRespondPolicy::MaxSignal
    && !txLog.containsText (deCall);
  bool const selectCurrentMaximum = currentPeriodCaller
    && AutoRespondPolicy::MaxSignal == periodPolicy;
  if ((selectPounceMaximum || selectCurrentMaximum)
      && m_autoRespondScores.wouldImproveMaximumDb(decodedtext.snr())) {
    if (!tryAutomaticSelection(decodedtext)) return;
    m_autoRespondScores.considerMaximumDb(decodedtext.snr());
    m_deCall=deCall;
    if (pounce) {
      startWaitRetry(false, int(6200.0*m_TRperiod), decodePeriodStart, true, WaitCallTimeoutOwner::Pounce);
    }
    ui->dxCallEntry->setText(deCall);
    genStdMsgs(QString::number(decodedtext.snr()));
    ui->RxFreqSpinBox->setValue(decodedtext.frequencyOffset());
    setTxMsg(m_ntx);
    m_currentMessageType=m_ntx;
    auto now = QDateTime::currentDateTimeUtc();
    m_dateTimeQSOOn = now.addSecs (-(m_ntx - 1) * int(m_TRperiod) - int(fmod(double(now.time().second()),m_TRperiod)));
  }

  bool const selectPounceMinimum = pounceCq
    && !fullDuplexBlocked
    && pouncePolicy == AutoRespondPolicy::MinSignal
    && !txLog.containsText (deCall);
  bool const selectCurrentMinimum = currentPeriodCaller
    && AutoRespondPolicy::MinSignal == periodPolicy;
  if ((selectPounceMinimum || selectCurrentMinimum)
      && m_autoRespondScores.wouldImproveMinimumDb(decodedtext.snr())) {
    if (!tryAutomaticSelection(decodedtext)) return;
    m_autoRespondScores.considerMinimumDb(decodedtext.snr());
    m_deCall=deCall;
    if (pounce) {
      startWaitRetry(false, int(6200.0*m_TRperiod), decodePeriodStart, true, WaitCallTimeoutOwner::Pounce);
    }
    ui->dxCallEntry->setText(deCall);
    genStdMsgs(QString::number(decodedtext.snr()));
    ui->RxFreqSpinBox->setValue(decodedtext.frequencyOffset());
    setTxMsg(m_ntx);
    m_currentMessageType=m_ntx;
    auto now = QDateTime::currentDateTimeUtc();
    m_dateTimeQSOOn = now.addSecs (-(m_ntx - 1) * int(m_TRperiod) - int(fmod(double(now.time().second()),m_TRperiod)));
  }
}

void MainWindow::processSuperHoundVerification(const DecodedText& decodedtext0)
{
  if (isHoundOperation () && decodedtext0.mid(3,18).contains(" verified")) {
    m_houndVerified = true;
    write_all("Vf",decodedtext0.string());
  } else {
#ifndef FOX_OTP
    if (isSuperHoundOperation () && (decodedtext0.mid(4,2).contains("00") or decodedtext0.mid(4,2).contains("30"))) m_houndVerified = false;
#endif
  }
  updateHoundVerificationStyle ();
}

QString MainWindow::calculateDistanceAndBearing(const DecodedText& decodedtext) const
{
  QString distance;
  auto const& deGrid = decodedtext.fields().grid;
  if ((m_config.showDistance() || m_config.showAzimuth()) && m_config.my_grid().length() >= 4
      && deGrid.contains(MainWindow::grid_regexp)) {
    double utch=0.0;
    int nAz,nEl,nDmiles,nDkm,nHotAz,nHotABetter;
    QString my_Grid = m_config.my_grid();
    if (my_Grid.length() < 5) my_Grid = m_config.my_grid().left(4)+"mm";
    QString de_Grid= deGrid.left(4)+"mm";
    azdist_(const_cast <char *> (my_Grid.toLatin1().constData()),
            const_cast <char *> (de_Grid.toLatin1().constData()),&utch,
            &nAz,&nEl,&nDmiles,&nDkm,&nHotAz,&nHotABetter,(FCL)6,(FCL)6);
    if (m_config.showDistance()) {
        int nd=nDkm;
        if(m_config.miles()) nd=nDmiles;
        distance = QString::number(nd);
        if(m_config.miles()) distance += " mi";
        if(!m_config.miles()) distance += " km";
    }
    if (m_config.showAzimuth()) {
        if (distance.length()) distance += " / ";
        distance += QString::number(nAz) + "°";
    }
  }
  return distance;
}

std::function<void()> MainWindow::beginBandActivityPeriod (QString const& timestamp, DecodeOperatingContext const& context)
{
  bool const fast = context.mode == QLatin1String ("MSK144");
  if (context.diskData || (!m_config.insert_blank () && !m_config.alert_Enabled ())
      || !timestamp.left (4).contains (four_digit_regexp)) return {};

  // Hidden rows can still queue alerts. Only a visible row consumes the separator.
  bool const first = m_bandActivityPeriod.begin (context.sequenceStart.date (), timestamp, context.mode);
  if (first) bandActivityDisplay ()->new_period ();
  if (!m_config.insert_blank () || (fast && BlankLineInserted) || !m_bandActivityPeriod.separatorPending ()) return {};
  if (!fast && context.specOp == SpecOp::FOX)
    {
      if (first && m_ActiveStationsWidget)
        {
          m_ActiveStationsWidget->clearStations ();
          m_ActiveStationsWidget->displayRecentStations (ActiveStations::DisplayMode::Fox, "");
        }
      return {};
    }
  QString separator;
  if (m_config.detailed_blank ())
    {
      separator = "------ " + context.sequenceStart.toString ("yyyy-MM-dd - hh:mm:ss' UTC - '")
        + context.band + " - " + context.mode;
      if (m_config.DXCC ()) separator += " ------";
    }
  else
    {
      if (m_displayBand || QDateTime::currentMSecsSinceEpoch () / 1000 - m_secBandChanged > int (context.trPeriod))
        separator = ' ' + context.band;
      separator = separator.rightJustified (40, '-');
    }
  return [this, separator, fast] {
    m_bandActivityPeriod.separatorInserted ();
    if (fast) BlankLineInserted = true;
    bandActivityDisplay ()->insertLineSpacer (separator);
  };
}

DecodedText MainWindow::bandActivityMessage (DecodedText const& message, QString const& mode) const
{
  if ((mode == "JT65" || mode == "JT9" || mode == "JT4") && m_config.DXCC ())
    {
      // Both live and sampled messages precede the 14-byte padding at byte 44.
      auto const raw = message.string ().toUtf8 ();
      return message.withDisplayString (QString::fromUtf8 (raw.left (44)) + QString::fromUtf8 (raw.mid (48, 2)));
    }
  if (m_modeControls.contains (ModeUiControl::ApFt8) && ui->actionHide_AP_info->isChecked ())
    return message.withDisplayString (message.withoutAnnotations ());
  return message;
}

bool MainWindow::displayDecodedTextLine (DecodedText const& decodedtext, std::function<void()> const& beforeRow,
                                         QString const& distance, bool haveFSpread, float fSpread, bool bDisplayPoints,
                                         DecodeClassification const& classification, bool showRow,
                                         StateColors const& customRowColors, bool queueAlerts,
                                         bool muteMyCall, bool applyCqOnly)
{
  bool const cqOnly = applyCqOnly && cqOnlyActive ();
  auto const displayed = bandActivityDisplay ()->displayDecodedText (
    bandActivityMessage (decodedtext, m_mode), m_config.my_callsign (), m_mode, m_config.DXCC (),
    m_logBook, m_currentBandPeriod, m_config.ppfx (), cqOnly, haveFSpread, fSpread, bDisplayPoints,
    m_points, distance, m_muted, &classification, showRow, customRowColors, queueAlerts, beforeRow, muteMyCall);
  if (displayed) Q_EMIT decodedMessageDisplayed (decodedtext.message ().simplified ());
  return displayed;
}

void MainWindow::set_mode_from_command_line(const QString& mode, bool lock_mode)
{
    QString m = mode.toLower();
    if (m == "ft8") {
        on_actionFT8_triggered();
    } else if (m == "ft4") {
        on_actionFT4_triggered();
    } else if (m == "jtty") {
        on_actionJTTY_triggered();
    } else {
        LOG_INFO("Invalid or unsupported mode specified via command line: " << mode);
    }
    
    if (lock_mode) {
        m_modeLocked = true;
        updateModeControlLock ();
    }
}
