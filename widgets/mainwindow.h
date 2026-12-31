// -*- Mode: C++ -*-
#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "wsjtx_config.h"
#include <QMainWindow>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QLabel>
#include <QThread>
#include <QProcess>
#include "Theme.hpp"
#include "widgets/FilterStatusPopup.hpp"
#include "Audio/IqHuntRun.hpp"
#include "Audio/IqHuntSlots.hpp"
#include <QTimer>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMap>
#include <QRegularExpression>
#include <QList>
#include "Audio/AudioDeviceInfo.hpp"
#include <QStringList>
#include <QScopedPointer>
#include <QDir>
#include <QAbstractSocket>
#include <QHostAddress>
#include <QPointer>
#include <QSet>
#include <QHash>
#include <QVector>
#include <QTextBlock>
#include <QQueue>
#include <QFuture>
#include <QFutureSynchronizer>
#include <QFutureWatcher>
#include <array>
#include <memory>
#include <optional>

class StationList;
class QHBoxLayout;
class WaitFeaturesApplicationTestController;
namespace DecoderIpc {class Session;}

#include "DecodedGridHistory.hpp"
#include <QUuid>
#include "MultiGeometryWidget.hpp"
#include "NonInheritingProcess.hpp"
#include "Audio/AudioDevice.hpp"
#include "Audio/TxIdentity.hpp"
#include "Audio/TxPlaybackDiagnostics.hpp"
#include "Audio/TxPlaybackEvidence.hpp"
#include "Audio/TxRequest.hpp"
#include "Audio/WavLoadCoordinator.hpp"
#include "commons.h"
#include "lib/qra/q65/q65_limits.h"
#include "FastDecode.hpp"
#include "ReferenceSpectrum.hpp"
#include "Radio.hpp"
#include "OperatingFrequency.hpp"
#include "OperatingBand.hpp"
#include "ModeEntry.hpp"
#include "models/Modes.hpp"
#include "models/FrequencyList.hpp"
#include "Configuration.hpp"
#include "JttyN1mmOutput.hpp"
#include "JttyReceiveAudio.hpp"
#include "JttyMmttyHandoff.hpp"
#include "JttyTxLifecycle.hpp"
#include "WSPR/WSPRBandHopping.hpp"
#include "WSPR/WsprRecording.hpp"
#include "Transceiver/Transceiver.hpp"
#include "DisplayManual.hpp"
#include "Network/PSKReporter.hpp"
#include "Network/Cloudlog.hpp"
#include "Network/UpdateChecker.hpp"
#include "logbook/logbook.h"
#include "astro.h"
#include "AstroController.hpp"
#include "EchoRun.hpp"
#include "qtextbrowser.h"
#include "widgets/QSYMessageCreator.h"
#include "widgets/QSYMessage.h"
#include "widgets/displaytext.h"
#include "widgets/qsymonitor.h"
#include "widgets/HeardByWindow.hpp"
#include "widgets/LiveCQViewWindow.hpp"
#include "MessageBox.hpp"
#include "Network/NetworkAccessManager.hpp"
#include "AutoRespondSelectionLatch.hpp"
#include "AutoRespondScoring.hpp"
#include "AutoRespondPeriod.hpp"
#include "HoundTransmissionPolicy.hpp"
#include "JttyLiveEntry.hpp"
#include "JttyMacroSets.hpp"
#include "JttyTransmitEcho.hpp"
#include "JttyTransmitHistory.hpp"
#include "JttyTransmitQueue.hpp"
#include "QsoProgress.hpp"
#include "DecodeOperatingContext.hpp"
#include "DecodeObservations.hpp"
#include "DecodeOutputPlan.hpp"
#include "DecodeRuleActions.hpp"
#include "MessageFilterLogic.hpp"
#include "BestSPController.hpp"
#include "HighlightPolicies.hpp"
#include "DecoderBackend.hpp"
#include "Ft8MtdDecodeCoordinator.hpp"
#include "NetworkTxHandoff.hpp"
#include "RigFrequencyChangePolicy.hpp"
#include "BeaconTxController.hpp"
#include "FootswitchInput.hpp"

namespace DecodeRules
{
  struct BuiltinRuleSettings;
  struct BuiltinRulePreview;
}

#define NUM_JT4_SYMBOLS 206                //(72+31)*2, embedded sync
#define NUM_JT65_SYMBOLS 126               //63 data + 63 sync
#define NUM_JT9_SYMBOLS 85                 //69 data + 16 sync
#define NUM_WSPR_SYMBOLS 162               //(50+31)*2, embedded sync
#define NUM_MSK144_SYMBOLS 144             //s8 + d48 + s8 + d80
#define NUM_Q65_SYMBOLS 85                 //63 data + 22 sync
#define NUM_FT8_SYMBOLS 79
#define NUM_SUPERFOX_SYMBOLS 153
#define NUM_FT4_SYMBOLS 105
#define NUM_FST4_SYMBOLS 160             //240/2 data + 5*8 sync
#define NUM_CW_SYMBOLS 250
#define MAX_NUM_SYMBOLS 250
#define TX_SAMPLE_RATE 48000
#define NRING 3456000
#define MAX_HOUNDS_IN_QUEUE 10

// extern int volatile itone[MAX_NUM_SYMBOLS];   //Audio tones for all Tx symbols
// extern int volatile icw[NUM_CW_SYMBOLS];	    //Dits for CW ID

//--------------------------------------------------------------- MainWindow
namespace Ui {
  class MainWindow;
}

class CentralLayout;
class DockWorkspace;

namespace ads {
  class CDockWidget;
}

class QWidget;
class QRadioButton;
class QToolButton;
struct QMapDecodeRecord;
class QFocusFrame;
class QFrame;
class QButtonGroup;

class QProcessEnvironment;
class QPaintEvent;
class QSharedMemory;
class JttyReceiveLine;
class QSplashScreen;
class IqWaterfall;
class IqMultiDecoder;
class IqHuntPanel;
class IqHuntScheduler;
class QAction;
class QSettings;
class QLineEdit;
class QFont;
class QHostInfo;
class EchoGraph;
class FastGraph;
class WideGraph;
class LogQSO;
class Transceiver;
class MessageAveraging;
class ActiveStations;
class CallRosterModel;
struct CallRosterEntry;
class FoxLogWindow;
class CabrilloLogWindow;
class SunNoiseDialog;
class DecodeMarginDialog;
class ColorHighlighting;
class MessageClient;
class QTime;
class WSPRBandHopping;
class HelpTextWindow;
class EQSL;
class WSPRNet;
class AudioOutputSink;
class Modulator;
class AudioInputSource;
class AudioSourceRouter;
class SoundOutputRouter;
class Detector;
class SampleDownloader;
class MultiSettings;

namespace DecodedMessageReaction
{
  enum class ContestHint;
  enum class ReactionDisposition;
  enum class SelectionOrigin;
  enum class WaitDecodeSource;
  struct QsoReactionEffect;
  struct QsoReactionPlan;
  struct QsoReactionSnapshot;
}
class EqualizationToolsDialog;
class UpdateBanner;
class UpdateDialog;
class DecodedText;
class Cloudlog;

#include "Audio/TxAudioQueue.hpp"
#include "Modulator/JttyTxStream.hpp"
#include "Modulator/CwGenerator.hpp"
#include "widgets/ModeTraits.hpp"
#include "QsoCompletion.hpp"
#include <deque>

#ifdef WIN32
class MMTTYIF;
#endif

class Theme;

