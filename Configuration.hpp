#ifndef CONFIGURATION_HPP_
#define CONFIGURATION_HPP_

#include <memory>

#include <QObject>
#include <functional>
#include <optional>
#include <QByteArray>
#include <QFont>
#include <QString>

#include "DataDirectories.hpp"
#include "LoggingPreferences.hpp"
#include "StationIdentity.hpp"
#include "SpecialOperatingActivity.hpp"
#include "Radio.hpp"
#include "RigFrequencyChangePolicy.hpp"
#include "Audio/TxIdentity.hpp"
#include "Audio/TxPlaybackEvidence.hpp"
#include "Audio/TxRequest.hpp"
#include "models/IARURegions.hpp"
#include "Audio/AudioDevice.hpp"
#include "Audio/AudioDeviceInfo.hpp"
#include "Transceiver/Transceiver.hpp"
#include "Network/CloudlogConfiguration.hpp"
#include "Network/ServiceBrowser.hpp"
#include "logbook/HistoryFolder.hpp"
#include "DecodeRuleActions.hpp"
#include "widgets/Theme.hpp"

// Qt 5 moc generates unqualified argument names for these value types.
using TxSessionId = TxEvidence::TxSessionId;
using TxGeneration = TxEvidence::TxGeneration;
using TxStartSnapshot = TxEvidence::TxStartSnapshot;
using TxRawPlayoutSnapshot = TxEvidence::TxRawPlayoutSnapshot;
#include "otpgenerator.h"

#include "pimpl_h.hpp"

class QSerialPortInfo;
class QSettings;
class QWidget;
class QDir;
class QNetworkAccessManager;
class Bands;
class FrequencyList_v2_101;
class StationList;
class QStringListModel;
class HamlibStreamSession;
class LotWUsers;
class Cloudlog;
class DecodeHighlightingModel;
class HistorySettingsStore;
class HamlibUpdateState;

namespace DecodeRules { struct HiddenStationEntry; }

//
// Class Configuration
//
//  Encapsulates the control, access  and, persistence of user defined
//  settings for the wsjtx GUI.  Setting values are accessed through a
//  QDialog window containing concept orientated tab windows.
//
// Responsibilities
//
//  Provides management of  the CAT and PTT  rig interfaces, providing
//  control access  via a minimal generic  set of Qt slots  and status
//  updates via Qt signals.  Internally  the rig control capability is
//  farmed out  to a  separate thread  since many  of the  rig control
//  functions are blocking.
//
//  All user  settings required by  the wsjtx GUI are  exposed through
//  query methods.  Settings only become  visible once they  have been
//  accepted by the user which is  done by clicking the "OK" button on
//  the settings dialog.
//
//  The QSettings instance  passed to the constructor is  used to read
//  and write user settings.
//
//  Pointers to three QAbstractItemModel  objects are provided to give
//  access to amateur band  information, user working frequencies and,
//  user operating  band information.  These porovide  consistent data
//  models that can  be used in GUI lists or  tables or simply queried
//  for user defined bands, default operating frequencies and, station
//  descriptions.
//
namespace DecodeRules
{
  struct BuiltinRuleSettings;
  struct BuiltinRulePreview;
}

class Configuration final
  : public QObject, public CloudlogConfiguration
{
  Q_OBJECT

public:
  using MODE = Transceiver::MODE;
  using TransceiverState = Transceiver::TransceiverState;
  using Frequency = Radio::Frequency;
  using port_type = quint16;

  using SerialPortEnumerator = QList<QSerialPortInfo> (*) ();

  enum DataMode {data_mode_none, data_mode_USB, data_mode_data};
  Q_ENUM (DataMode)
  enum Type2MsgGen {type_2_msg_1_full, type_2_msg_3_full, type_2_msg_5_only};
  Q_ENUM (Type2MsgGen)
  enum class InterfaceTheme {Light = 0, Dark = 1, FollowSystem = 2, ColorblindSafe = 3, NightRed = 4};

  explicit Configuration (QNetworkAccessManager *, QDir const& temp_directory, QSettings * settings,
                          QWidget * parent = nullptr,
                          SerialPortEnumerator enumerate_ports = nullptr, HamlibUpdateState * hamlib = nullptr,
                          unsigned input_sample_rate = 48000,
                          ServiceBrowser::Factory create_service_browser = nullptr);  // nullptr: no discovery
  ~Configuration ();

  void set_ui_language_preference (QString const&);
  Q_SIGNAL void ui_language_preference_changed (QString const&) const;

  void set_update_check_preferences (bool enabled, QString const& channel_key);
  Q_SIGNAL void update_check_preferences_changed (bool enabled, QString const& channel_key) const;

  static InterfaceTheme read_interface_theme (QSettings&);
  static std::optional<Theme::Id> interface_theme_request (InterfaceTheme);
  InterfaceTheme interface_theme () const;
  void refresh_theme_colors ();
  void set_interface_theme_custom_stylesheet_notice ();
  Q_SIGNAL void interface_theme_changed () const;

  void select_tab (int);
  int exec ();
  bool is_active () const;

  QDir temp_dir () const;
  QDir doc_dir () const;
  QDir data_dir () const;
  QDir writeable_data_dir () const;
  DataDirectories data_directories () const;
  StationIdentityStore const& station_identity () const;
  LoggingPreferences const& logging_preferences () const;

  AudioDeviceInfo const& audio_input_device () const;
  AudioDevice::Channel audio_input_channel () const;
  AudioDeviceInfo const& audio_output_device () const;
  AudioDevice::Channel audio_output_channel () const;
  void test_alert_sound (QString const& file, QWidget * parent) const;
  QString alert_audio_output_name () const;
  AudioDeviceInfo alert_audio_output () const;
  QString alert_audio_issue () const;
  void select_alert_output ();
  qint32 hamlib_audio_rx_attenuation_db () const;
  bool hamlib_audio_rx () const;
  bool hamlib_audio_tx () const;
  static QString hamlib_version_string ();
  bool hamlib_updates_supported () const;
  std::shared_ptr<HamlibStreamSession> hamlib_stream_session () const;
  void set_hamlib_audio_rx_active (bool);

  // These query methods should be used after a call to exec() to
  // determine if either the audio input or audio output stream
  // parameters have changed. The respective streams should be
  // re-opened if they return true.
  bool restart_audio_input () const;
  bool restart_audio_output () const;
  bool restart_tci () const;

  QString my_callsign () const;
  QString my_grid () const;
  bool has_precise_home_coordinates () const;
  double home_latitude () const;
  double home_longitude () const;
  QString Field_Day_Exchange() const;
  QString RTTY_Exchange() const;
  QString Contest_Name() const;
  QString Territory1() const;
  QString Territory2() const;
  QString Territory3() const;
  QString Territory4() const;
  HighlightingRules::RuleSet const& highlighting_rules () const;
  HighlightingRules::HighlightingRuleItems const& highlighting_rule_items () const;
  DecodeRules::PolicySet const * decode_rule_policy () const;
  bool decode_rule_filters_enabled () const;
  void set_decode_rule_samples (std::function<QList<DecodeRules::EditorSample> ()>);
  DecodeRules::BuiltinRuleSettings const& builtin_decode_rules () const;
  int imported_paused_ignore_entries () const;
  bool unified_decode_rules_available () const;
  bool decode_rule_editor_active () const;
  void raise_active_decode_rule_editor ();
  void select_decode_rules_page ();
  bool edit_decode_rules (QWidget * parent);
  bool edit_advanced_decode_rules (QWidget * parent);
  bool edit_hidden_stations (QWidget * parent);
  bool set_decode_rule_menu_switch (QString const& key, bool enabled);
  bool set_decode_rule_menu_switches (QVector<QPair<QString, bool>> const& updates);
  bool set_worked_filter_mode (QString const& hide_key, QString const& skip_key, bool hide, bool skip);
  bool mutate_hidden_stations (std::function<void (QList<DecodeRules::HiddenStationEntry>&)> mutator);
  void set_builtin_decode_rule_preview (
    std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&, DecodeRules::EditorSample const&)>);
  void set_country_abbreviated_names_provider (std::function<QStringList (std::optional<bool>)>);
  void set_known_dxcc_prefix_resolver (std::function<bool (QString const&, std::optional<bool>)>);
  QStringList pass_keywords () const;
  QStringList blacklist_keywords () const;
  QStringList whitelist_keywords () const;
  QString alert_sound_file (QString const& key) const;
  bool PWR_and_SWR() const;
  bool check_SWR() const;

  QFont text_font () const;
  QFont decoded_text_font () const;
  qint32 id_interval () const;
  qint32 align_steps () const;
  qint32 align_steps2 () const;
  qint32 ntrials() const;
  qint32 volume() const;
  qint32 aggressive() const;
  qint32 RxBandwidth() const;
  double degrade() const;
  double txDelay() const;
  bool tci_audio() const;
  // Receive audio from the radio's IQ stream through Hamlib. Transmit audio
  // then comes from the sound card output, or from Hamlib network audio when
  // its transmit box is checked.
  bool iq_audio() const;
  bool id_after_73 () const;
  bool tx_frequency_corrections_allowed () const;
  bool progressBar_red () const;
  bool spot_to_psk_reporter () const;
  bool psk_reporter_tcpip () const;
  bool send_to_eqsl () const;
  QString eqsl_username () const;
  QString eqsl_passwd () const;
  QString eqsl_nickname () const;
  bool monitor_off_at_startup () const;
  bool monitor_last_used () const;
  bool log_as_RTTY () const;
  bool report_in_comments () const;
  bool specOp_in_comments () const;
  bool cloudlog_enabled () const;
  QString cloudlog_api_url () const override;
  QString cloudlog_api_key () const override;
  qint32 cloudlog_api_station_id () const override;
  bool cloudlog_radio_enabled () const override;
  QString cloudlog_radio_name () const override;
  bool prompt_to_log () const;
  bool autoLog() const;
  bool contestingOnly() const;
  bool ZZ00() const;
  bool log4digitGrids() const;
  bool decodes_from_top () const;
  bool insert_blank () const;
  bool detailed_blank () const;
  bool DXCC () const;
  bool GridMap() const;
  bool GridMapAll() const;
  bool ppfx() const;
  bool miles () const;
  bool quick_call () const;
  bool disable_TX_on_73 () const;
  bool force_call_1st() const;
  bool alternate_bindings() const;
  int watchdog () const;
  int tune_watchdog_time () const;
  bool tune_watchdog () const;

  // Footswitch manual TX input on a serial port status line
  bool footswitch_enabled () const;
  QString footswitch_port () const;
  int footswitch_pin () const;  // 0=CTS 1=DSR 2=DCD 3=RI
  bool footswitch_port_clash () const; // footswitch port is also the CAT or PTT port
  bool TX_messages () const;
  bool split_mode () const;
  bool enable_VHF_features () const;
  bool decode_at_52s () const;
  bool kHz_without_k () const;
  bool button_coloring_disabled () const;
  bool Wait_features_enabled () const;
  bool showDistance() const ;
  bool showAzimuth() const ;
  bool align() const;
  bool repeat_Tx () const;
  int repeat_Tx_limit () const;
  bool auto_astro () const;
  bool single_decode () const;
  bool twoPass() const;
  bool superFox() const;
  bool bFox() const;
  bool bHound() const;
  bool bLowSidelobes() const;
  bool x2ToneSpacing() const;
  bool x4ToneSpacing() const;
  bool MyDx() const;
  bool CQMyN() const;
  bool NDxG() const;
  bool NN() const;
  bool EMEonly() const;
  bool post_decodes () const;
  QString opCall() const;
  void opCall (QString const&);
  QString udp_server_name () const;
  port_type udp_server_port () const;
  QStringList udp_interface_names () const;
  int udp_TTL () const;
  QString n1mm_server_name () const;
  port_type n1mm_server_port () const;
  bool valid_n1mm_info () const;
  bool broadcast_to_n1mm() const;
  bool broadcast_to_cloudlog() const;
  bool lowSidelobes() const;
  bool accept_udp_requests () const;
  bool udpWindowToFront () const;
  bool udpWindowRestore () const;
  Bands * bands ();
  Bands const * bands () const;
  IARURegions::Region region () const;
  FrequencyList_v2_101 * frequencies ();
  FrequencyList_v2_101 const * frequencies () const;
  StationList * stations ();
  StationList const * stations () const;
  QStringListModel * macros ();
  QStringListModel const * macros () const;
  QDir save_directory () const;
  QDir azel_directory () const;
  QString rig_name () const;
  Type2MsgGen type_2_msg_gen () const;
  bool AzElExtraLines () const;
  bool pwrBandTxMemory () const;
  bool pwrBandTuneMemory () const;
  LotWUsers const& lotw_users () const;
  DecodeHighlightingModel const& decode_highlighting () const;
  HistorySettingsStore const& history_settings () const;
  void set_log_rescan_available (bool);
  bool highlight_by_mode () const;
  bool best_sp_new_dxcc () const;
  bool best_sp_new_call_on_band () const;
  // Full path of the ADIF log that receives new QSOs: wsjtx_log.adi in the
  // data directory unless the user chose another (e.g. shared) location.
  QString adif_log_file_path () const;
  QStringList const& supplemental_history_files () const;
  HistoryFolders const& supplemental_history_folders () const;
  void set_worked_before_status (QString const& status, QString const& errors);
  bool highlight_only_fields () const;
  bool include_WAE_entities () const;
  bool highlight_73 () const;
  bool highlight_orange () const;
  bool highlight_blue () const;
  bool bSpecialOp () const;
  bool show_country_names () const;
  bool alternate_erase_button () const;
  void setSpecial_Q65_Pileup();
  void setSpecial_Hound();
  void setSpecial_Fox();
  void setSpecial_None();
  void setSpecial_On();
  void toggle_SF();
  bool highlight_DXcall () const;
  bool clear_DXcall () const;
  bool highlight_DXgrid () const;
  bool clear_DXgrid () const;
  bool erase_BandActivity () const;
  bool set_RXtoTX () const;
  bool Individual_Contest_Name() const;
  bool NCCC_Sprint() const;
  bool Blacklisted() const;
  bool Whitelisted() const;
  bool AlwaysPass() const;
  bool filters_for_Wait_and_Pounce_only() const;
  bool filters_for_word2() const;
  bool twoDays() const;
  bool alert_CQ () const;
  bool alert_MyCall () const;
  bool alert_DXCC () const;
  bool alert_DXCCOB () const;
  bool alert_Grid () const;
  bool alert_GridOB () const;
  bool alert_Continent () const;
  bool alert_ContinentOB () const;
  bool alert_CQZ () const;
  bool alert_CQZOB () const;
  bool alert_ITUZ () const;
  bool alert_ITUZOB () const;
  bool alert_DXcall () const;
  bool alert_Wanted () const;
  bool alert_QSYmessage () const;
  bool alert_Enabled () const;
  bool validate_otp_seed(QString);
  QString OTPSeed() const;
  QString OTPUrl() const;
  bool OTPEnabled() const;
  bool ShowOTP() const;
  unsigned int OTPinterval() const;