class MainWindow
  : public MultiGeometryWidget<3, QMainWindow>
{
  Q_OBJECT;

public:
  using Frequency = Radio::Frequency;
  using FrequencyDelta = Radio::FrequencyDelta;
  using Mode = Modes::Mode;
  using SpecOp = Configuration::SpecialOperatingActivity;

  enum class JttyTxRejectReason
  {
    Empty,
    EncodingFailed,
    QueueFull,
    BackendRejected,
    Aborted,
    NotAvailable,
    BackendTimedOut
  };
  Q_ENUM(JttyTxRejectReason)

  static QRegularExpression const message_alphabet;
  static QRegularExpression const grid_regexp;
  static QRegularExpression const non_r_db_regexp;

  explicit MainWindow(QDir const& temp_directory, MultiSettings *,
                      DecoderIpc::Session& decoderSession, unsigned downSampleFactor,
                      QSplashScreen *, QProcessEnvironment const&, bool automated_test,
                      HamlibUpdateState& hamlib_update, Theme&,
                      std::unique_ptr<AudioInputSource> audio_input_source = {},
                      std::unique_ptr<AudioOutputSink> sound_output = {},
                      QString decoder_data_path = {},
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
                      std::unique_ptr<DecoderBackend> decoder_backend = {},
#endif
                      QWidget *parent = nullptr);
  ~MainWindow();

#ifdef WIN32
  void initMMTTY(quint16 port);
  MMTTYIF *getMmttyIf() const;
#endif

  bool decoderBusy () const
    {return m_fastDecodePending || DecodeOwner::None != m_decodeOwner || m_ft8MtdDecodeCoordinator.hasPending () || jttyReviewBusy();}
  void set_mode_from_command_line(const QString& mode, bool lock_mode = false);
  bool decoderBackendRunning () const;
  bool diskDataActive () const {return m_diskData;}
  bool monitoringActive () const {return m_monitoring;}
  // Composes transmissions in the Tx box as they are sent. Guards that mean
  // JTTY the protocol -- frames, decoder, spectrum, MMTTY -- test m_mode.
  bool liveEntryMode () const {return ModeTraits::isLiveEntry (m_mode);}
  // The macro sets of whichever live-entry mode is current.
  Jtty::MacroLibrary& macroLibrary () {return m_mode == "CW" ? m_cwMacros : m_jttyMacros;}
  Jtty::MacroLibrary const& macroLibrary () const {return m_mode == "CW" ? m_cwMacros : m_jttyMacros;}
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  struct LiveAudioTestFt8TransmitRequest
  {
    qint64 session_id {-1};
    qint64 generation {-1};
  };

  bool liveAudioTestMultithreadedFt8Enabled () const {return m_multithreadFT8;}
  int liveAudioTestFt8ThreadCount () const {return m_ft8threads;}
  int liveAudioTestDecodeDepth () const {return m_ndepth & 7;}
  int liveAudioTestFt8Cycles () const {return m_nFT8Cycles;}
  int liveAudioTestFt8Sensitivity () const {return m_ft8Sensitivity;}
  int liveAudioTestFt8DecoderStart () const {return m_ft8DecoderStart;}
  QString liveAudioTestFt8BackpressureDiagnostics () const;
  static constexpr int liveAudioTestDecodeLowFrequency () {return 200;}
  static constexpr int liveAudioTestDecodeHighFrequency () {return 3000;}
  bool configureLiveAudioTestDecodeRange ();
  bool startWavDecodeTest (QString const& path);
  // Reports the decoder unresponsive, as a backend that watches its own progress would.
  bool liveAudioTestStallDecoder ();
  bool prepareLiveAudioTestFt8InputCompletion ();
  QString completeLiveAudioTestFt8Input (qint64 frames);
  bool configureLiveAudioTestHandoff ();
  quint64 liveAudioTestPublishedDecoderGeneration () const
  {
    return m_automated_test && DecodeOwner::Jt9 == m_decodeOwner
      ? m_decoderBackend->activeRequest () : 0;
  }
  quint64 liveAudioTestDecodeCycleGeneration () const {return m_decodeCycleGeneration;}
  quint64 liveAudioTestReceiveEpoch () const {return m_receiveConsumer.epoch ();}
  bool liveAudioTestReceivingAudio () const {return m_receivingAudio;}
  int liveAudioTestHalfSymbols () const {return m_ihsym;}
  std::optional<QString> pollLiveAudioTestJttyFrequencyChanges();
  bool liveAudioTestJttyRigReady() const
  {
    return m_startup_rig_reported && m_rigState.online() && m_rigState.frequency();
  }
  bool startLiveAudioTestJttyWav(QString const& path);
  QString checkLiveAudioTestJttyMailboxOverflow();
  QString checkLiveAudioTestJttyDrain();
  QString checkLiveAudioTestOutputFaults ();
#if WSJT_ENABLE_UPDATE_CHECK
  QString checkUpdatePreferencesTest ();
#endif
  QString checkQsoCompletionTest (QString const& requestedProfile);
  QString checkContestLogTest ();
  QString checkCompanionPanelsTest ();
  QString checkFoxHoundExchangeTest (QString const& station);
  bool liveAudioTestJttyStreamActive () const
  {
    return m_jttyTxStream && m_jttyTxStream->isActive ();
  }
  LiveAudioTestFt8TransmitRequest startLiveAudioTestFt8Transmit (
    qint64 targetPeriodStartMs);
#endif

  Q_SIGNALS:
  void decoderBackendStarted () const;
  void decoderBackendFailed (QString reason) const;
  void decodeCycleStarted (quint64 generation) const;
  void decodeCycleCompleted (quint64 generation) const;
  void decodeCycleAborted (quint64 generation) const;
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  void ft8DecoderInvocation (bool multithreaded, int threadCount, int depth,
                             int cycles, bool subpass, int decoderStart,
                             int halfSymbols, int sampleCount,
                             int lowFrequency, int highFrequency) const;
  // The sample pointer is borrowed for synchronous test observation.
  void liveAudioTestFt8RequestPublished (decoder_params_t const& params,
                                        decoder_input_metadata_t const& metadata,
                                        short const * samples, qint64 period) const;
  void liveAudioTestFt8SchedulingPoint (int halfSymbols, bool decoderAvailable) const;
  void liveAudioTestFt8RequestCaptured (decoder_params_t const& params,
                                       decoder_input_metadata_t const& metadata,
                                       short const * samples, qint64 period) const;
  void decoderOutputLine (QByteArray line) const;
  void liveAudioTestJttyFramesConsumed (qint64 frames) const;
  void liveAudioTestReceiveRejected (qint64 notifiedFrames) const;
  void liveAudioTestReceiveRange (quint64 epoch, int start, int end, bool accepted) const;
  void liveAudioTestReceiveBlock (ReceiveAudio block) const;
  void liveAudioTestReceiveCallback (qint64 notifiedFrames,
                                     qint64 currentFrames,
                                     qint16 observedLastSample) const;
  void liveAudioTestFt8TransmitStartDecided (qint64 sessionId,
                                             qint64 generation,
                                             qint64 targetPeriodStartMs,
                                             bool accepted,
                                             qint64 actualStartMs) const;
#endif
  void decodedMessageProcessed (QString message) const;
  void decodedMessageDisplayed (QString message) const;
  void jttyTextAccepted(qint64 requestId) const;
  void jttyTextRejected(qint64 requestId, JttyTxRejectReason reason) const;
  void jttyTextCompleted(qint64 requestId) const;
  void jttySessionDrained(qint64 sessionId) const;

  public slots:
  void showSoundInError(const QString& errorMsg);
  void showSoundOutError(TxEvidence::TxOutputError const& error);
  void invalidateSoundOutDevice(TxEvidence::TxOutputError const& error);
  void showStatusMessage(const QString& statusMsg);
  void showStatusWarning(const QString& statusMsg);
  // JTTY text submission is asynchronous. The returned request id is completed
  // by accepted/rejected signals; accepted means queued for backend transmit,
  // not finished on RF. Graceful external OFF commands should stop submitting
  // new text and let the JTTY drain path stop TX; use abort_jtty_tx() for hard
  // abort.
  qint64 submitJttyText(QString message);
  void updateJttyDecodeHeadings();
  void dataSink(qint64 frames);
  void fastSink(qint64 frames);
  void tci_mod_active(bool on) {m_tci_mod_active = on;}
  void diskDat();
  void freezeDecode(int n);
  void guiUpdate();
  void doubleClickOnCall (QString const& line, QString const& word, Qt::KeyboardModifiers,
                          QString const& clicked_token);
  void doubleClickOnCall2(QString const& line, QString const& word, Qt::KeyboardModifiers,
                          QString const& clicked_token);
  void doubleClickOnFoxQueue(QString const& line, QString const& word, Qt::KeyboardModifiers);
  void doubleClickOnFoxInProgress(QString const& line, QString const& word, Qt::KeyboardModifiers modifiers);
  void readFromStdout();
  void p1ReadFromStdout();
  void setXIT(int n, Frequency base = 0u);
  void setFreq4(int rxFreq, int txFreq);
  void msgAvgDecode2();
  void fastPick(int x0, int x1, int y);
  void skedFreq(double sf);
  void jttyDecodeAgainAtSample(quint64 reception, qint64 sample);

private:
  enum class FrequencyChangeIntent {Observation, NominalRequest, BandSelection};
  void requestModeChange (ModeEntry::Request, std::function<void()> setup = {});
  void reconcileModeSpectrumProfile ();
  void scheduleModeRefresh (int, QString const&, std::function<void()>);
  void configureHound (bool, ModeEntry::RetunePolicy);
  void applyRemoteConfiguration (quint32 frequency_tolerance, QString const& submode,
                                 bool fast_mode, quint32 tr_period, quint32 rx_df,
                                 QString const& dx_call, QString const& dx_grid, bool generate_messages);
  bool configureMode (QString const&);
  bool completeModeFrequencyChange (ModeEntry::Operation const&);
  std::optional<Frequency> freqCalStartTarget ();
  void resumeModeRetune ();
  void setupFST4 ();
  void setupFST4W ();
  void setupFT4 ();
  void setupFT8 ();
  void setupJT4 ();
  void setupJT9 ();
  void setupJT65 ();
  void setupQ65 ();
  void setupJTTY ();
  void setupCW ();
  bool setupMSK144 ();
  void setupWSPR ();
  void setupEcho ();
  void setupFreqCal ();
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  friend class ReceiveHandoffTestController;
  QDateTime m_networkTxTestUtc;
  friend class BestSPApplicationTestController;
  friend class WaitFeaturesApplicationTestController;
  friend class OperatingBandApplicationTestController;
#endif
  enum class DecodeOwner
  {
    None,
    Jt9,
    Wsprd
  };

  enum class DecodeEndState
  {
    Completed,
    Aborted
  };

  enum class DecodePublishResult
  {
    Published,
    Unavailable,
    Failed
  };

  struct ActiveJt9Decode
  {
    DecodeOperatingContext context;
    DecodeOperatingContext requestContext;
    bool obsolete {false};
    Ft8MtdDecodeCoordinator::Stage ft8Stage {Ft8MtdDecodeCoordinator::Stage::None};
    qint64 ft8Period {-1};
  };

  static constexpr int MaxActiveStationRows = 50;
  static constexpr int MaxQ65PileupCallers = Q65_CALLER_CAPACITY;

  void change_layout (std::size_t) override;
  void keyPressEvent (QKeyEvent *) override;
  void closeEvent(QCloseEvent *) override;
  void paintEvent(QPaintEvent *) override;
  void childEvent(QChildEvent *) override;
  bool eventFilter(QObject *, QEvent *) override;
  void showQSYMessage(QString message);
  QFuture<QString> save_wave_file (QString name, int samples, Frequency frequency,
                                   std::function<void (bool)> completed = {});
  void decodeWspr (QDateTime const& now);

private slots:
  void initialize_fonts ();
  void on_actionBand_Buttons_triggered ();
  void on_actionVHF_UHF_Buttons_triggered ();
  void on_pb160_clicked();
  void on_pb80_clicked();
  void on_pb60_clicked();
  void on_pb40_clicked();
  void on_pb30_clicked();
  void on_pb20_clicked();
  void on_pb17_clicked();
  void on_pb15_clicked();
  void on_pb12_clicked();
  void on_pb10_clicked();
  void on_pb8_clicked();
  void on_pb6_clicked();
  void on_pb2_clicked();
  void on_pb70_clicked();
  void on_pb50_clicked();
  void on_pb4_clicked();
  void on_pb144_clicked();
  void on_pb220_clicked();
  void on_pb432_clicked();
  void on_pb902_clicked();
  void on_pb23_clicked();
  void on_pb13_clicked();
  void on_pb9_clicked();
  void on_pb5G_clicked();
  void on_pb10G_clicked();
  void on_pb24G_clicked();
  void check_button_color();
  void refreshWaitFeatureControls();
  void reset_transmit_controls_after_stop (bool keepWaitAndCall = false);
  void stopWRTimeout();
  void stopWCTimeout();
  void bandHoppingTimer();
  void bandHopping(bool user_requested = false);
  void on_houndButton_clicked(bool checked);
  void on_cbHoldTxFreq_clicked (bool);
  void on_ft8Button_clicked();
  void on_ft4Button_clicked();
  void on_msk144Button_clicked();
  void on_q65Button_clicked();
  void on_jt65Button_clicked();
  void on_echoButton_clicked();
  void on_pb15A_clicked();
  void on_pb15C_clicked();
  void on_pb30B_clicked();
  void on_pb60C_clicked();
  void on_pb60D_clicked();
  void on_pb60E_clicked();
  void on_tx1_editingFinished();
  void on_tx2_editingFinished();
  void on_tx3_editingFinished();
  void on_tx4_editingFinished();
  void on_tx5_currentTextChanged (QString const&);
  void on_tx6_editingFinished();
  void on_actionSettings_triggered();
  void on_monitorButton_clicked (bool);
  void on_actionAbout_triggered();
  void on_actionCheck_for_Updates_triggered();
  void on_autoButton_clicked (bool);
  void on_stopTxButton_clicked();
  void on_stopButton_clicked();
  void on_pbBandHopping_clicked();
  void on_actionRelease_Notes_triggered ();
  void on_actionFT8_DXpedition_Mode_User_Guide_triggered();
  void on_actionSuperFox_User_Guide_triggered();
  void on_actionQSG_FST4_triggered();
  void on_actionQSG_Q65_triggered();
  void on_actionQSG_X250_M3_triggered();
  void on_actionQuick_Start_Guide_to_WSJT_X_2_7_and_QMAP_triggered();
  void on_actionOnline_User_Guide_triggered();
  void on_actionLocal_User_Guide_triggered();
  void on_actionWide_Waterfall_triggered();
  void on_actionReset_Window_Layout_triggered();
  void on_actionOpen_triggered();
  void on_actionOpen_next_in_directory_triggered();
  void on_actionDecode_remaining_files_in_directory_triggered();
  void on_actionDelete_all_wav_files_in_SaveDir_triggered();
  void on_actionOpen_log_directory_triggered ();
  void on_actionOpen_ADIF_log_folder_triggered ();
  void on_actionNone_triggered();
  void on_actionSave_all_triggered();
  void on_actionDefault_event_logging_triggered();
  void on_actionDiagnostic_mode_triggered();
  void on_actionDisable_event_logging_triggered();
  void on_actionDownload_EME_Ephemeris_Chart_triggered();
  void on_actionKeyboard_shortcuts_triggered();
  void on_actionSpecial_mouse_commands_triggered();
  void on_actionSolve_FreqCal_triggered();
  void on_actionCopyright_Notice_triggered();
  void on_actionTrademark_Policy_triggered();
  void on_actionSWL_Mode_triggered (bool checked);
  void on_DecodeButton_clicked (bool);
  void decode();
  void on_EraseButton_clicked();
  void band_activity_cleared ();
  void rx_frequency_activity_cleared ();
  void on_txFirstCheckBox_stateChanged(int arg1);
  void set_dateTimeQSO(int m_ntx);
  void set_ntx(int n);
  void on_txrb1_toggled(bool status);
  void on_txrb1_doubleClicked ();
  void on_txrb2_toggled(bool status);
  void on_txrb3_toggled(bool status);
  void on_txrb4_toggled(bool status);
  void on_txrb4_doubleClicked ();
  void on_txrb5_toggled(bool status);
  void on_txrb5_doubleClicked ();
  void on_txrb6_toggled(bool status);
  void on_txb1_clicked();
  void on_txb1_doubleClicked ();
  void on_txb2_clicked();
  void on_txb3_clicked();
  void on_txb4_clicked();
  void on_txb4_doubleClicked ();
  void on_txb5_clicked();
  void on_txb5_doubleClicked ();
  void on_txb6_clicked();
  void on_lookupButton_clicked();
  void on_ignoreButton_clicked();
  void on_comboBoxCQ_activated ();
  void on_DX_Call_Button_clicked (bool checked);
  void mousePressEvent(QMouseEvent *event) override;
  void on_dxCallEntry_textChanged (QString const&);
  void on_dxGridEntry_textChanged (QString const&);
  void on_dxCallEntry_editingFinished();
  void on_dxCallEntry_returnPressed ();
  void on_genStdMsgsPushButton_clicked();
  void on_logQSOButton_clicked();
  void read_txLog();
  void on_actionErase_Tx_Log_triggered();
  void hideStation (QString const& callsign, bool includePortable);
  void unhideStation (QString const& callsign);
  void openDecodeRulesEditor ();
  void updateHiddenStationsActionLabel ();
  void updateFilterStatusButton ();
  void showFilterStatusPopup ();
  FilterStatusSnapshot buildFilterStatusSnapshot (bool includeRecent = true);
  void recordHiddenDecode (DecodedText const& message, QString const& band, QString const& mode,
                           QString const& reason, bool fromHiddenStation, bool hiddenCaller,
                           bool playback = false);
  QString plainFilterReason (QString const& ruleKey, QString const& band) const;
  void read_ALLCALL7();
  void remove_old_files(const QString &directoryPath, int daysOld);
  void on_actionJT9_triggered();
  void on_actionJT65_triggered();
  void on_actionJT4_triggered();
  void on_actionFT4_triggered();
  void on_actionFT8_triggered();
  void on_actionFST4_triggered();
  void on_actionFST4W_triggered();
  void on_TxFreqSpinBox_valueChanged(int arg1);
  void on_TxFreqSpinBox_2_valueChanged(int arg1);
  void on_actionSave_decoded_triggered();
  void on_actionQuickDecode_toggled (bool);
  void on_actionMediumDecode_toggled (bool);
  void on_actionDeepestDecode_toggled (bool);

  //ft8md
  void on_actionDecFT8cycles1_triggered();
  void on_actionDecFT8cycles2_triggered();
  void on_actionDecFT8cycles3_triggered();
  void on_actionRXfLow_triggered();
  void on_actionRXfMedium_triggered();
  void on_actionRXfHigh_triggered();
  void on_actionMTAuto_triggered();
  void on_actionMT1_triggered();
  void on_actionMT2_triggered();
  void on_actionMT3_triggered();
  void on_actionMT4_triggered();
  void on_actionMT5_triggered();
  void on_actionMT6_triggered();
  void on_actionMT7_triggered();
  void on_actionMT8_triggered();
  void on_actionMT9_triggered();
  void on_actionMT10_triggered();
  void on_actionMT11_triggered();
  void on_actionMT12_triggered();
  void on_actionFT8SensMin_toggled(bool checked);
  void on_actionlowFT8thresholds_toggled(bool checked);
  void on_actionFT8subpass_toggled(bool checked);
  void on_actionStartTwoStage_toggled(bool checked);
  void on_actionStartThreeStage_toggled(bool checked);
  void on_actionStartEarly_toggled(bool checked);
  void on_actionStartNormal_toggled(bool checked);
  void on_actionStartLate_toggled(bool checked);
  void on_actionFT8WidebandDXCallSearch_toggled(bool checked);
  void on_actionUse_multithreaded_FT8_decoder_triggered(bool checked);

  void bumpFqso(int n);
  void on_actionErase_ALL_TXT_triggered();
  void on_reset_cabrillo_log_action_triggered ();
  void on_actionErase_wsjtx_log_adi_triggered();
  void on_actionErase_WSPR_hashtable_triggered();
  void on_actionErase_list_of_Q65_callers_triggered();
  void on_actionExport_Cabrillo_log_triggered();
  void on_actionExport_EME_Cabrillo_log_triggered();
  void on_actionSettings_backup_triggered ();
  void on_actionDecoding_margin_triggered();
  bool startTx2();
  void startP1();
  void stopTx();
  void stopTx2();
  int rxAudioBufferFrames () const;
  void startSoundcardInputStream ();
  void applyRxAudioBufferSize ();
  void on_rptSpinBox_valueChanged(int n);
  void killWaveFile();
  void on_tuneButton_clicked (bool);
  void on_pbR2T_clicked();
  void on_pbR2T_2_clicked();
  void on_pbT2R_clicked();
  void on_pbT2R_2_clicked();
  void acceptQSO (QDateTime const&, QString const& call, QString const& grid
                  , Frequency dial_freq, QString const& mode
                  , QString const& rpt_sent, QString const& rpt_received
                  , QString const& tx_power, QString const& comments
                  , QString const& name, QDateTime const& QSO_date_on, QString const& operator_call
                  , QString const& my_call, QString const& my_grid
                  , QString const& exchange_sent, QString const& exchange_rcvd
                  , QString const& propmode, QString const& satellite
                  , QString const& sat_mode
                  , QString const& freqRx, QByteArray const& ADIF);
  void on_bandComboBox_currentIndexChanged (int index);
  void on_bandComboBox_editTextChanged (QString const& text);
  void on_bandComboBox_activated (int index);
  void on_readFreq_clicked();
  void on_RxFreqSpinBox_valueChanged(int n);
  void on_RxFreqSpinBox_2_valueChanged(int n);
  void on_outAttenuation_valueChanged (int);
  void rigOpen ();
  void handle_transceiver_update (Transceiver::TransceiverState const&);
  void handleRadioModeControl (bool yielded, bool ready);
  void handle_transceiver_closing (bool failed);
  void handle_transceiver_failure (QString const& reason);
  void stop_transmit_on_rig_failure (QString const& reason);
  void handle_leavingSettings();
  void on_actionQSYMessage_Creator_triggered();
  void on_actionQSY_Monitor_triggered();
  void alertQSYmessage();
  void on_actionShort_list_of_add_on_prefixes_and_suffixes_triggered();
  bool monitorInputAvailable () const;
  void setMonitorEnabled (bool checked, bool retryInput = false);
  void monitor (bool);
  void applyMonitorEffects (bool checked, bool restored);
  OperatingFrequency::Context operatingFrequencyContext () const;
  void end_tuning ();
  void stop_tuning ();
  void stopTuneATU();
  void applyFootswitchSettings ();
  void footswitchPressed ();
  void footswitchReleased ();
  void stopFootswitchTx ();
  void auto_tx_mode(bool);
  void on_actionMessage_averaging_triggered();
  void on_actionColors_triggered();
  void on_actionInclude_averaging_toggled (bool);
  void on_actionInclude_correlation_toggled (bool);
  void on_actionEnable_AP_DXcall_toggled (bool);
  void on_actionAuto_Clear_Avg_toggled (bool);
  void VHF_features_enabled(bool b);
  void on_sbCwWpm_valueChanged (int);
  void on_cbCwRxVfoCw_toggled (bool);
  void on_pbCwClear_clicked ();
  QString cwReport () const;
  void clearCwQsoFields ();
  void on_sbSubmode_valueChanged(int n);
  void on_cbSendMsg_toggled(bool b);
  void on_cbShMsgs_toggled(bool b);
  void on_cbSWL_toggled(bool b);
  void on_cbTx6_toggled(bool b);
  void on_cbMenus_toggled(bool b);
  void on_cbAutoSeq_toggled(bool b);
  void on_cbLowerCase_toggled(bool);
  void networkError (QString const&);
  void on_ClrAvgButton_clicked();
  void on_actionWSPR_triggered();
  void on_syncSpinBox_valueChanged(int n);
  void on_TxPowerComboBox_currentIndexChanged(int);
  void on_sbTxPercent_valueChanged(int n);
  void on_cbUploadWSPR_Spots_toggled(bool b);
  void WSPR_config(bool b);
  void uploadWSPRSpots (bool direct_post = false, QString const& decode_text = QString {});
  void TxAgain();
  void uploadResponse(QString const& response);
  void on_WSPRfreqSpinBox_valueChanged(int n);
  void on_sbFST4W_RxFreq_valueChanged(int n);
  void on_sbFST4W_FTol_valueChanged(int n);
  void on_pbTxNext_clicked(bool b);
  void on_actionEcho_Graph_triggered();
  void on_actionEcho_triggered();
  void on_actionFast_Graph_triggered();
  void fast_decode_done();
  void on_actionMeasure_reference_spectrum_triggered();
  void on_actionErase_reference_spectrum_triggered();
  void on_actionMeasure_phase_response_triggered();
  void on_sbTR_valueChanged (int);
  void on_sbTR_FST4W_valueChanged (int);
  void on_sbFtol_valueChanged (int);
  void on_sbFtol_2_valueChanged (int);
  void on_cbFast9_clicked(bool b);
  void on_sbCQTxFreq_valueChanged(int n);
  void on_cbCQTx_toggled(bool b);
  void on_actionMSK144_triggered();
  void on_actionJTTY_triggered();
  void on_actionCW_triggered();
  void on_actionQ65_triggered();
  void on_actionFreqCal_triggered();
  void splash_done ();
  void on_measure_check_box_stateChanged (int);
  void on_freqcal_range_check_box_toggled (bool);
  void on_sbNlist_valueChanged(int n);
  void on_sbNslots_valueChanged(int n);
  void on_sbF_Low_valueChanged(int n);
  void on_sbF_High_valueChanged(int n);
  void chk_FST4_freq_range();
  void on_pbFoxReset_clicked();
  void on_pbFreeText_clicked();
  void FoxReset(QString reason);
  void on_comboBoxHoundSort_activated (int index);
  void checkMSK144ContestType();
  void on_pbBestSP_toggled (bool checked);
  void on_RoundRobin_currentTextChanged(QString);
  void setTxMsg(int n);
  bool stdCall(QString const& w);
  void remote_configure (QString const& mode, quint32 frequency_tolerance, QString const& submode
                         , bool fast_mode, quint32 tr_period, quint32 rx_df, QString const& dx_call
                         , QString const& dx_grid, bool generate_messages);
  void annotate_callsign (QString const& callsign, bool sort_order_provided, quint32 sort_order);
  void callSandP2(int nline, bool doubleClick);
  void qmapCallSandP(QMapDecodeRecord const& record, bool doubleClick);
  void refreshHoundQueueDisplay();
  void queueActiveWindowHound2(QString text);
  void update_tx5(const QString &qsy_text);
  void reply_tx5(const QString &qsy_text);
  void setQSYMessageCreatorStatus(const bool &QSYMessageCreatorValue);
  void on_rbFixedTone_toggled(bool b);
  void on_rbEchoMessage_toggled(bool b);
  void on_rbEchoCW_toggled(bool b);
  void on_leEchoMessage_textChanged();
  void on_pbSendMessage_clicked();

  void on_pbF1_clicked();
  void on_pbF2_clicked();
  void on_pbF3_clicked();
  void on_pbF4_clicked();
  void on_pbF5_clicked();
  void on_pbF6_clicked();
  void on_pbF7_clicked();
  void on_pbF8_clicked();
  void on_pbSF1_clicked();
  void on_pbSF2_clicked();
  void on_pbSF3_clicked();
  void on_pbSF4_clicked();
  void on_pbSF5_clicked();
  void on_pbSF6_clicked();
  void on_pbSF7_clicked();
  void on_pbSF8_clicked();
  void on_pbEditJttyMacros_clicked();
#ifdef WIN32
  void logText(const QString &text);
#endif

private:
  enum class FrequencyRequestOrigin
  {
    User,
    Automatic
  };

  enum class DecodeAlertSound { None, DXcall, Wanted };

  struct Q65StationSelection
  {
    QString call;
    QString grid;
    QString submode;            // "30B", "60D"; empty: the period and submode are left alone
    QString report;
    bool txFirst;
  };

  DecodeOutputPlan::ExperimentalFilterDecision experimentalFT8Filter (DecodedText const&, bool filtered) const;
  void applyQ65StationSelection (Q65StationSelection const& selection);
  void liveCQStationClicked (LiveCQViewWindow::Selection const&);
  void processFoxSignals(const DecodedText& dt);
  void processSFoxVerification(const DecodedText& dt, bool& filtered);
  using WaitReaction = DecodedMessageReaction::ReactionDisposition;
  WaitReaction processWaitReplyCall(
    DecodedText const& dt, DecodedMessageReaction::WaitDecodeSource source,
    bool * block_right_display = nullptr);
  bool waitDecodeEligible (DecodedMessageReaction::WaitDecodeSource, QString const& mode, SpecialOperatingActivity) const;
  bool isActiveQsoPartner (QString const& sender) const;
  bool isStationHidden (QString const& sender) const;
  bool isStationHiddenPortable (QString const& base) const;
  struct HiddenDecodePresentation;
  HiddenDecodePresentation hiddenDecodePresentation (DecodedText const&, QString const& sender,
    QString const& operatorCall, DecodeRules::BuiltinRuleSettings const * draft = nullptr) const;
  QString hiddenStationReason (DecodeRules::HiddenStationEntry const&) const;
  void refreshHiddenStationPresentation ();
  void rebuildDisplayedHoundCallers ();
  void pruneHiddenHoundQueue ();
  bool suppressHoundCaller (QString const&) const;
  void showHoundCallers ();
  bool isKnownDxccPrefix (QString const& token, std::optional<bool> includeWae = std::nullopt) const;
  DecodeOutputPlan::SelectionExclusions selectionExclusions (
    DecodeClassification const&, QDate const& todayUtc, DecodeRules::BuiltinRuleSettings const * draft = nullptr,
    bool example = false) const;
  DecodeOutputPlan::KeywordFilterDecision decodeFilterDecision (
    DecodedText const&, bool initiallyFiltered, DecodeClassification const *,
    DecodeRules::BuiltinRuleSettings const * draft = nullptr, DecodeRules::EditorSample const * sample = nullptr) const;
  DecodeOutputPlan::KeywordFilterContext keywordFilterContext (
    DecodeRules::BuiltinRuleSettings const&, QString const& mode, SpecialOperatingActivity) const;
  DecodeOutputPlan::VisibilityFilterContext visibilityFilterContext (DecodeRules::BuiltinRuleSettings const * draft) const;
  MessageFilterLogic::FilterContext msk144FilterContext (
    DecodeRules::BuiltinRuleSettings const * draft = nullptr, DecodeRules::EditorSample const * sample = nullptr) const;
  void setBestSPArmed (bool armed, QString const& feedback = {});
  void cancelAutomaticCQSelection ();
  void cancelAutomaticSelectionForTxMessage (int message);
  void selectTx6Message ();
  enum class CompetingCQSelection {None, WaitAndCall, WaitAndPounce};
  CompetingCQSelection competingCQSelection () const;
  void cancelBestSPForCQSelection ();
  void completeBestSP (quint64 backendRequest);
  struct LegacyDecodeHighlights
  {
    QList<QPair<QString, Theme::Text>> worked;
    HighlightingRules::HighlightEvaluation user;
    QString userMessage;
  };
  LegacyDecodeHighlights evaluateLegacyDecodeHighlights (DecodeRules::DecodeContext const&);
  QList<QPair<QString, Theme::Text>> workedStatusHighlights (DecodeRules::DecodeContext const&);
  HighlightingRules::HighlightEvaluation userHighlights (DecodeRules::DecodeContext const&) const;
  bool matchesHighlightWhitelist (QString const&) const;
  void applyHighlighting(const DecodedText& dt, DisplayText * decodePane, bool updateAlertState,
                         bool& play_Wanted, bool& play_DXcall, DecodeOperatingContext const * operatingContext = nullptr,
                         DecodeRules::DecodeContext const * ruleContext = nullptr,
                         LegacyDecodeHighlights const * legacyHighlights = nullptr);
  struct RuleSampleEvidence
  {
    QDateTime evaluated;
    QString recent_grid;
    DecodeRules::FactProvenance grid_provenance;
    DecodeRules::SampleRouting routing;
  };

  DecodeRules::DecodeContext decodeRuleContext (DecodedText const&,
                                                DecodeOperatingContext const * = nullptr,
                                                DecodeClassification const * = nullptr,
                                                RuleSampleEvidence const * = nullptr);
  std::shared_ptr<RuleSampleEvidence> rememberDecodeRuleSample (DecodedText const&, DecodeOperatingContext const&, bool averaged = false,
                                                DecodedText const * displayed = nullptr, bool haveFSpread = false,
                                                float fSpread = 0.0f);
  QList<DecodeRules::EditorSample> decodeRuleSamples ();
  DecodeRules::BuiltinRulePreview previewBuiltinDecodeRules (
    DecodeRules::BuiltinRuleSettings const&, DecodeRules::EditorSample const&) const;
  void updateDecodeRuleActions ();
  std::array<std::pair<char const *, QAction *>, 22> decodeRuleActions () const;
  static void highlight_rule_sender (DisplayText&, DecodeRules::DecodeContext const&,
                                     QColor const& background, QColor const& foreground = {});
  bool hideByDecodeRule (DecodeRules::EditorRuleEffects const&, DecodeOperatingContext const&) const;
  struct CustomDecodeAlert
  {
    DecodeAlertSound sound {DecodeAlertSound::None};
    std::optional<DecodeRules::AlertCooldown::Key> key;
    int cooldown_seconds {0};
  };
  CustomDecodeAlert decodeRuleAlert (DecodeRules::EditorRuleEffects const&, DecodedText const&,
                                     DecodeOperatingContext const&, DecodeRules::DecodeContext const *) const;
  DecodeRules::AlertCooldown m_customAlertCooldown;
  void applyUserHighlighting(DecodeRules::DecodeContext const&, DisplayText * decodePane,
                             bool updateAlertState, bool& play_Wanted);
  void highlightWorkedStatus(DecodeRules::DecodeContext const&, DisplayText * decodePane);
  bool workedStatusHighlightingEnabled () const;
  bool userRuleHighlightingEnabled () const;
  bool ruleHighlightingEnabled () const;
  HighlightPolicies::WorkedStatusHighlighter m_workedStatusHighlighter;
  QString m_ruleSession {QUuid::createUuid ().toString (QUuid::WithoutBraces)};
  DecodeRules::RecentObservationStore m_recentRuleGrids;
  struct RecentRuleDecode
  {
    DecodedText message;
    DecodedText displayed;
    DecodeOperatingContext reception;
    bool averaged;
    bool haveFSpread {false};
    float fSpread {0.0f};
    std::shared_ptr<RuleSampleEvidence> evidence;
  };
  QList<RecentRuleDecode> m_recentRuleDecodes;
  void cycleRespondMode();
  static DecodeAlertSound selectDecodeAlertSound(bool alertsEnabled, bool dxCallAlertEnabled, bool wantedAlertEnabled,
                                                 bool play_Wanted, bool play_DXcall, bool hasDXCall);
  void playDecodeAlertSound (bool play_Wanted, bool play_DXcall, CustomDecodeAlert preferred);
  QString decodeAlertFile (DecodeAlertSound sound) const;
  void updateRespondTarget(const DecodedText& dt, bool pounce,
                           QDateTime const& decodePeriodStart, bool diskData, bool selectionBlocked);
  QString selectedTxMessage() const;
  AutoRespondPolicy autoRespondPolicy() const;
  bool pendingCqAutoRespondIntent() const;
  std::function<void()> beginBandActivityPeriod (QString const& timestamp, DecodeOperatingContext const&);
  DecodedText bandActivityMessage (DecodedText const&, QString const& mode) const;
  bool displayDecodedTextLine (DecodedText const& dt, std::function<void()> const& beforeRow, QString const& distance,
                              bool haveFSpread, float fSpread, bool bDisplayPoints,
                              DecodeClassification const& classification, bool showRow,
                              StateColors const& customRowColors = {}, bool queueAlerts = true,
                              bool muteMyCall = false, bool applyCqOnly = true);
  QString calculateDistanceAndBearing(const DecodedText& dt) const;
  void processSuperHoundVerification(const DecodedText& dt);

private:
  Q_SIGNAL void initializeAudioOutputStream (AudioDeviceInfo,
      unsigned channels, unsigned msBuffered) const;
  Q_SIGNAL void stopAudioOutputStream () const;
  Q_SIGNAL void startAudioInputStream (AudioDeviceInfo const&,
      int framesPerBuffer, AudioDevice * sink,
      unsigned downSampleFactor, AudioDevice::Channel) const;
  Q_SIGNAL void suspendAudioInputStream () const;
  Q_SIGNAL void resumeAudioInputStream () const;
  Q_SIGNAL void stopAudioInputStream () const;
  Q_SIGNAL void startDetector (AudioDevice::Channel) const;
  Q_SIGNAL void FFTSize (unsigned) const;
  Q_SIGNAL void detectorClose () const;
  Q_SIGNAL void finished () const;
  Q_SIGNAL void transmitFrequency (double) const;
  Q_SIGNAL void endTransmitMessage (bool quick = false) const;
  Q_SIGNAL void tune (bool = true) const;
  Q_SIGNAL void sendMessage (TxEvidence::TxRequest, AudioOutputSink *) const;
  Q_SIGNAL void startJttyStream (TxEvidence::TxRequest, AudioOutputSink *);
  Q_SIGNAL void endJttyStream () const;
  Q_SIGNAL void clearJttyStream (TxAudioQueueEpoch epoch) const;
  Q_SIGNAL void enqueueJttyStream (QByteArray const& samples,
                                   TxAudioQueueEpoch epoch,
                                   qint64 enqueueId) const;
  Q_SIGNAL void outAttenuationChanged (qreal) const;
  Q_SIGNAL void toggleShorthand () const;
  Q_SIGNAL void reset_audio_input_stream (bool report_dropped_frames) const;

private:
  enum class TxControlOrigin { Automatic, Local };
  enum class TxEnableIntent { Ordinary, DecodedSelection };
  bool canEnableAutoTx (TxControlOrigin, TxEnableIntent = TxEnableIntent::Ordinary) const;
  bool prepareAutoTxEnable (TxControlOrigin, TxEnableIntent = TxEnableIntent::Ordinary);
  bool installAutoTxEnabled (bool checked, bool keepWaitAndCall = false);
  bool setAutoTxEnabled (bool, TxControlOrigin, TxEnableIntent = TxEnableIntent::Ordinary);
  bool tryAutomaticSelection (DecodedText const&, bool * block_right_display = nullptr);
  bool applyWaitReactionPlan (DecodedMessageReaction::QsoReactionPlan const&, DecodedText const&,
                              bool * block_right_display);
  void setTuneEnabled (bool, TxControlOrigin);
  void startPendingRigTune ();
  void cancelRigTune ();
  void updateRadioModeStatus ();
  void noteUnresolvedRefusal (Frequency dial);
  void set_mode (QString const& mode, ModeEntry::RetunePolicy = ModeEntry::RetunePolicy::Working);
  void dispatchTxRequest (TxEvidence::TxRequest const& request);
  void beginTxEvidenceSession ();
  void beginTxEvidenceGeneration (qint64 committedEndSample = -1,
                                  bool targetKnown = false);
  void recordTxSourceCommit (TxEvidence::TxStartSnapshot const& snapshot);
  void recordRawTxPlayout (TxEvidence::TxRawPlayoutSnapshot const& snapshot);
  void noteTxStopReason (TxEvidence::TxStopReason reason);
  void requestTxStop (TxEvidence::TxStopReason reason);
  QDateTime guiUtcNow () const;
  void guiUpdateAt (QDateTime const& nowUtc);
  void noteTxModeChange (QString const& mode);
  void updateModeControlLock ();
  int txStopTailMs (bool tciAudio) const;
  void stopTxEvidence (int tailMs);
  void captureJttyTxEvidenceTotals (qint64 servedSamples, qint64 totalSamples,
                                    QString const& diagnostic);
  bool astroDataEnabled () const;
  void resetAstroRigCorrection ();
  void astroUpdate ();
  void writeAllTxt(QString message);
  void auto_sequence (DecodedText const& message, unsigned start_tolerance, unsigned stop_tolerance,
                      bool excludeCqReply = false);
  void trim_view (bool b);
  bool hasDockedPanels () const;
  void foxTest();
  void setColorHighlighting();
  void chkFT4();
  bool elide_tx1_not_allowed () const;
  void toggle_tx1_enabled_preference ();
  bool rr73_tx4_allowed () const;
  bool send_rr73_for_tx4 () const;
  void set_rr73_tx4 (bool enabled);
  void scheduleLogQso (bool automatic = true);
  void showNextLogQso ();
  void processLogRequests ();
  void applyLogCompletionEffects (QsoLogRequest const&);
  bool ownsQsoContact (QsoLogRequest const&) const;
  QsoLogData captureLogQso ();
  std::shared_ptr<QsoCompletion> currentQsoCompletion ();
  bool repeatIsCurrent (std::shared_ptr<QsoCompletion> const&) const;
  bool repeatContextIsCurrent (std::shared_ptr<QsoCompletion> const&) const;
  void recordFinalConfirmation ();
  void applyPendingQsoClear (std::shared_ptr<QsoCompletion> const&);
  bool updateRepeatTransmission (QStringList const& messageParts);
  void endQsoRepeat (QsoRepeatEnd, std::shared_ptr<QsoCompletion> context = {});
  void readWidebandDecodes();
  void refreshQmapActiveStations(QDateTime const& nowUtc);
  void displayQ65ActiveStations();
  QString activeStationsBand() const;
  void showQ65QsoCount();
  void configActiveStations();
  void registerCompanionPanels ();
  void focusCompanion (ads::CDockWidget *);
  void setCompanionOpen (ads::CDockWidget *, bool open, bool activate = true);
  void updateCompanionActivity ();
  void prepareHeardBy ();
  void prepareLiveCQView ();
  void prepareAstro ();
  void scheduleFitFloatingAstro ();
  void fitFloatingAstro ();
  void prepareSunNoise ();
  void prepareFoxLog ();
  void prepareContestLog ();
  void prepareActiveStations ();
  void syncActiveStationsContext ();
  DecodeOperatingContext currentCallRosterReception () const;
  bool callRosterReceptionMatches (DecodeOperatingContext const&) const;
  void updateCallRosterCallAvailability ();
  void recordCallRosterDecode (DecodedText const&, DecodedText const& policyDecode,
                               DecodeClassification const&, DecodeOperatingContext const&,
                               DecodeRules::EditorRuleEffects const&, LegacyDecodeHighlights const&,
                               DecodeOutputPlan::KeywordFilterDecision const&, bool filteredBeforeRules,
                               RuleSampleEvidence const&);
  void updateCallRosterEntry (CallRosterEntry&, DecodedText const&, DecodeClassification const&,
                             DecodeRules::EditorRuleEffects const&, LegacyDecodeHighlights const&,
                             DecodeOutputPlan::KeywordFilterDecision const&);
  void updateCallRosterVisibility (CallRosterEntry&, DecodedText const&,
                                   DecodeOutputPlan::KeywordFilterDecision const&,
                                   bool hiddenByRule) const;
  void refreshCallRosterPresentation ();
  void callFromRoster (QString const&, quint64 decodeId, Qt::KeyboardModifiers);
  bool sfox_tx();
  void clearSuperFoxPreparedTx();
  void abortSuperFoxTxStart();
  void displayFoxTxMsgs();
  void jtty_tx(QString message);
  void setJttyPttEnabled(bool on, bool finalOver = false);
  bool prepareLiveEntryTx ();   // false, with the reason shown, when a JTTY or CW transmission must not start now
  bool liveEntryTxHeld ();      // the part of it that the Tx antenna and the restore of a reopened radio decide
  void noteJttyWithoutIqReceive ();
  void updateJttyPttStateLabel();
  void maybeCommitJttyLiveEntry();
  void maybeTopUpJttyFiller();
  bool jttyPendingIsOnlyFiller() const;
  qint64 jttyQueuedSamples() const;
  void commitJttyLiveEntry();     // deprecated alias, Ctrl+K
  void startJttyLiveStream();     // deprecated alias, Alt+J
  void autoAdvanceJttyLiveEntry();
  void idleFlushJttyLiveEntry();
  bool commitJttyLiveEntryPlan(bool forceFlush, int holdbackWords, bool isFinal);
  void sendJttyFillerPadding();
  void clearJttyLiveEntry();
  void insertJttyLiveEntryText(QString const& text);
  void insertJttyChatOpener();
  void insertJttyChatSignoff();
  void applyJttyLiveEntryFormatting();
  void guardJttyLiveEntryLock();
  void updateJttyLiveEntryFrameLabel();
  QString withJttyOverPrefix(QString const& expanded, QString const& uncommitted,
                             bool * added = nullptr);
  double jttyRequestSentFraction(qint64 requestId) const;
  int jttyRequestFramesDone(qint64 requestId) const;
  int liveEntryRequestUnitsDone(qint64 requestId, int totalUnits) const;
  int countJttyTransmitFrames(QString const& preparedMessage) const;
  Q_SLOT void switchToJttyAfterMmttyStartup();
#ifdef WIN32
  void handleMmttyTxString(QString message);
  void handleMmttyStartTx();
  void handleMmttyStopTx();
  void handleMmttyAbortTx();
  void handleMmttyJttyAccepted(qint64 requestId);
  void handleMmttyJttyRejected(qint64 requestId, JttyTxRejectReason reason);
  void handleMmttyJttyCompleted(qint64 requestId);
  void handleMmttyJttySessionDrained(qint64 sessionId);
  void completeMmttyJttyOutput(bool drained = false);
  void startPendingMmttyJttyTx();
  void beginMmttyHandoff();
  void resumeMmttyHandoff();
  void handleMmttyHandoffTimeout();
  void finalizeMmttyExternalAbort();
  bool mmttyNeedsHandoff() const;
  QString jttyRejectReasonText(JttyTxRejectReason reason) const;
#endif
  void execute_jtty_tx(qint64 requestId, QString message, bool isFinal = true);
  void execute_jtty_tones(qint64 requestId, QString const& message,
                          int const itone[], int nsym, int frequency = -1);
  void execute_live_entry_pcm(qint64 requestId, QString const& message,
                              QVector<qint16> const& samples);
  void execute_cw_tx(qint64 requestId, QString message);
  double cwWpm() const;
  int cwTxFreq() const;
  double cwToneHz() const;
  void syncCwGenerator();
  bool cwReceiveModeActive() const;
  Frequency transmittedFrequency () const;
  bool wsprGuardBlocksTx ();
  void applyCwReceiveMode();
  bool storeCwReceiveMode();
  void updateCwRxVfoCwEnabled();
  qint64 liveEntryCommitThreshold() const;
  qint64 liveEntryFillerLead() const;
  void enqueueJttySegments(qint64 requestId, QVector<Jtty::TransmitSegment> segments);
  void enqueueJttyToneSegment(qint64 requestId, QString const& message,
                              int const tones[], int toneCount);
  void feedJttyTransmitQueue();
  void updateJttyTransmitDisplay(qint64 servedSamples);
  void endJttyTxEcho();
  void recallJttyTransmission(int step);
  void clearJttySentText();
  void zoomJttyFont(int step);
  QFont jttyDisplayFont() const;
  void updateJttySendButton();
  void onJttyBackendProgress(TxAudioQueueProgress progress);
  qint64 jttyTxCommittedSamples() const;
  void completeJttyTxEnqueue(qint64 requestId,
                             TxAudioQueueProgress progress, bool newSession,
                             bool useTciAudio);
  void logJttyQso();
  void jttyEnterSendsMessage();
  void appendJttyReceivedExchange(QString const& word);
  void updateJttySentExchange();
  void updateJttyQsoFieldsVisibility();
  void abort_jtty_tx();
  void interruptJttyTx();
  void rejectPendingJttyMessages(JttyTxRejectReason reason);
  void sync_tci_tx_volume (bool force = false);
  void onJttyBackendDrained(TxAudioQueueDrainState drain);
  void finishJttyDrain(JttyTxLifecycle::Drain const& drain);
  void onJttyBackendEnqueueAccepted(qint64 enqueueId, qint64 sampleCount,
                                    TxAudioQueueProgress progress);
  void onJttyBackendEnqueueFailed(TxAudioQueueEpoch epoch, qint64 enqueueId,
                                  TxAudioQueueEnqueueFailure failure);
  void handleJttyEnqueueTimeout();
  void handleJttyTxWatchdog();
  void startJttyTxWatchdog(int durationMs);
  bool jtty_key_struck(QKeyEvent * e, QObject * receiver);
  void appendJttyTxBoxText(QString const& text);
  void backspaceJttyTxBox();
  void focusJttyDxCall();
  void installJttyWideGraphKeyFilter();
  bool sendJttyFunctionKey(int index);
  void refreshJttyMacroControls();
  struct JttyReceiveState;
  std::shared_ptr<JttyReceiveState> m_jttyReceive;
  void initializeJttyReceive();
  void consumeJttyAudio(JttyReceiveMailboxPtr mailbox);
  void pumpJttyReceive();
  void refreshJttyReceiveLines();
  void cancelJttyReview();
  void finishJttyReception();
  void restartJttyReception();
  void startJttyReview(quint64 reception, qint64 sample, bool picked);
  void decodeJttyDisk(int k);
  void finishJttyDisk();
  void updateJttyReceivePolicy(bool continuous);
  void updateJttyReceiveContext();
  void updateJttySavePolicy();
  void beginJttyDisk();
  bool jttyReviewBusy() const;
  bool jttyDrainInProgress() const;
  bool jttyDiskActive() const;
  void closeAfterJttyDrain();
  bool m_discardJttyWavLoad = false;
  void drainJttyReceive();
  void jtty_again();
  QString jtty_msg_expand(QString msg, int serialNumber = -1);
  int jttySnrForSelectedWord(QString const& word, bool leftPane) const;
  QString specOpLabel() const;
  void initializeFFT(int nsps);
  void initializeFFT(int nsps, int fftSize);
  void setTxButtonsEnabled(bool enabled);
  void setDXInfo(QString const& call, QString const& grid);
  void setDecodeTitles(QString const& lh, QString const& rh);
  void setDecodeHeadings(QString const& lh, QString const& rh);
  DisplayText * bandActivityDisplay () const;
  DisplayText * rxFrequencyDisplay () const;

  bool play_DXcall = false;
  bool play_Wanted = false;
  bool inSettings = false;

  quint64 m_startup_trace_run {0};
  bool m_startup_paint_reported {false};
  bool m_startup_decoder_reported {false};
  bool m_startup_audio_reported {false};
  bool m_startup_logbook_reported {false};
  bool m_startup_rig_reported {false};
  bool m_event_filter_ready {false};
  QProcessEnvironment const& m_env;
  NetworkAccessManager m_network_manager;
#ifdef FOX_OTP
  QNetworkAccessManager * m_foxNetwork {nullptr};
#endif
  bool m_valid;
  QSplashScreen * m_splash;
  QString m_revision;
  bool m_automated_test;
  MultiSettings * m_multi_settings;
  QPushButton * m_configurations_button;
  QSettings * m_settings;
  Theme& m_theme;
  QScopedPointer<Ui::MainWindow> ui;
  QButtonGroup * m_tx_message_button_group {nullptr};
  QFocusFrame * m_main_window_focus_frame {nullptr};
  QFrame * m_message_selector_focus_frame {nullptr};
  bool m_keyboard_focus_active {false};
  bool m_tx_first_user_enabled {true};
  bool m_tx_first_mode_enabled {true};

#ifdef WIN32
  MMTTYIF * m_mmttyif {nullptr};
#endif

  Configuration m_config;
  AstroController m_astroController;
  QDir m_decoderDataDir;
  LogBook m_logBook;            // must be after Configuration construction
  Cloudlog m_cloudlog;
  WSPRBandHopping m_WSPR_band_hopping;
  BeaconTx::Controller m_beaconTxController;
  MessageBox m_rigErrorMessageBox;
  struct DeferredRigFailure
  {
    QString reason;
    bool show_reason;
    QDateTime reported_at;
  };
  std::optional<DeferredRigFailure> m_deferredRigFailure;
  bool m_configurationsMenuOpen {false};
  bool m_configurationsMenuPending {false};
  bool m_rigErrorDialogActive {false};
  QScopedPointer<SampleDownloader> m_sampleDownloader;
  QScopedPointer<EqualizationToolsDialog> m_equalizationToolsDialog;
#if WSJT_ENABLE_UPDATE_CHECK
  QScopedPointer<UpdateChecker> m_updateChecker;
  UpdateBanner * m_updateBanner {nullptr};
  QPointer<UpdateDialog> m_updateDialog;
  QTimer m_updatePollTimer;
  bool m_updateAutoCheckEnabled {true};
  UpdateChecker::Channel m_updateChannel {UpdateChecker::Channel::Stable};
  std::optional<UpdateChecker::ReleaseInfo> m_notifiedUpdateRelease;
  QString m_sessionDismissedUpdateVersion;
  QString m_updateCheckStatusMessage;
  void initializeUpdateChecker ();
  void maybeRunScheduledUpdateCheck ();
  bool shouldNotifyBackgroundUpdate (UpdateChecker::ReleaseInfo const& release) const;
  void clearUpdateCheckStatusMessage ();
  void clearUpdateNotification ();
  void reconcileUpdateResult (QString const& version);
  void showPendingUpdateBannerIfIdle ();
  void showUpdateDetailsDialog (UpdateChecker::ReleaseInfo const& release);
  void applyUpdatePreferences (bool enabled, QString const& channel_key);
  void dismissUpdateForSession (QString const& version_string);
  void skipUpdateVersion (QString const& version_string);
#endif

  std::unique_ptr<CentralLayout> m_centralLayout;
  std::unique_ptr<DockWorkspace> m_dockWorkspace;
  ads::CDockWidget * m_wideGraphDock {nullptr};
  QPointer<WideGraph> m_wideGraph;
  ads::CDockWidget * m_fastGraphDock {nullptr};
  QPointer<FastGraph> m_fastGraph;
  ads::CDockWidget * m_echoGraphDock {nullptr};
  QPointer<EchoGraph> m_echoGraph;
  ads::CDockWidget * m_activeStationsDock {nullptr};
  ads::CDockWidget * m_heardByDock {nullptr};
  ads::CDockWidget * m_liveCQViewDock {nullptr};
  ads::CDockWidget * m_astroDock {nullptr};
  QSize m_astroCompactSize;
  QSize m_astroExpandedSize;
  bool m_astroFittedForTracking {false};
  bool m_astroFitPending {false};
  ads::CDockWidget * m_sunNoiseDock {nullptr};
  ads::CDockWidget * m_foxLogDock {nullptr};
  ads::CDockWidget * m_contestLogDock {nullptr};
  bool m_arrangingCompanions {true};
  IqWaterfall * m_iqWaterfall {nullptr};   // radio IQ spectrum window, owned by Qt
  IqMultiDecoder * m_iqMulti {nullptr};    // FT8, JT65 and Q65 decoding over the whole IQ span
  QThread * m_iqMultiThread {nullptr};     // m_iqMulti lives here: starting jt9 can stall for seconds
  QTimer * m_iqWideTimer {nullptr};
  QTimer * m_iqBandTimer {nullptr};
  QString m_iqBand;                        // the band the IQ window's labels and antenna belong to
  std::vector<double> m_iqPlanFrequencies; // the channels now planned (radio frequency of audio 0 Hz)
  double m_iqPlanLo {0.0}, m_iqPlanHi {0.0}; // the radio frequencies they were planned for
  double m_iqCoverLo {0.0}, m_iqCoverHi {0.0}; // the radio frequencies their audio covers
  QHash<qint64, double> m_iqPeriodDial;    // period start -> the dial when it went to the decoder
  int m_iqPlanChannels {0};
  int m_iqPlanRate {0};                    // the stream rate the plan was made for
  qint64 m_iqWideBandChangeUtc {0};        // periods that began before this are of another band
  QHash<QString, double> m_iqWideLines;    // decoded line -> its radio frequency
  QString m_iqWideMode;                    // the mode the lines in m_iqWideLines were decoded in
  unsigned m_iqWideGeneration {0};         // changes each time Wide decode is turned off
  // what the main decoder reads, relative to the dial: the Wide Graph's range, narrower in FT8
  // Hound, in JT65/Q65 single decode and in JT65 with VHF features and an Ftol under 1000
  void iqMainDecodeRange (double& low_hz, double& high_hz, QString const& mode, bool near_rx_window = true) const;
  void updateIqWide ();
  // Other modes decoded from the same IQ stream (up to three slots, listed in the IQ window)
  void updateIqHunt ();
  struct IqHuntLine {IqHuntRun::Slot what; double rf; double table_hz;};
  bool iqHuntSwitchTo (IqHuntRun::Slot what, double rf, double table_hz, int * audio_out = nullptr);
  void iqHuntLineClicked (QString const& line, IqHuntLine clicked, Qt::KeyboardModifiers modifiers);
  bool iqRefusedBySpecialOp (QString const& line);
  // A double click on a label never changes band: false, with a status message, when hz is not in the band of the dial
  bool iqLabelRetuneStaysInBand (double hz);
  bool iqMoveDial (double hz);
  void iqPlaceOnSignal (int audio, Qt::KeyboardModifiers modifiers = {});
  // Where the dial goes for a double click on a signal of an other-modes row, by the range the main
  // decoder reads in that mode (the Rx window is not used: Rx is about to move onto the signal)
  IqHuntSlots::DialTarget iqHuntTarget (IqHuntRun::Slot what, double rf, double table_hz) const;
  // The audio range of mode that a double click may place a signal in
  void iqLabelRange (double& low_hz, double& high_hz, QString const& mode) const;
  int iqHuntPlace (IqHuntRun::Slot what, double rf, double table_hz, bool mode_changed, int * audio_out);
  void iqHuntPlaceLater (IqHuntRun::Slot what, double rf, double table_hz, int tries, quint64 serial);
  bool m_suppressTxEnable {false};
  QHash<QString, IqHuntLine> m_iqHuntLines; // decoded line of an other-mode slot -> where it came from
  IqHuntPanel * m_iqHuntPanel {nullptr};
  IqHuntScheduler * m_iqHunt {nullptr};
  quint64 m_iqHuntPlaceSerial {0};          // the latest double click on a slot label
  QThread * m_iqHuntThread {nullptr};      // m_iqHunt lives here, like m_iqMulti
  unsigned m_iqHuntGeneration[3] {0, 0, 0}; // changes each time a slot is replanned or the band changes
  QString m_iqHuntSignature[3];            // what each slot's hub group was last planned for
  double m_iqHuntTable[3] {0.0, 0.0, 0.0}; // each slot's working frequency
  std::vector<double> m_iqHuntLastFrequencies[3]; // radio frequencies of each slot's last plan (a slid channel keeps its place)
  double m_iqHuntLastTable[3] {0.0, 0.0, 0.0};   // the working frequency that plan was for
  void iqBandWatch ();
  void sendIqAntenna (int antenna);
  void iqCenterRequested (double hz);      // the operator entered an IQ center (Hz, 0 = follow the dial)
  void iqCenterForBand ();                 // the IQ center a band returns to
  void iqCenterFollowDial ();              // the held IQ center goes to the dial when a dial move leaves it uncovered
  double m_iqCenterHeld {0.0};             // the IQ center asked for (Hz), 0 = follows the dial; offered to the
                                           // configuration on every band watch, which passes it on once the rig is active
  static QString iqCenterKey (QString const& band);
  int m_iqBandAntenna {1};                 // the antenna the band now in use is using
  bool m_iqAntennaChosen {false};          // the operator has chosen an antenna in the window
  static QString iqAntennaKey (QString const& band);
  static QString iqTxAntennaKey (QString const& band);
  int m_iqTxReported {0};                  // the transmit antenna the radio reports, 0 unknown
  int m_iqTxHold {0};                      // IqTxAntennaView::Hold of the last check
  bool m_iqTxResent {false};               // the stored port was sent again since the band, rig or choice changed
  void iqTxAntennaCheck ();                // shows the transmit antenna and holds Tx until it is confirmed
  void iqSendTxAntenna (int port);
  void iqResendAntennas ();                // sends the stored antennas of the band again
  void resumeMonitorAfterRigRestart ();
  void beginRigRestore (bool stop_monitor = true);   // saves the dial and Monitor, holds Tx and stops Monitor until the rig is back
  void noteDialChosen (Frequency, FrequencyRequestOrigin);   // a pending restore sends this dial instead of the saved one
  void holdTxForRigRestore ();             // stops the restore timer, holds transmission until the restore
  void abandonRigRestore ();               // drops a pending restore and releases the hold
  bool iqTxKeyed () const;                 // a transmission, PTT request or rig tune is under way
  std::optional<int> iqStoredTxAntenna (QString const& band) const;   // the confirmed port of a band, if valid
  QAction * m_actionIqSpectrum {nullptr};
  QAction * m_hiddenStationsAction {nullptr};
  QAction * m_activeFiltersAction {nullptr};
  QScopedPointer<LogQSO> m_logDlg;
  QScopedPointer<Astro> m_astroWidget;
  QScopedPointer<SunNoiseDialog> m_sunNoiseDialog;
  QScopedPointer<DecodeMarginDialog> m_decodeMarginDialog;
  QScopedPointer<QSYMessageCreator> m_QSYMessageCreatorWidget;
  QScopedPointer<QSYMessage> m_QSYMessageWidget;
  QScopedPointer<QSYMonitor> m_qsymonitorWidget;
  QScopedPointer<HelpTextWindow> m_shortcuts;
  QScopedPointer<HelpTextWindow> m_prefixes;
  QScopedPointer<HelpTextWindow> m_mouseCmnds;
  QScopedPointer<MessageAveraging> m_msgAvgWidget;
  std::unique_ptr<CallRosterModel> m_callRosterModel;
  DecodeOperatingContext m_callRosterReception;
  quint64 m_nextCallRosterDecodeId {0};
  bool m_callRosterHistoryComplete {false};
  QScopedPointer<ActiveStations> m_ActiveStationsWidget;
  // great-circle azimuth (degrees) and distance (km) from our grid to a locator; false if either is unusable
  bool azimuth_and_km (QString const& grid, int& az, int& km) const;
  std::function<double (QString const&)> distance_to_grid () const;
  std::function<double (QString const&)> bearing_to_grid () const;
  LiveCQSpotsShare * m_liveCqShare {nullptr};   // Heard by and LiveCQView ask LiveCQ once for the same question
  HeardByMqttShare * m_heardByMqttShare {nullptr}; // Heard by and Call Roster share matching PSK Reporter MQTT feeds
  QScopedPointer<HeardByWindow> m_heardByWindow;
  QScopedPointer<LiveCQViewWindow> m_liveCQViewWindow;
  QScopedPointer<FoxLogWindow> m_foxLogWindow;
  QScopedPointer<CabrilloLogWindow> m_contestLogWindow;
  QScopedPointer<ColorHighlighting> m_colorHighlighting;
  Transceiver::TransceiverState m_rigState;
  QPointer<MessageBox> m_swrWarning;
  OperatingBand::Controller m_operatingBandController;
  ModeEntry::Queue m_modeEntries;
  // Setup callbacks must not publish or apply frequency effects against provisional controls.
  bool m_modeSetupActive {false};
  QString m_modeSetupMode;
  ModeEntry::PendingRetune m_pendingModeRetune;
  QMap<quint64, std::function<void()>> m_modeSetupContinuations;
  std::optional<QString> m_renderedBand;
  QTimer m_bandReportingTimer;
  QTimer m_bandApTimer;
  QTimer m_bandMskTimer;
  QString m_lastCallsign;
  Frequency  m_dialFreqRxWSPR;  // best guess at WSPR QRG
  bool m_QSYMessageCreatorValue = false;
  bool m_qsymonitorValue = false;

  Detector * m_detector;
  unsigned m_FFTSize;
  AudioInputSource * m_soundInput;
  AudioSourceRouter * m_audioRouter {nullptr};
  quint64 m_decodeCycleGeneration {0};
  Modulator * m_modulator;
  QScopedPointer<TxAudioQueue> m_jttyTxQueue;
  JttyTxStream * m_jttyTxStream;
  AudioOutputSink * m_soundOutput;
  int m_rx_audio_buffer_frames_override {0};  // WSJT_RX_AUDIO_BUFFER_FRAMES, 0 = unset
  int m_rx_audio_buffer_frames_active {0};    // size the capture stream was last opened with
  bool m_rx_audio_buffer_restart_pending {false};
  std::optional<quint64> m_localInputFailureGeneration;
  bool m_microphonePermissionPending {false};
  bool m_microphonePermissionDenied {false};
  SoundOutputRouter * m_outputRouter {nullptr};
  void applyAudioSourceSelection ();
  void connectAudioOutput ();
  void handleReceiveAudio (ReceiveAudio audio);
  void showSoundOutMessage (QString const& message);
  bool networkTxStopping () const;
  void cancelNetworkPreparation (QString const& reason);
  void releaseNetworkPreparation (qint64 id);
  bool networkTxSelected () const;
  bool scheduledNetworkTxMode () const;
  void queueNetworkTxUpdate ();
  void networkFinalSubmitted (quint64 epoch, int halfSymbols);
  bool networkFinalExpected (qint64 slotMs) const;
  bool prepareNetworkTx (NetworkTxStartPlan const&, qint64 periodMs, qint64 now);
  int txAudioDelayMs () const;
  NetworkTxHandoff m_networkHandoff;
  qint64 m_keyedPreparation {0};
  qint64 m_closingPreparation {0};
  qint64 m_monitorStartedMs {-1};
  QElapsedTimer m_networkStartClock;
  bool expireNetworkTxDrain (quint64 epoch);
  void completeNetworkTxDrain (quint64 epoch);
  bool m_hamlibTxActive {false};
  bool m_networkTxDrainPending {false};
  quint64 m_networkTxDrainEpoch {0};
  qint64 m_networkTxAudioStartMs {-1};
  qint64 m_networkTxLatestStartMs {-1};
  qint64 m_networkTxLastAttemptedSlotMs {-1};
  int m_tx_audio_buffer_frames;
  QThread m_audioThread;

  qint64  m_msErase;
  qint64  m_secBandChanged;
  qint64  m_msDecStarted; //ft8md
  qint64  m_freqMoon;
  qint64  m_fullFoxCallTime;
  qint64  m_msEchoTxStart=0;

  OperatingFrequency m_operatingFrequency;
  struct DialStep
  {
    RigFrequency::Request pending;
    Frequency target;
    FrequencyChangeIntent intent;
  };
  std::optional<DialStep> m_queuedDialStep;
  qint64 m_dialWheelDelta {0};
  Frequency m_freqNominalPeriod;
  Frequency m_msk144basefreq {0};
  quint64  m_mslastTX;   //ft8md
  qint32  m_nlasttx;     //ft8md
  qint32  m_lapmyc;      //ft8md
  bool m_reverse_Doppler;

  double  m_tRemaining;
  double  m_TRperiod;
  double  m_fSpread {0.};
  double  m_s6;
  double  m_fDither {0.};
  double  m_fAudioShift {0.};

  float   m_DTtol;
  float   m_t0;
  float   m_t1;
  float   m_t0Pick;
  float   m_t1Pick;
  float   m_fCPUmskrtd;
  float   m_tEcho=0;

  qint32  m_waterfallAvg;
  qint32  m_ntx;
  bool m_gen_message_is_cq;
  bool m_send_RR73;
  qint32  m_timeout;
  qint32  m_setftx;
  qint32  m_ndepth;
  qint32  m_ncandthin; //ft8md

  //ft8md
  qint32  m_nFT8Cycles;
  qint32  m_nFT8SWLCycles;
  qint32  m_nFT8RXfSens;
  qint32  m_ft8threads;
  qint32  m_ft8Sensitivity;
  qint32  m_ft8DecoderStart;
  qint32  m_nsecBandChanged;
  qint32  m_nFT4depth;
  qint32  m_nsym_jtty {0};
  //ft8md

  qint32  m_sec0;
  qint32  m_RxLog;
  qint32  m_nutc0;
  qint32  m_tx;
  quint64  m_mslastMon;
  int     m_addtx;
  quint32 m_delay;
  qint32  m_hsym;
  qint32  m_nsps;
  qint32  m_hsymStop;
  qint32  m_inGain;
  qint32  m_ncw;
  qint32  m_secID;
  qint32  m_idleMinutes;
  qint32  m_nSubMode;
  qint32  m_nclearave;
  bool m_jt65ClearAveragesPending {true};
  bool m_q65ClearAveragesPending {true};
  qint32  m_minSync;
  qint32  m_dBm;
  qint32  m_nWSPRdecodes;
  qint32  m_k0;
  qint32  m_kdone;
  qint32  m_nPick;
  FrequencyList_v2_101::const_iterator m_frequency_list_fcal_iter;
  qint32  m_nTx73;
  qint32  m_UTCdisk;
  QDateTime    m_UTCdiskDateTime;
  qint32  m_wait;
  qint32  m_isort;
  qint32  m_max_dB;
  qint32  m_nDXped=0;
  qint32  m_nSortedHounds=0;
  qint32  m_nHoundsCalling=0;
  qint32  m_Nlist=12;
  qint32  m_Nslots=5;
  qint32  m_Nslots0=0;
  qint32  m_nFoxMsgTimes[5]={0,0,0,0,0};
  qint32  m_tAutoOn;
  qint32  m_tFoxTx=0;
  qint32  m_tFoxTx0=0;
  qint32  m_maxStrikes=3;      //Max # of repeats: 3 strikes and you're out
  qint32  m_maxFoxWait=3;      //Max wait time for expected Hound replies
  qint32  m_foxCQtime=10;      //CQs at least every 5 minutes
  qint32  m_tFoxTxSinceCQ=999; //Fox Tx cycles since most recent CQ
  HoundTransmissionPolicy::State m_houndTransmissionState;
  qint32  m_kin0=0;
  qint32  m_earlyDecode=41;
  qint32  m_earlyDecode2=47;
  qint32  m_nDecodes=0;
  qint32  m_maxPoints=-1;
  qint32  m_points=-99;
  qint32  m_score=0;
  qint32  m_fDop=0;
  qint32  m_echoSec0=0;
  qint32  m_fetched=0;
  QDateTime m_qmapDisplayTime;   // readWidebandDecodes()'s last "now" (file-playback-aware);
                                 // reused by redraw-only Active Stations refreshes
  qint64  m_decoderDiagSequence=0;
  qint64  m_decoderDiagActiveSequence=0;
  qint32  m_decoderDiagStartIhsym=0;
  qint32  m_decoderDiagStartHsymStop=0;
  qint32  m_decoderDiagStartNzhsym=0;
  qint32  m_decoderDiagStartNewdat=0;
  qint32  m_decoderDiagStartNagain=0;
  qint32  m_decoderDiagStartNdiskdat=0;
  qint32  m_decoderDiagProgressCount=0;
  double  m_decoderDiagStartTRperiod=0.0;
  QElapsedTimer m_decoderDiagElapsedTimer;
  QElapsedTimer m_decoderDiagProgressTimer;
  QString m_decoderDiagStartMode;
  QMap<QString, QDateTime> m_decoderDiagLastSampleUtc;

  bool    m_btxok;		//True if OK to transmit
  bool    m_diskData;
  // A replay has no live recording, even if Monitor clears m_diskData mid-decode.
  std::optional<WsprRecording> m_wsprRecording;
  QFuture<QString> m_wsprWaveSave;
  bool    m_loopall;
  DecodeOwner m_decodeOwner=DecodeOwner::None;
  bool    m_modeLocked = false;
  bool    m_decoderDiagActive=false;
  bool    m_decoderDiagBusyRequestLogged=false;
  bool    m_decoderDiagOverrunLogged=false;
  bool    m_decoderDiagHardHangLogged=false;
  bool    m_decoderDiagAbnormalClear=false;
  bool    m_decoderCompletedSinceStart=false;
  bool    m_closing=false;
  bool    m_txFirst;
  bool    m_tx1_enabled_preference {true};
  bool    m_auto;
  bool    m_restart;
  bool    m_generated_message_error;
  bool    m_startAnother;
  ActiveJt9Decode m_activeJt9Decode;
  DecodeOperatingContext m_retainedRuleContext;
  Ft8MtdDecodeCoordinator m_ft8MtdDecodeCoordinator;
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  qint64 m_liveAudioTestPendingFt8FinalPeriod {-1};
  bool m_liveAudioTestAwaitFt8InputCompletion {false};
  bool m_liveAudioTestFt8InputComplete {false};
#endif

  // start ft8md
  bool    m_FT8EarlyStart;   
  bool    m_FT8WideDxCallSearch; 
  bool    m_skipTx1;
  bool    m_swl; 
  bool    m_filter;
  bool    m_agcc;
  bool    m_hint;
  bool	  m_multithreadFT8; 
  bool 	  m_houndMode;
  bool    m_commonFT8b;
  bool	  m_manualDecode;   
  bool	  m_modeChanged;   
  bool    m_bMyCallStd;
  bool    m_bHisCallStd;
  bool    m_multInst;
  bool    m_bandChanged;
  bool 	  m_lasthint; 
  // end ft8md

  bool    m_saveDecoded;
  bool    m_saveAll;
  bool    m_widebandDecode;
  bool    m_dataAvailable;
  bool    m_bDecoded;
  bool    m_noSuffix;
  bool    m_sentFirst73;
  bool	  m_tci_mod_active;
  bool    m_tci;
  bool    m_tci_audio;
  bool    m_iq_audio;            // receive audio from the radio IQ stream
  double  m_iqPeriodSent {0.0};  // T/R period last given to the radio IQ receiver
  RadioIqRestart m_iqRestart;
  // Receive audio comes from the radio (TCI or IQ), not the sound card.
  // Transmit-side behaviour keeps following m_tci_audio.
  bool rxFromRadio () const {return m_tci_audio || m_iq_audio;}
  int     m_currentMessageType;
  QString m_currentMessage;
  int     m_lastMessageType;
  QString m_lastMessageSent;
  DecodeOutputPlan::BandActivityPeriod m_bandActivityPeriod;
  QString m_wsprPeriod;
  bool    m_bShMsgs;
  bool    m_bSWL;
  bool    m_uploadWSPRSpots;
  bool    m_grid6;
  bool    m_bTxTime;
  bool    m_bSimplex; // not using split even if it is available
  bool    m_bEchoTxOK;
  EchoRun m_echoRun;
  enum class EchoSource { Own, Monitor, Playback };
  EchoSource m_echoAverageSource {EchoSource::Monitor};
  bool    m_bFastMode=false;
  bool    m_bFast9;
  bool    m_bFastDecodeCalled;
  bool    m_bDoubleClickAfterCQnnn;
  bool    m_bRefSpec;
  bool    m_bClearRefSpec;
  bool    m_bTrain;
  bool    m_bUseRef;
  bool    m_bFastDone;
  bool    m_bAltV;
  bool    m_bNoMoreFiles;
  bool    m_bDoubleClicked;
  bool    m_bCallingCQ;
  bool    m_bAutoReply;
  QString m_lastloggedcall; //ft8md
  bool    m_contestModeHintShown;
  bool    m_bWarnedSplit=false;
  bool    m_bTUmsg;
  BestSPController m_bestSP;
  bool    m_bOK_to_chk=false;
  bool    m_bSentReport=false;
  bool    m_discard_decoded_hounds_this_cycle=false;     // if something changes, like frequency, discard decoded messages that may be in-flight.
  bool    m_houndVerified=false;

  SpecOp  m_specOp;

  static constexpr QsoProgress CALLING {QsoProgress::Calling};
  static constexpr QsoProgress REPLYING {QsoProgress::Replying};
  static constexpr QsoProgress REPORT {QsoProgress::Report};
  static constexpr QsoProgress ROGER_REPORT {QsoProgress::RogerReport};
  static constexpr QsoProgress ROGERS {QsoProgress::Rogers};
  static constexpr QsoProgress SIGNOFF {QsoProgress::Signoff};
  QsoProgress m_QSOProgress;

  enum {CALL, GRID, DXCC, MULT};

  int			m_ihsym;
  int			m_nzap;
  int			m_npts8;
  float		m_px;
  float   m_pxmax;
  float		m_df3;
  int			m_iptt0;
  bool		m_btxok0;
  int			m_nsendingsh;
  double	m_onAirFreq0;
  bool		m_first_error;

  char    m_msg[100][80];

  // labels in status bar
  QLabel tx_status_label;
  QToolButton * m_filterStatusButton {nullptr};
  FilterStatusPopup * m_filterStatusPopup {nullptr};
  QList<RecentHiddenDecode> m_recentHiddenDecodes;
  QList<HiddenCallerEntry> m_hiddenCallers;
  bool m_radioModeStatusVisible {false};
  std::pair<quint64, Frequency> m_refusalShown;  // rig connection and dial plus offset, so that a retry or a new Doppler correction is not reported again
  bool m_pendingRigTune {false};
  bool m_tx_inhibited {false};
  QLabel config_label;
  QLabel mode_label;
  QLabel last_tx_label;
  QLabel auto_tx_label;
  QLabel band_hopping_label;
  QLabel swr_label;
  QLabel ndecodes_label;
  QToolButton * m_dopplerStatus {};
  QAction * m_stopDopplerTracking {};
  ThemeProgressBar progressBar {m_theme};
  QLabel watchdog_label;
  QLabel * m_txFrequencyLabel {};
  QLabel * m_frequencyToleranceLabel {};
  QLabel * m_rxFrequencyLabel {};
  QLabel * m_reportLabel {};
  QLabel * m_trPeriodLabel {};
  QLabel * m_submodeLabel {};
  QLabel * m_maxDriftLabel {};
  QHBoxLayout * m_frequencyToleranceRow {};
  QHBoxLayout * m_modeCheckboxRow {};
  WavLoadCoordinator m_wav_load_coordinator;
  QFutureWatcher<FastDecodeResult> watcher3;
  bool m_fastDecodePending = false;
  ReferenceSpectrumInput m_referenceInput;
  ReceiveAudioConsumer m_receiveConsumer;
  QQueue<ReceiveAudio> m_receiveQueue;
  ReceiveAudio m_activeReceiveAudio;
  bool m_receivingAudio = false;
  QFutureSynchronizer<QString> m_saveWAVSynchronizer;

  NonInheritingProcess p1;
  NonInheritingProcess p3;

  QProcess p2;
  QProcess p4;

  WSPRNet *wsprNet;
  EQSL *Eqsl;

  QTimer m_guiTimer;
  QTimer stopWRTimer;               //Wait & Reply
  QTimer stopWCTimer;               //Wait & Call
  QTimer m_pounceSelectionTimer;
  struct WaitRetryContext
  {
    QString call;
    QString mode;
    QString band;
    double period {0};
    QDateTime receivedPeriod;
    quint64 generation {0};
    bool acknowledgeReply {true};
  };
  enum class WaitCallTimeoutOwner {None, WaitAndCall, Pounce};
  WaitCallTimeoutOwner m_waitCallTimeoutOwner {WaitCallTimeoutOwner::None};
  std::optional<WaitRetryContext> m_waitReplyAttempt;
  std::optional<WaitRetryContext> m_waitCallAttempt;
  int m_waitCallTransmissionsRemaining {0};
  quint64 m_waitRetryGeneration {0};
  QTimer ptt1Timer;                 //StartTx delay
  QTimer ptt0Timer;                 //StopTx delay
  QTimer logQSOTimer;
  QTimer m_repeatDeadline;
  bool m_processingLogRequests {false};
  std::shared_ptr<QsoCompletion> m_qsoCompletion;
  std::deque<QsoLogRequest> m_pendingLogQsos;
  std::optional<QsoLogRequest> m_openLogQso;
  QTimer killFileTimer;
  QTimer tuneButtonTimer;
  // A radio IQ rig reopened after a settings change or a lost connection is online again after a few
  // seconds; the restore of the antennas, the dial and Monitor waits for it.
  static constexpr int rig_restart_monitor_delay_ms = 5000;     // after the new connection is online
  static constexpr int rig_restore_dial_tries = 20;             // one a second; then the hold is released
  QTimer m_resumeMonitorTimer;
  bool m_resumeMonitorAfterRig {false};
  bool m_resumeMonitorWanted {false};     // the restore turns Monitor on (after a lost connection: it was on)
  bool m_resumeMonitorRigOnline {false};
  Frequency m_resumeDial {0};
  int m_resumeDialTries {0};              // requests of the dial that the application refused
  QTimer rigTuneTimer;
  QTimer uploadTimer;
  QTimer tuneATU_Timer;
  FootswitchInput m_footswitch;
  bool m_footswitchTune {false}; // current Tune was started by the footswitch
  int m_footswitchRetries {0};
  bool m_footswitchPowerBypass {false}; // Tune power memory untouched by footswitch TX
  QTimer m_footswitchLimitTimer;        // upper limit on one footswitch transmission
  bool m_footswitchLimitReached {false}; // limit message showing until release
  bool m_footswitchPortReleased {false}; // stopped so Settings could test CAT/PTT on its port
  static int constexpr footswitch_tx_limit_ms {3 * 60 * 1000};
  QTimer TxAgainTimer;
  QTimer minuteTimer;
  QTimer splashTimer;
  QTimer p1Timer;
  QTimer m_jttyTxWatchdog;
  QTimer m_jttyEnqueueWatchdog;
  QTimer m_refSpecTimer;
  AutoRespondSelectionLatch m_autoRespondSelectionLatch;
  AutoRespondScores m_autoRespondScores;
  AutoRespondPeriodState m_autoRespondPeriodState;
  int m_refSpecSecondsRemaining = 0;

  QString m_path;
  QString m_baseCall;
  QString m_hisCall;
  bool m_dxSelectedWithoutTx {false};
  enum class SuperHoundFoxSelection {None, AwaitingDecode, Decoded};
  SuperHoundFoxSelection m_superHoundFoxSelection {SuperHoundFoxSelection::None};
  QString m_hisGrid;
  int m_jttyHisCallSnr = -10;  // SNR of the decode selected as DX call, for %R; cleared when the DX call changes
  // The CW report last actually transmitted by a %R macro; empty until one is.
  QString m_cwReportSent;
  Jtty::MacroLibrary m_jttyMacros;
  Jtty::MacroLibrary m_cwMacros {Jtty::Flavour::Cw};
  Jtty::EnterStep m_jttyEnterStep {Jtty::EnterStep::Idle};
  QString m_appDir;
  QString m_cqStr;
  QString m_palette;
  QString m_dateTime;
  QString m_mode;
  QString m_fnameWE;            // save path without extension
  QString m_rpt;
  QString m_nextRpt;
  QString m_rptSent;
  QString m_rptRcvd;
  QString m_qsoStart;
  QString m_qsoStop;
  QStringList m_cmndP1;
  QString m_msgSent0;
  QString m_calls;
  QString m_CQtype;
  QString m_opCall;
  QString m_rawHoundCallers;     //Unfiltered sorted Hound callers for live presentation refreshes
  QString m_houndCallers;        //Sorted list of Hound callers
  QString m_fm0;
  QString m_fm1;
  QString m_xSent;               //Contest exchange sent
  QMetaObject::Connection m_statusWarningConnection;
  QString m_xRcvd;               //Contest exchange received
  QString m_currentBandPeriod;
  QString m_nextCall;
  QString m_nextGrid;
  QString m_fileDateTime;
  QString m_inQSOwith;
  QString m_deCall;
  QString m_deGrid;
  QString m_freeTextMsg;
  QString m_freeTextMsg0;
  std::array<QString, MaxActiveStationRows> m_ready2call;
  Frequency m_q65SelectionDial = 0;
  std::array<QString, MaxQ65PileupCallers> m_callers;
  // Q65 Pileup mode: selected DX call whose last Tx was copied by a decode.
  // The value is consumed by the next matching Q65 Tx message.
  QString m_q65PileupCopiedLastRxCall;
  // Q65 Pileup mode: callers whose latest decode carried the copied flag ('#'); a standing display annotation, cleared only on leaving the Pileup context, not per decode pass.
  QSet<QString> m_q65PileupCopiedCallers;

  QSet<QString> m_pfx;
  QSet<QString> m_sfx;

  struct FoxQSO       //Everything we need to know about QSOs in progress (or recently logged).
  {
    QString grid;       //Hound's declared locator
    QString sent;       //Report sent to Hound
    QString rcvd;       //Report received from Hound
    qint32  ncall;      //Number of times report sent to Hound
    qint32  nRR73;      //Number of times RR73 sent to Hound
    qint32  tFoxRrpt;   //m_tFoxTx (Fox Tx cycle counter) when R+rpt was received from Hound
    qint32  tFoxTxRR73; //m_tFoxTx when RR73 was sent to Hound
  };

  QMap<QString,FoxQSO> m_foxQSO;       //Key = HoundCall, value = parameters for QSO in progress
  QMap<QString,QString> m_loggedByFox; //Key = HoundCall, value = logged band
  QMap<QString,qint32> m_annotated_callsigns;  //Key = HoundCall, value = provided by api call

  struct FixupQSO       //Info for fixing Fox's log from file "FoxQSO.txt"
  {
    QString grid;       //Hound's declared locator
    QString sent;       //Report sent to Hound
    QString rcvd;       //Report received from Hound
    QDateTime QSO_time;
  };
  QMap<QString,FixupQSO> m_fixupQSO;       //Key = HoundCall, value = info for QSO in progress

  struct ActiveCall
  {
    QString grid4;
    QSet<QString> workedBands;
    qint32 points {0};
  };
  QMap<QString,ActiveCall> m_activeCall;

  struct EMECall
  {
    QString grid4;
    double frx;
    double fsked;
    qint32 nsnr;
    QDateTime lastHeard;
    bool worked;
    bool ready2call;
    QString submode;
  };
  QMap<QString,EMECall> m_EMECall;

  DecodedGridHistory m_decodedGridHistory;

  struct ARRL_logged
  {
    QDateTime time;
    QString band;
    qint32 points;
  };
  QList<ARRL_logged> m_arrl_log;

  QQueue<QString> m_houndQueue;        //Selected Hounds available for starting a QSO
  QQueue<QString> m_foxQSOinProgress;  //QSOs in progress: Fox has sent a report
  QQueue<qint64>  m_foxRateQueue;

  QDateTime m_dateTimeQSOOn;
  QDateTime m_dateTimeLastTX;
  QDateTime m_dateTimeSentTx3;
  QDateTime m_dateTimeRcvdRR73;
  QDateTime m_dateTimeSeqStart;        //Nominal start time of Rx sequence about to be decoded

  std::unique_ptr<DecoderBackend> m_decoderBackend;
  QString m_QSOText;
  unsigned m_downSampleFactor;
  QThread::Priority m_audioThreadPriority;
  bool m_splitMode;
  bool m_monitoring=false;
  bool m_echoRunning=false;
  bool m_tx_when_ready;
  bool m_transmitting;
  bool m_tune;
  bool m_tx_watchdog;           // true when watchdog triggered
  TxEvidence::TxPlaybackDiagnostics m_txPlaybackDiagnostics;
  TxEvidence::TxSessionId m_txEvidenceSession;
  TxEvidence::TxSessionId m_txEvidenceSourceSession;
  TxEvidence::TxGeneration m_txEvidenceGeneration;
  TxEvidence::TxStopReason m_pendingTxStopReason {TxEvidence::TxStopReason::NormalEnd};
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  qint64 m_liveAudioTestFt8StartWindowOpenMs {-1};
  qint64 m_liveAudioTestFt8StartWindowCloseMs {-1};
  qint64 m_liveAudioTestFt8StartSessionId {-1};
  qint64 m_liveAudioTestFt8StartGeneration {-1};
#endif
  JttyTxLifecycle m_jttyTxLifecycle;
  JttyTxLifecycle::StopContext m_delayedJttyStopContext;
  struct PendingJttyMessage
  {
    TxAudioQueueEpoch epoch;
    qint64 enqueueId;
    qint64 requestId;
    qint64 sampleCount;
    QString message;
    bool newSession;
  };
  QVector<PendingJttyMessage> m_pendingJttyMessages;
  Jtty::TransmitQueue m_jttyTransmitQueue;
  // Persistent across an over: phase and the timing residue must carry from
  // one character's segment to the next.
  Cw::Generator m_cwGenerator;
  int m_cwOverTxFreq {0};   // the over's Tx audio frequency; see cwTxFreq ()
  bool m_cwAfterSpace {true};   // see Cw::segmentText
  // The audio backend's latest report on the live-entry queue.
  TxAudioQueueProgress m_jttyQueueProgress;
  bool m_feedingJttyTransmitQueue {false};
  // The over being echoed into the QSO Frequency pane, frame by frame.
  Jtty::TransmitEcho m_jttyTxEcho;
  std::shared_ptr<JttyReceiveLine> m_jttyTxEchoLine;
  QDateTime m_jttyTxEchoStart;
  Jtty::TransmitHistory m_jttyTxHistory;
  bool m_jttyRecalling {false};
  int m_jttyFontZoom {0};   // points added to the Decoded Text Font in JTTY
  // Most recently started segment was filler; drives the Diddle/Tx label.
  bool m_jttyDiddling {false};
  QString m_jttyQueueNotice;
  bool m_jttyLiveEntryArmed {false};
  bool m_guardingJttyLiveEntryLock {false};
  bool m_jttyOverPrefixed {false};    // this over's text already got the MyCall prefix
  int m_jttyLiveEntryCommitted {0};  // Tx_Message chars already sent/queued; locked against edits.
  QString m_jttyLiveEntryLockedText;  // cached committed prefix, to detect edits that touch it
  // cwReport: the report a CW span's %R sends, logged once the span has played.
  struct PendingLiveEntryCommit { qint64 requestId; int start, end; int totalUnits {0}; QString cwReport {}; };
  // Committed spans not yet confirmed fully transmitted; drives progressive sent/queued coloring and reject-triggered unlocking.
  QVector<PendingLiveEntryCommit> m_jttyLiveEntryPending;
  // Progress from commits that have fully drained since the box was last cleared, in the units the mode counts: JTTY frames, CW characters.
  int m_jttyLiveEntryUnitsSent {0};
  // Unbroken diddle frames since text last went out; bounds an over the
  // operator has walked away from.
  int m_jttyDiddleFrames {0};
  // Requests whose audio had started when a halt cancelled them. Their text
  // stays committed: it was heard, so reopening it would send it twice.
  QSet<qint64> m_jttyRequestsOnAir;
  // Releases a trailing unterminated word once typing pauses.
  QTimer m_jttyAutoAdvanceIdleTimer;
  qint64 m_jttyTxRequestId;
  qint64 m_jttyEnqueueId;
#ifdef WIN32
  Jtty::N1mmOutput m_mmttyJttyOutput;
  struct PendingMmttyJttyMessage
  {
    qint64 requestId;
    QString message;
    QVector<int> tones;
    bool literal {false};
  };
  QVector<PendingMmttyJttyMessage> m_pendingMmttyJttyMessages;
  Jtty::MmttyHandoff m_mmttyHandoff;
  QTimer m_mmttyHandoffWatchdog;
  bool m_preserveMmttyOutputDuringStop {false};
#endif
  bool m_block_pwr_tooltip;
  bool m_PwrBandSetOK;
  bool m_bDisplayedOnce;
  double m_toneSpacing;
  QTimer m_heartbeat;
  MessageClient * m_messageClient;
  PSKReporter m_psk_Reporter;
  DisplayManual m_manual;
  QHash<QString, QVariant> m_pwrBandTxMemory; // Remembers power level by band
  QHash<QString, QVariant> m_pwrBandTuneMemory; // Remembers power level by band for tuning
  QByteArray m_geometryNoControls;
  QVector<double> m_phaseEqCoefficients;
  bool m_block_udp_status_updates;

  //---------------------------------------------------- private functions
  void readSettings();
  void readViewSettings ();
  void configureModeControlsLayout();
  void updateModeControlsLayout();
  void applyApplicationStyle(QFont const&);
  void setTrPeriodVisible(bool);
  void set_application_font (QFont const&);
  void updateMainWindowControlSizes();
  void updateFrequencyToleranceRowAlignment();
  void updateCentralMinimumWidth();
  void setDecodedTextFont (QFont const&);
  void writeSettings();
  void saveToolWindowSettings ();
  bool flushSettingsForBackup ();
  void createStatusBar();
  void updateDopplerStatus ();
  void handleTxInhibitStatus (bool supported, bool inhibited, QString const& holder,
                              quint32 hold_rx, quint32 release_rx,
                              quint32 expiries, quint32 invalid);
  void startTxAudioAfterPttDelay ();
  void updateRigMeters (Transceiver::TransceiverState const&);
  bool stopForHighSWR (Transceiver::TransceiverState const&);
  void showHighSWRWarning (unsigned swr);
  void updateStatusBar();
  void updateMainWindowAccessibility();
  void registerMainWindowFocusControls();
  void handleDialFreqWheelEvent(QWheelEvent const *event);
  void cancelDialSteps ();
  void stepDial (FrequencyDelta, FrequencyChangeIntent);
  void applyDialStep (Frequency, FrequencyChangeIntent);
  bool handleDialFreqMousePressEvent(QMouseEvent const *event);
  std::array<QRadioButton *, 6> txNextButtons() const;
  std::array<QWidget *, 13> focusIndicatorWidgets() const;
  void showMainWindowFocusIndicator(QWidget *widget);
  void hideMainWindowFocusIndicators();
  void updateTxNextFocusPolicies();
  void updateTxFirstEnabledState();
  void setTxFirstModeEnabled(bool enabled);
  bool switchTxNextMessage(QKeyEvent const *key_event);
  bool switchMainWindowTab(QKeyEvent const *key_event);
  void genStdMsgs(QString rpt, bool unconditional = false);
  void genStdMsgsForSelection(QString const& rpt, bool unconditional = false);
  void selectTxNextMessage(int n);
  void genCQMsg();
  void clearDX ();
  void lookup();
  void addCallToDatabase ();
  QString expandTxMacros(QString const& message) const;
  void ba2msg(QByteArray ba, char* message);
  void msgtype(QString t, QLineEdit* tx);
  void setTxMessageStyle (QString const&, QLineEdit *);
  void show_generated_message_error ();
  void clear_generated_message_error ();
  void update_generated_message_error ();
  void stub();
  void statusChanged();
  void fixStop();
  void finishReferenceSpectrumMeasurement(bool notify);
  void updateReferenceSpectrumCountdown();
  bool shortList(QString callsign) const;
  void transmit (double snr = 99.);
  void rigFailure (QString const& reason, bool show_reason = false,
                   QDateTime const& reported_at = QDateTime::currentDateTimeUtc ());
  bool configurationsMenuActive () const;
  void scheduleDeferredRigFailureFlush ();
  void flushDeferredRigFailure ();
  void pskSetLocal (QString const& rx_band);
  void pskPost(DecodedText const& decodedtext);
  void pskPost(DecodedText const& decodedtext,
               DecodeOperatingContext const& context);
  void displayDialFrequency ();
  Frequency displayedDialFrequency () const;
  QString operatingBand () const;
  QString operatingBandName () const;
  QString nominalRxBand () const;
  QString processedOperatingBand () const;
  OperatingBand::Context operatingBandContext () const;
  void applyOperatingBandPlan (OperatingBand::Plan const&, OperatingBand::State const&,
                               OperatingBand::Context const&);
  void updateBandEditor (bool force = false);
  void synchronizeOperatingBandState (FrequencyChangeIntent = FrequencyChangeIntent::Observation);
  void completeBandReportingTransition (quint64 identity);
  void transmitDisplay (bool);
  void selectStationWithoutTx (QString const& call, QString const& grid, QString const& mode,
                               int frequency, int snr, unsigned timeSeconds);
  void releaseNoTxSelection ();
  void handleDecodeSelection(QString const& line, Qt::KeyboardModifiers modifiers,
                             DecodedMessageReaction::SelectionOrigin selection_origin,
                             QString const& clicked_token);
  void processMessage(DecodedText const& message, Qt::KeyboardModifiers modifiers,
                      DecodedMessageReaction::SelectionOrigin selection_origin);
  void processSyntheticMessage(DecodedText const& message);
  void processSyntheticMessage(DecodedText const& message,
                               DecodedMessageReaction::SelectionOrigin origin);
  DecodedMessageReaction::QsoReactionSnapshot qsoReactionSnapshot(
    Qt::KeyboardModifiers modifiers = Qt::NoModifier) const;
  DecodedMessageReaction::QsoReactionSnapshot qsoReactionSnapshot(
    Qt::KeyboardModifiers modifiers,
    DecodedMessageReaction::SelectionOrigin selection_origin) const;
  bool applyQsoReactionPlan(DecodedMessageReaction::QsoReactionPlan const& plan,
                            DecodedText const& message, bool * block_right_display = nullptr);
  bool applyQsoReactionEffect(DecodedMessageReaction::QsoReactionEffect const& effect,
                              DecodedText const& message, bool * block_right_display);
  bool isWaitStation (QString const& call) const;
  void startWaitRetry (bool reply, int milliseconds, QDateTime const& receivedPeriod,
                       bool acknowledge = true,
                       WaitCallTimeoutOwner owner = WaitCallTimeoutOwner::WaitAndCall);
  void cancelWaitRetry (bool reply);
  void disarmWaitAndCall ();
  void cancelWaitAndCallForContextChange ();
  void dispatchWaitRetryTimeout (bool reply, quint64 generation);
  void acknowledgeWaitReply (DecodedText const&, QDateTime const&, bool sequencedReply = false);
  void invalidateWaitRetries ();
  void showContestHint(DecodedMessageReaction::ContestHint hint);
  void refreshQsoPane(DecodedText const& message);
  void notifyAcceptedUdpRequest ();
  void replyToCQ (QTime, qint32 snr, float delta_time, quint32 delta_frequency, QString const& mode, QString const& message_text, bool low_confidence, quint8 modifiers);
  void locationChange(QString const& location);
  void replayDecodes ();
  void postDecode (bool is_new, QString const& message);
  void postJttyText (qint64 message_id, QDateTime const& start, quint32 delta_frequency, qint32 snr
                     , QString const& text, bool complete, bool off_air);
  void postWSPRDecode (bool is_new, QStringList message_parts, bool off_air);
  void enable_DXCC_entity (bool on);
  void switch_mode (Mode);
  bool hasMsk144BaseFrequency () const {return m_msk144basefreq > 0;}
  BeaconTx::RoundRobinPolicy beaconRoundRobinPolicy () const;
  BeaconTx::RoundRobinPolicy configuredRoundRobinPolicy () const;
  void enterBeaconMode ();
  void processBeaconActions (BeaconTx::Controller::Actions actions);
  BeaconTx::ScheduleProposal beaconScheduleProposal ();
  bool applyBeaconBandChange (BeaconTx::HoppingProposal const& proposal);
  void freqCalStep();
  RigFrequencyChangePolicy::Activity rigFrequencyActivity () const;
  RigFrequencyChangePolicy::Decision rigFrequencyChangeDecision (
    RigFrequencyChangePolicy::ChangeKind) const;
  bool nominalFrequencyChangeAllowed (FrequencyRequestOrigin);
  bool requestNominalFrequencyChange (Frequency, FrequencyRequestOrigin);
  bool tryRequestNominalFrequencyChange (Frequency, FrequencyRequestOrigin, bool monitoring);
  bool dispatchNominalFrequency (RigFrequency::Request const&, FrequencyRequestOrigin, bool monitoring);
  bool m_frequencyRetryRequested = false;
  bool requestBandChange (Frequency, FrequencyRequestOrigin);
  bool workingFrequencyAt (int row, Frequency&) const;
  Frequency listSelectionDial (Frequency entry) const;
  FrequencyList_v2_101::const_iterator calibrationEntryForDial (Frequency dial) const;
  bool requestBandButtonFrequency (Frequency lookup_frequency, Frequency fallback_frequency,
                                   double msk144_tr_period = 0.);
  bool requestAlternateBandFrequency (Frequency);
  bool reapplyCurrentRigFrequencyCorrection ();
  // Sends the dial again if Tx is held for it and no such request is on its way.
  bool resendHeldDial (bool transmitting_requested = false);
  // After Settings: if the station (transverter) offset for the dial changed, the radio still has
  // the old mapping, so send the dial again.
  bool stationOffsetChanged (StationList const& stations_before) const;
  bool reapplyDialAfterStationOffsetChange (StationList const& stations_before);
  void restoreOperatingBandSelection ();
  void WSPR_history(Frequency dialFreq, int ndecodes);
  QString beacon_start_time (int n = 0);
  QString WSPR_message();
  void setFastModeControls(bool fast);
  void CQTxFreq();
  void useNextCall();
  void abortQSO();
  void updateRate();
  void write_all(QString txRx, QString message,
                 DecodeOperatingContext const * context = nullptr);
  bool isWorked(int itype, QString key, float fMHz=0, QString="");

  void hound_reply (int foxFrequency);
  QString sortHoundCalls(QString t, int isort, int max_dB);
  void rm_tb4(QString houndCall);
  void read_wav_file (QString const& fname);
  void wav_file_loaded ();
  void update_wav_file_actions ();
  void finishDecodeUi ();
  bool subProcessFailed (QProcess *, int exit_code, QProcess::ExitStatus);
  bool subProcessFailed (QString const& program, QStringList const& processArguments,
                         int exit_code, QProcess::ExitStatus, QByteArray const& standardError);
  void subProcessError (QProcess *, QProcess::ProcessError);
  void subProcessError (QString const& program, QStringList const& processArguments,
                        QString const& detail);
  void statusUpdate () const;
  void update_watchdog_label ();
  bool normalWatchdogWarningActive () const;
  bool isHoundOperation () const;
  bool isSuperHoundOperation () const;
  void updateHoundVerificationStyle ();
  void invalidate_frequencies_filter ();
  void on_the_minute ();
  void add_child_to_event_filter (QObject *);
  void remove_child_from_event_filter (QObject *);
  void setup_status_bar (bool vhf);
  void tx_watchdog (bool triggered);
  enum class ModeUiControl
  {
    TxFirst,
    TxFrequency,
    RxFrequency,
    FrequencyTolerance,
    Report,
    TrPeriod,
    CqTxFrequency,
    ShortMessages,
    Fast9,
    AutoSequence,
    Tx6,
    CopyRxToTx,
    CopyTxToRx,
    HoldTxFrequency,
    Submode,
    Sync,
    WsprControls,
    ClearAverage,
    DecodeDepth,
    IncludeAveraging,
    IncludeCorrelation,
    Swl,
    ApFt8,
    ApJt65,
    ApDxCall,
    Respond,
    Measure,
    FreqCalRange,
    DxpedLabel,
    RxAll,
    CqOnly,
    Fst4wTrPeriod,
    LowFrequency,
    HighFrequency,
    AutoClearAverage,
    MaxDrift,
    FoxQueueTab
  };
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  friend uint qHash (ModeUiControl control, uint seed) noexcept
  {
    return ::qHash (static_cast<int> (control), seed);
  }
#endif
  using ModeUiState = QSet<ModeUiControl>;
  ModeUiState m_modeControls;
  bool m_swlView {false};
  bool m_respondEnabled {false};
  bool operatingControl (ModeUiControl) const;
  bool autoSequenceAvailable () const;
  bool autoSequenceActive () const;
  void setRespondEnabled (bool enabled);
  bool respondActive () const;
  bool cqOnlyActive () const;
  bool cqTxFrequencyAvailable () const;
  bool cqTxFrequencyActive () const;
  bool averagingEnabled () const;
  bool supportsAveraging () const;
  void applyModeUiState(ModeUiState);
  QChar current_submode () const; // returns QChar {0} if submode is not appropriate
  void write_transmit_entry (QString const& file_name);
  void selectHound(QString t, bool bTopQueue);
  void removeHoundFromCallingList(QString callsign);
  void houndCallers();
  void updateFoxQSOsInProgressDisplay();
  void foxQueueTopCallCommand();
  void foxRxSequencer(DecodedText const& message);
  bool foxTxSequencer();
  void foxGenWaveform(int i,QString fm);
  void writeFoxQSO (QString const& msg);
  void update_foxLogWindow_rate();
  DecodePublishResult publishDecodeRequest(
      bool copySamples,
      Ft8MtdDecodeCoordinator::Stage ft8Stage = Ft8MtdDecodeCoordinator::Stage::None,
      qint64 ft8Period = -1);
  DecodePublishResult publishPendingFt8Decode ();
  void decode (Ft8MtdDecodeCoordinator::Stage stage, qint64 ft8Period = -1,
               quint64 liveFinalEpoch = 0);
  qint64 currentFt8DecodePeriod () const;
  QDateTime receiveDateTime () const;
  void beginDecoderInput ();
  bool usesFt8MtdFinal () const;
  int configuredFt8MtdEarlyStageCount () const;
  std::unique_ptr<Ft8MtdDecodeCoordinator::PendingMtdDecode>
    capturePendingFt8MtdDecode (qint64 period, quint64 liveFinalEpoch);
  void resetReceiveContext (QString const& reason);
  void cancelPendingFt8Decode (QString const& reason);
  void reportFt8BackpressureDecision (
      Ft8MtdDecodeCoordinator::Decision const& decision, qint64 period);
  void reportFt8BackpressureRecovery (qint64 period);
  void emitFt8DecoderInvocation (decoder_params_t const& params) const;
  bool handleDecoderOutput(DecoderBackend::Output const& output,
                           bool& decodeCompleted);
  void handleDecoderFailure(DecoderBackend::Failure const& failure);
  DecodeOperatingContext currentDecodeOperatingContext() const;
  bool decodeOperatingContextMatchesCurrent(
      DecodeOperatingContext const& context) const;
  bool pendingFt8DecodeOperatingContextMatchesCurrent(
      DecodeOperatingContext const& context) const;
  bool activeDecodeOperatingContextMatchesCurrent() const;
  void failDecoderStartup(QString const& reason);
  bool beginDecode(
      DecodeOwner owner, decoder_params_t const * diagnosticParams = nullptr,
      DecodeOperatingContext const * diagnosticContext = nullptr);
  void endDecode(DecodeOwner owner,
                 DecodeEndState state = DecodeEndState::Completed);
  void updateDecodeControls();
  bool usesJt9Process() const;
  void abortJt9Transaction();
  void recoverDecoderAtBoundary(QString const& reason, bool manual);
  void requestDecoderRestart(QString const& reason);
  qint64 decoderDiagnosticElapsedMs() const;
  qint64 decoderDiagnosticIdleMs() const;
  qint64 decoderRequestDeadlineMs() const;
  bool decoderRequestDeadlineExpired() const;
  void beginDecoderDiagnostic(
      decoder_params_t const * params = nullptr,
      DecodeOperatingContext const * context = nullptr);
  void markDecoderProgress();
  void logDecoderBusyRequest(QString const& reason);
  void logDecoderProgress();
  void logDecoderAbnormalClear(QString const& reason);
  void finishDecoderDiagnostic();
  void clearHungDecoderStatus(QString const& reason);
  bool is77BitMode () const;
  void cease_auto_Tx_after_QSO ();
  Q_SLOT void ARRL_Digi_Display();
  static int arrlDigiPoints (int km) { return 1 + (km + 499) / 500; }
  void ARRL_Digi_Update(DecodedText dt);
  void refreshPileupList();
  void handleVerifyMsg(int status, QDateTime ts, QString callsign, QString code, unsigned int hz, QString const &response);
  void writeFoxTxMsgs();
#ifdef FOX_OTP
  QString foxOTPcode();
#endif
};

extern void getDev(int* numDevices,char hostAPI_DeviceName[][50],
                   int minChan[], int maxChan[],
                   int minSpeed[], int maxSpeed[]);
extern int next_tx_state(int pctx);

#endif // MAINWINDOW_H