//                                      0       1      2         3       4       5      6     7        8           9
  using SpecialOperatingActivity = ::SpecialOperatingActivity;
  SpecialOperatingActivity special_op_id () const;

  struct CalibrationParams
  {
    CalibrationParams ()
      : intercept {0.}
      , slope_ppm {0.}
    {
    }

    CalibrationParams (double the_intercept, double the_slope_ppm)
      : intercept {the_intercept}
      , slope_ppm {the_slope_ppm}
    {
    }

    double intercept;           // Hertz
    double slope_ppm;           // Hertz
  };

  // Temporarily enable or disable calibration adjustments.
  void enable_calibration (bool = true);

  // Set the calibration parameters and enable calibration corrections.
  void set_calibration (CalibrationParams);

  // Set the dynamic grid which is only used if configuration setting is enabled.
  void set_location (QString const&);

  // This method queries if a CAT and PTT connection is operational.
  bool is_transceiver_online () const;
  bool rig_unavailable () const;

  // Start the rig connection, safe and normal to call when rig is
  // already open.
  bool transceiver_online ();
  bool recovery_active () const;
  void pause_recovery (bool);
  enum class RecoveryStatus {Inactive, Recovering, Paused, Reconnected, Stopped};
  Q_ENUM (RecoveryStatus)
  void stop_recovery ();
  void retry_recovery ();
  void set_hamlib_receive_expected (bool);

  // check if a real rig is configured
  bool is_dummy_rig () const;
  bool is_tci () const;

  // Frequency resolution of the rig
  //
  //  0 - 1Hz
  //  1 - 10Hz rounded
  // -1 - 10Hz truncated
  //  2 - 100Hz rounded
  // -2 - 100Hz truncated
  int transceiver_resolution () const;

  // Close down connection to rig.
  void transceiver_offline ();

  void set_CTY_DAT_version(QString const& version);
  void read_CALL3_version ();

  // Set transceiver frequency in Hertz.
  Q_SLOT bool transceiver_frequency (Frequency, RigFrequencyChangePolicy::ChangeKind);
  bool request_frequency (RigFrequency::Request const&, RigFrequencyChangePolicy::ChangeKind);
  quint64 frequency_generation () const;
  // True only when the open rig's reported ranges exclude this dial frequency
  // (after station offset and calibration); false when no ranges are known or
  // the user checked FreqCal's "Ignore range" box.
  bool rig_cannot_tune (Frequency) const;
  // True while a rig is configured but has not yet reported its ranges
  // (opening, or restarting after Settings).
  bool rig_ranges_pending () const;
  bool rig_range_override () const;
  void set_rig_range_override (bool);
  // Tests only: the in-process "None" rig reports no ranges of its own.
  void set_rig_tuning_ranges_for_test (RigFrequency::Ranges const&);
  void set_frequency_activity_provider (std::function<RigFrequencyChangePolicy::Activity ()>);
  Q_SIGNAL void frequency_result (RigFrequency::Result const&);
  Q_SIGNAL void frequency_observation (RigFrequency::Evidence const&);
  Q_SIGNAL void frequency_failure (QString const&);

  // Setting a non zero TX frequency means split operation
  // rationalise_mode means ensure TX uses same mode as RX.
  Q_SLOT bool transceiver_tx_frequency (Frequency, RigFrequencyChangePolicy::ChangeKind);

  // A mode may ask for the Rx VFO to carry a different mode from the Tx VFO:
  // CW receives in the rig's CW mode and transmits in a data mode. UNK, the
  // default, leaves both VFOs on the configured mode as before. Honoured only
  // where split_receive_mode_available () is true. Returns whether it
  // changed; with send false the caller sends it, or lets a QSY carry it.
  bool receive_mode_override (Transceiver::MODE, bool send = true);
  void send_receive_mode ();
  Transceiver::MODE receive_mode_override () const;
  bool split_receive_mode_available () const;

  // Request configured mode at the observed dial; readiness is asynchronous.
  bool prepare_radio_mode ();
  bool radio_mode_ready () const;
  bool radio_mode_yielded () const;
  Q_SIGNAL void radio_mode_control_changed (bool yielded, bool ready) const;

  // Set transceiver mode.
  Q_SLOT void transceiver_mode (MODE);

  // Set/unset PTT.
  //
  // Note that this must be called even if VOX PTT is selected since
  // the "Emulate Split" mode requires PTT information to coordinate
  // frequency changes.
  Q_SLOT void transceiver_ptt (bool = true);
//  Q_SLOT void transceiver_tune (bool = true);

  // Set/unset Audio streaming for TCI.
  //
  Q_SLOT void transceiver_audio (bool = false);

  // Set/unset Tune for TCI.
  //
  Q_SLOT void transceiver_tune (bool = false);

  // Set period for TCI audio
  //
  Q_SLOT void transceiver_period (double = 15.0);
  Q_SLOT void transceiver_receive_policy (ReceivePolicy);
  Q_SLOT void transceiver_receive_context (quint64);
  Q_SLOT void transceiver_receive_stop_reason (JttyReceiveReason);
  Q_SLOT void requestContinuousReceiveDrain (quint64 requestId);
  Q_SLOT void transceiver_receive_discontinuity (JttyReceiveReason);

  // Set blocksize for TCI audio.
  //
  Q_SLOT void transceiver_blocksize (qint32 = 6912 / 2);

  // Receive antenna of a radio IQ slice, 1 to 6 (ANT1, ANT2, RX A, XVTR A,
  // RX B, XVTR B for a Flex); 0 sends no antenna command.
  Q_SLOT void transceiver_rx_antenna (int antenna);
  // RF frequency (Hz) the radio IQ stream is held centered on, wherever the dial goes; 0 follows the dial
  Q_SLOT void transceiver_iq_center (double hz);
  // Attenuation of the audio made from the radio IQ stream, in dB (0 to 90), applied at once
  Q_SLOT void transceiver_iq_attenuation (int db);

  // Transmit antenna of a radio IQ slice, same numbering; 0 sends no command. Only an explicit
  // operator choice calls this; the receive antenna never changes it.
  Q_SLOT void transceiver_tx_antenna (int antenna);

  // While set, transmission is held (radio_mode_ready () is false): the transmit antenna of the
  // band in use has not been confirmed by the operator, or the radio does not report it.
  void set_tx_antenna_hold (bool hold);
  bool tx_antenna_hold () const;

  // The radio's own frequency for a receive frequency that it refused, zero when none is refused.
  // The radio is then not where the dial and the station offset say, so transmission is held
  // (radio_mode_ready () is false) until it accepts one.
  Frequency refused_rx_frequency () const;

  // The station offset for the dial was changed: transmission is held until the radio has accepted
  // the receive frequency that the new offset gives. Closing the rig does not end it, because the
  // radio may come back on the frequency of the old offset.
  void hold_tx_for_station_offset ();
  bool station_offset_hold () const;

  // Transmission is held for one of the two reasons above and no request with the present station
  // offset is on its way, so the dial has to be sent again. replaces_retry () says that a refused
  // request with an older offset is still being retried.
  bool dial_resend_needed () const;
  bool replaces_retry () const;

  // Send the latest transmit frequency again with the present station offset.
  void resend_tx_frequency ();

  // Transmission is held for a reason that preparing the radio mode does not end.
  bool tx_start_held () const
  {
    return tx_antenna_hold () || refused_rx_frequency () || station_offset_hold ();
  }

  // While set, transmission is held (radio_mode_ready () is false): a radio IQ rig is being opened
  // again and what this application had is not yet sent to the new connection. prepare_radio_mode ()
  // is not held: restoring the dial needs it. It does not hold another rig that was
  // opened meanwhile.
  void set_rig_restore_hold (bool hold);
  bool rig_restore_hold () const;

  // The rig that is open, which with Settings open need not be the accepted one, is a radio IQ rig.
  bool radio_iq_rig_open () const;

  // Set modulation start TCI audio
  //
  Q_SLOT void transceiver_modulator_start (TxEvidence::TxRequest request = {});

  Q_SLOT void transceiver_enqueue_jtty_pcm (QByteArray const&, TxAudioQueueEpoch, qint64);
  Q_SLOT void transceiver_clear_jtty_pcm (TxAudioQueueEpoch);

  // Set modulation start TCI audio
  //
  Q_SLOT void transceiver_modulator_stop (bool = false);

  // Set spread for TCI audio
  //
  Q_SLOT void transceiver_spread (double = 0.0);

  // Set nsym for TCI audio
  //
  Q_SLOT void transceiver_nsym (int = 79);

  // Set trfrequency for TCI audio
  //
  Q_SLOT void transceiver_trfrequency (double = 1500.0);

  // Attempt to (re-)synchronise transceiver state.
  //
  // Force signal guarantees either a transceiver_update or a
  // transceiver_failure signal.
  //
  // The enforce_mode_and_split parameter ensures that future
  // transceiver updates have the correct mode and split setting
  // i.e. the transceiver is ready for use.
  Q_SLOT void sync_transceiver (bool force_signal = false, bool enforce_mode_and_split = false);

  Q_SLOT void invalidate_audio_input_device (QString error);
  Q_SLOT void invalidate_audio_output_device (QString error);

  //
  // These signals indicate a font has been selected and accepted for
  // the application text and decoded text respectively.
  //
  Q_SIGNAL void text_font_changed (QFont) const;
  Q_SIGNAL void decoded_text_font_changed (QFont) const;
  Q_SIGNAL void hamlib_audio_rx_attenuation_changed (int attenuationDb) const;

  //
  // This signal is emitted when the UDP server changes
  //
  Q_SIGNAL void udp_server_changed (QString& udp_server_name, QStringList const& network_interfaces) const;
  Q_SIGNAL void udp_server_port_changed (port_type server_port) const;
  Q_SIGNAL void udp_TTL_changed (int TTL) const;
  Q_SIGNAL void accept_udp_requests_changed (bool checked) const;

  Q_SIGNAL void decode_rules_changed () const;

  // signal updates to decode highlighting
  Q_SIGNAL void decode_highlighting_changed (DecodeHighlightingModel const&) const;
  Q_SIGNAL void decodes_from_top_changed (bool enabled) const;
  Q_SIGNAL void supplemental_history_sources_changed () const;
  Q_SIGNAL void worked_before_status_changed () const;
  Q_SIGNAL void rescan_log_requested () const;
  Q_SIGNAL void region_changed (IARURegions::Region) const;

  //
  // These signals are emitted and reflect transceiver state changes
  //

  // signals a change in one of the TransceiverState members
  Q_SIGNAL void transceiver_update (Transceiver::TransceiverState const&) const;
  Q_SIGNAL void transceiver_TCIframesWritten (qint64) const;
  Q_SIGNAL void transceiverReceiveAudio (ReceiveAudio) const;
  Q_SIGNAL void transceiverReceiveStatus (QString const&) const;
  Q_SIGNAL void transceiverKeyDownRefused () const;
  Q_SIGNAL void transceiverTunerUnavailable () const;
  Q_SIGNAL void transceiverTunerRefused () const;
  Q_SIGNAL void transceiverAntennas (int rx, int tx) const;   // as the radio reports them, 1 up, 0 unknown
  Q_SIGNAL void transceiverIqSpectrum (IqSpectrumRow const&) const;
  Q_SIGNAL void continuousAudioAvailable (JttyReceiveMailboxPtr) const;
  Q_SIGNAL void continuousReceptionStopped (JttyReceiveMailboxPtr) const;
  Q_SIGNAL void continuousReceiveDrained (quint64 requestId, JttyReceiveMailboxPtr) const;
  Q_SIGNAL void transceiver_TCImodActive (bool) const;
  Q_SIGNAL void txSourceCommitted (TxEvidence::TxStartSnapshot) const;
  Q_SIGNAL void rawTxPlayoutSnapshot (TxEvidence::TxRawPlayoutSnapshot) const;
  Q_SIGNAL void transceiver_jtty_drained (TxAudioQueueDrainState drain) const;
  Q_SIGNAL void transceiver_jtty_progress (TxAudioQueueProgress progress) const;
  Q_SIGNAL void transceiver_jtty_enqueue_accepted (qint64 enqueueId, qint64 sampleCount,
                                                   TxAudioQueueProgress progress) const;
  Q_SIGNAL void transceiver_jtty_enqueue_failed (TxAudioQueueEpoch epoch,
                                                  qint64 enqueueId,
                                                  TxAudioQueueEnqueueFailure failure) const;
  Q_SIGNAL void tx_inhibit_status_changed (
    bool supported, bool inhibited, QString const& holder,
    quint32 hold_rx, quint32 release_rx, quint32 expiries, quint32 invalid) const;
  Q_SIGNAL void tx_inhibit_command (QString const& controller, quint32 ttl_ms,
                                    QString const& station) const;
  Q_SIGNAL void tx_inhibit_invalid (quint64 count) const;
  // CAT or PTT is about to be opened on the port the live footswitch uses
  Q_SIGNAL void footswitch_port_needed () const;
  Q_SIGNAL void transceiver_closing (bool failed) const;
  Q_SIGNAL void hamlib_stream_session_changed (
    std::shared_ptr<HamlibStreamSession> session) const;
  Q_SIGNAL void leavingSettings (bool) const;

  // Signals a failure of a control rig CAT or PTT connection.
  //
  // A failed rig CAT or PTT connection is fatal and the underlying
  // connections are closed automatically. The connections can be
  // re-established with a call to transceiver_online(true) assuming
  // the fault condition has been rectified or is transient.
  Q_SIGNAL void transceiver_failure (QString const& reason) const;

  // A radio IQ rig lost its connection: the rig is closed and opened again after a pause, and what the
  // application had is sent to it again
  Q_SIGNAL void radio_connection_lost (QString const& reason) const;
  // A radio IQ rig was closed to be opened again by the recovery (each time it is closed): the
  // new connection starts on a slice at the radio's defaults
  Q_SIGNAL void radio_closed_for_recovery () const;

  // Settings (Test CAT, Test PTT, OK, or Cancel after one of them) is about to close an open radio IQ
  // rig to open one again: until the slot returns the dial is still the operator's.
  Q_SIGNAL void radio_iq_rig_replaced () const;
  // The same moment for any rig: commands sent from the slot still go to the old connection
  Q_SIGNAL void rig_replaced () const;
  Q_SIGNAL void recovery_status (QString text, RecoveryStatus status) const;
  Q_SIGNAL void recovery_started (QString reason) const;
  Q_SIGNAL void recovery_failed (QString reason) const;
  Q_SIGNAL void hamlib_audio_error (QString reason) const;

  Q_SIGNAL void alert_audio_issue_changed (QString const&);

  // signal announces audio devices are being enumerated
  //
  // As this can take some time, particularly on Linux, consumers
  // might like to notify the user.
  Q_SIGNAL void enumerating_audio_devices ();

public slots:
  Q_SLOT void transceiver_volume (double = 0);
  Q_SLOT void transceiver_txvolume (double = 0, bool force = false);

private:
  friend class TestConfigurationRadio;
  friend class OperatingBandApplicationTestController;
  bool poll_dummy_rig_for_test () const;
  // Audio state last commanded to the rig (for tests).
  bool transceiver_audio_commanded () const;
  class impl;
  pimpl<impl> m_;
};

ENUM_QDATASTREAM_OPS_DECL (Configuration, DataMode);
ENUM_QDATASTREAM_OPS_DECL (Configuration, Type2MsgGen);

ENUM_CONVERSION_OPS_DECL (Configuration, DataMode);
ENUM_CONVERSION_OPS_DECL (Configuration, Type2MsgGen);

#endif
