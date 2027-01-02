#include "Configuration.hpp"
#include "Audio/AudioOutputFormat.hpp"
#include "Network/RigctldServiceList.hpp"
#include "Network/TciServerList.hpp"
#include "DecodeRuleSettings.hpp"
#include "FrequencyAdapter.hpp"
#include "Transceiver/HamlibIqReceiver.hpp"
#include "RadioModePolicy.hpp"

//
// Read me!
//
// This file defines a configuration dialog with the user. The general
// strategy is to expose agreed  configuration parameters via a custom
// interface (See  Configuration.hpp). The state exposed  through this
// public   interface  reflects   stored  or   derived  data   in  the
// Configuration::impl object.   The Configuration::impl  structure is
// an implementation of the PIMPL (a.k.a.  Cheshire Cat or compilation
// firewall) implementation hiding idiom that allows internal state to
// be completely removed from the public interface.
//
// There  is a  secondary level  of parameter  storage which  reflects
// current settings UI  state, these parameters are not  copied to the
// state   store  that   the  public   interface  exposes   until  the
// Configuration:impl::accept() operation is  successful. The accept()
// operation is  tied to the settings  OK button. The normal  and most
// convenient place to store this intermediate settings UI state is in
// the data models of the UI  controls, if that is not convenient then
// separate member variables  must be used to store that  state. It is
// important for the user experience that no publicly visible settings
// are changed  while the  settings UI are  changed i.e.  all settings
// changes   must    be   deferred   until   the    "OK"   button   is
// clicked. Conversely, all changes must  be discarded if the settings
// UI "Cancel" button is clicked.
//
// There is  a complication related  to the radio interface  since the
// this module offers  the facility to test the  radio interface. This
// test means  that the  public visibility to  the radio  being tested
// must be  changed.  To  maintain the  illusion of  deferring changes
// until they  are accepted, the  original radio related  settings are
// stored upon showing  the UI and restored if the  UI is dismissed by
// canceling.
//
// It  should be  noted that  the  settings UI  lives as  long as  the
// application client that uses it does. It is simply shown and hidden
// as it  is needed rather than  creating it on demand.  This strategy
// saves a  lot of  expensive UI  drawing at the  expense of  a little
// storage and  gives a  convenient place  to deliver  settings values
// from.
//
// Here is an overview of the high level flow of this module:
//
// 1)  On  construction the  initial  environment  is initialized  and
// initial   values  for   settings  are   read  from   the  QSettings
// database. At  this point  default values for  any new  settings are
// established by  providing a  default value  to the  QSettings value
// queries. This should be the only place where a hard coded value for
// a   settings  item   is   defined.   Any   remaining  one-time   UI
// initialization is also done. At the end of the constructor a method
// initialize_models()  is called  to  load the  UI  with the  current
// settings values.
//
// 2) When the settings UI is displayed by a client calling the exec()
// operation, only temporary state need be stored as the UI state will
// already mirror the publicly visible settings state.
//
// 3) As  the user makes  changes to  the settings UI  only validation
// need be  carried out since the  UI control data models  are used as
// the temporary store of unconfirmed settings.  As some settings will
// depend  on each  other a  validate() operation  is available,  this
// operation implements a check of any complex multi-field values.
//
// 4) If the  user discards the settings changes by  dismissing the UI
// with the  "Cancel" button;  the reject()  operation is  called. The
// reject() operation calls initialize_models()  which will revert all
// the  UI visible  state  to  the values  as  at  the initial  exec()
// operation.  No   changes  are  moved   into  the  data   fields  in
// Configuration::impl that  reflect the  settings state  published by
// the public interface (Configuration.hpp).
//
// 5) If  the user accepts the  settings changes by dismissing  the UI
// with the "OK" button; the  accept() operation is called which calls
// the validate() operation  again and, if it passes,  the fields that
// are used  to deliver  the settings  state are  updated from  the UI
// control models  or other temporary  state variables. At the  end of
// the accept()  operation, just  before hiding  the UI  and returning
// control to the caller; the new  settings values are stored into the
// settings database by a call to the write_settings() operation, thus
// ensuring that  settings changes are  saved even if  the application
// crashes or is subsequently killed.
//
// 6)  On  destruction,  which   only  happens  when  the  application
// terminates,  the settings  are saved  to the  settings database  by
// calling the  write_settings() operation. This is  largely redundant
// but is still done to save the default values of any new settings on
// an initial run.
//
// To add a new setting:
//
// 1) Update the UI with the new widget to view and change the value.
//
// 2)  Add  a member  to  Configuration::impl  to store  the  accepted
// setting state. If the setting state is dynamic; add a new signal to
// broadcast the setting value.
//
// 3) Add a  query method to the  public interface (Configuration.hpp)
// to access the  new setting value. If the settings  is dynamic; this
// step  is optional  since  value  changes will  be  broadcast via  a
// signal.
//
// 4) Add a forwarding operation to implement the new query (3) above.
//
// 5)  Add a  settings read  call to  read_settings() with  a sensible
// default value. If  the setting value is dynamic, add  a signal emit
// call to broadcast the setting value change.
//
// 6) Add  code to  initialize_models() to  load the  widget control's
// data model with the current value.
//
// 7) If there is no convenient data model field, add a data member to
// store the proposed new value. Ensure  this member has a valid value
// on exit from read_settings().
//
// 8)  Add  any  required  inter-field validation  to  the  validate()
// operation.
//
// 9) Add code to the accept()  operation to extract the setting value
// from  the  widget   control  data  model  and  load   it  into  the
// Configuration::impl  member  that  reflects  the  publicly  visible
// setting state. If  the setting value is dynamic; add  a signal emit
// call to broadcast any changed state of the setting.
//
// 10) Add  a settings  write call  to save the  setting value  to the
// settings database.
//

#include <stdexcept>
#include <iterator>
#include <algorithm>
#include <functional>
#include <limits>
#include <cmath>

#include <QApplication>
#include <QCursor>
#include <QMetaType>
#include <QList>
#include <QPair>
#include <QVariant>
#include <QSettings>
#include <QAudio>
#include "Audio/AudioDeviceInfo.hpp"
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QMediaDevices>
#include <QTimeZone>
#endif
#include "widgets/AlertSound.hpp"
#include "widgets/AlertSoundsDialog.hpp"
#include <QDialog>
#include <QAction>
#include <QKeyEvent>
#include <QScreen>
#include <QScrollArea>
#include <QShowEvent>
#include <QHideEvent>
#include <QCompleter>
#include <QTabBar>
#include <QWindow>
#include <QFileDialog>
#include <QDesktopServices>
#include <QFileInfo>
#include <QListWidget>
#include <QTextEdit>
#include <QLabel>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QUrl>
#include <QDir>
#include <QTemporaryFile>
#include <QFormLayout>
#include <QItemSelectionModel>
#include <QString>
#include <QStringList>
#include <QStringListModel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QKeyEvent>
#include <QIntValidator>
#include <QDoubleValidator>
#include <QLocale>
#include <QThread>
#include <QTimer>
#include <QElapsedTimer>
#include <QPointer>
#include <QStandardPaths>
#include "ApplicationPaths.hpp"
#include <QOperatingSystemVersion>
#include <QFont>
#include <QFontDialog>
#include <QComboBox>
#include <QScopedValueRollback>
#include <QScopedPointer>
#include <QSignalBlocker>
#include <QNetworkInterface>
#include <QHostInfo>
#include <QHostAddress>
#include <QStandardItem>
#include <QDebug>
#include <QDateTimeEdit>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSerialPortInfo>
#include <QItemSelectionModel>
#include <QMenu>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <vector>
#include <utility>
#include <iostream>
#include <memory>

#include "pimpl_impl.hpp"
#include "HamlibLibraryFiles.hpp"
#include "Logger.hpp"
#include "L10nLoader.hpp"
#include "PerformanceTrace.hpp"
#include "Transceiver/TxInhibitTransceiver.hpp"
#include "qt_helpers.hpp"
#include "MetaDataRegistry.hpp"
#include "SettingsGroup.hpp"
#include "widgets/FrequencyLineEdit.hpp"
#include "widgets/FrequencyDeltaLineEdit.hpp"
#include "item_delegates/CandidateKeyFilter.hpp"
#include "item_delegates/ForeignKeyDelegate.hpp"
#include "item_delegates/FrequencyDelegate.hpp"
#include "item_delegates/FrequencyDeltaDelegate.hpp"
#include "item_delegates/MessageItemDelegate.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "Transceiver/Transceiver.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "Transceiver/DirectHamlibRecovery.hpp"

#include <hamlib/rig.h>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "models/Bands.hpp"
#include "models/IARURegions.hpp"
#include "models/Modes.hpp"
#include "models/FrequencyList.hpp"
#include "models/FrequencySuggestions.hpp"
#include "models/StationList.hpp"
#include "Network/NetworkServerLookup.hpp"
#include "Network/FoxVerifier.hpp"
#include "widgets/DecodeRulesDialog.hpp"
#include "widgets/HiddenStationsDialog.hpp"
#include "widgets/SimpleDecodeSettingsWidget.hpp"
#include "widgets/MessageBox.hpp"
#include "widgets/SettingsDialogLayout.hpp"
#include "widgets/SuggestedFrequenciesDialog.hpp"
#include "validators/MaidenheadLocatorValidator.hpp"
#include "validators/CallsignValidator.hpp"
#include "Network/LotWUsers.hpp"
#include "Network/Cloudlog.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "DecodeRules.hpp"
#include "logbook/HistorySettings.hpp"
#include "widgets/LazyFillComboBox.hpp"
#include "Network/FileDownload.hpp"

#include "ui_Configuration.h"
#include "moc_Configuration.cpp"

struct AlertOutputPin
{
  QString name;
  QByteArray id;

  bool is_default () const {return name.isEmpty () && id.isEmpty ();}

  QString display_name () const
  {
    if (!name.isEmpty ()) return name;
    auto const text = QString::fromUtf8 (id);
    if (!text.trimmed ().isEmpty () && !text.contains (QChar::Null) && text.toUtf8 () == id) return text;
    return QString::fromLatin1 (id.toHex ());
  }
};
Q_DECLARE_METATYPE (AlertOutputPin)

namespace
{
  QVariantMap alert_preferences (bool enabled, AlertOutputPin const& pin, AlertSoundSets const& sounds,
                                int sound_set, bool sound_set_unavailable)
  {
    QVariantMap values {{"alert_Enabled", enabled},
                        {"AlertSoundOutName", pin.is_default () ? QVariant {} : QVariant {pin.name}},
                        {"AlertSoundOutId", pin.id.isEmpty () ? QVariant {} : QVariant {pin.id}}};
    if (!sound_set_unavailable)
      {
        values.insert ("Voice", sounds.voice (sound_set));
        values.insert ("AlertSoundSet", sounds.installed (sound_set) ? QVariant {} : QVariant {sounds.sets.at (sound_set).id});
      }
    return values;
  }

  void set_settings_values (QSettings& settings, QVariantMap const& values)
  {
    for (auto it = values.cbegin (); it != values.cend (); ++it)
      {
        if (it.value ().isValid ()) settings.setValue (it.key (), it.value ());
        else settings.remove (it.key ());
      }
  }

  QFontDialog::FontDialogOptions font_dialog_options (QFontDialog::FontDialogOptions options = {})
  {
#ifdef Q_OS_MACOS
    // The native panel cannot accept a modal font selection on macOS 27 (QTBUG-151608).
    if (QOperatingSystemVersion::current () >= QOperatingSystemVersion {QOperatingSystemVersion::MacOS, 27})
      {
        options |= QFontDialog::DontUseNativeDialog;
      }
#endif
    return options;
  }

  char const * frequency_outcome_name (RigFrequency::Outcome outcome)
  {
    using RigFrequency::Outcome;
    switch (outcome)
      {
      case Outcome::Pending: return "Pending";
      case Outcome::Deferred: return "Deferred";
      case Outcome::Established: return "Established";
      case Outcome::Rejected: return "Rejected";
      case Outcome::Failed: return "Failed";
      }
    return "Unknown";
  }

  char const * frequency_basis_name (RigFrequency::Basis basis)
  {
    using RigFrequency::Basis;
    switch (basis)
      {
      case Basis::Retained: return "Retained";
      case Basis::BackendOperation: return "BackendOperation";
      case Basis::Readback: return "Readback";
      case Basis::Emulated: return "Emulated";
      }
    return "Unknown";
  }

  char const * split_mode_name (TransceiverFactory::SplitMode mode)
  {
    switch (mode)
      {
      case TransceiverFactory::split_mode_none: return "None";
      case TransceiverFactory::split_mode_rig: return "Rig";
      case TransceiverFactory::split_mode_emulate: return "Fake It";
      }
    return "Unknown";
  }

  constexpr char interface_theme_key[] {"Common/InterfaceTheme"};
  constexpr char legacy_dark_style_key[] {"Common/DarkStyle"};

  enum class AudioDirection {Input, Output};

  QList<AudioDeviceInfo> available_audio_devices (AudioDirection direction)
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return direction == AudioDirection::Input ? QMediaDevices::audioInputs ()
                                             : QMediaDevices::audioOutputs ();
#else
    return AudioDeviceInfo::availableDevices (direction == AudioDirection::Input
                                              ? QAudio::AudioInput : QAudio::AudioOutput);
#endif
  }

  AudioDeviceInfo default_audio_output_device ()
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return QMediaDevices::defaultAudioOutput ();
#else
    return AudioDeviceInfo::defaultOutputDevice ();
#endif
  }

  QString audio_device_settings_name (AudioDeviceInfo const& device)
  {
    if (device.isNull ()) return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_LINUX)
    // Qt 5 PulseAudio settings identify devices by their native names.
    return QString::fromUtf8 (device.id ());
#elif QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return device.description ();
#else
    return device.deviceName ();
#endif
  }

  constexpr int missing_audio_name_role = Qt::UserRole + 1;

  AlertOutputPin alert_pin (AudioDeviceInfo const& device)
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return {device.description (), device.id ()};
#else
    return {device.deviceName (), {}};
#endif
  }

  AudioDeviceInfo resolve_alert_pin (AlertOutputPin const& pin, QList<AudioDeviceInfo> const& outputs)
  {
    if (pin.is_default ()) return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (!pin.id.isEmpty ())
      {
        for (auto const& device : outputs)
          if (device.id () == pin.id) return device;
        return {};
      }
#if defined (Q_OS_LINUX)
    // Older PulseAudio settings used the native sink name.
    auto const native_id = pin.name.toUtf8 ();
    for (auto const& device : outputs)
      if (device.id () == native_id) return device;
#endif
    auto const& name = pin.name;
#else
    auto const name = pin.id.isEmpty () ? pin.name : qt5_output_name_for_id (pin.id);
#endif
    if (name.isEmpty ()) return {};
    AudioDeviceInfo match;
    for (auto const& device : outputs)
      {
        if (device.isNull () || alert_pin (device).name != name) continue;
        if (!match.isNull ()) return {};
        match = device;
      }
    return match;
  }

  AudioDeviceInfo alert_target (AlertOutputPin const& pin)
  {
    return pin.is_default () ? default_audio_output_device ()
                             : resolve_alert_pin (pin, available_audio_devices (AudioDirection::Output));
  }

  QString audio_device_single_display_name (AudioDeviceInfo const& device)
  {
    if (device.isNull ()) return {};
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return device.description ();
#else
    return device.deviceName ();
#endif
  }

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  bool unique_audio_description (QString const& description, QList<AudioDeviceInfo> const& devices)
  {
    return std::count_if (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& device) {
      return device.description () == description;
    }) == 1;
  }
#endif

  QString alert_device_name (AudioDeviceInfo const& device, QList<AudioDeviceInfo> const& devices)
  {
    auto name = audio_device_single_display_name (device);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (!unique_audio_description (name, devices))
      name += " (" + QString::fromUtf8 (device.id ()) + ')';
#else
    Q_UNUSED (devices);
#endif
    return name;
  }

  QString audio_device_display_name (AudioDeviceInfo const& device, QList<AudioDeviceInfo> const& devices)
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_LINUX)
    if (!unique_audio_description (device.description (), devices))
      return device.description () + " (" + audio_device_settings_name (device) + ')';
#else
    Q_UNUSED (devices);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return device.description ();
#else
    return device.deviceName ();
#endif
  }

  QList<int> audio_channel_counts (AudioDeviceInfo const& device, unsigned sample_rate)
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    QList<int> channels;
    auto format = device.preferredFormat ();
    format.setSampleRate (sample_rate);
    format.setSampleFormat (QAudioFormat::Int16);
    for (int count : {1, 2})
      {
        format.setChannelCount (count);
        if (device.isFormatSupported (format)) channels.append (count);
      }
    return channels;
#else
    Q_UNUSED (sample_rate);
    return device.supportedChannelCounts ();
#endif
  }

  bool is_psk_reporter_destination (QString host)
  {
    host = host.trimmed ();
    if (host.endsWith ('.')) host.chop (1);
    if (host.compare ("pskreporter.info", Qt::CaseInsensitive) == 0
        || host.endsWith (".pskreporter.info", Qt::CaseInsensitive)) return true;

    // The collector address is intentionally separate from the website's shared hosting.
    QHostAddress const collector {QStringLiteral ("15.204.212.142")};
    return QHostAddress {host}.isEqual (collector, QHostAddress::ConvertV4MappedToIPv4);
  }

  class LocationLineEditEnterFilter final : public QObject
  {
  public:
    explicit LocationLineEditEnterFilter (QObject * parent) : QObject {parent} {}

  protected:
    bool eventFilter (QObject * watched, QEvent * event) override
    {
      if (event->type () == QEvent::KeyPress)
        {
          auto key_event = static_cast<QKeyEvent *> (event);
          if (key_event->key () == Qt::Key_Return || key_event->key () == Qt::Key_Enter)
            {
              if (auto edit = qobject_cast<QLineEdit *> (watched))
                {
                  edit->clearFocus ();
                  return true;
                }
            }
        }
      return QObject::eventFilter (watched, event);
    }
  };

  // these undocumented flag values when stored in (Qt::UserRole - 1)
  // of a ComboBox item model index allow the item to be enabled or
  // disabled
  int const combo_box_item_enabled (32 | 1);
  int const combo_box_item_disabled (0);

  QRegularExpression message_alphabet {"[- @A-Za-z0-9+./?#<>;$]*"};
  QRegularExpression RTTY_roundup_exchange_re {
    R"(
        (
           AL|AZ|AR|CA|CO|CT|DE|FL|GA      # 48 contiguous states
          |ID|IL|IN|IA|KS|KY|LA|ME|MD
          |MA|MI|MN|MS|MO|MT|NE|NV|NH|NJ
          |NM|NY|NC|ND|OH|OK|OR|PA|RI|SC
          |SD|TN|TX|UT|VT|VA|WA|WV|WI|WY
          |NB|NS|QC|ON|MB|SK|AB|BC|NWT|NF  # VE provinces
          |LB|NU|YT|PEI
          |DC                              # District of Columbia
          |DX                              # anyone else
          |SCC                             # Slovenia Contest Club contest
          |DR|FR|GD|GR|OV|ZH|ZL            # Dutch provinces (also FL,NH,UT,NB,LB)
          |X01|X02|X03|X04|X05|X06|X07     # 99 neutral exchanges
          |X08|X09|X10|X11|X12|X13|X14
          |X15|X16|X17|X18|X19|X20|X21
          |X22|X23|X24|X25|X26|X27|X28
          |X29|X30|X31|X32|X33|X34|X35
          |X36|X37|X38|X39|X40|X41|X42
          |X43|X44|X45|X46|X47|X48|X49
          |X50|X51|X52|X53|X54|X55|X56
          |X57|X58|X59|X60|X61|X62|X63
          |X64|X65|X66|X67|X68|X69|X70
          |X71|X72|X73|X74|X75|X76|X77
          |X78|X79|X80|X81|X82|X83|X84
          |X85|X86|X87|X88|X89|X90|X91
          |X92|X93|X94|X95|X96|X97|X98
          |X99
          |[0][0][0][1-9]                  # 4-digit numbers
          |[0][0-9][1-9][0-9]              # between 0001
          |[1-7][0-9][0-9][0-9]            # and 7999
        )
      )", QRegularExpression::CaseInsensitiveOption | QRegularExpression::ExtendedPatternSyntaxOption};

  QRegularExpression field_day_exchange_re {
    R"(
        (
           [1-9]                          # # transmitters (1 to 32 inc.)
          |[0-2]\d
          |3[0-2]
        )
        [A-F]\ *                          # class and optional space
        (
           AB|AK|AL|AR|AZ|BC|CO|CT|DE|EB  # ARRL/RAC section
          |EMA|ENY|EPA|EWA|GA|GH|IA|ID
          |IL|IN|KS|KY|LA|LAX|MB|MDC|ME
          |MI|MN|MO|MS|MT|NB|NC|ND|NE|NFL
          |NH|NL|NLI|NM|NNJ|NNY|NS|NTX|NV
          |OH|OK|ONE|ONN|ONS|OR|ORG|PAC
          |PE|PR|QC|RI|SB|SC|SCV|SD|SDG
          |SF|SFL|SJV|SK|SNJ|STX|SV|TER
          |TN|UT|VA|VI|VT|WCF|WI|WMA|WNY
          |WPA|WTX|WV|WWA|WY
          |DX                             # anyone else
        )
      )", QRegularExpression::CaseInsensitiveOption | QRegularExpression::ExtendedPatternSyntaxOption};

  // Magic numbers for file validation
  constexpr quint32 qrg_magic {0xadbccbdb};
  constexpr quint32 qrg_version {101}; // M.mm
  constexpr quint32 qrg_version_100 {100};

  Theme::State cloudlog_connection_check_state (Cloudlog::ConnectionCheckStatus status)
  {
    switch (status)
      {
      case Cloudlog::ConnectionCheckStatus::Success:
        return Theme::State::Active;
      case Cloudlog::ConnectionCheckStatus::ReadOnlyKey:
      case Cloudlog::ConnectionCheckStatus::InsufficientScope:
        return Theme::State::Warning;
      case Cloudlog::ConnectionCheckStatus::InvalidKey:
      case Cloudlog::ConnectionCheckStatus::StationProfileUnavailable:
      case Cloudlog::ConnectionCheckStatus::EndpointUnavailable:
      case Cloudlog::ConnectionCheckStatus::UploadShapeRejected:
      case Cloudlog::ConnectionCheckStatus::NetworkError:
      case Cloudlog::ConnectionCheckStatus::UnexpectedResponse:
        return Theme::State::Error;
      }
    return Theme::State::Normal;
  }

  void apply_connection_test_colors (QPushButton * button, Theme::State state, QString legacy)
  {
    auto const themed = Theme::systemContrast () || Theme::activeId () != Theme::Id::Light;
    if (themed) legacy.clear ();
    else
      switch (state)
        {
        case Theme::State::Active: legacy = QStringLiteral ("QPushButton {background-color: green;}"); break;
        case Theme::State::Warning: legacy = QStringLiteral ("QPushButton {background-color: orange;}"); break;
        case Theme::State::Error: legacy = QStringLiteral ("QPushButton {background-color: red;}"); break;
        default: break;
        }
    if (button->styleSheet () != legacy) button->setStyleSheet (legacy);
    Theme::setState (button, themed ? state : Theme::State::Normal);
  }
}


//
// Dialog to get a new Frequency item
//
class FrequencyDialog final
  : public QDialog
{
  Q_OBJECT

public:
  using Item = FrequencyList_v2_101::Item;

  explicit FrequencyDialog (IARURegions * regions_model, Modes * modes_model, QWidget * parent = nullptr)
    : QDialog {parent}
  {
    start_date_time_edit_ = new QDateTimeEdit(QDateTime(QDate::currentDate(), QTime(0,0,0,0), Qt::UTC), parent);
    end_date_time_edit_ = new QDateTimeEdit(QDateTime(QDate::currentDate().addDays(2), QTime(0,0,0,0), Qt::UTC), parent);

    enable_dates_checkbox_ = new QCheckBox {tr ("")};
    start_date_time_edit_->setDisplayFormat("yyyy.MM.dd hh:mm:ss 'UTC'");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    start_date_time_edit_->setTimeZone(QTimeZone::UTC);
#else
    start_date_time_edit_->setTimeSpec(Qt::UTC);
#endif
    start_date_time_edit_->setMinimumDate(QDate::currentDate().addDays(-365));

    end_date_time_edit_->setDisplayFormat("yyyy.MM.dd hh:mm:ss 'UTC'");
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    end_date_time_edit_->setTimeZone(QTimeZone::UTC);
#else
    end_date_time_edit_->setTimeSpec(Qt::UTC);
#endif
    end_date_time_edit_->setMinimumDate(QDate::currentDate().addDays(-365));
    preferred_frequency_checkbox_ = new QCheckBox {tr ("")};

    setWindowTitle (QApplication::applicationName () + " - " +
                    tr ("Add Frequency"));

    region_combo_box_.setModel (regions_model);
    mode_combo_box_.setModel (modes_model);

    auto form_layout = new QFormLayout ();
    form_layout->addRow (tr ("IARU &Region:"), &region_combo_box_);
    form_layout->addRow (tr ("&Mode:"), &mode_combo_box_);
    form_layout->addRow (tr ("&Frequency (MHz):"), &frequency_line_edit_);
    form_layout->addRow (tr ("&Preferred for Band/Mode:"), preferred_frequency_checkbox_);
    form_layout->addRow (tr ("&Description:"), &description_line_edit_);
    form_layout->addRow (tr ("&Enable Date Range:"), enable_dates_checkbox_);
    form_layout->addRow (tr ("S&tart:"), start_date_time_edit_);
    form_layout->addRow (tr ("&End:"), end_date_time_edit_);
    form_layout->addRow (tr ("&Source:"), &source_line_edit_);

    auto main_layout = new QVBoxLayout (this);
    main_layout->addLayout (form_layout);

    button_box = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel};
    main_layout->addWidget (button_box);

    connect (button_box, &QDialogButtonBox::accepted, this, &FrequencyDialog::accept);
    connect (button_box, &QDialogButtonBox::rejected, this, &FrequencyDialog::reject);
    connect (&frequency_line_edit_, &QLineEdit::textChanged, this, &FrequencyDialog::update_accept_button);
    connect (start_date_time_edit_, &QDateTimeEdit::dateTimeChanged, this, &FrequencyDialog::checkSaneDates);
    connect (end_date_time_edit_, &QDateTimeEdit::dateTimeChanged, this, &FrequencyDialog::checkSaneDates);
    connect (enable_dates_checkbox_, &QCheckBox::stateChanged, this, &FrequencyDialog::toggleValidity);
    toggleValidity();
  }

    void toggleValidity()
    {
        start_date_time_edit_->setEnabled(enable_dates_checkbox_->isChecked());
        end_date_time_edit_->setEnabled(enable_dates_checkbox_->isChecked());
        checkSaneDates();
    }

    void checkSaneDates()
    {
        if (!dates_are_sane ())
        {
            QMessageBox::warning(this, tr("Invalid Date Range"), tr("Start date must be before end date"));
        }
        update_accept_button ();
    }

  Item item () const
  {
    QDateTime start_time = enable_dates_checkbox_->isChecked() ? start_date_time_edit_->dateTime() : QDateTime();
    QDateTime end_time = enable_dates_checkbox_->isChecked() ? end_date_time_edit_->dateTime()  : QDateTime();
    return {
            frequency_line_edit_.frequency(),
            mode_combo_box_.currentData (Qt::EditRole).value<Modes::Mode> (),
            region_combo_box_.currentData (Qt::EditRole).value<IARURegions::Region> (),
            description_line_edit_.text(), source_line_edit_.text(),
            start_time,
            end_time,
            preferred_frequency_checkbox_->isChecked()
    };
  }

private:
  bool dates_are_sane () const
  {
    return !enable_dates_checkbox_->isChecked ()
      || !start_date_time_edit_->dateTime ().isValid ()
      || !end_date_time_edit_->dateTime ().isValid ()
      || start_date_time_edit_->dateTime () <= end_date_time_edit_->dateTime ();
  }

  void update_accept_button ()
  {
    button_box->button (QDialogButtonBox::Ok)->setEnabled (frequency_line_edit_.hasAcceptableInput ()
        && region_combo_box_.currentIndex () >= 0 && mode_combo_box_.currentIndex () >= 0
        && dates_are_sane ());
  }

  QComboBox region_combo_box_;
  QComboBox mode_combo_box_;
  FrequencyLineEdit frequency_line_edit_;
  QLineEdit description_line_edit_;
  QLineEdit source_line_edit_;
  QDialogButtonBox * button_box;
  QCheckBox *enable_dates_checkbox_;
  QCheckBox *preferred_frequency_checkbox_;
  QDateTimeEdit *end_date_time_edit_;
  QDateTimeEdit *start_date_time_edit_;
};


//
// Dialog to get a new Station item
//
class StationDialog final
  : public QDialog
{
  Q_OBJECT

public:
  explicit StationDialog (StationList const * stations, Bands * bands, QWidget * parent = nullptr)
    : QDialog {parent}
    , filtered_bands_ {new CandidateKeyFilter {bands, stations, 0, 0}}
  {
    setWindowTitle (QApplication::applicationName () + " - " + tr ("Add Station"));

    band_.setModel (filtered_bands_.data ());
      
    auto form_layout = new QFormLayout ();
    form_layout->addRow (tr ("&Band:"), &band_);
    form_layout->addRow (tr ("&Offset (MHz):"), &delta_);
    form_layout->addRow (tr ("&Antenna:"), &description_);

    auto main_layout = new QVBoxLayout (this);
    main_layout->addLayout (form_layout);

    button_box_ = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel};
    main_layout->addWidget (button_box_);

    connect (button_box_, &QDialogButtonBox::accepted, this, &StationDialog::accept);
    connect (button_box_, &QDialogButtonBox::rejected, this, &StationDialog::reject);
    connect (&delta_, &QLineEdit::textChanged, this, &StationDialog::update_accept_button);

    if (delta_.text ().isEmpty ())
      {
        delta_.setText ("0");
      }
    update_accept_button ();
  }

  StationList::Station station () const
  {
    return {band_.currentText (), delta_.frequency_delta (), description_.text ()};
  }

  int exec () override
  {
    filtered_bands_->set_active_key ();
    return QDialog::exec ();
  }

private:
  void update_accept_button ()
  {
    button_box_->button (QDialogButtonBox::Ok)->setEnabled (delta_.hasAcceptableInput ());
  }

  QScopedPointer<CandidateKeyFilter> filtered_bands_;

  QComboBox band_;
  FrequencyDeltaLineEdit delta_;
  QLineEdit description_;
  QDialogButtonBox * button_box_;
};

class RearrangableMacrosModel
  : public QStringListModel
{
public:
  Qt::ItemFlags flags (QModelIndex const& index) const override
  {
    auto flags = QStringListModel::flags (index);
    if (index.isValid ())
      {
        // disallow drop onto existing items
        flags &= ~Qt::ItemIsDropEnabled;
      }
    return flags;
  }
};




// Internal implementation of the Configuration class.
class Configuration::impl final
  : public QDialog
{
  friend class TestConfigurationRadio;
  Q_OBJECT;

public:
  using FrequencyDelta = Radio::FrequencyDelta;
  using port_type = Configuration::port_type;
  using audio_info_type = QPair<AudioDeviceInfo , QList<QVariant> >;

  explicit impl (Configuration * self
                 , QNetworkAccessManager * network_manager
                 , QDir const& temp_directory
                 , QSettings * settings
                 , QWidget * parent, SerialPortEnumerator enumerate_ports, HamlibUpdateState * hamlib, unsigned input_sample_rate
                 , ServiceBrowser::Factory create_service_browser);
  ~impl ();

  bool have_rig ();
  bool can_control_rig (char const * command) const;
  void mark_rig_offline ();
  static QString summarize_transceiver_failure (QString const& reason);

  RigFrequencyChangePolicy::Activity frequency_change_activity () const;
  bool frequency_change_allowed (RigFrequencyChangePolicy::ChangeKind) const;
  bool transceiver_frequency (Frequency, RigFrequencyChangePolicy::ChangeKind);
  bool transceiver_tx_frequency (Frequency, RigFrequencyChangePolicy::ChangeKind);
  bool request_frequency (RigFrequency::Request const&, RigFrequencyChangePolicy::ChangeKind);
  void dispatch_frequencies ();
  void handle_frequency_result (RigFrequency::Result const&);
  void handle_frequency_observation (RigFrequency::Evidence const&);
  void reproject_frequencies ();
  void resubmit_frequency (RigFrequency::Path, bool present_offset);
  bool station_offset_outdated (std::optional<FrequencyAdapter::Mapping> const&) const;
  void transceiver_mode (MODE);
  void transceiver_ptt (bool);
  void transceiver_audio (bool);
  void transceiver_tune (bool);
  void transceiver_period (double);
  void transceiver_blocksize (qint32);
  void transceiver_rx_antenna (int);
  void transceiver_iq_center (double);
  void transceiver_iq_attenuation (int);
  void transceiver_tx_antenna (int);
  bool tx_antenna_hold_ {false};
  bool rig_restore_hold_ {false};
  Frequency refused_rx_frequency_ {0};
  bool station_offset_hold_ {false};
  bool mode_policy_ready () const;
  void transceiver_modulator_start (TxEvidence::TxRequest const&);
  void transceiver_enqueue_jtty_pcm (QByteArray const&, TxAudioQueueEpoch, qint64);
  void transceiver_clear_jtty_pcm (TxAudioQueueEpoch);
  void transceiver_modulator_stop (bool);
  void transceiver_spread (double);
  void transceiver_nsym (int);
  void transceiver_trfrequency (double);
  void transceiver_volume (double);
  void transceiver_txvolume (double, bool = false);
  void sync_transceiver (bool force_signal);

  Q_SLOT int exec () override;
  Q_SLOT void accept () override;
  Q_SLOT void reject () override;
  Q_SLOT void done (int) override;

private:
  typedef QList<AudioDeviceInfo> AudioDevices;
  struct SettingsFocusPage
  {
    QWidget * page;
    QList<QWidget *> tab_stops;
  };

  bool eventFilter (QObject *, QEvent *) override;
  void showEvent (QShowEvent *) override;
  void hideEvent (QHideEvent *) override;
  void register_settings_focus_page (QWidget * page, QList<QWidget *> const& tab_stops);
  QList<QWidget *> current_settings_focus_path () const;
  QList<QWidget *> settings_dialog_buttons () const;
  int settings_focus_index (QList<QWidget *> const& path, QWidget * widget) const;
  bool move_settings_focus (QList<QWidget *> const& path, int current_index, bool reverse);

  void read_settings ();
  void write_settings ();
  friend class Configuration;
  bool save_decode_rules (DecodeRules::RuleSettings const&, DecodeRules::BuiltinRuleSettings const&, QWidget *);
  void apply_decode_rules (DecodeRules::RuleSettings, DecodeRules::BuiltinRuleSettings const&);
  void refresh_decode_rule_summary ();
  void bind_rule_preview (DecodeRulesEditorWidget&, QString const& key);
  void recover_decode_rules ();
  QStringList country_abbreviated_names (std::optional<bool> include_wae = std::nullopt) const;
  bool is_known_dxcc_prefix (QString const& token, std::optional<bool> include_wae = std::nullopt) const;
  int enabled_custom_rule_count (QList<DecodeRules::PolicyRule> const& rules) const;
  bool open_staged_advanced_rules (QWidget * parent, QList<DecodeRules::PolicyRule>& rules,
                                   DecodeRules::BuiltinRuleSettings& builtins, bool audio_enabled,
                                   QFont const& decode_font, QString const& preview_key);

  void find_audio_devices ();
  AudioDeviceInfo find_audio_device (AudioDirection, QComboBox *, QString const& device_name);
  void load_audio_devices (AudioDirection, QComboBox *, AudioDeviceInfo *);
  void populate_audio_devices (AudioDirection, QComboBox *, AudioDeviceInfo *,
                               QList<AudioDeviceInfo> const& devices);
  void update_audio_channels (QComboBox const *, int, QComboBox *, bool);
  bool is_local_audio_output_active () const;
  QString output_channel_issue (int device_index, AudioDevice::Channel channel) const;
  void update_output_channel_status ();
  void restore_output_audio_channel (AudioDevice::Channel channel);

  void load_network_interfaces (CheckableItemComboBox *, QStringList current);
  Q_SLOT void validate_network_interfaces (QString const&);
  QStringList get_selected_network_interfaces (CheckableItemComboBox *);
  Q_SLOT void host_info_results (QHostInfo);
  void check_multicast (QHostAddress const&);
  bool update_udp_destination_error (QLineEdit *, QLabel *);

  void find_tab (QWidget *);

  void initialize_models (QList<QSerialPortInfo> const * ports = nullptr);
  InterfaceTheme selected_interface_theme () const;
  void refresh_theme_colors ();
  void set_cat_test_state (Theme::State);
  void set_cloudlog_test_state (Theme::State);
  bool split_mode () const
  {
    auto const& params = operating_rig_params ();
    return (WSJT_RIG_NONE_CAN_SPLIT || !operating_rig_is_dummy ())
      && params.split_mode != TransceiverFactory::split_mode_none;
  }
  // What the rig's current VFO should read back as. Readiness is judged on
  // this, not on configured_mode (): with a receive-mode override the Rx VFO
  // is meant to differ, and comparing against the Tx mode would never match.
  Transceiver::MODE expected_rig_mode () const
  {
    auto const rx = effective_receive_mode ();
    return rx == Transceiver::UNK ? configured_mode () : rx;
  }
  Transceiver::MODE effective_receive_mode () const
  {
    return split_receive_mode_available () ? receive_mode_override_ : Transceiver::UNK;
  }
  // Whether the rig can hold the CW mode on its Rx VFO while transmitting in
  // a data mode on the other. The Tx dial offset depends on the same answer,
  // so both must read it here rather than each deciding for itself.
  bool split_receive_mode_available () const
  {
    auto const& params = operating_rig_params ();
    if (configured_mode () == Transceiver::UNK) return false;   // "None": hands off
    if (params.split_mode != TransceiverFactory::split_mode_rig) return false;
    if (!split_mode ()) return false;
    auto const& rigs = transceiver_factory_.supported_transceivers ();
    auto const rig = rigs.find (params.rig_name);
    return rig != rigs.end () && rig->can_set_split_mode_;
  }
  TransceiverFactory::ParameterPack const& operating_rig_params () const
  {
    return rig_active_ ? opened_rig_params_ : rig_params_;
  }
  bool operating_rig_is_dummy () const
  {
    return operating_rig_params ().rig_name == TransceiverFactory::basic_transceiver_name_;
  }
  MODE configured_mode () const;
  void send_transceiver (MODE = Transceiver::UNK, MODE tx_mode = Transceiver::UNK,
                         RigFrequency::Request const& rx_request = {},
                         RigFrequency::Request const& tx_request = {});
  bool prepare_radio_mode ();
  void handle_mode_status (Transceiver::ModeStatus const&, unsigned);
  void notify_mode_control (RadioModePolicy::State);
  enum class TestPttState { Idle, Opening, Preparing, Active };
  void set_test_ptt_state (TestPttState, QString const& status = {});
  void prepare_test_ptt ();
  void finish_test_ptt_preparation ();
  void stop_test_ptt ();
  void handle_transceiver_key_down_refused ();
  void handle_transceiver_receive_status (QString const&);
  bool open_rig (bool force = false, TransceiverFactory::ParameterPack const * parameters = nullptr);
  void cancel_recovery (bool close = true);
  void recover (QString const&);
  void recovery_terminal (QString const&);
  void recovery_teardown_complete ();
  void recovery_tick ();
  bool recovery_session_proven () const;
  bool recovery_session_ready () const;
  void recovery_publish ();
  void update_recovery_timer ();
  void handle_recovery_failure (HamlibStreamSession::FailureKind, QString const& operation,
                               int result, quint64 stream_generation,
                               quint64 stream_lifetime, QString const& message);
  static qint64 recovery_now ();
  bool rig_reported_online () const { return rig_active_ && recovery_cat_online_; }
  bool rig_params_match (TransceiverFactory::ParameterPack const& draft,
                         TransceiverFactory::ParameterPack const& active) const;
  bool rig_restart_required (TransceiverFactory::ParameterPack const&, bool) const;
  bool tx_inhibit_blocks_rig_restart (TransceiverFactory::ParameterPack const&, bool) const;
  void warn_tx_inhibit_restart_blocked ();
  //bool set_mode ();
  void close_rig (bool failed = false);
  TransceiverFactory::ParameterPack gather_rig_data ();
  TransceiverFactory::ParameterPack current_rig_data () const;
  bool rig_available (QString const&) const;
  static void populate_rig_selector (QComboBox&, TransceiverFactory::Transceivers const&, QString const& saved_rig);
  void normalize_rig_selections (bool restore = false, QList<QSerialPortInfo> const * ports = nullptr);
  void set_rig_invariants ();
  void update_rigctld_browsing ();
  void fill_rigctld_entries ();
  void rigctld_list_closed ();
  struct AnnouncedEntry
  {
    QString text;
    QString toolTip;
    QString endpoint;
  };
  QString announced_service_type () const;
  QList<AnnouncedEntry> announced_entries () const;
  void use_service_list (QString const& type);
  bool radio_iq_rig_open () const;
  bool opened_rig_has_radio_iq () const;
  QString tx_hold_text () const;
  void update_network_credentials (bool commit_endpoint = false);
  enum class RadioValidationError { none, invalid_ptt_method, invalid_ptt_port, invalid_footswitch_port };
  static bool footswitch_port_clashes (QString const& footswitch_port, QString const& cat_serial_port,
                                       TransceiverFactory::PTTMethod, QString const& ptt_port);
  void update_footswitch_controls ();
  RadioValidationError validate_radio_settings ();
  bool validate ();
  QList<QSerialPortInfo> available_serial_ports () const;
  static void fill_port_combo_box (QComboBox *, QList<QSerialPortInfo> const& ports);
  void set_serial_cat_port (QList<QSerialPortInfo> const&);

  void delete_frequencies ();
  void load_frequencies ();
  void merge_frequencies ();
  void save_frequencies ();
  void reset_frequencies ();
  void insert_frequency ();
  void show_suggested_frequencies ();
  void refresh_suggestion_notice ();
  void dismiss_suggestions ();
  void persist_seen_suggestions ();
  void size_frequency_table_columns();

    FrequencyList_v2_101::FrequencyItems read_frequencies_file (QString const&);

  void delete_stations ();
  void insert_station ();
  void handle_cloudlog_connection_check_result (Cloudlog::ConnectionCheckResult const& result);
  void set_cloudlog_station_profiles (QList<Cloudlog::StationProfile> const& profiles);
  qint32 cloudlog_station_profile_id () const;

  Q_SLOT void on_font_push_button_clicked ();
  Q_SLOT void on_decoded_text_font_push_button_clicked ();
  Q_SLOT void on_PTT_port_combo_box_currentTextChanged (QString const&);
  Q_SLOT void on_CAT_port_combo_box_currentTextChanged (QString const&);
  Q_SLOT void on_CAT_serial_baud_combo_box_currentIndexChanged (int);
  Q_SLOT void on_CAT_poll_interval_spin_box_valueChanged (int);
  Q_SLOT void on_test_CAT_push_button_clicked ();
  Q_SLOT void on_test_PTT_push_button_clicked (bool checked);
  Q_SLOT void on_pbTestCloudlog_clicked ();
  Q_SLOT void on_cbCloudlog_toggled (bool checked);
  Q_SLOT void on_cbCloudlogRadio_toggled (bool checked);
  Q_SLOT void on_cbEQSL_toggled (bool checked);
  Q_SLOT void on_force_DTR_combo_box_currentIndexChanged (int);
  Q_SLOT void on_force_RTS_combo_box_currentIndexChanged (int);
  void apply_rig_power_restrictions ();
  Q_SLOT void on_refresh_push_button_clicked ();
  Q_SLOT void on_tci_audio_check_box_clicked(bool checked);
  Q_SLOT void on_hamlib_audio_rx_attenuation_spin_box_valueChanged (int attenuationDb);
  Q_SLOT void on_add_macro_push_button_clicked (bool = false);
  Q_SLOT void on_delete_macro_push_button_clicked (bool = false);
  Q_SLOT void on_move_macro_up_push_button_clicked (bool = false);
  Q_SLOT void on_move_macro_down_push_button_clicked (bool = false);
  Q_SLOT void on_grid_line_edit_editingFinished ();
  Q_SLOT void on_latitude_line_edit_editingFinished ();
  Q_SLOT void on_longitude_line_edit_editingFinished ();
  void update_home_coordinates_style ();
  Q_SLOT void on_add_macro_line_edit_editingFinished ();
  Q_SLOT void delete_macro ();
  void delete_selected_macros (QModelIndexList);
  void move_selected_macros (int);
  void after_CTY_downloaded();
  void set_CTY_DAT_version(QString const& version);
  void error_during_CTY_download (QString const& reason);
  void start_CALL3_download (QString const& filename);
  void finish_CALL3_download (bool saved);
  void read_CALL3_version();
  Q_SLOT void on_udp_server_line_edit_textChanged (QString const&);
  Q_SLOT void on_udp_server_line_edit_editingFinished ();
  Q_SLOT void on_save_path_select_push_button_clicked (bool);
  Q_SLOT void on_azel_path_select_push_button_clicked (bool);
  Q_SLOT void on_calibration_intercept_spin_box_valueChanged (double);
  Q_SLOT void handle_leavingSettings ();
  Q_SLOT void on_calibration_slope_ppm_spin_box_valueChanged (double);
  Q_SLOT void handle_transceiver_tciframeswritten (qint64);
  Q_SLOT void handle_transceiver_update (TransceiverState const&, unsigned sequence_number);
  Q_SLOT void handle_transceiver_failure (QString const& reason);
  Q_SLOT void on_DXCC_check_box_toggled (bool);
  void update_DXCC_control_availability ();
  Q_SLOT void on_PWR_and_SWR_check_box_toggled (bool);
  void update_PWR_and_SWR_control_availability ();
  QString adif_log_path (QString const& custom) const
  {
    return resolve_adif_log_path (custom, writeable_data_dir_);
  }
  void update_highlighting_rules ();
  Q_SLOT void on_rescan_log_push_button_clicked (bool);
  Q_SLOT void on_history_sources_push_button_clicked (bool);
  Q_SLOT void on_CTY_download_button_clicked (bool);
  Q_SLOT void on_CALL3_download_button_clicked (bool);
  Q_SLOT void on_CALL3_EME_download_button_clicked (bool);
  Q_SLOT void on_LotW_CSV_fetch_push_button_clicked (bool);
  Q_SLOT void on_hamlib_download_button_clicked (bool);
  Q_SLOT void on_revert_update_button_clicked (bool);
#ifdef WIN32
  void finish_hamlib_download (bool saved);
#endif
  void display_file_information();
  void check_visibility();

  Q_SLOT void on_cbx2ToneSpacing_toggled (bool);
  Q_SLOT void on_cbx4ToneSpacing_toggled (bool);
  Q_SLOT void on_prompt_to_log_check_box_toggled (bool);
  Q_SLOT void on_cbAutoLog_toggled (bool);
  void update_logging_control_availability ();
  Q_SLOT void on_Field_Day_Exchange_editingFinished ();
  Q_SLOT void on_RTTY_Exchange_editingFinished ();
  Q_SLOT void on_OTPUrl_textEdited (QString const&);
  Q_SLOT void on_OTPSeed_textEdited (QString const&);
  Q_SLOT void on_cbSortAlphabetically_clicked(bool);
  Q_SLOT void on_cbHideCARD_clicked(bool);
  Q_SLOT void on_Contest_Name_editingFinished ();
  Q_SLOT void on_pb_test_alerts_clicked (bool);
  void show_sound_sets (int index);
  Q_SLOT void on_manage_alert_sounds_clicked ();
  enum class TxOutputKind {Local, HamlibNetwork, Tci};
  struct TxOutputInfo
  {
    TxOutputKind kind {TxOutputKind::Local};
    AudioDeviceInfo device {};
    QString settings_name {};
  };
  TxOutputInfo current_tx_output () const;
  AlertOutputPin current_alert_pin () const;
  void test_alert_sound (QString const&, QWidget *, AlertOutputPin const&,
                         std::optional<TxOutputInfo> const& proposed_tx = {}) const;
  static bool alert_collides_with_tx (TxOutputInfo const&, AudioDeviceInfo const&);
  QString alert_output_label (AlertOutputPin const&, AudioDeviceInfo const&,
                              QList<AudioDeviceInfo> const&, bool matches_tx) const;
  void populate_alert_output_combo (QComboBox *, AlertOutputPin const& selected, TxOutputInfo const& tx) const;
  void load_alert_audio_devices ();
  void update_alert_audio_status ();
  AudioDeviceInfo checked_alert_output () const;

  // typenames used as arguments must match registered type names :(
  Q_SIGNAL void start_transceiver (unsigned seqeunce_number) const;
  Q_SIGNAL void set_transceiver (Transceiver::TransceiverState const&,
                                 unsigned sequence_number) const;
  Q_SIGNAL void stop_transceiver () const;
  Q_SIGNAL void enqueue_jtty_pcm (QByteArray const&, TxAudioQueueEpoch, qint64) const;
  Q_SIGNAL void clear_jtty_pcm (TxAudioQueueEpoch) const;
  Q_SIGNAL void receive_discontinuity (JttyReceiveReason) const;
  Q_SIGNAL void receive_stop_reason (JttyReceiveReason) const;
  Q_SIGNAL void receive_drain (quint64 requestId) const;

  PerformanceTrace::Phase construction_trace_;
  Configuration * const self_;  // back pointer to public interface

  SerialPortEnumerator const enumerate_ports_;
  ServiceBrowser * const rigctld_browser_;  // a child of this dialog; nullptr: no discovery
  RigctldServiceList rigctld_list_;
  TciServerList tci_list_;
  bool rigctld_browsing_failed_ {false};  // not tried again before the next show or choice of a rig
  QStringList rigctld_failures_warned_;  // the reasons of a failed browse that the log has as warnings
  bool rigctld_rig_changed_ {false};  // the choice of a rig being handled changed the rig
  bool rigctld_refill_due_ {false};  // the entries changed while the CAT port box's list was open
  bool rigctld_list_used_ {false};  // a key or a mouse button was pressed in that list since it opened
  QString rigctld_operator_text_;  // the CAT port box before Qt last made a daemon entry current
  QCompleter * rigctld_completer_ {nullptr};  // the CAT port box's own, set aside while browsing
  QThread * transceiver_thread_;
  TransceiverFactory transceiver_factory_;
  std::shared_ptr<HamlibStreamSession> hamlib_stream_session_;
  QString network_credentials_rig_;
  QString network_credentials_endpoint_;
  bool remember_network_password_ {false};
  QList<QMetaObject::Connection> rig_connections_;
  QPointer<Transceiver> rig_instance_;
  bool rig_teardown_pending_ {false};
  quint64 rig_instance_generation_ {0};
  quint64 teardown_generation_ {0};
  qint64 teardown_started_ {0};
  bool teardown_reported_ {false};
  quint64 rig_generation_ {0};
  DirectHamlibRecovery recovery_;
  QTimer recovery_timer_;
  TransceiverFactory::ParameterPack recovery_parameters_;
  TransceiverFactory::ParameterPack opened_rig_parameters_;
  TransceiverFactory::ParameterPack pending_rig_parameters_;
  bool pending_rig_open_ {false};
  bool recovery_cat_online_ {false};
  bool recovery_established_ {false};
  bool recovery_stopped_ {false};
  bool recovery_ready_ {false};
  RecoveryStatus recovery_status_ {RecoveryStatus::Inactive};
  QString recovery_status_text_;
  bool recovery_rx_requested_ {false};
  bool recovery_manual_replacement_ {false};
  bool recovery_qualification_suspended_ {false};
  QString recovery_reason_;
  QString recovery_terminal_reason_;

  QScopedPointer<Ui::configuration_dialog> ui_;
  QList<SettingsFocusPage> settings_focus_pages_;

  QNetworkAccessManager * network_manager_;
  QSettings * settings_;
  QString ui_language_preference_;
  bool update_check_enabled_ {true};
  QString update_check_channel_ {QStringLiteral ("stable")};
  InterfaceTheme interface_theme_ {InterfaceTheme::Light};
  Theme::State cat_test_state_ {Theme::State::Normal};
  Theme::State cloudlog_test_state_ {Theme::State::Normal};
  bool use_default_geometry_ {false};
  bool log_rescan_available_ {false};

  QDir doc_dir_;
  QDir data_dir_;
  QDir temp_dir_;
  QDir writeable_data_dir_;
  QDir default_save_directory_;
  QDir save_directory_;
  QDir default_azel_directory_;
  QDir azel_directory_;

  QFont font_;
  QFont next_font_;

  QFont decoded_text_font_;
  QFont next_decoded_text_font_;

  LotWUsers lotw_users_;
  Cloudlog cloudlog_;

  bool restart_sound_input_device_;
  bool restart_sound_output_device_;
  bool restart_tci_device_;

  Type2MsgGen type_2_msg_gen_;

  QStringListModel macros_;
  RearrangableMacrosModel next_macros_;
  QAction * macro_delete_action_;

  Bands bands_;
  IARURegions regions_;
  Modes modes_;
  FrequencyList_v2_101 frequencies_;
  FrequencyList_v2_101 next_frequencies_;
  StationList stations_;
  StationList next_stations_;
  FrequencyAdapter frequency_adapter_;
  RadioModePolicy radio_mode_policy_;
  TestPttState test_ptt_state_ = TestPttState::Idle;
  bool test_ptt_refusal_pending_ = false;
  unsigned test_ptt_cancel_sequence_ = 0;
  bool ptt_command_sent_ = false;  // the last command sent had PTT on
  Radio::Frequency tx_plan_vfo_a_ = 0;  // cached Rx frequency when the latest Tx request was accepted
  // Rx path: the mode of a nominal QSY has not yet gone out with an
  // established request.
  bool mode_awaits_frequency_ {false};
  // The mode policy was preparing when an Rx request was deferred; the mode is
  // sent on its own once that request is established, unless a retry carried it.
  bool mode_held_by_deferral_ {false};
  Frequency rig_rx_frequency_ = 0;
  quint64 rig_rx_frequency_serial_ = 0;
  std::optional<Frequency> observed_rig_tx_;
  quint64 observed_rig_tx_serial_ = 0;
  std::optional<bool> observed_rig_split_;
  RigFrequency::Request dispatched_rx_ {};
  RigFrequency::Request dispatched_tx_ {};
  bool deferred_frequency_retry_scheduled_ = false;
  std::function<RigFrequencyChangePolicy::Activity ()> frequency_activity_provider_;
  quint64 legacy_frequency_id_ = quint64 {1} << 63;
  std::array<RigFrequencyChangePolicy::ChangeKind, 2> frequency_kinds_ {{
    RigFrequencyChangePolicy::ChangeKind::TxPathCorrection,
    RigFrequencyChangePolicy::ChangeKind::TxPathCorrection}};

  QAction * frequency_delete_action_;
  QAction * frequency_insert_action_;
  QAction * load_frequencies_action_;
  QAction * save_frequencies_action_;
  QAction * merge_frequencies_action_;
  QAction * reset_frequencies_action_;
  QAction * suggested_frequencies_action_;
  FrequencyDialog * frequency_dialog_;
  QFrame * suggestions_notice_ {nullptr};
  QLabel * suggestions_notice_label_ {nullptr};
  QPushButton * suggestions_browse_button_ {nullptr};
  QPushButton * suggestions_dismiss_button_ {nullptr};
  FrequencySuggestions::NoticeState suggestion_notice_state_;

  QAction station_delete_action_;
  QAction station_insert_action_;
  StationDialog * station_dialog_;

  DecodeHighlightingModel decode_highlighing_model_;
  HighlightingRules::HighlightingRuleItems highlighting_rule_items_;
  HighlightingRules::RuleSet highlighting_rules_;
  DecodeRules::DecodeRuleProfile decode_rule_profile_;
  DecodeRules::BuiltinRuleSettings next_builtin_rules_;
  std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&, DecodeRules::EditorSample const&)> builtin_rule_preview_;
  QList<DecodeRules::PolicyRule> next_decode_rules_;
  std::function<QList<DecodeRules::EditorSample> ()> decode_rule_samples_;
  std::function<QStringList (std::optional<bool>)> country_abbreviated_names_provider_;
  std::function<bool (QString const&, std::optional<bool>)> known_dxcc_prefix_resolver_;
  bool direct_rule_editor_active_ {false};
  QPointer<QDialog> direct_rule_editor_dialog_;
  SimpleDecodeSettingsWidget * simple_decode_settings_ {nullptr};
  bool best_sp_new_dxcc_ {true};
  bool best_sp_new_call_on_band_ {true};
  HistorySettingsStore history_settings_;
  QString next_adif_log_file_;
  QStringList next_supplemental_history_files_;
  HistoryFolders next_supplemental_history_folders_;
  QString worked_before_status_;
  QString worked_before_errors_;
  bool highlight_73_;
  bool bSpecialOp_;
  bool alternate_erase_button_;
  bool show_country_names_;
  int LotW_days_since_upload_;
  int sound_set_ {};
  bool sound_set_unavailable_ {};

  TransceiverFactory::ParameterPack rig_params_;
  TransceiverFactory::ParameterPack presented_rig_params_;
  TransceiverFactory::ParameterPack opened_rig_params_;
  TransceiverFactory::Capabilities::PortType last_port_type_;
  bool rig_is_dummy_;
  RigFrequency::Ranges rig_tuning_ranges_;
  bool rig_ranges_known_ {false};      // set by the rig's own online update
  bool rig_ranges_fixed_ {false};      // tests only: ranges set by hand
  bool rig_range_override_ {false};    // FreqCal's "Ignore range" box
  bool is_tci_;
  bool iq_audio_;
  // The rig shown in Settings has radio IQ. While the dialog is open it need not be the accepted
  // one or the open one: opened_rig_has_radio_iq () and radio_iq_rig_open () tell about that.
  bool radio_iq_rig_;
  // A radio IQ rig fixes the Hamlib audio Rx and Tx boxes. These are the choices they held for the
  // other rigs, put back when such a rig is selected again.
  struct HamlibAudioChoice {bool rx {false}; bool tx {false};};
  HamlibAudioChoice hamlib_audio_choice_;       // accepted, used while the accepted rig is a radio IQ rig
  HamlibAudioChoice next_hamlib_audio_choice_;  // the dialog's
  bool hamlib_audio_fixed_ {false};             // the dialog's boxes are fixed by a radio IQ rig
  // The radio drops a closed client a moment after the connection closes. With SmartSDR also
  // connected, a new connection opened at once is refused as one client too many.
  QElapsedTimer radio_iq_closed_at_;
  int radio_iq_open_retries_ {0};
  static constexpr int radio_iq_reopen_pause_ms = 2500;
  // the radio can keep the place of a closed connection for more than 10 seconds
  static constexpr int radio_iq_open_retry_limit = 6;
  static constexpr int radio_iq_open_retry_ms = 2000;
  bool rig_active_;
  bool tx_inhibit_active_ {false};
  bool tx_inhibit_status_forwarded_ {false};
  quint64 tx_inhibit_generation_ {0};
  bool have_rig_;
  bool rig_changed_;
  TransceiverState cached_rig_state_;
  int rig_resolution_;          // see Transceiver::resolution signal
  CalibrationParams calibration_;
  bool frequency_calibration_disabled_; // not persistent
  unsigned transceiver_command_number_;
  bool initializing_models_;

  // configuration fields that we publish
  StationIdentityStore station_identity_;
  LoggingPreferences logging_preferences_;
  QString FD_exchange_;
  QString RTTY_exchange_;
  QString Contest_Name_;
  QString cloudLogApiUrl_;
  QString cloudLogApiKey_;
  QString cloudLogRadioName_;
  AlertSoundSets sounds_;
  AlertSoundSets next_sounds_;
  bool send_to_eqsl_;
  QString eqsl_username_;
  QString eqsl_passwd_;
  QString eqsl_nickname_;

  QString OTPUrl_;
  QString OTPSeed_;
  bool  OTPEnabled_;
  bool  ShowOTP_;
  qint32 OTPinterval_;

  qint32 id_interval_;
  qint32 align_steps_;
  qint32 align_steps2_;
  qint32 ntrials_;
  qint32 volume_;
  qint32 hamlib_audio_rx_attenuation_db_;
  qint32 aggressive_;
  qint32 RxBandwidth_;
  qint32 cloudLogStationID_;
  bool PWR_and_SWR_;
  bool check_SWR_;
  double degrade_;
  double txDelay_;
  bool tci_audio_;
  bool id_after_73_;
  bool tx_frequency_corrections_allowed_;
  bool progressBar_red_;
  bool spot_to_psk_reporter_;
  bool psk_reporter_tcpip_;
  bool monitor_off_at_startup_;
  bool monitor_last_used_;
  bool decodes_from_top_;
  bool insert_blank_;
  bool detailed_blank_;
  bool DXCC_;
  bool gridMap_;
  bool gridMapAll_;
  bool ppfx_;
  bool miles_;
  bool quick_call_;
  bool disable_TX_on_73_;
  bool force_call_1st_;
  bool alternate_bindings_;
  int watchdog_;
  int tune_watchdog_time_;
  bool tune_watchdog_;
  bool footswitch_enabled_ {false};
  QString footswitch_port_;
  int footswitch_pin_ {0};
  bool TX_messages_;
  bool enable_VHF_features_;
  bool decode_at_52s_;
  bool kHz_without_k_;
  bool button_coloring_disabled_;
  bool Wait_features_enabled_;
  bool showDistance_;
  bool showAzimuth_;
  bool align_;
  bool repeat_Tx_;
  int repeat_Tx_limit_;
  bool auto_astro_;
  bool single_decode_;
  bool twoPass_;
  bool bSuperFox_;
  bool Individual_Contest_Name_;
  bool NCCC_Sprint_;
  bool bCloudLog_;
  bool cloudLogRadioEnabled_;
  int  SelectedActivity_;
  bool x2ToneSpacing_;
  bool x4ToneSpacing_;
  QString udp_server_name_;
  bool udp_server_name_edited_;
  int dns_lookup_id_;
  port_type udp_server_port_;
  QStringList udp_interface_names_;
  QString loopback_interface_name_;
  int udp_TTL_;
  QString n1mm_server_name_;
  port_type n1mm_server_port_;
  bool broadcast_to_n1mm_;
  bool accept_udp_requests_;
  bool udpWindowToFront_;
  bool udpWindowRestore_;
  DataMode data_mode_;
  Transceiver::MODE receive_mode_override_ {Transceiver::UNK};
  bool bLowSidelobes_;
  bool sortAlphabetically_;
  bool hideCARD_;
  bool AzElExtraLines_;
  bool pwrBandTxMemory_;
  bool pwrBandTuneMemory_;
  bool clear_DXcall_;
  bool clear_DXgrid_;
  bool erase_BandActivity_;
  bool set_RXtoTX_;
  bool alert_Enabled_ {false};

  unsigned const input_sample_rate_;
  AudioDeviceInfo audio_input_device_;
  AudioDeviceInfo next_audio_input_device_;
  AudioDevice::Channel audio_input_channel_;
  AudioDevice::Channel next_audio_input_channel_;
  AudioDeviceInfo audio_output_device_;
  AudioDeviceInfo next_audio_output_device_;
  AudioDevice::Channel audio_output_channel_;
  AudioDevice::Channel next_audio_output_channel_;
  AlertOutputPin alert_output_pin_;
  mutable QString alert_audio_issue_;
  QString default_output_channel_tooltip_;
  TxOutputInfo committed_tx_output_;
  FileDownload cty_download_;
  FileDownload call3_download_;
  bool call3_download_active_ {false};
  QString call3_download_error_;
#ifdef WIN32
  HamlibUpdateState * hamlib_;
  std::unique_ptr<HamlibLibraryFiles> hamlib_update_files_;
  FileDownload hamlib_download_;
  QString hamlib_download_error_;
#endif
  
  bool default_audio_input_device_selected_;
  bool default_audio_output_device_selected_;
  
  friend class Configuration;
};

#include "Configuration.moc"


// delegate to implementation class
Configuration::Configuration (QNetworkAccessManager * network_manager, QDir const& temp_directory,
                              QSettings * settings, QWidget * parent,
                              SerialPortEnumerator enumerate_ports, HamlibUpdateState * hamlib, unsigned input_sample_rate,
                              ServiceBrowser::Factory create_service_browser)
  : m_ {this, network_manager, temp_directory, settings, parent, enumerate_ports, hamlib, input_sample_rate,
        create_service_browser}
{
}

Configuration::~Configuration ()
{
}
QDir Configuration::doc_dir () const {return m_->doc_dir_;}
QDir Configuration::data_dir () const {return m_->data_dir_;}
QDir Configuration::writeable_data_dir () const {return m_->writeable_data_dir_;}
QDir Configuration::temp_dir () const {return m_->temp_dir_;}
DataDirectories Configuration::data_directories () const {return {m_->writeable_data_dir_, m_->data_dir_};}
StationIdentityStore const& Configuration::station_identity () const {return m_->station_identity_;}
LoggingPreferences const& Configuration::logging_preferences () const {return m_->logging_preferences_;}

void Configuration::set_ui_language_preference (QString const& language)
{
  auto const index = m_->ui_->language_combo_box->findData (language);
  m_->ui_language_preference_ = index < 0 ? QString {} : language;
  m_->ui_->language_combo_box->setCurrentIndex (index < 0 ? 0 : index);
}

void Configuration::set_update_check_preferences (bool enabled, QString const& channel_key)
{
  m_->update_check_enabled_ = enabled;
  m_->ui_->auto_update_check_box->setChecked (enabled);
  auto const index = m_->ui_->update_channel_combo_box->findData (channel_key);
  m_->update_check_channel_ = index < 0 ? QStringLiteral ("stable") : channel_key;
  m_->ui_->update_channel_combo_box->setCurrentIndex (index < 0 ? 0 : index);
}

Configuration::InterfaceTheme Configuration::read_interface_theme (QSettings& settings)
{
  auto const parse_theme = [] (int value) {
    switch (value)
      {
      case static_cast<int> (InterfaceTheme::Dark): return InterfaceTheme::Dark;
      case static_cast<int> (InterfaceTheme::FollowSystem): return InterfaceTheme::FollowSystem;
      case static_cast<int> (InterfaceTheme::ColorblindSafe): return InterfaceTheme::ColorblindSafe;
      case static_cast<int> (InterfaceTheme::NightRed): return InterfaceTheme::NightRed;
      default: return InterfaceTheme::Light;
      }
  };
  if (settings.contains (interface_theme_key))
    {
      return parse_theme (settings.value (interface_theme_key).toInt ());
    }
  if (!settings.contains (legacy_dark_style_key)) return InterfaceTheme::Light;
  auto const stored = settings.value (legacy_dark_style_key).toString ();
  auto const theme = stored == "true" ? InterfaceTheme::Dark
    : (stored == "false" ? InterfaceTheme::Light : parse_theme (stored.toInt ()));
  settings.setValue (interface_theme_key, static_cast<int> (theme));
  if (stored != "true" && stored != "false")
    {
      settings.setValue (legacy_dark_style_key, theme == InterfaceTheme::Dark);
    }
  return theme;
}

std::optional<Theme::Id> Configuration::interface_theme_request (InterfaceTheme theme)
{
  switch (theme)
    {
    case InterfaceTheme::Light: return Theme::Id::Light;
    case InterfaceTheme::Dark: return Theme::Id::Dark;
    case InterfaceTheme::FollowSystem: return std::nullopt;
    case InterfaceTheme::ColorblindSafe: return Theme::Id::ColorblindSafe;
    case InterfaceTheme::NightRed: return Theme::Id::NightRed;
    }
  Q_UNREACHABLE ();
}

Configuration::InterfaceTheme Configuration::interface_theme () const
{
  return m_->selected_interface_theme ();
}

void Configuration::refresh_theme_colors ()
{
  m_->refresh_theme_colors ();
}

void Configuration::set_interface_theme_custom_stylesheet_notice ()
{
  auto * selector = m_->ui_->interface_theme_combo_box;
  auto const notice = tr ("The command-line stylesheet takes precedence for any widget colors it specifies.");
  selector->setToolTip (notice);
  selector->setAccessibleDescription (selector->accessibleDescription () + ' ' + notice);
}

void Configuration::select_tab (int index) {m_->ui_->configuration_tabs->setCurrentIndex (index);}
int Configuration::exec () {return m_->exec ();}
bool Configuration::is_active () const {return m_->isVisible ();}

AudioDeviceInfo const& Configuration::audio_input_device () const {return m_->audio_input_device_;}
AudioDevice::Channel Configuration::audio_input_channel () const {return m_->audio_input_channel_;}
AudioDeviceInfo const& Configuration::audio_output_device () const {return m_->audio_output_device_;}
AudioDevice::Channel Configuration::audio_output_channel () const
{
  return m_->rig_params_.hamlib_audio_tx ? AudioDevice::Mono : m_->audio_output_channel_;
}
void Configuration::test_alert_sound (QString const& file, QWidget * parent) const
{
  m_->test_alert_sound (file, parent, m_->alert_output_pin_);
}
QString Configuration::alert_audio_output_name () const {return m_->alert_output_pin_.name;}
AudioDeviceInfo Configuration::alert_audio_output () const {return m_->checked_alert_output ();}
QString Configuration::alert_audio_issue () const {return m_->alert_audio_issue_;}
void Configuration::select_alert_output () {m_->find_tab (m_->ui_->alert_sound_output_combo_box);}
qint32 Configuration::hamlib_audio_rx_attenuation_db () const {return m_->hamlib_audio_rx_attenuation_db_;}
bool Configuration::hamlib_audio_rx () const {return m_->rig_params_.hamlib_audio_rx;}
bool Configuration::hamlib_audio_tx () const {return m_->rig_params_.hamlib_audio_tx;}
QString Configuration::hamlib_version_string ()
{
  return QString::fromLatin1 (hamlib_version2);
}

bool Configuration::hamlib_updates_supported () const
{
#if defined(Q_OS_WIN) && !HAVE_HAMLIB_STREAM_API
  HMODULE library {};
  return GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                            | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR> (hamlib_version), &library)
    && library == GetModuleHandleW (L"libhamlib-4.dll");
#else
  return false;
#endif
}

std::shared_ptr<HamlibStreamSession> Configuration::hamlib_stream_session () const {return m_->hamlib_stream_session_;}
void Configuration::set_hamlib_audio_rx_active (bool active)
{
  m_->ui_->hamlib_audio_rx_attenuation_spin_box->setEnabled (active || (m_->radio_iq_rig_ && m_->iq_audio_));
}
bool Configuration::restart_audio_input () const {return m_->restart_sound_input_device_;}
bool Configuration::restart_audio_output () const {return m_->restart_sound_output_device_;}
bool Configuration::restart_tci () const {return m_->restart_tci_device_;}
auto Configuration::type_2_msg_gen () const -> Type2MsgGen {return m_->type_2_msg_gen_;}
QString Configuration::my_callsign () const {return m_->station_identity_.my_callsign ();}
QFont Configuration::text_font () const {return m_->font_;}
QFont Configuration::decoded_text_font () const {return m_->decoded_text_font_;}
qint32 Configuration::id_interval () const {return m_->id_interval_;}
qint32 Configuration::align_steps () const {return m_->align_steps_;}
qint32 Configuration::align_steps2 () const {return m_->align_steps2_;}
qint32 Configuration::ntrials() const {return m_->ntrials_;}
qint32 Configuration::volume() const {return m_->volume_;}
qint32 Configuration::aggressive() const {return m_->aggressive_;}
double Configuration::degrade() const {return m_->degrade_;}
double Configuration::txDelay() const {return m_->txDelay_;}
qint32 Configuration::RxBandwidth() const {return m_->RxBandwidth_;}
bool Configuration::tci_audio () const {return m_->tci_audio_;}
bool Configuration::iq_audio () const
{
  return m_->iq_audio_ && m_->radio_iq_rig_;
}
bool Configuration::id_after_73 () const {return m_->id_after_73_;}
bool Configuration::tx_frequency_corrections_allowed () const {return m_->tx_frequency_corrections_allowed_;}
bool Configuration::progressBar_red () const {return m_->progressBar_red_;}
bool Configuration::spot_to_psk_reporter () const
{
  // rig must be open and working to spot externally
  return is_transceiver_online () && m_->spot_to_psk_reporter_;
}
bool Configuration::psk_reporter_tcpip () const {return m_->psk_reporter_tcpip_;}
bool Configuration::send_to_eqsl () const {return m_->send_to_eqsl_;}
QString Configuration::eqsl_username () const {return m_->eqsl_username_;}
QString Configuration::eqsl_passwd () const {return m_->eqsl_passwd_;}
QString Configuration::eqsl_nickname () const {return m_->eqsl_nickname_;}
bool Configuration::monitor_off_at_startup () const {return m_->monitor_off_at_startup_;}
bool Configuration::monitor_last_used () const {return m_->rig_is_dummy_ || m_->monitor_last_used_;}
bool Configuration::log_as_RTTY () const {return m_->logging_preferences_.log_as_rtty;}
bool Configuration::report_in_comments () const {return m_->logging_preferences_.report_in_comments;}
bool Configuration::specOp_in_comments () const {return m_->logging_preferences_.spec_op_in_comments;}
bool Configuration::cloudlog_enabled () const {return m_->bCloudLog_;}
QString Configuration::cloudlog_api_url () const {return m_->cloudLogApiUrl_;}
QString Configuration::cloudlog_api_key () const {return m_->cloudLogApiKey_;}
qint32 Configuration::cloudlog_api_station_id () const {return m_->cloudLogStationID_;}
bool Configuration::cloudlog_radio_enabled () const {return m_->cloudLogRadioEnabled_;}
QString Configuration::cloudlog_radio_name () const {return m_->cloudLogRadioName_;}
bool Configuration::prompt_to_log () const {return m_->logging_preferences_.prompt_to_log;}
bool Configuration::autoLog() const {return m_->logging_preferences_.auto_log;}
bool Configuration::contestingOnly() const {return m_->logging_preferences_.contesting_only;}
bool Configuration::ZZ00() const {return m_->logging_preferences_.zz00;}
bool Configuration::log4digitGrids() const {return m_->logging_preferences_.log_4_digit_grids;}
bool Configuration::decodes_from_top () const {return m_->decodes_from_top_;}
bool Configuration::insert_blank () const {return m_->insert_blank_;}
bool Configuration::detailed_blank () const {return m_->detailed_blank_;}
bool Configuration::DXCC () const {return m_->DXCC_;}
bool Configuration::GridMap() const { return m_->gridMap_;}
bool Configuration::GridMapAll() const { return m_->gridMapAll_;}
bool Configuration::ppfx() const {return m_->ppfx_;}
bool Configuration::miles () const {return m_->miles_;}
bool Configuration::quick_call () const {return m_->quick_call_;}
bool Configuration::disable_TX_on_73 () const {return m_->disable_TX_on_73_;}
bool Configuration::force_call_1st() const {return m_->force_call_1st_;}
bool Configuration::alternate_bindings() const {return m_->alternate_bindings_;}
int Configuration::watchdog () const {return m_->watchdog_;}
int Configuration::tune_watchdog_time () const {return m_->tune_watchdog_time_;}
bool Configuration::tune_watchdog () const {return m_->tune_watchdog_;}
bool Configuration::footswitch_enabled () const {return m_->footswitch_enabled_;}
QString Configuration::footswitch_port () const {return m_->footswitch_port_;}
int Configuration::footswitch_pin () const {return m_->footswitch_pin_;}
bool Configuration::footswitch_port_clash () const
{
  auto const& params = m_->operating_rig_params ();
  auto const serial_CAT = TransceiverFactory::Capabilities::serial
    == m_->transceiver_factory_.CAT_port_type (params.rig_name);
  return impl::footswitch_port_clashes (m_->footswitch_port_,
                                        serial_CAT ? params.serial_port : QString {},
                                        params.ptt_type, params.ptt_port);
}
bool Configuration::TX_messages () const {return m_->TX_messages_;}
bool Configuration::enable_VHF_features () const {return m_->enable_VHF_features_;}
bool Configuration::decode_at_52s () const {return m_->decode_at_52s_;}
bool Configuration::kHz_without_k () const {return m_->kHz_without_k_;}
bool Configuration::button_coloring_disabled () const {return m_->button_coloring_disabled_;}
bool Configuration::Wait_features_enabled () const {return m_->Wait_features_enabled_;}
bool Configuration::showDistance() const {return m_->showDistance_;}
bool Configuration::showAzimuth() const {return m_->showAzimuth_;}
bool Configuration::align() const {return m_->align_;}
bool Configuration::repeat_Tx () const {return m_->repeat_Tx_;}
int Configuration::repeat_Tx_limit () const {return m_->repeat_Tx_limit_;}
bool Configuration::auto_astro () const {return m_->auto_astro_;}
bool Configuration::single_decode () const {return m_->single_decode_;}
bool Configuration::twoPass() const {return m_->twoPass_;}
bool Configuration::superFox() const {return m_->bSuperFox_;}
bool Configuration::Individual_Contest_Name() const {return m_->Individual_Contest_Name_;}
bool Configuration::NCCC_Sprint() const {return m_->NCCC_Sprint_;}
bool Configuration::Blacklisted() const {return builtin_decode_rules ().enabled (QStringLiteral ("Blacklisted"));}
bool Configuration::Whitelisted() const {return builtin_decode_rules ().enabled (QStringLiteral ("Whitelisted"));}
bool Configuration::AlwaysPass() const {return builtin_decode_rules ().enabled (QStringLiteral ("AlwaysPass"));}
bool Configuration::filters_for_Wait_and_Pounce_only() const {return builtin_decode_rules ().enabled (QStringLiteral ("FiltersForWaitAndPounceOnly"));}
bool Configuration::filters_for_word2() const {return builtin_decode_rules ().enabled (QStringLiteral ("FiltersForWord2"));}
bool Configuration::twoDays() const {return builtin_decode_rules ().enabled (QStringLiteral ("TwoDays"));}
bool Configuration::PWR_and_SWR () const {return m_->PWR_and_SWR_;}
bool Configuration::check_SWR () const {return m_->check_SWR_;}
bool Configuration::x2ToneSpacing() const {return m_->x2ToneSpacing_;}
bool Configuration::x4ToneSpacing() const {return m_->x4ToneSpacing_;}
bool Configuration::split_mode () const {return m_->split_mode ();}
bool Configuration::split_receive_mode_available () const
{return m_->split_receive_mode_available ();}
Transceiver::MODE Configuration::receive_mode_override () const
{return m_->receive_mode_override_;}
bool Configuration::receive_mode_override (Transceiver::MODE m, bool send)
{
  if (m_->receive_mode_override_ == m) return false;
  m_->receive_mode_override_ = m;
  if (send) send_receive_mode ();
  return true;
}

void Configuration::send_receive_mode ()
{
  auto const m = m_->receive_mode_override_;
  // Not via prepare_radio_mode (): it returns early while the policy is
  // Preparing, and again once the mode it tracks already matches -- neither
  // of which knows the Rx VFO's mode has to change.
  // Without split receive no command carries the override, so there is
  // nothing to change on the rig.
  if (!m_->split_receive_mode_available ())
    {
      if (m != Transceiver::UNK)
        LOG_WARN (QString {"receive mode %1 not sent: rig cannot hold separate VFO modes"}
                  .arg (enum_to_qstring (m)));
      return;
    }
  if (!m_->have_rig () || !m_->cached_rig_state_.frequency ()
      || !m_->frequency_change_allowed (RigFrequencyChangePolicy::ChangeKind::NominalQsy))
    {
      LOG_WARN (QString {"receive mode %1 not sent: rig not ready"}.arg (enum_to_qstring (m)));
      return;
    }
  m_->cached_rig_state_.online (true);
  LOG_DEBUG (QString {"receive mode %1 sent"}.arg (enum_to_qstring (m)));
  m_->send_transceiver (m_->configured_mode ());
}
QString Configuration::opCall() const {return m_->station_identity_.op_call ();}
void Configuration::opCall (QString const& call) {m_->station_identity_.set_op_call (call);}
QString Configuration::udp_server_name () const {return m_->udp_server_name_;}
auto Configuration::udp_server_port () const -> port_type {return m_->udp_server_port_;}
QStringList Configuration::udp_interface_names () const {return m_->udp_interface_names_;}
int Configuration::udp_TTL () const {return m_->udp_TTL_;}
bool Configuration::accept_udp_requests () const {return m_->accept_udp_requests_;}
QString Configuration::n1mm_server_name () const {return m_->n1mm_server_name_;}
auto Configuration::n1mm_server_port () const -> port_type {return m_->n1mm_server_port_;}
bool Configuration::broadcast_to_n1mm () const {return m_->broadcast_to_n1mm_;}
bool Configuration::broadcast_to_cloudlog () const {return m_->bCloudLog_;}
bool Configuration::lowSidelobes() const {return m_->bLowSidelobes_;}
bool Configuration::udpWindowToFront () const {return m_->udpWindowToFront_;}
bool Configuration::udpWindowRestore () const {return m_->udpWindowRestore_;}
Bands * Configuration::bands () {return &m_->bands_;}
Bands const * Configuration::bands () const {return &m_->bands_;}
StationList * Configuration::stations () {return &m_->stations_;}
StationList const * Configuration::stations () const {return &m_->stations_;}
IARURegions::Region Configuration::region () const {return m_->station_identity_.region ();}
FrequencyList_v2_101 * Configuration::frequencies () {return &m_->frequencies_;}
FrequencyList_v2_101 const * Configuration::frequencies () const {return &m_->frequencies_;}
QStringListModel * Configuration::macros () {return &m_->macros_;}
QStringListModel const * Configuration::macros () const {return &m_->macros_;}
QDir Configuration::save_directory () const {return m_->save_directory_;}
QDir Configuration::azel_directory () const {return m_->azel_directory_;}
QString Configuration::rig_name () const {return m_->rig_params_.rig_name;}
bool Configuration::AzElExtraLines () const {return m_->AzElExtraLines_;}
bool Configuration::pwrBandTxMemory () const {return m_->pwrBandTxMemory_;}
bool Configuration::pwrBandTuneMemory () const {return m_->pwrBandTuneMemory_;}
LotWUsers const& Configuration::lotw_users () const {return m_->lotw_users_;}
DecodeHighlightingModel const& Configuration::decode_highlighting () const {return m_->decode_highlighing_model_;}
HighlightingRules::RuleSet const& Configuration::highlighting_rules () const {return m_->highlighting_rules_;}
HighlightingRules::HighlightingRuleItems const& Configuration::highlighting_rule_items () const {return m_->highlighting_rule_items_;}
DecodeRules::PolicySet const * Configuration::decode_rule_policy () const {return m_->decode_rule_profile_.custom.policy.get ();}
bool Configuration::decode_rule_filters_enabled () const {return m_->decode_rule_profile_.custom.filters_enabled;}
DecodeRules::BuiltinRuleSettings const& Configuration::builtin_decode_rules () const {return m_->decode_rule_profile_.builtins;}
int Configuration::imported_paused_ignore_entries () const {return m_->decode_rule_profile_.imported_paused_ignore_entries;}
bool Configuration::unified_decode_rules_available () const {return m_->decode_rule_profile_.status == DecodeRules::RuleSettingsStatus::Valid;}
bool Configuration::decode_rule_editor_active () const {return m_->direct_rule_editor_active_ || m_->isVisible ();}
void Configuration::raise_active_decode_rule_editor ()
{
  if (m_->direct_rule_editor_dialog_)
    {
      m_->direct_rule_editor_dialog_->raise ();
      m_->direct_rule_editor_dialog_->activateWindow ();
    }
  else if (m_->isVisible ())
    {
      m_->raise ();
      m_->activateWindow ();
    }
}
void Configuration::select_decode_rules_page ()
{
  m_->ui_->configuration_tabs->setCurrentWidget (m_->ui_->decode_rules_tab);
}
bool Configuration::edit_decode_rules (QWidget * parent)
{
  if (decode_rule_editor_active ())
    {
      raise_active_decode_rule_editor ();
      return false;
    }
  if (!unified_decode_rules_available ()) return false;
  QScopedValueRollback<bool> editing {m_->direct_rule_editor_active_, true};
  auto const& profile = m_->decode_rule_profile_;
  auto draft_rules = profile.custom.rules;
  auto draft_builtins = profile.builtins;
  bool draft_alert_enabled = m_->alert_Enabled_;
  auto draft_sounds = m_->sounds_;
  bool draft_sounds_modified = false;
  int draft_sound_set = m_->sound_set_;
  bool draft_sound_set_unavailable = m_->sound_set_unavailable_;
  auto draft_alert_pin = m_->alert_output_pin_;

  QDialog dialog {parent};
  QScopedValueRollback<QPointer<QDialog>> active_dialog {m_->direct_rule_editor_dialog_, &dialog};
  dialog.setWindowTitle (tr ("Filters, Colors & Alerts"));
  dialog.setObjectName (QStringLiteral ("simple_decode_settings_dialog"));
  dialog.setWindowModality (Qt::WindowModal);
  dialog.resize (820, 740);
  auto * layout = new QVBoxLayout {&dialog};
  layout->setSpacing (6);

  // Shared Audio Alerts header bar (same controls and safety checks as Settings).
  auto * audio_row1 = new QHBoxLayout;
  auto * alerts_btn = new QPushButton {tr ("Enable Audio Alerts"), &dialog};
  alerts_btn->setObjectName (QStringLiteral ("pbAlerts"));
  alerts_btn->setCheckable (true);
  alerts_btn->setAutoDefault (false);
  alerts_btn->setChecked (draft_alert_enabled);
  auto * sound_label = new QLabel {tr ("Sound &set"), &dialog};
  auto * sound_combo = new QComboBox {&dialog};
  sound_combo->setObjectName (QStringLiteral ("voices_combo_box"));
  sound_label->setBuddy (sound_combo);
  auto * edit_sounds_btn = new QPushButton {tr ("Edit sounds…"), &dialog};
  edit_sounds_btn->setObjectName (QStringLiteral ("manage_alert_sounds"));
  edit_sounds_btn->setAutoDefault (false);
  audio_row1->addWidget (alerts_btn);
  audio_row1->addWidget (sound_label);
  audio_row1->addWidget (sound_combo, 1);
  audio_row1->addWidget (edit_sounds_btn);
  audio_row1->addStretch (1);
  layout->addLayout (audio_row1);

  auto * audio_row2 = new QHBoxLayout;
  auto * out_label = new QLabel {tr ("Alert &output:"), &dialog};
  auto * out_combo = new LazyFillComboBox {&dialog};
  out_combo->setObjectName (QStringLiteral ("alert_sound_output_combo_box"));
  out_label->setBuddy (out_combo);
  auto * test_btn = new QPushButton {tr ("Test"), &dialog};
  test_btn->setObjectName (QStringLiteral ("pb_test_alerts"));
  test_btn->setAutoDefault (false);
  audio_row2->addWidget (out_label);
  audio_row2->addWidget (out_combo, 1);
  audio_row2->addWidget (test_btn);
  layout->addLayout (audio_row2);

  auto * audio_notice = new QLabel {&dialog};
  audio_notice->setObjectName (QStringLiteral ("decode_rule_audio_notice"));
  audio_notice->setWordWrap (true);
  audio_notice->setMargin (4);
  Theme::setState (audio_notice, Theme::State::Warning);
  audio_notice->hide ();
  layout->addWidget (audio_notice);

  auto populate_sound_sets = [&] (int index) {
    QSignalBlocker const block {sound_combo};
    sound_combo->clear ();
    for (int i = 0; i < draft_sounds.sets.size (); ++i)
      sound_combo->addItem (draft_sounds.sets.at (i).name, draft_sounds.file (i, "Testing123.wav"));
    if (draft_sound_set_unavailable && index >= 0 && index < sound_combo->count ())
      {
        sound_combo->addItem (tr ("Unavailable (using %1)").arg (sound_combo->itemText (index)),
                              sound_combo->itemData (index));
        index = sound_combo->count () - 1;
      }
    if (index >= 0 && index < sound_combo->count ()) sound_combo->setCurrentIndex (index);
  };
  populate_sound_sets (draft_sound_set);

  auto populate_alert_outputs = [&] {
    m_->populate_alert_output_combo (out_combo, draft_alert_pin, m_->committed_tx_output_);
  };
  populate_alert_outputs ();

  auto refresh_audio_notice = [&] {
    auto const pin = out_combo->currentData ().value<AlertOutputPin> ();
    auto const devices = available_audio_devices (AudioDirection::Output);
    auto const dev = pin.is_default () ? default_audio_output_device () : resolve_alert_pin (pin, devices);
    bool const collides = Configuration::impl::alert_collides_with_tx (m_->committed_tx_output_, dev);
    bool const missing = dev.isNull ();
    bool const enabled = alerts_btn->isChecked ();
    audio_notice->setVisible (enabled && (collides || missing));
    test_btn->setEnabled (!missing);
    if (enabled && collides)
      audio_notice->setText (tr ("Audio alerts paused. The selected output matches Radio TX. Choose another alert output."));
    else if (enabled && missing)
      audio_notice->setText (tr ("Audio alerts paused. Choose an available output."));
  };
  refresh_audio_notice ();

  connect (out_combo, &LazyFillComboBox::about_to_show_popup, &dialog, [&] {
    QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
    populate_alert_outputs ();
    refresh_audio_notice ();
    QGuiApplication::restoreOverrideCursor ();
  });
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  connect (new QMediaDevices {&dialog}, &QMediaDevices::audioOutputsChanged, &dialog, [&] {
    populate_alert_outputs ();
    refresh_audio_notice ();
  });
#endif

  auto * simple = new SimpleDecodeSettingsWidget {
    draft_builtins, m_->enabled_custom_rule_count (draft_rules), draft_alert_enabled,
    m_->decoded_text_font_, [this] { return m_->country_abbreviated_names (); },
    profile.imported_paused_ignore_entries > 0, false, &dialog,
    [this] (QString const& token) { return m_->is_known_dxcc_prefix (token); }};
  layout->addWidget (simple, 1);

  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Apply | QDialogButtonBox::Cancel, &dialog};
  if (auto * apply = buttons->button (QDialogButtonBox::Apply))
    {
      apply->setDefault (true);
      connect (apply, &QPushButton::clicked, &dialog, &QDialog::accept);
    }
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget (buttons);

  connect (alerts_btn, &QPushButton::toggled, &dialog, [&] (bool checked) {
    simple->set_audio_enabled (checked);
    refresh_audio_notice ();
  });
  connect (out_combo, QOverload<int>::of (&QComboBox::currentIndexChanged), &dialog, [&] (int) {
    draft_alert_pin = out_combo->currentData ().value<AlertOutputPin> ();
    refresh_audio_notice ();
  });
  connect (edit_sounds_btn, &QPushButton::clicked, &dialog, [&] {
    if (!draft_sounds.error.isEmpty ())
      {
        MessageBox::warning_message (&dialog, tr ("Cannot manage alert sounds"), draft_sounds.error);
        return;
      }
    AlertSoundsDialog sound_dlg {draft_sounds, sound_combo->currentIndex (), &dialog, true};
    connect (&sound_dlg, &AlertSoundsDialog::preview, &dialog, [&] (QString const& file) {
      for (auto * sound : sound_dlg.findChildren<QSoundEffect *> (QString {}, Qt::FindDirectChildrenOnly))
        sound->stop ();
      m_->test_alert_sound (file, &sound_dlg, out_combo->currentData ().value<AlertOutputPin> (),
                            m_->committed_tx_output_);
    });
    if (sound_dlg.exec () == QDialog::Accepted)
      {
        draft_sounds = sound_dlg.library ();
        draft_sounds_modified = true;
        draft_sound_set_unavailable = false;
        populate_sound_sets (sound_dlg.selection ());
      }
  });
  connect (test_btn, &QPushButton::clicked, &dialog, [&] {
    for (auto * sound : dialog.findChildren<QSoundEffect *> (QString {}, Qt::FindDirectChildrenOnly))
      sound->stop ();
    m_->test_alert_sound (sound_combo->currentData ().toString (), &dialog,
                          out_combo->currentData ().value<AlertOutputPin> (),
                          m_->committed_tx_output_);
  });
  connect (simple, &SimpleDecodeSettingsWidget::openAdvancedRulesRequested, &dialog, [&] {
    auto staged_builtins = simple->builtins ();
    if (m_->open_staged_advanced_rules (&dialog, draft_rules, staged_builtins, alerts_btn->isChecked (),
                                        m_->decoded_text_font_, QStringLiteral ("Configuration/window/filterPreview")))
      {
        simple->reset (staged_builtins, m_->enabled_custom_rule_count (draft_rules), alerts_btn->isChecked (),
                       m_->decoded_text_font_, profile.imported_paused_ignore_entries > 0);
      }
  });

  while (dialog.exec () == QDialog::Accepted)
    {
      auto const new_builtins = simple->builtins ();
      bool const rules_changed = (profile.custom.rules != draft_rules || profile.builtins != new_builtins);
      auto const new_alert_enabled = alerts_btn->isChecked ();
      auto const new_pin = out_combo->currentData ().value<AlertOutputPin> ();
      int const selected_sound = sound_combo->currentIndex ();
      bool const sound_selected = selected_sound >= 0 && selected_sound < draft_sounds.sets.size ();
      bool const sound_changed = sound_selected && (selected_sound != m_->sound_set_ || m_->sound_set_unavailable_
        || draft_sounds.sets.at (selected_sound).id != m_->sounds_.sets.at (m_->sound_set_).id);
      bool const pin_changed = new_pin.name != m_->alert_output_pin_.name || new_pin.id != m_->alert_output_pin_.id;
      bool const audio_changed = (new_alert_enabled != m_->alert_Enabled_) || pin_changed || sound_changed;
      if (!rules_changed && !audio_changed && !draft_sounds_modified) return false;

      auto const& source = *m_->settings_;
      QSettings writer {source.fileName (), source.format ()};
      DecodeRules::copy_settings_codec (source, writer);
      writer.beginGroup (source.group ());
      writer.sync ();
      auto const profile_error = tr ("The settings could not be written to this profile.");
      if (source.status () == QSettings::FormatError || writer.status () != QSettings::NoError)
        {
          MessageBox::warning_message (&dialog, tr ("Could not apply settings"), profile_error);
          continue;
        }

      auto compiled = rules_changed ? DecodeRules::compile_rule_settings (draft_rules) : DecodeRules::RuleSettings {};
      QVariantMap updates;
      if (rules_changed)
        {
          updates = DecodeRules::decode_rule_profile_update (writer, draft_rules, new_builtins);
          if (updates.isEmpty ())
            {
              MessageBox::warning_message (&dialog, tr ("Could not save decode rules"), compiled.errors.value (0, profile_error));
              continue;
            }
        }
      int const new_sound = sound_selected ? selected_sound : m_->sound_set_;
      bool const sound_unavailable = !sound_selected && m_->sound_set_unavailable_;
      if (audio_changed)
        {
          auto const audio = alert_preferences (new_alert_enabled, new_pin, draft_sounds, new_sound, sound_unavailable);
          for (auto it = audio.cbegin (); it != audio.cend (); ++it)
            updates.insert (QStringLiteral ("Configuration/") + it.key (), it.value ());
        }

      QVariantMap previous;
      for (auto it = updates.cbegin (); it != updates.cend (); ++it)
        previous.insert (it.key (), writer.value (it.key ()));
      set_settings_values (writer, updates);
      writer.sync ();
      if (writer.status () != QSettings::NoError)
        {
          set_settings_values (writer, previous);
          MessageBox::warning_message (&dialog, tr ("Could not apply settings"), profile_error);
          continue;
        }

      if (draft_sounds_modified)
        {
          auto error = draft_sounds.save (m_->sounds_);
          if (!error.isEmpty ())
            {
              // The sound library and the profile have separate atomic writers.
              set_settings_values (writer, previous);
              writer.sync ();
              if (writer.status () != QSettings::NoError)
                error += QStringLiteral ("\n\n") + tr ("The previous profile settings could not be restored on disk.");
              MessageBox::warning_message (&dialog, tr ("Could not save alert sounds"), error);
              continue;
            }
          m_->sounds_ = draft_sounds;
          m_->next_sounds_ = draft_sounds;
        }
      if (audio_changed)
        {
          m_->sound_set_ = new_sound;
          m_->sound_set_unavailable_ = sound_unavailable;
          m_->alert_Enabled_ = new_alert_enabled;
          m_->alert_output_pin_ = new_pin;
        }
      if (rules_changed) m_->apply_decode_rules (std::move (compiled), new_builtins);
      if (audio_changed) m_->checked_alert_output ();
      return true;
    }
  return false;
}

bool Configuration::edit_advanced_decode_rules (QWidget * parent)
{
  if (decode_rule_editor_active ())
    {
      raise_active_decode_rule_editor ();
      return false;
    }
  if (!unified_decode_rules_available ()) return false;
  QScopedValueRollback<bool> editing {m_->direct_rule_editor_active_, true};
  auto const& profile = m_->decode_rule_profile_;
  DecodeRulesDialog dialog {profile.custom.rules, m_->decode_rule_samples_ ? m_->decode_rule_samples_ () : QList<DecodeRules::EditorSample> {},
                            parent, profile.builtins, m_->builtin_rule_preview_, m_->alert_Enabled_, m_->decoded_text_font_};
  QScopedValueRollback<QPointer<QDialog>> active_dialog {m_->direct_rule_editor_dialog_, &dialog};
  dialog.setWindowModality (Qt::WindowModal);
  m_->bind_rule_preview (dialog.editor (), QStringLiteral ("Configuration/window/filterPreview"));
  dialog.prepare_direct_apply ();
  while (dialog.exec () == QDialog::Accepted)
    {
      if (profile.custom.rules == dialog.rules () && profile.builtins == dialog.builtins ()) return false;
      auto compiled = DecodeRules::compile_rule_settings (dialog.rules ());
      if (!m_->save_decode_rules (compiled, dialog.builtins (), &dialog)) continue;
      m_->apply_decode_rules (std::move (compiled), dialog.builtins ());
      return true;
    }
  return false;
}
bool Configuration::edit_hidden_stations (QWidget * parent)
{
  if (decode_rule_editor_active ())
    {
      raise_active_decode_rule_editor ();
      return false;
    }
  if (!unified_decode_rules_available ()) return false;
  QScopedValueRollback<bool> active {m_->direct_rule_editor_active_, true};
  auto const& current = m_->decode_rule_profile_;
  HiddenStationsDialog dialog {current.builtins.hidden_stations,
                               current.imported_paused_ignore_entries > 0,
                               true, parent,
                               [this] (QString const& token) { return m_->is_known_dxcc_prefix (token); }};
  QScopedValueRollback<QPointer<QDialog>> active_dialog {m_->direct_rule_editor_dialog_, &dialog};
  while (dialog.exec () == QDialog::Accepted)
    {
      auto builtins = current.builtins;
      builtins.hidden_stations = dialog.entries ();
      if (builtins.hidden_stations == current.builtins.hidden_stations) return false;
      if (!DecodeRules::save_decode_rule_profile (*m_->settings_, current.custom.rules, builtins))
        {
          MessageBox::warning_message (&dialog, tr ("Could not save Hidden Stations"),
                                       tr ("The hidden station list could not be written to this profile."));
          continue;
        }
      m_->decode_rule_profile_.builtins = std::move (builtins);
      Q_EMIT decode_rules_changed ();
      return true;
    }
  return false;
}

bool Configuration::set_decode_rule_menu_switch (QString const& key, bool enabled)
{
  return set_decode_rule_menu_switches ({{key, enabled}});
}

bool Configuration::set_decode_rule_menu_switches (QVector<QPair<QString, bool>> const& updates)
{
  if (m_->direct_rule_editor_active_ || m_->isVisible ()) return false;
  if (updates.isEmpty ()) return true;
  auto& current = m_->decode_rule_profile_;
  auto builtins = current.builtins;
  bool any_change {false};
  for (auto const& [key, enabled] : updates)
    {
      if (builtins.options.value (key).userType () != QMetaType::Bool) return false;
      if (builtins.enabled (key) != enabled)
        {
          builtins.options.insert (key, enabled);
          any_change = true;
        }
    }
  if (!any_change) return true;
  if (!unified_decode_rules_available ())
    {
      auto const& source = *m_->settings_;
      if (source.status () == QSettings::FormatError) return false;
      QSettings writer {source.fileName (), source.format ()};
      DecodeRules::copy_settings_codec (source, writer);
      writer.beginGroup (source.group ());
      writer.sync ();
      if (writer.status () != QSettings::NoError) return false;

      QVariantMap writes;
      for (auto const& [key, enabled] : updates)
        {
          auto const legacy_key = DecodeRules::legacy_switch_settings_key (key);
          if (legacy_key.isEmpty ()) return false;
          writes.insert (legacy_key, enabled);
        }
      // Preserve menu edits across MigrationPending retries when a pre-v3 unified profile already exists.
      auto const unified_key = QStringLiteral ("Configuration/UnifiedDecodeRules");
      if (current.status == DecodeRules::RuleSettingsStatus::MigrationPending
          && writer.contains (unified_key))
        {
          auto doc = writer.value (unified_key).toMap ();
          auto options = doc.value (QStringLiteral ("options")).toMap ();
          if (!doc.isEmpty () && !options.isEmpty ())
            {
              for (auto const& [key, enabled] : updates)
                options.insert (key, enabled);
              doc.insert (QStringLiteral ("options"), options);
              writes.insert (unified_key, doc);
            }
        }
      QVariantMap previous;
      for (auto it = writes.cbegin (); it != writes.cend (); ++it)
        previous.insert (it.key (), writer.value (it.key ()));
      set_settings_values (writer, writes);
      writer.sync ();
      if (writer.status () != QSettings::NoError)
        {
          set_settings_values (writer, previous);
          return false;
        }
      for (auto const& [key, enabled] : updates)
        if (key == QLatin1String ("HighlightWhitelistEntries"))
          builtins.options.insert (QStringLiteral ("WantedWhitelist"),
            enabled && writer.value (QStringLiteral ("Configuration/alert_Wanted"), false).toBool ());
    }
  else
    {
      if (!DecodeRules::save_decode_rule_profile (*m_->settings_, current.custom.rules, builtins)) return false;
    }
  current.builtins = std::move (builtins);
  Q_EMIT decode_rules_changed ();
  return true;
}

bool Configuration::set_worked_filter_mode (QString const& hide_key, QString const& skip_key, bool hide, bool skip)
{
  return set_decode_rule_menu_switches ({{hide_key, hide}, {skip_key, skip}});
}

bool Configuration::mutate_hidden_stations (std::function<void (QList<DecodeRules::HiddenStationEntry>&)> mutator)
{
  if (!mutator || m_->direct_rule_editor_active_ || m_->isVisible () || !unified_decode_rules_available ())
    return false;
  auto& current = m_->decode_rule_profile_;
  auto builtins = current.builtins;
  mutator (builtins.hidden_stations);
  if (builtins.hidden_stations == current.builtins.hidden_stations) return true;
  if (!DecodeRules::save_decode_rule_profile (*m_->settings_, current.custom.rules, builtins)) return false;
  current.builtins = std::move (builtins);
  Q_EMIT decode_rules_changed ();
  return true;
}

void Configuration::set_builtin_decode_rule_preview (
  std::function<DecodeRules::BuiltinRulePreview (DecodeRules::BuiltinRuleSettings const&, DecodeRules::EditorSample const&)> preview)
{
  m_->builtin_rule_preview_ = std::move (preview);
}
void Configuration::set_decode_rule_samples (std::function<QList<DecodeRules::EditorSample> ()> samples)
{
  m_->decode_rule_samples_ = std::move (samples);
}
void Configuration::set_country_abbreviated_names_provider (std::function<QStringList (std::optional<bool>)> provider)
{
  m_->country_abbreviated_names_provider_ = std::move (provider);
}
void Configuration::set_known_dxcc_prefix_resolver (std::function<bool (QString const&, std::optional<bool>)> resolver)
{
  m_->known_dxcc_prefix_resolver_ = std::move (resolver);
}
HistorySettingsStore const& Configuration::history_settings () const {return m_->history_settings_;}
void Configuration::set_log_rescan_available (bool available) {m_->log_rescan_available_ = available;}
bool Configuration::highlight_by_mode () const {return m_->history_settings_.highlight_by_mode ();}
bool Configuration::best_sp_new_dxcc () const {return m_->best_sp_new_dxcc_;}
bool Configuration::best_sp_new_call_on_band () const {return m_->best_sp_new_call_on_band_;}
QString Configuration::adif_log_file_path () const {return m_->history_settings_.adif_log_file_path ();}
QStringList const& Configuration::supplemental_history_files () const {return m_->history_settings_.supplemental_history_files ();}
HistoryFolders const& Configuration::supplemental_history_folders () const {return m_->history_settings_.supplemental_history_folders ();}
void Configuration::set_worked_before_status (QString const& status, QString const& errors)
{
  m_->worked_before_status_ = status;
  m_->worked_before_errors_ = errors;
  m_->ui_->worked_before_status_line_edit->setText (status);
  m_->ui_->worked_before_status_line_edit->setCursorPosition (0);
  m_->ui_->worked_before_status_line_edit->setToolTip (tr ("Open History sources for the full scan report and diagnostic details."));
  Q_EMIT worked_before_status_changed ();
}
bool Configuration::highlight_only_fields () const {return m_->history_settings_.highlight_only_fields ();}
bool Configuration::include_WAE_entities () const {return m_->history_settings_.include_WAE_entities ();}
bool Configuration::highlight_73 () const {return m_->highlight_73_;}
bool Configuration::highlight_orange () const {return builtin_decode_rules ().enabled (QStringLiteral ("HighlightOrange"));}
bool Configuration::highlight_blue () const {return builtin_decode_rules ().enabled (QStringLiteral ("HighlightBlue"));}
bool Configuration::bSpecialOp () const {return m_->bSpecialOp_;}
bool Configuration::alternate_erase_button () const {return m_->alternate_erase_button_;}
bool Configuration::show_country_names () const {return m_->show_country_names_;}
bool Configuration::highlight_DXcall () const {return builtin_decode_rules ().enabled (QStringLiteral ("highlight_DXcall"));}
bool Configuration::clear_DXcall () const {return m_->clear_DXcall_;}
bool Configuration::highlight_DXgrid () const {return builtin_decode_rules ().enabled (QStringLiteral ("highlight_DXgrid"));}
bool Configuration::clear_DXgrid () const {return m_->clear_DXgrid_;}
bool Configuration::erase_BandActivity () const {return m_->erase_BandActivity_;}
bool Configuration::set_RXtoTX () const {return m_->set_RXtoTX_;}
bool Configuration::alert_CQ () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_CQ"));}
bool Configuration::alert_MyCall () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_MyCall"));}
bool Configuration::alert_DXCC () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_DXCC"));}
bool Configuration::alert_DXCCOB () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_DXCCOB"));}
bool Configuration::alert_Grid () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_Grid"));}
bool Configuration::alert_GridOB () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_GridOB"));}
bool Configuration::alert_Continent () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_Continent"));}
bool Configuration::alert_ContinentOB () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_ContinentOB"));}
bool Configuration::alert_CQZ () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_CQZ"));}
bool Configuration::alert_CQZOB () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_CQZOB"));}
bool Configuration::alert_ITUZ () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_ITUZ"));}
bool Configuration::alert_ITUZOB () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_ITUZOB"));}
bool Configuration::alert_DXcall () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_DXcall"));}
bool Configuration::alert_Wanted () const {auto const& rules = builtin_decode_rules ();
  return rules.enabled (QStringLiteral ("WantedOrange")) || rules.enabled (QStringLiteral ("WantedBlue"))
    || rules.enabled (QStringLiteral ("WantedWhitelist"));}
bool Configuration::alert_QSYmessage () const {return builtin_decode_rules ().enabled (QStringLiteral ("alert_QSYmessage"));}
bool Configuration::alert_Enabled () const {return m_->alert_Enabled_;}


void Configuration::set_CTY_DAT_version(QString const& version)
{
  m_->set_CTY_DAT_version(version);
}

void Configuration::read_CALL3_version ()
{
  m_->read_CALL3_version ();
}

void Configuration::set_calibration (CalibrationParams params)
{
  m_->calibration_ = params;
  m_->reproject_frequencies ();
}

void Configuration::enable_calibration (bool on)
{
  if (m_->frequency_calibration_disabled_ == !on) return;
  m_->frequency_calibration_disabled_ = !on;
  m_->reproject_frequencies ();
}

bool Configuration::is_transceiver_online () const
{
  return m_->rig_active_;
}

bool Configuration::rig_unavailable () const
{
  auto const& rig = m_->rig_params_.rig_name;
  return !m_->rig_active_ && !rig.isEmpty () && !m_->rig_available (rig);
}

bool Configuration::is_dummy_rig () const
{
  return m_->rig_is_dummy_;
}

bool Configuration::is_tci () const
{
  return m_->is_tci_;
}

bool Configuration::transceiver_online ()
{
  LOG_TRACE (m_->cached_rig_state_);
  if (m_->recovery_stopped_) return false;
  if (recovery_active ()) return m_->rig_active_;
  return m_->have_rig ();
}

bool Configuration::recovery_active () const
{
  return m_->recovery_.active () || !m_->recovery_terminal_reason_.isEmpty ();
}

void Configuration::pause_recovery (bool on)
{
  m_->recovery_.pause (on, m_->recovery_now ());
  if (!on) m_->recovery_qualification_suspended_ = false;
  if (!on && !m_->recovery_terminal_reason_.isEmpty ())
    {
      auto const reason = m_->recovery_terminal_reason_;
      Q_EMIT recovery_failed (reason);
      m_->recovery_terminal_reason_.clear ();
    }
  m_->recovery_publish ();
}

void Configuration::stop_recovery ()
{
  if (!m_->recovery_.active () || m_->recovery_ready_ || m_->recovery_session_ready ()) return;
  m_->cancel_recovery ();
  m_->recovery_stopped_ = true;
  m_->recovery_publish ();
}

void Configuration::retry_recovery ()
{
  if (!m_->recovery_stopped_) return;
  m_->recovery_stopped_ = false;
  m_->recover (tr ("Radio recovery requested."));
}

void Configuration::set_hamlib_receive_expected (bool on)
{
  m_->recovery_rx_requested_ = on;
}

int Configuration::transceiver_resolution () const
{
  return m_->rig_resolution_;
}

void Configuration::transceiver_offline ()
{
  LOG_TRACE (m_->cached_rig_state_);
  m_->cancel_recovery (false);
  m_->close_rig ();
}

bool Configuration::transceiver_frequency (Frequency f, RigFrequencyChangePolicy::ChangeKind kind)
{
  LOG_TRACE (f << ' ' << m_->cached_rig_state_);
  if (!m_->frequency_change_allowed (kind)) return false;
  if (!m_->can_control_rig ("transceiver_frequency")) return false;
  return m_->transceiver_frequency (f, kind);
}

bool Configuration::request_frequency (RigFrequency::Request const& request,
                                        RigFrequencyChangePolicy::ChangeKind kind)
{
  if (!m_->can_control_rig ("request_frequency")) return false;
  return m_->request_frequency (request, kind);
}

bool Configuration::rig_ranges_pending () const
{
  return m_->rig_active_ && !m_->rig_ranges_known_;
}

void Configuration::set_rig_tuning_ranges_for_test (RigFrequency::Ranges const& ranges)
{
  m_->rig_tuning_ranges_ = ranges;
  m_->rig_ranges_known_ = true;
  m_->rig_ranges_fixed_ = true;
}

bool Configuration::rig_range_override () const {return m_->rig_range_override_;}
void Configuration::set_rig_range_override (bool override_ranges)
{
  m_->rig_range_override_ = override_ranges;
  SettingsGroup g {m_->settings_, "Configuration"};
  m_->settings_->setValue ("RigRangeOverride", override_ranges);
}

bool Configuration::rig_cannot_tune (Frequency frequency) const
{
  if (!m_->rig_active_ || !frequency || m_->rig_range_override_) return false;
  FrequencyAdapter::Projection projection;
  projection.offset = m_->stations_.offset (frequency);
  projection.intercept = m_->calibration_.intercept;
  projection.slope_ppm = m_->calibration_.slope_ppm;
  projection.calibrated = !m_->frequency_calibration_disabled_;
  // tunable() is empty when no ranges are known, and then the tune is allowed.
  return !RigFrequency::tunable (m_->rig_tuning_ranges_, projection.encode (frequency)).value_or (true);
}

quint64 Configuration::frequency_generation () const
{
  return m_->frequency_adapter_.generation ();
}

void Configuration::set_frequency_activity_provider (
  std::function<RigFrequencyChangePolicy::Activity ()> provider)
{
  m_->frequency_activity_provider_ = std::move (provider);
}

bool Configuration::transceiver_tx_frequency (Frequency f, RigFrequencyChangePolicy::ChangeKind kind)
{
  LOG_TRACE (f << ' ' << m_->cached_rig_state_);
  if (!m_->frequency_change_allowed (kind)) return false;
  if (!m_->can_control_rig ("transceiver_tx_frequency")) return false;
  return m_->transceiver_tx_frequency (f, kind);
}

bool Configuration::prepare_radio_mode ()
{
  return !rig_unavailable () && m_->prepare_radio_mode ();
}

bool Configuration::impl::mode_policy_ready () const
{
  return configured_mode () == Transceiver::UNK || operating_rig_is_dummy ()
    || radio_mode_policy_.ready ();
}

bool Configuration::radio_mode_ready () const
{
  return !tx_start_held () && !rig_restore_hold () && m_->mode_policy_ready ();
}

void Configuration::set_rig_restore_hold (bool hold)
{
  m_->rig_restore_hold_ = hold;
}

bool Configuration::radio_iq_rig_open () const
{
  return m_->radio_iq_rig_open ();
}

bool Configuration::rig_restore_hold () const
{
  // it does not hold another rig that was opened meanwhile
  return m_->rig_restore_hold_ && (!m_->rig_active_ || m_->opened_rig_has_radio_iq ());
}

void Configuration::set_tx_antenna_hold (bool hold)
{
  m_->tx_antenna_hold_ = hold;
}

bool Configuration::tx_antenna_hold () const
{
  return m_->tx_antenna_hold_;
}

auto Configuration::refused_rx_frequency () const -> Frequency
{
  return m_->refused_rx_frequency_;
}

void Configuration::hold_tx_for_station_offset ()
{
  m_->station_offset_hold_ = true;
}

bool Configuration::station_offset_hold () const
{
  return m_->station_offset_hold_;
}

bool Configuration::dial_resend_needed () const
{
  if (!station_offset_hold () && !refused_rx_frequency ()) return false;
  auto const rx = m_->frequency_adapter_.snapshot (RigFrequency::Path::Rx);
  return (!rx.pending && !rx.queued) || replaces_retry ()
    || m_->station_offset_outdated (m_->frequency_adapter_.latest (RigFrequency::Path::Tx));
}

bool Configuration::replaces_retry () const
{
  auto const rx = m_->frequency_adapter_.snapshot (RigFrequency::Path::Rx);
  return m_->station_offset_outdated (rx.queued ? rx.queued : rx.pending);
}

void Configuration::resend_tx_frequency ()
{
  m_->resubmit_frequency (RigFrequency::Path::Tx, true);
  m_->dispatch_frequencies ();
}

bool Configuration::radio_mode_yielded () const
{
  return m_->configured_mode () != Transceiver::UNK && m_->radio_mode_policy_.yielded ();
}

void Configuration::transceiver_mode (MODE mode)
{
  LOG_TRACE (mode << ' ' << m_->cached_rig_state_);
  if (!m_->can_control_rig ("transceiver_mode")) return;
  m_->transceiver_mode (mode);
}

void Configuration::transceiver_ptt (bool on)
{
  LOG_TRACE (on << ' ' << m_->cached_rig_state_);
  if (!m_->can_control_rig ("transceiver_ptt")) return;
  m_->transceiver_ptt (on);
}

bool Configuration::poll_dummy_rig_for_test () const
{
  return m_->rig_active_
    && m_->opened_rig_parameters_.rig_name == TransceiverFactory::basic_transceiver_name_
    && QMetaObject::invokeMethod (m_->rig_instance_, "handle_timeout", Qt::QueuedConnection);
}

bool Configuration::transceiver_audio_commanded () const
{
  return m_->cached_rig_state_.audio ();
}

void Configuration::transceiver_audio (bool on)
{
  LOG_TRACE (on << ' ' << m_->cached_rig_state_);
  if (!m_->can_control_rig ("transceiver_audio")) return;
  m_->transceiver_audio (on);
}

void Configuration::transceiver_tune (bool on)
{
  LOG_TRACE (on << ' ' << m_->cached_rig_state_);
  if (!m_->can_control_rig ("transceiver_tune")) return;
  m_->transceiver_tune (on);
}

void Configuration::transceiver_period (double period)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_period:" << period << m_->cached_rig_state_;
#endif

  m_->transceiver_period (period);
}

void Configuration::transceiver_receive_policy (ReceivePolicy policy)
{
  m_->cached_rig_state_.receive_policy (policy);
  if (m_->cached_rig_state_.online () && m_->can_control_rig ("transceiver_receive_policy"))
    m_->send_transceiver ();
}

void Configuration::transceiver_receive_discontinuity (JttyReceiveReason reason)
{
  Q_EMIT m_->receive_discontinuity (reason);
}

void Configuration::transceiver_receive_context (quint64 context)
{
  if (context == m_->cached_rig_state_.receive_context ()) return;
  m_->cached_rig_state_.receive_context (context);
  if (m_->cached_rig_state_.online () && m_->can_control_rig ("transceiver_receive_context"))
    m_->send_transceiver ();
}

void Configuration::transceiver_receive_stop_reason (JttyReceiveReason reason)
{
  Q_EMIT m_->receive_stop_reason (reason);
}

void Configuration::requestContinuousReceiveDrain (quint64 requestId)
{
  if (!m_->rig_active_)
    {
      Q_EMIT continuousReceiveDrained (requestId, {});
      return;
    }
  Q_EMIT m_->receive_drain (requestId);
}

void Configuration::transceiver_blocksize (qint32 blocksize)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_blocksize:" << blocksize << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_blocksize")) return;
  m_->transceiver_blocksize (blocksize);
}

void Configuration::transceiver_rx_antenna (int antenna)
{
  if (!m_->can_control_rig ("transceiver_rx_antenna")) return;
  m_->transceiver_rx_antenna (antenna);
}

void Configuration::transceiver_iq_center (double hz)
{
  if (!m_->can_control_rig ("transceiver_iq_center")) return;
  m_->transceiver_iq_center (hz);
}

void Configuration::transceiver_iq_attenuation (int db)
{
  if (!m_->can_control_rig ("transceiver_iq_attenuation")) return;
  m_->transceiver_iq_attenuation (db);
}

void Configuration::transceiver_tx_antenna (int antenna)
{
  if (!m_->can_control_rig ("transceiver_tx_antenna")) return;
  m_->transceiver_tx_antenna (antenna);
}

void Configuration::transceiver_modulator_start (TxEvidence::TxRequest request)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_modulator_start:" << request.symbols_length << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_modulator_start")) return;
  m_->transceiver_modulator_start (request);
}

void Configuration::transceiver_enqueue_jtty_pcm (QByteArray const& samples,
                                                   TxAudioQueueEpoch epoch,
                                                   qint64 enqueueId)
{
  m_->transceiver_enqueue_jtty_pcm (samples, epoch, enqueueId);
}

void Configuration::transceiver_clear_jtty_pcm (TxAudioQueueEpoch epoch)
{
  m_->transceiver_clear_jtty_pcm (epoch);
}

void Configuration::transceiver_modulator_stop (bool on)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_stop:" << on << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_modulator_stop")) return;
  m_->transceiver_modulator_stop (on);
}

void Configuration::transceiver_spread (double spread)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_spread:" << spread << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_spread")) return;
  m_->transceiver_spread (spread);
}

void Configuration::transceiver_nsym (qint32 nsym)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_nsym:" << nsym << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_nsym")) return;
  m_->transceiver_nsym (nsym);
}

void Configuration::transceiver_trfrequency (double trfrequency)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_trfrequency:" << trfrequency << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_trfrequency")) return;
  m_->transceiver_trfrequency (trfrequency);
}

void Configuration::transceiver_txvolume (qreal txvolume, bool force)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_txvolume:" << txvolume << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_txvolume")) return;
  m_->transceiver_txvolume (txvolume, force);
}

void Configuration::transceiver_volume (qreal volume)
{
#if WSJT_TRACE_CAT
  qDebug () << "Configuration::transceiver_volume:" << volume << m_->cached_rig_state_;
#endif

  if (!m_->can_control_rig ("transceiver_volume")) return;
  m_->transceiver_volume (volume);
}


void Configuration::sync_transceiver (bool force_signal, bool enforce_mode_and_split)
{
  LOG_TRACE ("force signal: " << force_signal << " enforce_mode_and_split: " << enforce_mode_and_split << ' ' << m_->cached_rig_state_);
  if (!m_->can_control_rig ("sync_transceiver")) return;
  m_->sync_transceiver (force_signal);
  if (!enforce_mode_and_split)
    {
      m_->transceiver_tx_frequency (0, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection);
    }
}

void Configuration::invalidate_audio_input_device (QString /* error */)
{
  m_->audio_input_device_ = AudioDeviceInfo {};
}

void Configuration::invalidate_audio_output_device (QString /* error */)
{
  m_->audio_output_device_ = AudioDeviceInfo {};
}

// OTP seed can be empty, in which case it is not used, or a valid 16 character base32 string.
bool Configuration::validate_otp_seed(QString seed)
{
  if (seed.isEmpty())
    {
      return true;
    }
  if (seed.size() != 16)
    {
      return false;
    }
  for (QChar c: seed)
  {
    if (!QString(BASE32_CHARSET).contains(c))
    {
      return false;
    }
  }
  return true;
}
bool Configuration::valid_n1mm_info () const
{
  // do very rudimentary checking on the n1mm server name and port number.
  //
  auto server_name = m_->n1mm_server_name_;
  auto port_number = m_->n1mm_server_port_;
  return(!(server_name.trimmed().isEmpty() || port_number == 0));
}

QString Configuration::my_grid() const
{
  return m_->station_identity_.effective_grid ();
}

bool Configuration::has_precise_home_coordinates () const
{
  return m_->station_identity_.has_precise_home_coordinates ();
}

double Configuration::home_latitude () const
{
  return m_->station_identity_.home_latitude ();
}

double Configuration::home_longitude () const
{
  return m_->station_identity_.home_longitude ();
}

QString Configuration::Field_Day_Exchange() const
{
  return m_->FD_exchange_;
}

QString Configuration::RTTY_Exchange() const
{
  return m_->RTTY_exchange_;
}

QString Configuration::Contest_Name() const
{
  return m_->Contest_Name_;
}

QString Configuration::Territory1() const
{
  return builtin_decode_rules ().text (QStringLiteral ("Territory1"));
}

QString Configuration::Territory2() const
{
  return builtin_decode_rules ().text (QStringLiteral ("Territory2"));
}

QString Configuration::Territory3() const
{
  return builtin_decode_rules ().text (QStringLiteral ("Territory3"));
}

QString Configuration::Territory4() const
{
  return builtin_decode_rules ().text (QStringLiteral ("Territory4"));
}

QString Configuration::alert_sound_file (QString const& key) const
{
  return m_->sounds_.file (m_->sound_set_, key);
}

QStringList Configuration::pass_keywords() const
{
  return builtin_decode_rules ().entries (QStringLiteral ("Pass"));
}

QStringList Configuration::blacklist_keywords() const
{
  return builtin_decode_rules ().entries (QStringLiteral ("Blacklist"));
}

QStringList Configuration::whitelist_keywords() const
{
  return builtin_decode_rules ().entries (QStringLiteral ("Whitelist"));
}

auto Configuration::special_op_id () const -> SpecialOperatingActivity
{
  return m_->bSpecialOp_ ? static_cast<SpecialOperatingActivity> (m_->SelectedActivity_) : SpecialOperatingActivity::NONE;
}

void Configuration::set_location (QString const& grid_descriptor)
{
  // change the dynamic grid
  // qDebug () << "Configuration::set_location - location:" << grid_descriptor;
  m_->station_identity_.set_dynamic_grid (grid_descriptor);
}

void Configuration::setSpecial_Q65_Pileup()
{
  m_->bSpecialOp_=true;
  m_->ui_->cbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->ui_->rbQ65pileup->setChecked(true);
  m_->SelectedActivity_ = static_cast<int> (SpecialOperatingActivity::Q65_PILEUP);
  m_->write_settings();
}

void Configuration::setSpecial_Hound()
{
  m_->bSpecialOp_=true;
  m_->ui_->cbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->ui_->rbHound->setChecked(true);
  m_->SelectedActivity_ = static_cast<int> (SpecialOperatingActivity::HOUND);
  m_->write_settings();
}

void Configuration::setSpecial_Fox()
{
  m_->bSpecialOp_=true;
  m_->ui_->cbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->ui_->rbFox->setChecked(true);
  m_->SelectedActivity_ = static_cast<int> (SpecialOperatingActivity::FOX);
  m_->write_settings();
}

void Configuration::setSpecial_None()
{
  m_->bSpecialOp_=false;
  m_->ui_->cbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->write_settings();
}

void Configuration::setSpecial_On()
{
  m_->bSpecialOp_=true;
  m_->ui_->cbSpecialOpActivity->setChecked(m_->bSpecialOp_);
  m_->write_settings();
}

void Configuration::toggle_SF()
{
  if (m_->bSuperFox_) {
    m_->ui_->cbSuperFox->setChecked(false);
  } else {
    m_->ui_->cbSuperFox->setChecked(true);
  }
  m_->bSuperFox_ = m_->ui_->cbSuperFox->isChecked ();
  m_->write_settings();
}

QString Configuration::OTPSeed() const
{
  return m_->OTPSeed_;
}

QString Configuration::OTPUrl() const
{
  return m_->OTPUrl_;
}

unsigned int Configuration::OTPinterval() const
{
  return m_->OTPinterval_;
}

bool Configuration::OTPEnabled() const
{
  return m_->OTPSeed_.size() == 16 && m_->OTPEnabled_;
}

bool Configuration::ShowOTP () const
{
  return m_->ShowOTP_;
}

namespace
{
#if defined (Q_OS_MACOS)
  char const * app_root = "/../../../";
#else
  char const * app_root = "/../";
#endif
  QString doc_path ()
  {
#if CMAKE_BUILD
    if (QDir::isRelativePath (CMAKE_INSTALL_DOCDIR))
      {
	return QApplication::applicationDirPath () + app_root + CMAKE_INSTALL_DOCDIR;
      }
    return CMAKE_INSTALL_DOCDIR;
#else
    return QApplication::applicationDirPath ();
#endif
  }

}

bool Configuration::impl::eventFilter (QObject *object, QEvent *event)
{
  if (object == ui_->frequencies_tab)
    {
      if (event->type () == QEvent::Show || event->type () == QEvent::Hide)
        {
          // Qt measures every row when a hidden table resizes columns to their contents.
          auto const mode = event->type () == QEvent::Show ? QHeaderView::ResizeToContents : QHeaderView::Fixed;
          auto * table = ui_->frequencies_table_view;
          table->horizontalHeader ()->setSectionResizeMode (mode);
          table->verticalHeader ()->setSectionResizeMode (mode);
        }
    }
  else if (object == ui_->CAT_port_combo_box->view ()
           || object == ui_->CAT_port_combo_box->view ()->viewport ())
    {
      // What the operator does in the open list is noted, for the choice of
      // an entry that may follow. Opening the list is no such thing.
      auto * const list = ui_->CAT_port_combo_box->view ();
      switch (event->type ())
        {
        case QEvent::Show:
          rigctld_list_used_ = false;
          break;

        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::ShortcutOverride:  // where Qt takes Return for a pick
        case QEvent::KeyPress:
          rigctld_list_used_ = list->isVisible ();
          break;

        case QEvent::Hide:
          // Qt hides the list before it tells of the pick made in it, so what
          // waits for the list to close is done when that has been dealt with.
          if (object == list)
            {
              QMetaObject::invokeMethod (this, &Configuration::impl::rigctld_list_closed, Qt::QueuedConnection);
            }
          break;

        default:
          break;
        }
    }
  else if (event->type () == QEvent::KeyPress)
    {
      auto key_event = static_cast<QKeyEvent *> (event);
      auto const navigation_modifiers = key_event->modifiers ()
        & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
      auto const is_forward_tab = key_event->key () == Qt::Key_Tab
        && navigation_modifiers == Qt::NoModifier;
      auto const is_reverse_tab = (key_event->key () == Qt::Key_Tab
                                   && navigation_modifiers == Qt::ShiftModifier)
        || (key_event->key () == Qt::Key_Backtab
            && (navigation_modifiers == Qt::NoModifier
                || navigation_modifiers == Qt::ShiftModifier));
      auto const is_tab = is_forward_tab || is_reverse_tab;
      if (is_tab)
        {
          auto const path = current_settings_focus_path ();
          auto object_widget = qobject_cast<QWidget *> (object);
          auto current_index = settings_focus_index (path, QApplication::focusWidget ());
          if (current_index < 0)
            {
              current_index = settings_focus_index (path, object_widget);
            }
          if (current_index >= 0)
            {
              return move_settings_focus (path, current_index, is_reverse_tab);
            }
        }
    }

  return QDialog::eventFilter (object, event);
}

void Configuration::impl::register_settings_focus_page (QWidget * page, QList<QWidget *> const& tab_stops)
{
  settings_focus_pages_.append ({page, tab_stops});

  for (auto control : tab_stops)
    {
      control->setFocusPolicy (Qt::StrongFocus);
      control->installEventFilter (this);
    }
}

void Configuration::impl::hideEvent (QHideEvent * event)
{
  QDialog::hideEvent (event);
  update_rigctld_browsing ();
}

void Configuration::impl::showEvent (QShowEvent * event)
{
  QDialog::showEvent (event);
  rigctld_browsing_failed_ = false;
  rigctld_rig_changed_ = false;
  update_rigctld_browsing ();

  auto * window = windowHandle ();
  auto * screen = window ? window->screen () : QGuiApplication::primaryScreen ();
  if (!screen)
    {
      return;
    }

  auto const requested_size = use_default_geometry_
    ? SettingsDialogLayout::preferredWindowSize (*this, *ui_) : size ();
  use_default_geometry_ = false;
  auto const available = screen->availableGeometry ();
  auto const bounded_size = SettingsDialogLayout::boundedWindowSize (
    requested_size, available.size (),
    window ? window->frameMargins () : QMargins {});
  if (bounded_size != size ())
    {
      resize (bounded_size);
    }

  auto const frame = frameGeometry ();
  auto const bounded_position = SettingsDialogLayout::boundedFramePosition (frame, available);
  if (bounded_position != frame.topLeft ())
    {
      move (pos () + (bounded_position - frame.topLeft ()));
    }
}

QList<QWidget *> Configuration::impl::current_settings_focus_path () const
{
  auto const current_page = ui_->configuration_tabs->currentWidget ();
  for (auto const& focus_page : settings_focus_pages_)
    {
      if (focus_page.page == current_page)
        {
          auto path = QList<QWidget *> {ui_->configuration_tabs};
          path.append (focus_page.tab_stops);
          path.append (settings_dialog_buttons ());
          return path;
        }
    }

  return {};
}

QList<QWidget *> Configuration::impl::settings_dialog_buttons () const
{
  QList<QWidget *> buttons;
  auto const button_box = ui_->configuration_dialog_button_box;
  for (auto button : {
       button_box->button (QDialogButtonBox::Ok),
       button_box->button (QDialogButtonBox::Cancel),
       })
    {
      if (button)
        {
          buttons.append (button);
        }
    }

  std::sort (buttons.begin (), buttons.end (), [button_box] (QWidget * lhs, QWidget * rhs) {
    auto const lhs_center = lhs->geometry ().center ();
    auto const rhs_center = rhs->geometry ().center ();
    if (button_box->orientation () == Qt::Vertical && lhs_center.y () != rhs_center.y ())
      {
        return lhs_center.y () < rhs_center.y ();
      }

    if (button_box->layoutDirection () == Qt::RightToLeft)
      {
        return lhs_center.x () > rhs_center.x ();
      }

    return lhs_center.x () < rhs_center.x ();
  });

  return buttons;
}

int Configuration::impl::settings_focus_index (QList<QWidget *> const& path, QWidget * widget) const
{
  if (!widget)
    {
      return -1;
    }

  auto const tab_bar = ui_->configuration_tabs->tabBar ();
  for (int index = 0; index < path.size (); ++index)
    {
      if (path.at (index) == widget
          || (path.at (index) == ui_->configuration_tabs && tab_bar == widget))
        {
          return index;
        }
    }

  return -1;
}

bool Configuration::impl::move_settings_focus (QList<QWidget *> const& path, int current_index, bool reverse)
{
  if (current_index < 0 || path.isEmpty ())
    {
      return false;
    }

  auto const direction = reverse ? -1 : 1;
  for (int offset = 1; offset <= path.size (); ++offset)
    {
      auto const next_index = (current_index + direction * offset + path.size ()) % path.size ();
      auto next = path.at (next_index);
      if (next->isEnabledTo (this) && next->isVisibleTo (this))
        {
          next->setFocus (reverse ? Qt::BacktabFocusReason : Qt::TabFocusReason);
          return true;
        }
    }

  return false;
}

Configuration::impl::impl (Configuration * self, QNetworkAccessManager * network_manager
                           , QDir const& temp_directory, QSettings * settings
                           , QWidget * parent, SerialPortEnumerator enumerate_ports, HamlibUpdateState * hamlib, unsigned input_sample_rate
                           , ServiceBrowser::Factory create_service_browser)
  : QDialog {parent}
  , construction_trace_ {"configuration.construct"}
  , self_ {self}
  , enumerate_ports_ {enumerate_ports ? enumerate_ports : &QSerialPortInfo::availablePorts}
  , rigctld_browser_ {create_service_browser ? create_service_browser (this) : nullptr}
  , transceiver_thread_ {nullptr}
  , ui_ {new Ui::configuration_dialog}
  , network_manager_ {network_manager}
  , settings_ {settings}
  , doc_dir_ {doc_path ()}
  , data_dir_ {installed_data_directory ()}
  , temp_dir_ {temp_directory}
  , writeable_data_dir_ {ApplicationPaths::data ()}
  , lotw_users_ {network_manager_}
  , cloudlog_ {self, network_manager_}
  , restart_sound_input_device_ {false}
  , restart_sound_output_device_ {false}
  , restart_tci_device_ {false}
  , frequencies_ {&bands_}
  , next_frequencies_ {&bands_}
  , stations_ {&bands_}
  , next_stations_ {&bands_}
  , frequency_dialog_ {new FrequencyDialog {&regions_, &modes_, this}}
  , station_delete_action_ {tr ("&Delete"), nullptr}
  , station_insert_action_ {tr ("&Insert ..."), nullptr}
  , station_dialog_ {new StationDialog {&next_stations_, &bands_, this}}
  , history_settings_ {{writeable_data_dir_, data_dir_}}
  , highlight_73_ {false}
  , bSpecialOp_ {false}
  , alternate_erase_button_ {false}
  , show_country_names_ {false}
  , LotW_days_since_upload_ {0}
  , last_port_type_ {TransceiverFactory::Capabilities::none}
  , rig_is_dummy_ {false}
  , is_tci_ {false}
  , iq_audio_ {false}
  , radio_iq_rig_ {false}
  , rig_active_ {false}
  , have_rig_ {false}
  , rig_changed_ {false}
  , rig_resolution_ {0}
  , frequency_calibration_disabled_ {false}
  , transceiver_command_number_ {0}
  , initializing_models_ {false}
  , degrade_ {0.}               // initialize to zero each run, not
                                // saved in settings
  , udp_server_name_edited_ {false}
  , dns_lookup_id_ {-1}
  , input_sample_rate_ {input_sample_rate}
  , audio_input_channel_ {AudioDevice::Mono}
  , next_audio_input_channel_ {AudioDevice::Mono}
  , audio_output_channel_ {AudioDevice::Mono}
  , next_audio_output_channel_ {AudioDevice::Mono}
#ifdef WIN32
  , hamlib_ {hamlib}
#endif
  , default_audio_input_device_selected_ {false}
  , default_audio_output_device_selected_ {false}
{
  {
    PerformanceTrace::Phase ui_setup {"configuration.ui_setup"};
    ui_->setupUi (this);
  }

  connect (&call3_download_, &FileDownload::error, this,
           [this] (QString const& reason) { call3_download_error_ = reason; });
  connect (&call3_download_, &FileDownload::complete, this, [this] { finish_CALL3_download (true); });
  connect (&call3_download_, &FileDownload::load_finished, this, [this] { finish_CALL3_download (false); });
#ifdef WIN32
  connect (&hamlib_download_, &FileDownload::error, this,
           [this] (QString const& reason) { hamlib_download_error_ = reason; });
  connect (&hamlib_download_, &FileDownload::complete, this, [this] { finish_hamlib_download (true); });
  connect (&hamlib_download_, &FileDownload::load_finished, this, [this] { finish_hamlib_download (false); });
#else
  Q_UNUSED (hamlib);
#endif

  ui_->interface_theme_combo_box->addItem (tr ("Light"), static_cast<int> (InterfaceTheme::Light));
  ui_->interface_theme_combo_box->addItem (tr ("Dark"), static_cast<int> (InterfaceTheme::Dark));
  ui_->interface_theme_combo_box->insertItem (0, tr ("Follow system"), static_cast<int> (InterfaceTheme::FollowSystem));
  ui_->interface_theme_combo_box->addItem (tr ("Dark (red-green friendly)"), static_cast<int> (InterfaceTheme::ColorblindSafe));
  ui_->interface_theme_combo_box->addItem (tr ("Night (Red)"), static_cast<int> (InterfaceTheme::NightRed));
  ui_->language_combo_box->addItem (tr ("System default"), QString {});
  ui_->language_combo_box->addItem (tr ("English"), QStringLiteral ("en"));
  QList<QPair<QString, QString>> languages;
  for (auto const& language : L10nLoader::available_languages ())
    {
      if (language == "en") continue;
      QLocale const locale {language};
      auto name = locale.nativeLanguageName ();
      if (language.contains ('_'))
        {
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
          name += " (" + locale.nativeTerritoryName () + ')';
#else
          name += " (" + locale.nativeCountryName () + ')';
#endif
        }
      languages.append ({name, language});
    }
  std::sort (languages.begin (), languages.end (), [] (auto const& left, auto const& right) {
      return QString::localeAwareCompare (left.first, right.first) < 0;
    });
  for (auto const& language : languages)
    ui_->language_combo_box->addItem (language.first, language.second);

  ui_->update_channel_combo_box->addItem (tr ("Stable"), QStringLiteral ("stable"));
  ui_->update_channel_combo_box->addItem (tr ("Beta (Release Candidates)"), QStringLiteral ("beta"));
#if !WSJT_ENABLE_UPDATE_CHECK
  ui_->software_updates_group_box->setVisible (false);
#endif

  SettingsDialogLayout::install (*ui_);

  connect (ui_->n1mm_server_name_line_edit, &QLineEdit::editingFinished, this, [this] {
      update_udp_destination_error (ui_->n1mm_server_name_line_edit, ui_->n1mm_server_error_label);
    });
  connect (ui_->n1mm_server_name_line_edit, &QLineEdit::textChanged, this, [this] {
      update_udp_destination_error (ui_->n1mm_server_name_line_edit, ui_->n1mm_server_error_label);
    });

  installEventFilter (this);
  ui_->configuration_tabs->setFocusPolicy (Qt::StrongFocus);
  ui_->configuration_tabs->installEventFilter (this);
  ui_->configuration_tabs->tabBar ()->installEventFilter (this);
  ui_->configuration_dialog_button_box->installEventFilter (this);
  for (auto button : settings_dialog_buttons ())
    {
      button->setFocusPolicy (Qt::StrongFocus);
      button->installEventFilter (this);
    }

  auto update_rig_invariants_when_checked = [this] (QButtonGroup *button_group) {
#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
    connect (button_group, QOverload<int, bool>::of (&QButtonGroup::buttonToggled),
#else
    connect (button_group, &QButtonGroup::idToggled,
#endif
             this, [this] (int, bool checked) {
               if (checked && !initializing_models_)
                 {
                   set_rig_invariants ();
                 }
             });
  };
  update_rig_invariants_when_checked (ui_->CAT_data_bits_button_group);
  update_rig_invariants_when_checked (ui_->CAT_stop_bits_button_group);
  update_rig_invariants_when_checked (ui_->CAT_handshake_button_group);
  update_rig_invariants_when_checked (ui_->PTT_method_button_group);
  update_rig_invariants_when_checked (ui_->split_mode_button_group);
  update_rig_invariants_when_checked (ui_->TX_mode_button_group);
  update_rig_invariants_when_checked (ui_->TX_audio_source_button_group);
  for (auto field : {ui_->network_username_line_edit, ui_->network_password_line_edit})
    connect (field, &QLineEdit::textChanged, this, &Configuration::impl::set_rig_invariants);
  for (auto route : {ui_->hamlib_audio_rx_check_box, ui_->hamlib_audio_tx_check_box})
    connect (route, &QCheckBox::toggled, this, &Configuration::impl::set_rig_invariants);
  connect (ui_->tci_audio_check_box, &QCheckBox::toggled, this, &Configuration::impl::stop_test_ptt);
  connect (ui_->PWR_and_SWR_check_box, &QCheckBox::toggled, this, &Configuration::impl::stop_test_ptt);
  connect (&rigctld_list_, &RigctldServiceList::entriesChanged, this, &Configuration::impl::fill_rigctld_entries);
  connect (&tci_list_, &TciServerList::entriesChanged, this, &Configuration::impl::fill_rigctld_entries);
  ui_->CAT_port_combo_box->view ()->installEventFilter (this);
  ui_->CAT_port_combo_box->view ()->viewport ()->installEventFilter (this);
  if (rigctld_browser_)
    {
      connect (rigctld_browser_, &ServiceBrowser::failed, this, [this] (QString const& reason) {
        // A system without a discovery service fails like this every time the
        // dialog is shown: the log has each reason once as a warning.
        if (!rigctld_failures_warned_.contains (reason))
          {
            rigctld_failures_warned_ << reason;
            LOG_WARN ("service discovery failed: " << reason);
          }
        else
          {
            LOG_DEBUG ("service discovery failed again: " << reason);
          }
        rigctld_browsing_failed_ = true;
        use_service_list ({});  // nobody would say when these services go
      });
    }
  // Keep the text that is the operator's: every text of the box except the
  // label of a daemon entry that Qt has just made current.
  connect (ui_->CAT_port_combo_box->lineEdit (), &QLineEdit::textChanged, this, [this] (QString const& text) {
    auto * const box = ui_->CAT_port_combo_box;
    auto const index = box->currentIndex ();
    if (!box->itemData (index, Qt::UserRole).isValid () || text != box->itemText (index))
      {
        rigctld_operator_text_ = text;
      }
  });
  // What the operator types is the operator's, also when it equals that label.
  connect (ui_->CAT_port_combo_box->lineEdit (), &QLineEdit::textEdited, this, [this] (QString const& text) {
    rigctld_operator_text_ = text;
  });
  // A picked daemon is written as its endpoint. What the operator chooses in
  // the open list is a pick whatever the text of the box. Qt also emits
  // activated when an edit ends with a text that matches an item's, which it
  // does as the list opens too, and a name comes from the network: then the
  // text stays as it was. This must stay ahead of the other handler of
  // activated, which reads the text.
  connect (ui_->CAT_port_combo_box, QOverload<int>::of (&QComboBox::activated), this, [this] (int index) {
    auto * const box = ui_->CAT_port_combo_box;
    auto const in_list = std::exchange (rigctld_list_used_, false);
    auto const endpoint = box->itemData (index, Qt::UserRole).toString ();
    if (endpoint.isEmpty ()) return;

    auto const text = rigctld_operator_text_;  // a copy: it follows the box
    if (in_list || box->itemText (index).compare (text, Qt::CaseInsensitive))
      {
        box->setEditText (endpoint);
        return;
      }
    {
      QSignalBlocker signals_blocker {box};
      box->setCurrentIndex (-1);
    }
    box->setEditText (text);
  });
  connect (ui_->CAT_port_combo_box->lineEdit (), &QLineEdit::editingFinished,
           this, [this] { update_network_credentials (true); });
  connect (ui_->CAT_port_combo_box, QOverload<int>::of (&QComboBox::activated),
           this, [this] { update_network_credentials (true); });

  ui_->CAT_port_combo_box->setAccessibleName (tr ("CAT control port"));
  ui_->CAT_serial_baud_combo_box->setAccessibleName (tr ("CAT baud rate"));
  ui_->CAT_default_bit_radio_button->setAccessibleName (tr ("Default CAT data bits"));
  ui_->CAT_7_bit_radio_button->setAccessibleName (tr ("Seven CAT data bits"));
  ui_->CAT_8_bit_radio_button->setAccessibleName (tr ("Eight CAT data bits"));
  ui_->CAT_default_stop_bit_radio_button->setAccessibleName (tr ("Default CAT stop bits"));
  ui_->CAT_one_stop_bit_radio_button->setAccessibleName (tr ("One CAT stop bit"));
  ui_->CAT_two_stop_bit_radio_button->setAccessibleName (tr ("Two CAT stop bits"));
  ui_->CAT_handshake_default_radio_button->setAccessibleName (tr ("Default CAT handshake"));
  ui_->CAT_handshake_none_radio_button->setAccessibleName (tr ("No CAT handshake"));
  ui_->CAT_handshake_xon_radio_button->setAccessibleName (tr ("XON/XOFF CAT handshake"));
  ui_->CAT_handshake_hardware_radio_button->setAccessibleName (tr ("Hardware CAT handshake"));
  ui_->force_DTR_combo_box->setAccessibleName (tr ("Force DTR control line"));
  ui_->force_RTS_combo_box->setAccessibleName (tr ("Force RTS control line"));
  ui_->PTT_VOX_radio_button->setAccessibleName (tr ("VOX PTT method"));
  ui_->PTT_DTR_radio_button->setAccessibleName (tr ("DTR PTT method"));
  ui_->PTT_CAT_radio_button->setAccessibleName (tr ("CAT PTT method"));
  ui_->PTT_RTS_radio_button->setAccessibleName (tr ("RTS PTT method"));
  ui_->PTT_port_combo_box->setAccessibleName (tr ("PTT control port"));
  ui_->TX_source_data_radio_button->setAccessibleName (tr ("Rear or data transmit audio source"));
  ui_->TX_source_mic_radio_button->setAccessibleName (tr ("Front or mic transmit audio source"));
  ui_->mode_none_radio_button->setAccessibleName (tr ("No radio mode control"));
  ui_->mode_USB_radio_button->setAccessibleName (tr ("USB radio mode"));
  ui_->mode_data_radio_button->setAccessibleName (tr ("Data or packet radio mode"));
  ui_->split_none_radio_button->setAccessibleName (tr ("No split operation"));
  ui_->split_rig_radio_button->setAccessibleName (tr ("Rig split operation"));
  ui_->split_emulate_radio_button->setAccessibleName (tr ("Fake It split operation"));
  ui_->CAT_poll_interval_spin_box->setAccessibleName (tr ("CAT poll interval"));
  ui_->footswitch_group_box->setAccessibleName (tr ("Footswitch T/R"));
  ui_->footswitch_enable_check_box->setAccessibleName (tr ("Use footswitch"));
  ui_->footswitch_port_combo_box->setAccessibleName (tr ("Footswitch port"));
  ui_->footswitch_pin_combo_box->setAccessibleName (tr ("Footswitch input line"));
  ui_->calibration_slope_ppm_spin_box->setAccessibleName (tr ("Frequency calibration slope"));
  ui_->calibration_intercept_spin_box->setAccessibleName (tr ("Frequency calibration intercept"));
  ui_->frequencies_table_view->setAccessibleName (tr ("Working frequencies table"));
  suggestions_notice_ = new QFrame {ui_->frequencies_tab};
  suggestions_notice_->setFrameShape (QFrame::StyledPanel);
  auto * suggestions_notice_layout = new QHBoxLayout {suggestions_notice_};
  suggestions_notice_label_ = new QLabel {suggestions_notice_};
  suggestions_notice_label_->setWordWrap (true);
  suggestions_browse_button_ = new QPushButton {tr ("Browse suggestions..."), suggestions_notice_};
  suggestions_dismiss_button_ = new QPushButton {tr ("Dismiss"), suggestions_notice_};
  suggestions_notice_layout->addWidget (suggestions_notice_label_, 1);
  suggestions_notice_layout->addWidget (suggestions_browse_button_);
  suggestions_notice_layout->addWidget (suggestions_dismiss_button_);
  ui_->horizontalLayout->insertWidget (0, suggestions_notice_);
  suggestions_notice_->hide ();
  connect (suggestions_browse_button_, &QPushButton::clicked,
           this, &Configuration::impl::show_suggested_frequencies);
  connect (suggestions_dismiss_button_, &QPushButton::clicked,
           this, &Configuration::impl::dismiss_suggestions);
  simple_decode_settings_ = new SimpleDecodeSettingsWidget {
    next_builtin_rules_, enabled_custom_rule_count (next_decode_rules_),
    ui_->pbAlerts->isChecked (), next_decoded_text_font_,
    [this] { return country_abbreviated_names (ui_->include_WAE_check_box->isChecked ()); },
    decode_rule_profile_.imported_paused_ignore_entries > 0, true, ui_->decode_rules_editor_host,
    [this] (QString const& token) { return is_known_dxcc_prefix (token, ui_->include_WAE_check_box->isChecked ()); }};
  ui_->decode_rules_editor_host_layout->addWidget (simple_decode_settings_, 1);
  connect (simple_decode_settings_, &SimpleDecodeSettingsWidget::openAdvancedRulesRequested, this, [this] {
    auto staged_builtins = simple_decode_settings_->builtins ();
    if (open_staged_advanced_rules (this, next_decode_rules_, staged_builtins, ui_->pbAlerts->isChecked (),
                                    next_decoded_text_font_, QStringLiteral ("Configuration/window/settingsPreview")))
      {
        next_builtin_rules_ = staged_builtins;
        simple_decode_settings_->reset (next_builtin_rules_, enabled_custom_rule_count (next_decode_rules_),
                                        ui_->pbAlerts->isChecked (), next_decoded_text_font_,
                                        decode_rule_profile_.imported_paused_ignore_entries > 0);
      }
  });
  connect (simple_decode_settings_, &SimpleDecodeSettingsWidget::openLogbookTabRequested, this, [this] {
    ui_->configuration_tabs->setCurrentWidget (ui_->colors_tab);
  });
  connect (simple_decode_settings_, &SimpleDecodeSettingsWidget::openAdvancedTabRequested, this, [this] {
    ui_->configuration_tabs->setCurrentWidget (ui_->advanced_tab);
  });
  connect (ui_->decode_rules_recover_button, &QPushButton::clicked, this, &Configuration::impl::recover_decode_rules);
  connect (ui_->pbAlerts, &QPushButton::toggled, this, [this] (bool checked) {
    if (simple_decode_settings_) simple_decode_settings_->set_audio_enabled (checked);
    update_alert_audio_status ();
  });
  ui_->alert_audio_conflict_widget->hide ();
  default_output_channel_tooltip_ = ui_->sound_output_channel_combo_box->toolTip ();
  ui_->sound_output_channel_warning_label->hide ();
  connect (ui_->open_alert_audio_button, &QPushButton::clicked, self_, &Configuration::select_alert_output);
  ui_->manage_alert_sounds->setAccessibleDescription (tr ("Preview alerts and assign your own WAV files."));
  ui_->stations_table_view->setAccessibleName (tr ("Station information table"));
  ui_->history_sources_push_button->setAccessibleName (tr ("Manage worked-before history sources"));
  ui_->worked_before_status_line_edit->setAccessibleName (tr ("Worked-before history loading status"));
  ui_->worked_before_status_line_edit->setAccessibleDescription (tr ("Last scan result. Open History sources for source paths and error details."));

  register_settings_focus_page (ui_->general_tab, {
    ui_->callsign_line_edit,
    ui_->grid_line_edit,
    ui_->use_dynamic_grid,
    ui_->region_combo_box,
    ui_->type_2_msg_gen_combo_box,
    ui_->decodes_from_top_check_box,
    ui_->insert_blank_check_box,
    ui_->cb_detailed_blank_line,
    ui_->miles_check_box,
    ui_->font_push_button,
    ui_->TX_messages_check_box,
    ui_->decoded_text_font_push_button,
    ui_->DXCC_check_box,
    ui_->ppfx_check_box,
    ui_->show_country_names_check_box,
    ui_->interface_theme_combo_box,
    ui_->language_combo_box,
    ui_->monitor_off_check_box,
    ui_->enable_VHF_features_check_box,
    ui_->repeat_Tx_check_box,
    ui_->repeat_Tx_limit_spin_box,
    ui_->monitor_last_used_check_box,
    ui_->tx_frequency_corrections_check_box,
    ui_->auto_astro_check_box,
    ui_->quick_call_check_box,
    ui_->decode_at_52s_check_box,
    ui_->kHz_without_k_check_box,
    ui_->disable_TX_on_73_check_box,
    ui_->single_decode_check_box,
    ui_->progress_bar_check_box,
    ui_->force_call_1st_check_box,
    ui_->CW_id_after_73_check_box,
    ui_->CW_id_interval_spin_box,
    ui_->alternate_bindings_check_box,
    ui_->tune_watchdog_check_box,
    ui_->tune_watchdog_spin_box,
    ui_->tx_watchdog_spin_box,
    ui_->Map_Grid_to_State,
    ui_->cbEraseBandActivity,
    ui_->alternate_erase_button_check_box,
    ui_->Map_All_Messages,
    ui_->cbRxToTxAfterQSO,
    ui_->enable_Wait_features_check_box,
    ui_->cbClearDXcall,
    ui_->cbClearDXgrid,
    ui_->disable_button_coloring_check_box,
    ui_->cb_showDistance,
    ui_->cb_showAzimuth,
    ui_->cb_Align,
    ui_->align_spin_box,
    ui_->align_spin_box2,
#if WSJT_ENABLE_UPDATE_CHECK
    ui_->auto_update_check_box,
    ui_->update_channel_combo_box,
#endif
  });

  register_settings_focus_page (ui_->radio_tab, {
    ui_->rig_combo_box,
    ui_->CAT_poll_interval_spin_box,
    ui_->CAT_port_combo_box,
    ui_->network_username_line_edit,
    ui_->network_password_line_edit,
    ui_->remember_network_password_check_box,
    ui_->CAT_serial_baud_combo_box,
    ui_->CAT_default_bit_radio_button,
    ui_->CAT_7_bit_radio_button,
    ui_->CAT_8_bit_radio_button,
    ui_->CAT_default_stop_bit_radio_button,
    ui_->CAT_one_stop_bit_radio_button,
    ui_->CAT_two_stop_bit_radio_button,
    ui_->CAT_handshake_default_radio_button,
    ui_->CAT_handshake_none_radio_button,
    ui_->CAT_handshake_xon_radio_button,
    ui_->CAT_handshake_hardware_radio_button,
    ui_->force_DTR_combo_box,
    ui_->force_RTS_combo_box,
    ui_->PTT_VOX_radio_button,
    ui_->PTT_DTR_radio_button,
    ui_->PTT_CAT_radio_button,
    ui_->PTT_RTS_radio_button,
    ui_->PTT_port_combo_box,
    ui_->footswitch_enable_check_box,
    ui_->footswitch_port_combo_box,
    ui_->footswitch_pin_combo_box,
    ui_->TX_source_data_radio_button,
    ui_->TX_source_mic_radio_button,
    ui_->mode_none_radio_button,
    ui_->mode_USB_radio_button,
    ui_->mode_data_radio_button,
    ui_->split_none_radio_button,
    ui_->split_rig_radio_button,
    ui_->split_emulate_radio_button,
    ui_->test_CAT_push_button,
    ui_->test_PTT_push_button,
    ui_->rbHamlib64,
    ui_->rbHamlib32,
    ui_->hamlib_download_button,
    ui_->revert_update_button,
    ui_->PWR_and_SWR_check_box,
    ui_->check_SWR_check_box,
  });

  register_settings_focus_page (ui_->audio_tab, {
    ui_->sound_input_combo_box,
    ui_->sound_input_channel_combo_box,
    ui_->sound_output_combo_box,
    ui_->sound_output_channel_combo_box,
    ui_->open_alert_audio_button,
    ui_->refresh_push_button,
    ui_->tci_audio_check_box,
    ui_->TCI_spin_box,
    ui_->hamlib_audio_rx_check_box,
    ui_->hamlib_audio_tx_check_box,
    ui_->hamlib_audio_rx_attenuation_spin_box,
    ui_->cbSortAlphabetically,
    ui_->cbHideCARD,
    ui_->save_path_select_push_button,
    ui_->azel_path_select_push_button,
    ui_->checkBoxAzElExtraLines,
    ui_->checkBoxPwrBandTxMemory,
    ui_->checkBoxPwrBandTuneMemory,
  });

  register_settings_focus_page (ui_->tx_macros_tab, {
    ui_->add_macro_line_edit,
    ui_->add_macro_push_button,
    ui_->delete_macro_push_button,
    ui_->move_macro_up_push_button,
    ui_->move_macro_down_push_button,
    ui_->macros_list_view,
  });

  register_settings_focus_page (ui_->reporting_tab, {
    ui_->psk_reporter_check_box,
    ui_->psk_reporter_tcpip_check_box,
    ui_->udp_server_line_edit,
    ui_->udp_server_port_spin_box,
    ui_->udp_interfaces_combo_box,
    ui_->udp_TTL_spin_box,
    ui_->accept_udp_requests_check_box,
    ui_->udpWindowToFront,
    ui_->udpWindowRestore,
    ui_->enable_n1mm_broadcast_check_box,
    ui_->n1mm_server_name_line_edit,
    ui_->n1mm_server_port_spin_box,
    ui_->cbCloudlog,
    ui_->leCloudlogApiUrl,
    ui_->leCloudlogApiKey,
    ui_->cbCloudlogStationProfile,
    ui_->pbTestCloudlog,
    ui_->cbCloudlogRadio,
    ui_->leCloudlogRadioName,
    ui_->cbEQSL,
    ui_->eqsluser_edit,
    ui_->eqslpasswd_edit,
    ui_->eqslnick_edit,
  });

  register_settings_focus_page (ui_->frequencies_tab, {
    ui_->calibration_slope_ppm_spin_box,
    ui_->calibration_intercept_spin_box,
    suggestions_browse_button_,
    suggestions_dismiss_button_,
    ui_->frequencies_actions_tool_button,
    ui_->frequencies_table_view,
    ui_->stations_actions_tool_button,
    ui_->stations_table_view,
  });

  register_settings_focus_page (ui_->colors_tab, {
    ui_->prompt_to_log_check_box,
    ui_->opCallEntry,
    ui_->cbAutoLog,
    ui_->cbContestingOnly,
    ui_->cbZZ00,
    ui_->cbLog4digitGrids,
    ui_->log_as_RTTY_check_box,
    ui_->report_in_comments_check_box,
    ui_->specOp_in_comments_check_box,
    ui_->history_sources_push_button,
    ui_->rescan_log_push_button,
    ui_->worked_before_status_line_edit,
    ui_->highlight_by_mode_check_box,
    ui_->only_fields_check_box,
    ui_->include_WAE_check_box,
    ui_->highlight_73_check_box,
    ui_->LotW_CSV_URL_line_edit,
    ui_->LotW_CSV_fetch_push_button,
    ui_->LotW_days_since_upload_spin_box,
  });

  register_settings_focus_page (ui_->advanced_tab, {
    ui_->sbNtrials,
    ui_->sbAggressive,
    ui_->cbTwoPass,
    ui_->sbDegrade,
    ui_->sbBandwidth,
    ui_->sbTxDelay,
    ui_->cbx2ToneSpacing,
    ui_->cbx4ToneSpacing,
    ui_->rbLowSidelobes,
    ui_->rbMaxSensitivity,
    ui_->best_sp_new_dxcc_check_box,
    ui_->best_sp_new_call_on_band_check_box,
    ui_->cbSpecialOpActivity,
    ui_->rbFox,
    ui_->cbSuperFox,
    ui_->rbHound,
    ui_->cbOTP,
    ui_->OTPSeed,
    ui_->sbOTPinterval,
    ui_->cbShowOTP,
    ui_->OTPUrl,
    ui_->rbNA_VHF_Contest,
    ui_->cb_NCCC_Sprint,
    ui_->rbField_Day,
    ui_->Field_Day_Exchange,
    ui_->rbEU_VHF_Contest,
    ui_->rbRTTY_Roundup,
    ui_->RTTY_Exchange,
    ui_->rbWW_DIGI,
    ui_->rbARRL_Digi,
    ui_->rbQ65pileup,
    ui_->cbContestName,
    ui_->Contest_Name,
    ui_->CTY_download_button,
    ui_->CALL3_download_button,
    ui_->CALL3_EME_download_button,
  });

  auto update_visibility_when_toggled = [this] (QAbstractButton *button) {
    connect (button, &QAbstractButton::toggled, this, &Configuration::impl::check_visibility);
  };
  update_visibility_when_toggled (ui_->cbSpecialOpActivity);
  update_visibility_when_toggled (ui_->rbFox);
  update_visibility_when_toggled (ui_->rbHound);
  update_visibility_when_toggled (ui_->rbNA_VHF_Contest);
  update_visibility_when_toggled (ui_->rbEU_VHF_Contest);
  update_visibility_when_toggled (ui_->rbField_Day);
  update_visibility_when_toggled (ui_->rbRTTY_Roundup);
  update_visibility_when_toggled (ui_->rbWW_DIGI);
  update_visibility_when_toggled (ui_->rbARRL_Digi);
  update_visibility_when_toggled (ui_->rbQ65pileup);
  update_visibility_when_toggled (ui_->cbOTP);
  update_visibility_when_toggled (ui_->cbContestName);

  {
    PerformanceTrace::Phase data_directories {"configuration.data_directories"};
    // Make sure the default save directory exists
    QString save_dir {"save"};
    default_save_directory_ = writeable_data_dir_;
    default_azel_directory_ = writeable_data_dir_;
    if (!default_save_directory_.mkpath (save_dir) || !default_save_directory_.cd (save_dir))
      {
        if (ApplicationPaths::managed ()) throw std::runtime_error {"Cannot create test save directory"};
        MessageBox::critical_message (this, tr ("Failed to create save directory"),
                                      tr ("path: \"%1\%")
                                      .arg (default_save_directory_.absoluteFilePath (save_dir)));
        throw std::runtime_error {"Failed to create save directory"};
      }

    // we now have a deafult save path that exists

    // make sure samples directory exists
    QString samples_dir {"samples"};
    if (!default_save_directory_.mkpath (samples_dir))
      {
        if (ApplicationPaths::managed ()) throw std::runtime_error {"Cannot create test samples directory"};
        MessageBox::critical_message (this, tr ("Failed to create samples directory"),
                                      tr ("path: \"%1\"")
                                      .arg (default_save_directory_.absoluteFilePath (samples_dir)));
        throw std::runtime_error {"Failed to create samples directory"};
      }

    // copy in any new sample files to the sample directory
    QDir dest_dir {default_save_directory_};
    dest_dir.cd (samples_dir);
    
    QDir source_dir {":/" + samples_dir};
    source_dir.cd (save_dir);
    source_dir.cd (samples_dir);
    auto list = source_dir.entryInfoList (QStringList {{"*.wav"}}, QDir::Files | QDir::Readable);
    Q_FOREACH (auto const& item, list)
      {
        if (!dest_dir.exists (item.fileName ()))
          {
            QFile file {item.absoluteFilePath ()};
            file.copy (dest_dir.absoluteFilePath (item.fileName ()));
          }
      }
  }

  // this must be done after the default paths above are set
  {
    PerformanceTrace::Phase settings_read {"configuration.settings_read"};
    read_settings ();
  }
  {
    SettingsGroup g {settings_, "Configuration"};
    suggestion_notice_state_ = FrequencySuggestions::NoticeState {
      settings_->value ("SeenSuggestedFrequencyKeys").toStringList (),
      settings_->contains ("SeenSuggestedFrequencyKeys")};
  }

  // Rig validation can uncheck an unsupported route during the same toggled signal.
  connect (ui_->hamlib_audio_rx_check_box, &QCheckBox::toggled, this, [this] {
      ui_->hamlib_audio_rx_attenuation_spin_box->setEnabled (ui_->hamlib_audio_rx_check_box->isChecked ()
                                                             || radio_iq_rig_);
    });
  connect (ui_->hamlib_audio_tx_check_box, &QCheckBox::toggled, this, [this] {
      ui_->sound_output_combo_box->setEnabled (!ui_->hamlib_audio_tx_check_box->isChecked ());
      update_output_channel_status ();
      update_alert_audio_status ();
    });
  connect (ui_->tci_audio_check_box, &QCheckBox::toggled, this, [this] {
      update_output_channel_status ();
      update_alert_audio_status ();
    });
  connect (ui_->sound_output_channel_combo_box, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] {
      update_output_channel_status ();
    });

  // set up dynamic loading of audio devices
  connect (ui_->sound_input_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      load_audio_devices (AudioDirection::Input, ui_->sound_input_combo_box, &next_audio_input_device_);
      update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);
      ui_->sound_input_channel_combo_box->setCurrentIndex (next_audio_input_channel_);
      QGuiApplication::restoreOverrideCursor ();
    });
  connect (ui_->sound_output_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      QSignalBlocker block {ui_->sound_output_combo_box};
      load_audio_devices (AudioDirection::Output, ui_->sound_output_combo_box, &next_audio_output_device_);
      block.unblock ();
      restore_output_audio_channel (next_audio_output_channel_);
      update_alert_audio_status ();
      QGuiApplication::restoreOverrideCursor ();
    });
  connect (ui_->alert_sound_output_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      load_alert_audio_devices ();
      QGuiApplication::restoreOverrideCursor ();
    });
  connect (ui_->alert_sound_output_combo_box, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] {
      update_alert_audio_status ();
    });
  connect (ui_->alert_sound_output_combo_box, &LazyFillComboBox::popup_hidden,
           this, &Configuration::impl::update_alert_audio_status);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  connect (new QMediaDevices {this}, &QMediaDevices::audioOutputsChanged, this, [this] {
    checked_alert_output ();
    if (isVisible ()) update_alert_audio_status ();
  });
#endif

  // A radio IQ rig receives from its IQ stream only: set_rig_invariants keeps radio IQ checked and
  // Hamlib audio Rx unchecked for it on every toggle of the Hamlib audio boxes, so a request to check
  // Rx is reverted and does not clear radio IQ. These rules cover the toggles made while the models
  // are being initialized, when set_rig_invariants returns early. Hamlib audio Tx is not a receive
  // path and is not affected.
  connect (ui_->iq_audio_check_box, &QCheckBox::toggled, this, [this] (bool checked) {
      if (checked && radio_iq_rig_)
        ui_->hamlib_audio_rx_check_box->setChecked (false);
    });
  connect (ui_->hamlib_audio_rx_check_box, &QCheckBox::toggled, this, [this] {
      if (ui_->hamlib_audio_rx_check_box->isChecked () && radio_iq_rig_)
        ui_->iq_audio_check_box->setChecked (false);
    });

  // set up dynamic loading of network interfaces
  connect (ui_->udp_interfaces_combo_box, &LazyFillComboBox::about_to_show_popup, [this] () {
      QGuiApplication::setOverrideCursor (QCursor {Qt::WaitCursor});
      load_network_interfaces (ui_->udp_interfaces_combo_box, udp_interface_names_);
      QGuiApplication::restoreOverrideCursor ();
    });
  connect (ui_->udp_interfaces_combo_box, &QComboBox::currentTextChanged, this, &Configuration::impl::validate_network_interfaces);

  // set up LoTW users CSV file fetching
  connect (&lotw_users_, &LotWUsers::load_finished, [this] () {
    ui_->LotW_CSV_fetch_push_button->setEnabled (true);
  });

  connect(&lotw_users_, &LotWUsers::progress, [this] (QString const& msg) {
      ui_->LotW_CSV_status_label->setText(msg);
  });

  lotw_users_.set_local_file_path (writeable_data_dir_.absoluteFilePath ("lotw-user-activity.csv"));

  connect (&cloudlog_, &Cloudlog::connection_check_finished, this, &Configuration::impl::handle_cloudlog_connection_check_result);

  //
  // validation
  //
  ui_->callsign_line_edit->setValidator (new CallsignValidator {this});
  ui_->grid_line_edit->setValidator (new MaidenheadLocatorValidator {this});
  auto latitude_validator = new QDoubleValidator {-90.0, 90.0, 8, this};
  latitude_validator->setNotation (QDoubleValidator::StandardNotation);
  latitude_validator->setLocale (QLocale::c ());
  ui_->latitude_line_edit->setValidator (latitude_validator);
  auto longitude_validator = new QDoubleValidator {-180.0, 180.0, 8, this};
  longitude_validator->setNotation (QDoubleValidator::StandardNotation);
  longitude_validator->setLocale (QLocale::c ());
  ui_->longitude_line_edit->setValidator (longitude_validator);

  auto location_enter_filter = new LocationLineEditEnterFilter {this};
  ui_->grid_line_edit->installEventFilter (location_enter_filter);
  ui_->latitude_line_edit->installEventFilter (location_enter_filter);
  ui_->longitude_line_edit->installEventFilter (location_enter_filter);
  // My Grid is only checked once editing is finished (see
  // on_grid_line_edit_editingFinished), since a partly typed locator
  // would briefly make grid-derived coordinates look user-entered.
  for (auto edit : {ui_->latitude_line_edit, ui_->longitude_line_edit})
    {
      connect (edit, &QLineEdit::textChanged, this, &Configuration::impl::update_home_coordinates_style);
    }

  ui_->add_macro_line_edit->setValidator (new QRegularExpressionValidator {message_alphabet, this});
  ui_->Field_Day_Exchange->setValidator (new QRegularExpressionValidator {field_day_exchange_re, this});
  ui_->RTTY_Exchange->setValidator (new QRegularExpressionValidator {RTTY_roundup_exchange_re, this});
  QRegularExpression b32(QString("(^[") + QString(BASE32_CHARSET)+QString(BASE32_CHARSET).toLower() + QString("]{16}$)|(^$)"));
  ui_->OTPSeed->setValidator(new QRegularExpressionValidator(b32, this));

  //
  // assign ids to radio buttons
  //
  ui_->CAT_data_bits_button_group->setId (ui_->CAT_default_bit_radio_button, TransceiverFactory::default_data_bits);
  ui_->CAT_data_bits_button_group->setId (ui_->CAT_7_bit_radio_button, TransceiverFactory::seven_data_bits);
  ui_->CAT_data_bits_button_group->setId (ui_->CAT_8_bit_radio_button, TransceiverFactory::eight_data_bits);

  ui_->CAT_stop_bits_button_group->setId (ui_->CAT_default_stop_bit_radio_button, TransceiverFactory::default_stop_bits);
  ui_->CAT_stop_bits_button_group->setId (ui_->CAT_one_stop_bit_radio_button, TransceiverFactory::one_stop_bit);
  ui_->CAT_stop_bits_button_group->setId (ui_->CAT_two_stop_bit_radio_button, TransceiverFactory::two_stop_bits);

  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_default_radio_button, TransceiverFactory::handshake_default);
  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_none_radio_button, TransceiverFactory::handshake_none);
  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_xon_radio_button, TransceiverFactory::handshake_XonXoff);
  ui_->CAT_handshake_button_group->setId (ui_->CAT_handshake_hardware_radio_button, TransceiverFactory::handshake_hardware);

  ui_->PTT_method_button_group->setId (ui_->PTT_VOX_radio_button, TransceiverFactory::PTT_method_VOX);
  ui_->PTT_method_button_group->setId (ui_->PTT_CAT_radio_button, TransceiverFactory::PTT_method_CAT);
  ui_->PTT_method_button_group->setId (ui_->PTT_DTR_radio_button, TransceiverFactory::PTT_method_DTR);
  ui_->PTT_method_button_group->setId (ui_->PTT_RTS_radio_button, TransceiverFactory::PTT_method_RTS);

  ui_->TX_audio_source_button_group->setId (ui_->TX_source_mic_radio_button, TransceiverFactory::TX_audio_source_front);
  ui_->TX_audio_source_button_group->setId (ui_->TX_source_data_radio_button, TransceiverFactory::TX_audio_source_rear);

  ui_->TX_mode_button_group->setId (ui_->mode_none_radio_button, data_mode_none);
  ui_->TX_mode_button_group->setId (ui_->mode_USB_radio_button, data_mode_USB);
  ui_->TX_mode_button_group->setId (ui_->mode_data_radio_button, data_mode_data);

  ui_->split_mode_button_group->setId (ui_->split_none_radio_button, TransceiverFactory::split_mode_none);
  ui_->split_mode_button_group->setId (ui_->split_rig_radio_button, TransceiverFactory::split_mode_rig);
  ui_->split_mode_button_group->setId (ui_->split_emulate_radio_button, TransceiverFactory::split_mode_emulate);

  ui_->special_op_activity_button_group->setId (ui_->rbNA_VHF_Contest, static_cast<int> (SpecialOperatingActivity::NA_VHF));
  ui_->special_op_activity_button_group->setId (ui_->rbEU_VHF_Contest, static_cast<int> (SpecialOperatingActivity::EU_VHF));
  ui_->special_op_activity_button_group->setId (ui_->rbField_Day, static_cast<int> (SpecialOperatingActivity::FIELD_DAY));
  ui_->special_op_activity_button_group->setId (ui_->rbRTTY_Roundup, static_cast<int> (SpecialOperatingActivity::RTTY));
  ui_->special_op_activity_button_group->setId (ui_->rbWW_DIGI, static_cast<int> (SpecialOperatingActivity::WW_DIGI));
  ui_->special_op_activity_button_group->setId (ui_->rbARRL_Digi, static_cast<int> (SpecialOperatingActivity::ARRL_DIGI));
  ui_->special_op_activity_button_group->setId (ui_->rbFox, static_cast<int> (SpecialOperatingActivity::FOX));
  ui_->special_op_activity_button_group->setId (ui_->rbHound, static_cast<int> (SpecialOperatingActivity::HOUND));
  ui_->special_op_activity_button_group->setId (ui_->rbQ65pileup, static_cast<int> (SpecialOperatingActivity::Q65_PILEUP));

  //
  // setup PTT port combo box drop down content
  //
  auto const startup_ports = [this] {
    PerformanceTrace::Phase serial_ports {"configuration.serial_ports"};
    return available_serial_ports ();
  } ();
  fill_port_combo_box (ui_->PTT_port_combo_box, startup_ports);
  ui_->PTT_port_combo_box->addItem ("CAT");
  ui_->PTT_port_combo_box->setItemData (ui_->PTT_port_combo_box->count () - 1, "Delegate to proxy CAT service", Qt::ToolTipRole);

  //
  // the Tx-until-73 time limit only matters while that option is on
  //
  connect (ui_->repeat_Tx_check_box, &QCheckBox::toggled,
           ui_->repeat_Tx_limit_spin_box, &QWidget::setEnabled);

  //
  // setup footswitch port and input pin combo boxes
  //
  fill_port_combo_box (ui_->footswitch_port_combo_box, startup_ports);
  ui_->footswitch_pin_combo_box->addItems ({"CTS", "DSR", "DCD", "RI"});
  connect (ui_->footswitch_enable_check_box, &QCheckBox::toggled,
           this, &Configuration::impl::update_footswitch_controls);

  //
  // setup hooks to keep audio channels aligned with devices
  //
  {
    using namespace std;
    using namespace std::placeholders;

    function<void (int)> cb (bind (&Configuration::impl::update_audio_channels, this, ui_->sound_input_combo_box, _1, ui_->sound_input_channel_combo_box, false));
    connect (ui_->sound_input_combo_box, static_cast<void (QComboBox::*)(int)> (&QComboBox::currentIndexChanged), cb);
    cb = bind (&Configuration::impl::update_audio_channels, this, ui_->sound_output_combo_box, _1, ui_->sound_output_channel_combo_box, true);
    connect (ui_->sound_output_combo_box, static_cast<void (QComboBox::*)(int)> (&QComboBox::currentIndexChanged), cb);
    connect (ui_->sound_output_combo_box, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] {
      update_alert_audio_status ();
    });
  }

  //
  // setup macros list view
  //
  ui_->macros_list_view->setModel (&next_macros_);
  ui_->macros_list_view->setItemDelegate (new MessageItemDelegate {this});
  ui_->macros_list_view->setTabKeyNavigation (false);

  macro_delete_action_ = new QAction {tr ("&Delete"), ui_->macros_list_view};
  ui_->macros_list_view->insertAction (nullptr, macro_delete_action_);
  connect (macro_delete_action_, &QAction::triggered, this, &Configuration::impl::delete_macro);

  // setup IARU region combo box model
  ui_->region_combo_box->setModel (&regions_);

  //
  // setup working frequencies table model & view
  //
  frequencies_.sort (FrequencyList_v2_101::frequency_column);

  ui_->frequencies_table_view->setModel (&next_frequencies_);
  connect (&next_frequencies_, &QAbstractItemModel::dataChanged,
           this, [this] { refresh_suggestion_notice (); });
  connect (&next_frequencies_, &QAbstractItemModel::rowsInserted,
           this, [this] { refresh_suggestion_notice (); });
  connect (&next_frequencies_, &QAbstractItemModel::rowsRemoved,
           this, [this] { refresh_suggestion_notice (); });
  connect (&next_frequencies_, &QAbstractItemModel::modelReset,
           this, [this] { refresh_suggestion_notice (); });
  ui_->frequencies_tab->installEventFilter (this);
  ui_->frequencies_table_view->setTabKeyNavigation (false);
  ui_->frequencies_table_view->horizontalHeader ()->setSectionResizeMode (QHeaderView::Fixed);

  ui_->frequencies_table_view->horizontalHeader ()->setResizeContentsPrecision (0);
  ui_->frequencies_table_view->horizontalHeader ()->moveSection(8, 3); // swap preferred to be in front of description
  ui_->frequencies_table_view->verticalHeader ()->setSectionResizeMode (QHeaderView::Fixed);
  ui_->frequencies_table_view->verticalHeader ()->setResizeContentsPrecision (0);
  ui_->frequencies_table_view->sortByColumn (FrequencyList_v2_101::frequency_column, Qt::AscendingOrder);
  ui_->frequencies_table_view->setColumnHidden (FrequencyList_v2_101::frequency_mhz_column, true);
  ui_->frequencies_table_view->setColumnHidden (FrequencyList_v2_101::source_column, true);

  // delegates
  ui_->frequencies_table_view->setItemDelegateForColumn (FrequencyList_v2_101::frequency_column, new FrequencyDelegate {this});
  ui_->frequencies_table_view->setItemDelegateForColumn (FrequencyList_v2_101::region_column, new ForeignKeyDelegate {&regions_, 0, this});
  ui_->frequencies_table_view->setItemDelegateForColumn (FrequencyList_v2_101::mode_column, new ForeignKeyDelegate {&modes_, 0, this});

  // actions
  frequency_delete_action_ = new QAction {tr ("&Delete"), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, frequency_delete_action_);
  connect (frequency_delete_action_, &QAction::triggered, this, &Configuration::impl::delete_frequencies);

  frequency_insert_action_ = new QAction {tr ("&Insert ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, frequency_insert_action_);
  connect (frequency_insert_action_, &QAction::triggered, this, &Configuration::impl::insert_frequency);

  suggested_frequencies_action_ = new QAction {tr ("Add suggested frequencies ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, suggested_frequencies_action_);
  connect (suggested_frequencies_action_, &QAction::triggered,
           this, &Configuration::impl::show_suggested_frequencies);

  load_frequencies_action_ = new QAction {tr ("&Load ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, load_frequencies_action_);
  connect (load_frequencies_action_, &QAction::triggered, this, &Configuration::impl::load_frequencies);

  save_frequencies_action_ = new QAction {tr ("&Save as ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, save_frequencies_action_);
  connect (save_frequencies_action_, &QAction::triggered, this, &Configuration::impl::save_frequencies);

  merge_frequencies_action_ = new QAction {tr ("&Merge ..."), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, merge_frequencies_action_);
  connect (merge_frequencies_action_, &QAction::triggered, this, &Configuration::impl::merge_frequencies);

  reset_frequencies_action_ = new QAction {tr ("&Reset"), ui_->frequencies_table_view};
  ui_->frequencies_table_view->insertAction (nullptr, reset_frequencies_action_);
  connect (reset_frequencies_action_, &QAction::triggered, this, &Configuration::impl::reset_frequencies);

  auto frequencies_actions_menu = new QMenu {ui_->frequencies_actions_tool_button};
  frequencies_actions_menu->addAction (frequency_insert_action_);
  frequencies_actions_menu->addAction (frequency_delete_action_);
  frequencies_actions_menu->addSeparator ();
  frequencies_actions_menu->addAction (suggested_frequencies_action_);
  frequencies_actions_menu->addAction (load_frequencies_action_);
  frequencies_actions_menu->addAction (save_frequencies_action_);
  frequencies_actions_menu->addAction (merge_frequencies_action_);
  frequencies_actions_menu->addSeparator ();
  frequencies_actions_menu->addAction (reset_frequencies_action_);
  ui_->frequencies_actions_tool_button->setMenu (frequencies_actions_menu);

  //
  // setup stations table model & view
  //
  stations_.sort (StationList::band_column);
  ui_->stations_table_view->setModel (&next_stations_);
  ui_->stations_table_view->setTabKeyNavigation (false);
  ui_->stations_table_view->horizontalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  ui_->stations_table_view->horizontalHeader ()->setResizeContentsPrecision (0);
  ui_->stations_table_view->verticalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  ui_->stations_table_view->verticalHeader ()->setResizeContentsPrecision (0);
  ui_->stations_table_view->sortByColumn (StationList::band_column, Qt::AscendingOrder);

  // stations delegates
  ui_->stations_table_view->setItemDelegateForColumn (StationList::offset_column, new FrequencyDeltaDelegate {this});
  ui_->stations_table_view->setItemDelegateForColumn (StationList::band_column, new ForeignKeyDelegate {&bands_, &next_stations_, 0, StationList::band_column, this});

  // stations actions
  ui_->stations_table_view->addAction (&station_delete_action_);
  connect (&station_delete_action_, &QAction::triggered, this, &Configuration::impl::delete_stations);

  ui_->stations_table_view->addAction (&station_insert_action_);
  connect (&station_insert_action_, &QAction::triggered, this, &Configuration::impl::insert_station);

  auto stations_actions_menu = new QMenu {ui_->stations_actions_tool_button};
  stations_actions_menu->addAction (&station_insert_action_);
  stations_actions_menu->addAction (&station_delete_action_);
  ui_->stations_actions_tool_button->setMenu (stations_actions_menu);

  {
    PerformanceTrace::Phase rig_models {"configuration.rig_models"};
    populate_rig_selector (*ui_->rig_combo_box, transceiver_factory_.supported_transceivers (), rig_params_.rig_name);
  }
  apply_rig_power_restrictions ();
  connect (ui_->rig_combo_box, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] {
    rigctld_browsing_failed_ = false;
    rigctld_rig_changed_ = true;
    set_rig_invariants ();
    apply_rig_power_restrictions ();
  });
  // Choosing the same rig again is how the operator asks for another try. A
  // choice that changed the rig has had its try in the handler above.
  connect (ui_->rig_combo_box, QOverload<int>::of (&QComboBox::activated), this, [this] {
    if (!rigctld_rig_changed_)
      {
        rigctld_browsing_failed_ = false;
        update_rigctld_browsing ();
      }
    rigctld_rig_changed_ = false;
  });
  {
    PerformanceTrace::Phase models {"configuration.models_initialize"};
    initialize_models (&startup_ports);
  }
  connect (ui_->interface_theme_combo_box, QOverload<int>::of (&QComboBox::currentIndexChanged),
           self_, &Configuration::interface_theme_changed);
  restart_tci_device_ = false;

  audio_input_device_ = next_audio_input_device_;
  audio_input_channel_ = next_audio_input_channel_;
  audio_output_device_ = next_audio_output_device_;
  audio_output_channel_ = next_audio_output_channel_;
  committed_tx_output_ = current_tx_output ();
  checked_alert_output ();

  bool fetch_if_needed {false};
  for (auto const& item : decode_highlighing_model_.items ())
    {
      if (DecodeHighlightingModel::Highlight::LotW == item.type_)
        {
          fetch_if_needed = item.enabled_;
          break;
        }
    }
  // load the LoTW users dictionary if it exists, fetch and load if it
  // doesn't and we need it
  lotw_users_.load (ui_->LotW_CSV_URL_line_edit->text (), fetch_if_needed);

  transceiver_thread_ = new QThread {this};
  transceiver_thread_->start ();
  recovery_timer_.setInterval (100);
  connect (&recovery_timer_, &QTimer::timeout, this, &Configuration::impl::recovery_tick);

  connect (&history_settings_, &HistorySettingsStore::sources_changed,
           self_, &Configuration::supplemental_history_sources_changed);
  ui_->eqsluser_edit->setText (eqsl_username_);
  ui_->eqslpasswd_edit->setText (eqsl_passwd_);
  ui_->eqslnick_edit->setText (eqsl_nickname_);
  construction_trace_.finish ();
}

Configuration::impl::~impl ()
{
  disconnect (&cty_download_, nullptr, this, nullptr);
  cty_download_.abort ();
  call3_download_.abort ();
#ifdef WIN32
  disconnect (&hamlib_download_, nullptr, this, nullptr);
  hamlib_download_.abort ();
#endif

  recovery_timer_.stop ();
  recovery_.cancel ();
  pending_rig_open_ = false;
  if (hamlib_stream_session_) hamlib_stream_session_->invalidate ();
  {
    PerformanceTrace::Phase transceiver_thread {"transceiver_thread.shutdown"};
    transceiver_thread_->quit ();
    transceiver_thread_->wait ();
  }
  {
    PerformanceTrace::Phase settings_write {"configuration.settings_write"};
    write_settings ();
  }
}

void Configuration::impl::initialize_models (QList<QSerialPortInfo> const * ports)
{
  QScopedValueRollback<bool> initializing_models {initializing_models_, true};

  next_font_ = font_;
  next_decoded_text_font_ = decoded_text_font_;

  ui_->interface_theme_combo_box->setCurrentIndex (
    ui_->interface_theme_combo_box->findData (static_cast<int> (interface_theme_)));
  ui_->language_combo_box->setCurrentIndex (ui_->language_combo_box->findData (ui_language_preference_));
  ui_->auto_update_check_box->setChecked (update_check_enabled_);
  {
    auto const update_channel_index = ui_->update_channel_combo_box->findData (update_check_channel_);
    ui_->update_channel_combo_box->setCurrentIndex (update_channel_index < 0 ? 0 : update_channel_index);
  }
  next_audio_input_device_ = audio_input_device_;
  next_audio_input_channel_ = audio_input_channel_;
  next_audio_output_device_ = audio_output_device_;
  next_audio_output_channel_ = audio_output_channel_;
  restart_sound_input_device_ = false;
  restart_sound_output_device_ = false;
  restart_tci_device_ = false;

  {
    SettingsGroup g {settings_, "Configuration"};
    find_audio_devices ();
  }
  {
    QSignalBlocker block {ui_->alert_sound_output_combo_box};
    ui_->alert_sound_output_combo_box->clear ();
    ui_->alert_sound_output_combo_box->addItem (QString {}, QVariant::fromValue (alert_output_pin_));
  }
  refresh_theme_colors ();
  ui_->callsign_line_edit->setText (station_identity_.my_callsign ());
  ui_->grid_line_edit->setText (station_identity_.home_grid ());
  ui_->latitude_line_edit->setText (station_identity_.have_home_coordinates () ? QString::number (station_identity_.home_latitude (), 'f', 6) : QString {});
  ui_->longitude_line_edit->setText (station_identity_.have_home_coordinates () ? QString::number (station_identity_.home_longitude (), 'f', 6) : QString {});
  if (!station_identity_.have_home_coordinates ()) on_grid_line_edit_editingFinished ();
  update_home_coordinates_style ();
  ui_->use_dynamic_grid->setChecked(station_identity_.use_dynamic_grid ());
  ui_->CW_id_interval_spin_box->setValue (id_interval_);
  ui_->align_spin_box->setValue (align_steps_);
  ui_->align_spin_box2->setValue (align_steps2_);
  ui_->sbNtrials->setValue (ntrials_);
  ui_->TCI_spin_box->setValue (volume_);
  ui_->hamlib_audio_rx_attenuation_spin_box->setValue (hamlib_audio_rx_attenuation_db_);
  ui_->hamlib_audio_rx_check_box->setChecked (rig_params_.hamlib_audio_rx);
  ui_->hamlib_audio_tx_check_box->setChecked (rig_params_.hamlib_audio_tx);
  next_hamlib_audio_choice_ = hamlib_audio_choice_;
  hamlib_audio_fixed_ = HamlibIqReceiver::supported () && transceiver_factory_.may_have_radio_iq (rig_params_.rig_name);
  ui_->hamlib_audio_rx_attenuation_spin_box->setEnabled (rig_params_.hamlib_audio_rx || radio_iq_rig_);
  ui_->sbTxDelay->setValue (txDelay_);
  ui_->sbAggressive->setValue (aggressive_);
  ui_->sbDegrade->setValue (degrade_);
  ui_->sbBandwidth->setValue (RxBandwidth_);
  ui_->tci_audio_check_box->setChecked (tci_audio_);
  ui_->iq_audio_check_box->setChecked (iq_audio_);
  ui_->iq_audio_check_box->setVisible (radio_iq_rig_);
  ui_->PTT_method_button_group->button (rig_params_.ptt_type)->setChecked (true);
  ui_->PWR_and_SWR_check_box->setChecked (PWR_and_SWR_);
  ui_->check_SWR_check_box->setChecked (check_SWR_);
  update_PWR_and_SWR_control_availability ();
  ui_->save_path_display_label->setText (save_directory_.absolutePath ());
  ui_->azel_path_display_label->setText (azel_directory_.absolutePath ());
  ui_->CW_id_after_73_check_box->setChecked (id_after_73_);
  ui_->tx_frequency_corrections_check_box->setChecked (tx_frequency_corrections_allowed_);
  ui_->progress_bar_check_box->setChecked (progressBar_red_);
  ui_->psk_reporter_check_box->setChecked (spot_to_psk_reporter_);
  ui_->psk_reporter_tcpip_check_box->setChecked (psk_reporter_tcpip_);
  ui_->monitor_off_check_box->setChecked (monitor_off_at_startup_);
  ui_->monitor_last_used_check_box->setChecked (monitor_last_used_);
  ui_->log_as_RTTY_check_box->setChecked (logging_preferences_.log_as_rtty);
  ui_->report_in_comments_check_box->setChecked (logging_preferences_.report_in_comments);
  ui_->specOp_in_comments_check_box->setChecked (logging_preferences_.spec_op_in_comments);
  ui_->prompt_to_log_check_box->setChecked (logging_preferences_.prompt_to_log);
  ui_->cbAutoLog->setChecked(logging_preferences_.auto_log);
  ui_->cbContestingOnly->setChecked(logging_preferences_.contesting_only);
  update_logging_control_availability ();
  ui_->cbZZ00->setChecked(logging_preferences_.zz00);
  ui_->cbLog4digitGrids->setChecked(logging_preferences_.log_4_digit_grids);
  ui_->decodes_from_top_check_box->setChecked (decodes_from_top_);
  ui_->insert_blank_check_box->setChecked (insert_blank_);
  ui_->cb_detailed_blank_line->setChecked (detailed_blank_);
  ui_->DXCC_check_box->setChecked (DXCC_);
  ui_->ppfx_check_box->setChecked (ppfx_);
  ui_->show_country_names_check_box->setChecked (show_country_names_);
  update_DXCC_control_availability ();
  ui_->Map_Grid_to_State->setChecked(gridMap_);
  ui_->Map_All_Messages->setChecked(gridMapAll_);
  ui_->miles_check_box->setChecked (miles_);
  ui_->quick_call_check_box->setChecked (quick_call_);
  ui_->disable_TX_on_73_check_box->setChecked (disable_TX_on_73_);
  ui_->force_call_1st_check_box->setChecked (force_call_1st_);
  ui_->alternate_bindings_check_box->setChecked (alternate_bindings_);
  ui_->tx_watchdog_spin_box->setValue (watchdog_);
  ui_->tune_watchdog_check_box->setChecked(tune_watchdog_);
  ui_->footswitch_enable_check_box->setChecked (footswitch_enabled_);
  ui_->footswitch_port_combo_box->setCurrentText (footswitch_port_);
  ui_->footswitch_pin_combo_box->setCurrentIndex (footswitch_pin_);
  update_footswitch_controls ();
  ui_->tune_watchdog_spin_box->setValue (tune_watchdog_time_);
  ui_->TX_messages_check_box->setChecked (TX_messages_);
  ui_->enable_VHF_features_check_box->setChecked(enable_VHF_features_);
  ui_->decode_at_52s_check_box->setChecked(decode_at_52s_);
  ui_->kHz_without_k_check_box->setChecked(kHz_without_k_);
  ui_->disable_button_coloring_check_box->setChecked(button_coloring_disabled_);
  ui_->enable_Wait_features_check_box->setChecked(Wait_features_enabled_);
  ui_->cb_showDistance->setChecked(showDistance_);
  ui_->cb_showAzimuth->setChecked(showAzimuth_);
  ui_->cb_Align->setChecked(align_);
  ui_->repeat_Tx_check_box->setChecked(repeat_Tx_);
  ui_->repeat_Tx_limit_spin_box->setValue (repeat_Tx_limit_);
  ui_->auto_astro_check_box->setChecked(auto_astro_);
  ui_->single_decode_check_box->setChecked(single_decode_);
  ui_->cbTwoPass->setChecked(twoPass_);
  ui_->cbSuperFox->setChecked(bSuperFox_);
  ui_->cbContestName->setChecked(Individual_Contest_Name_);
  ui_->cb_NCCC_Sprint->setChecked(NCCC_Sprint_);
  ui_->cbSpecialOpActivity->setChecked(bSpecialOp_);
  ui_->cbCloudlog->setChecked(bCloudLog_);
  ui_->cbEQSL->setChecked(send_to_eqsl_);
  ui_->leCloudlogApiUrl->setText(cloudLogApiUrl_);
  ui_->leCloudlogApiKey->setText(cloudLogApiKey_);
  ui_->cbCloudlogRadio->setChecked (cloudLogRadioEnabled_);
  ui_->leCloudlogRadioName->setText (cloudLogRadioName_);
  ui_->cbCloudlogStationProfile->clear ();
  if (cloudLogStationID_ > 0)
    {
      ui_->cbCloudlogStationProfile->addItem (QString::number (cloudLogStationID_), cloudLogStationID_);
    }
  on_cbCloudlog_toggled (ui_->cbCloudlog->isChecked ());
  on_cbEQSL_toggled (ui_->cbEQSL->isChecked ());
  ui_->special_op_activity_button_group->button (SelectedActivity_)->setChecked (true);
  ui_->cbx2ToneSpacing->setChecked(x2ToneSpacing_);
  ui_->cbx4ToneSpacing->setChecked(x4ToneSpacing_);
  ui_->type_2_msg_gen_combo_box->setCurrentIndex (type_2_msg_gen_);
  ui_->rig_combo_box->setCurrentText (rig_params_.rig_name);
  ui_->TX_mode_button_group->button (data_mode_)->setChecked (true);
  ui_->split_mode_button_group->button (rig_params_.split_mode)->setChecked (true);
  ui_->CAT_serial_baud_combo_box->setCurrentText (QString::number (rig_params_.baud));
  ui_->CAT_data_bits_button_group->button (rig_params_.data_bits)->setChecked (true);
  ui_->CAT_stop_bits_button_group->button (rig_params_.stop_bits)->setChecked (true);
  ui_->CAT_handshake_button_group->button (rig_params_.handshake)->setChecked (true);
  ui_->cbSortAlphabetically->setChecked(sortAlphabetically_);
  ui_->cbHideCARD->setChecked(hideCARD_);
  ui_->cbHideCARD->setEnabled(sortAlphabetically_);
  ui_->checkBoxAzElExtraLines->setChecked(AzElExtraLines_);
  ui_->checkBoxPwrBandTxMemory->setChecked(pwrBandTxMemory_);
  ui_->checkBoxPwrBandTuneMemory->setChecked(pwrBandTuneMemory_);
  if (rig_params_.force_dtr)
    {
      ui_->force_DTR_combo_box->setCurrentIndex (rig_params_.dtr_high ? 1 : 2);
    }
  else
    {
      ui_->force_DTR_combo_box->setCurrentIndex (0);
    }
  if (rig_params_.force_rts)
    {
      ui_->force_RTS_combo_box->setCurrentIndex (rig_params_.rts_high ? 1 : 2);
    }
  else
    {
      ui_->force_RTS_combo_box->setCurrentIndex (0);
    }
  ui_->TX_audio_source_button_group->button (rig_params_.audio_source)->setChecked (true);
  ui_->CAT_poll_interval_spin_box->setValue (rig_params_.poll_interval & 0x7fff);
  ui_->opCallEntry->setText (station_identity_.op_call ());
  ui_->udp_server_line_edit->setEnabled(false);
  ui_->udp_server_line_edit->setText (udp_server_name_);
  ui_->udp_server_line_edit->setEnabled(true);
  on_udp_server_line_edit_editingFinished ();
  ui_->udp_server_port_spin_box->setValue (udp_server_port_);
  load_network_interfaces (ui_->udp_interfaces_combo_box, udp_interface_names_);
  if (!udp_interface_names_.size ())
    {
      udp_interface_names_ = get_selected_network_interfaces (ui_->udp_interfaces_combo_box);
    }
  ui_->udp_TTL_spin_box->setValue (udp_TTL_);
  ui_->accept_udp_requests_check_box->setChecked (accept_udp_requests_);
  ui_->n1mm_server_name_line_edit->setText (n1mm_server_name_);
  update_udp_destination_error (ui_->n1mm_server_name_line_edit, ui_->n1mm_server_error_label);
  ui_->n1mm_server_port_spin_box->setValue (n1mm_server_port_);
#if !HAVE_HAMLIB_STREAM_API
  ui_->hamlib_audio_rx_group_box->setChecked (false);
  ui_->hamlib_audio_rx_group_box->setVisible (false);
  ui_->hamlib_audio_rx_check_box->setChecked (false);
  ui_->hamlib_audio_tx_check_box->setChecked (false);
#endif
  ui_->sound_output_combo_box->setEnabled (!ui_->hamlib_audio_tx_check_box->isChecked ());
  ui_->enable_n1mm_broadcast_check_box->setChecked (broadcast_to_n1mm_);
  ui_->udpWindowToFront->setChecked(udpWindowToFront_);
  ui_->udpWindowRestore->setChecked(udpWindowRestore_);
  ui_->calibration_intercept_spin_box->setValue (calibration_.intercept);
  ui_->calibration_slope_ppm_spin_box->setValue (calibration_.slope_ppm);
  ui_->rbLowSidelobes->setChecked(bLowSidelobes_);
  if(!bLowSidelobes_) ui_->rbMaxSensitivity->setChecked(true);

  if (rig_params_.ptt_port.isEmpty ())
    {
      if (ui_->PTT_port_combo_box->count ())
        {
          ui_->PTT_port_combo_box->setCurrentText (ui_->PTT_port_combo_box->itemText (0));
        }
    }
  else
    {
      ui_->PTT_port_combo_box->setCurrentText (rig_params_.ptt_port);
    }

  ui_->region_combo_box->setCurrentIndex (
    ui_->region_combo_box->findData (QVariant::fromValue (station_identity_.region ()), Qt::EditRole));

  next_macros_.setStringList (macros_.stringList ());
  next_frequencies_.frequency_list (frequencies_.frequency_list ());
  if (suggestion_notice_state_.acknowledge_present_catalog (
        FrequencyList_v2_101::default_items (), frequencies_.frequency_list ()))
    persist_seen_suggestions ();
  refresh_suggestion_notice ();
  next_decode_rules_ = decode_rule_profile_.custom.rules;
  next_builtin_rules_ = decode_rule_profile_.builtins;
  next_stations_.station_list (stations_.station_list ());

  ui_->highlight_by_mode_check_box->setChecked (history_settings_.highlight_by_mode ());
  ui_->best_sp_new_dxcc_check_box->setChecked (best_sp_new_dxcc_);
  ui_->best_sp_new_call_on_band_check_box->setChecked (best_sp_new_call_on_band_);
  next_adif_log_file_ = history_settings_.custom_adif_log_file ();
  next_supplemental_history_files_ = history_settings_.supplemental_history_files ();
  next_supplemental_history_folders_ = history_settings_.supplemental_history_folders ();
  ui_->only_fields_check_box->setChecked (history_settings_.highlight_only_fields ());
  ui_->include_WAE_check_box->setChecked (history_settings_.include_WAE_entities ());
  ui_->highlight_73_check_box->setChecked (highlight_73_);
  ui_->alternate_erase_button_check_box->setChecked (alternate_erase_button_);
  ui_->LotW_days_since_upload_spin_box->setValue (LotW_days_since_upload_);
  ui_->cbClearDXcall->setChecked(clear_DXcall_);
  ui_->cbClearDXgrid->setChecked(clear_DXgrid_);
  ui_->cbEraseBandActivity->setChecked(erase_BandActivity_);
  ui_->cbRxToTxAfterQSO->setChecked(set_RXtoTX_);
  ui_->pbAlerts->setChecked (alert_Enabled_);
  next_sounds_ = sounds_;
  show_sound_sets (sound_set_);
  refresh_decode_rule_summary ();

  set_cloudlog_test_state (Theme::State::Normal);

  check_visibility ();

  normalize_rig_selections (true, ports);
  network_credentials_rig_ = rig_params_.rig_name;
  network_credentials_endpoint_ = rig_params_.network_port;
  ui_->network_username_line_edit->setText (rig_params_.network_username);
  ui_->network_password_line_edit->setText (rig_params_.network_password);
  ui_->remember_network_password_check_box->setChecked (remember_network_password_);
  initializing_models_ = false;
  set_rig_invariants ();
  update_alert_audio_status ();
  presented_rig_params_ = gather_rig_data ();
}

void Configuration::impl::done (int r)
{
  stop_test_ptt ();
  // do this here since window is still on screen at this point
  SettingsGroup g {settings_, "Configuration"};
  settings_->setValue ("window/geometry", saveGeometry ());
  handle_leavingSettings();

  QDialog::done (r);
}

void Configuration::impl::refresh_theme_colors ()
{
  QPalette palette;
  if (Theme::activeId () == Theme::Id::Light && !Theme::systemContrast ())
    {
      palette.setColor (QPalette::Base, station_identity_.my_callsign ().isEmpty () ? QColor {"#ffccff"} : QColor {Qt::white});
      for (auto group : {QPalette::Active, QPalette::Inactive})
        palette.setColor (group, QPalette::Text, Qt::black);
    }
  ui_->callsign_line_edit->setPalette (palette);
  ui_->grid_line_edit->setPalette (palette);
  update_home_coordinates_style ();
  set_cat_test_state (cat_test_state_);
  set_cloudlog_test_state (cloudlog_test_state_);
  if (simple_decode_settings_) simple_decode_settings_->refresh_theme ();
}

void Configuration::impl::set_cat_test_state (Theme::State state)
{
  cat_test_state_ = state;
  apply_connection_test_colors (ui_->test_CAT_push_button, state, {});
}

void Configuration::impl::set_cloudlog_test_state (Theme::State state)
{
  cloudlog_test_state_ = state;
  apply_connection_test_colors (ui_->pbTestCloudlog, state, QStringLiteral ("QPushButton {background-color: none;}"));
}

Configuration::InterfaceTheme Configuration::impl::selected_interface_theme () const
{
  auto const selected = ui_->interface_theme_combo_box->currentData ();
  return selected.isValid () ? static_cast<InterfaceTheme> (selected.toInt ()) : interface_theme_;
}

void Configuration::impl::read_settings ()
{
  interface_theme_ = Configuration::read_interface_theme (*settings_);
  decode_rule_profile_ = DecodeRules::load_decode_rule_profile (
    *settings_, writeable_data_dir_.absoluteFilePath (QStringLiteral ("ignore.list")));
  history_settings_.load (*settings_, {writeable_data_dir_, data_dir_});
  station_identity_.load (*settings_);
  logging_preferences_.load (*settings_);
  SettingsGroup g {settings_, "Configuration"};
  LOG_INFO(QString{"Configuration Settings (%1)"}.arg(settings_->fileName()));

  use_default_geometry_ = !settings_->contains ("window/geometry");
  if (!use_default_geometry_)
    {
      restoreGeometry (settings_->value ("window/geometry").toByteArray ());
    }

  FD_exchange_ = settings_->value ("Field_Day_Exchange",QString {}).toString ();
  RTTY_exchange_ = settings_->value ("RTTY_Exchange",QString {}).toString ();
  Contest_Name_ = settings_->value ("Contest_Name",QString {}).toString ();
  ui_->Field_Day_Exchange->setText(FD_exchange_);
  ui_->RTTY_Exchange->setText(RTTY_exchange_);
  ui_->Contest_Name->setText(Contest_Name_);

  PWR_and_SWR_ = settings_->value ("PWRandSWR", false).toBool ();
  check_SWR_ = settings_->value ("CheckSWR", false).toBool ();

  OTPinterval_ = settings_->value ("OTPinterval", 1).toUInt ();
  OTPUrl_ = FoxVerifier::normalize_url (settings_->value ("OTPUrl", FoxVerifier::default_url()).toString ());
  if (OTPUrl_.isEmpty ())
    {
      OTPUrl_ = FoxVerifier::default_url ();
    }
  OTPSeed_ = settings_->value ("OTPSeed", QString {}).toString ();
  OTPEnabled_ = settings_->value ("OTPEnabled", false).toBool ();
  ShowOTP_ = settings_->value ("ShowOTP", false).toBool ();

  ui_->sbOTPinterval->setValue(OTPinterval_);
  ui_->OTPUrl->setText(OTPUrl_);
  ui_->OTPSeed->setText(OTPSeed_);
  ui_->cbOTP->setChecked(OTPEnabled_);
  ui_->cbShowOTP->setChecked(ShowOTP_);

  if (next_font_.fromString (font_setting (*settings_, "Font", QGuiApplication::font ().toString ()))
      && next_font_ != font_)
    {
      font_ = next_font_;
      Q_EMIT self_->text_font_changed (font_);
    }
  else
    {
      next_font_ = font_;
    }
  if (next_decoded_text_font_.fromString (font_setting (*settings_, "DecodedTextFont", "Courier, 10"))
      && next_decoded_text_font_ != decoded_text_font_)
    {
      decoded_text_font_ = next_decoded_text_font_;
      Q_EMIT self_->decoded_text_font_changed (decoded_text_font_);
    }
  else
    {
      next_decoded_text_font_ = decoded_text_font_;
    }

  id_interval_ = settings_->value ("IDint", 0).toInt ();
  align_steps_ = settings_->value ("AlignSteps", 2).toInt ();
  align_steps2_ = settings_->value ("AlignSteps2", 0).toInt ();
  ntrials_ = settings_->value ("nTrials", 6).toInt ();
  volume_ = settings_->value ("volume", 0).toInt ();
  if (settings_->contains ("HamlibAudioRxAttenuation"))
    {
      hamlib_audio_rx_attenuation_db_ =
        qBound (0, settings_->value ("HamlibAudioRxAttenuation").toInt (), 90);
    }
  else if (settings_->contains ("HamlibAudioRxGain"))
    {
      hamlib_audio_rx_attenuation_db_ =
        54 - qBound (-30, settings_->value ("HamlibAudioRxGain").toInt (), 30);
    }
  else
    {
      hamlib_audio_rx_attenuation_db_ = 0;
    }
  txDelay_ = settings_->value ("TxDelay",0.2).toDouble();
  aggressive_ = settings_->value ("Aggressive", 4).toInt ();
  RxBandwidth_ = settings_->value ("RxBandwidth", 2500).toInt ();
  save_directory_.setPath (settings_->value ("SaveDir", default_save_directory_.absolutePath ()).toString ());
  azel_directory_.setPath (settings_->value ("AzElDir", default_azel_directory_.absolutePath ()).toString ());

  tci_audio_ = settings_->value ("TCIAudio", false).toBool ();
  iq_audio_ = settings_->value ("IQAudio", false).toBool ();

  type_2_msg_gen_ = settings_->value ("Type2MsgGen", QVariant::fromValue (Configuration::type_2_msg_3_full)).value<Configuration::Type2MsgGen> ();

  monitor_off_at_startup_ = settings_->value ("MonitorOFF", false).toBool ();
  rig_range_override_ = settings_->value ("RigRangeOverride", false).toBool ();
  monitor_last_used_ = settings_->value ("MonitorLastUsed", false).toBool ();
  spot_to_psk_reporter_ = settings_->value ("PSKReporter", false).toBool ();
  psk_reporter_tcpip_ = settings_->value ("PSKReporterTCPIP", false).toBool ();
  eqsl_username_ = settings_->value ("EQSLUser", "").toString ();
  eqsl_passwd_ = settings_->value ("EQSLPasswd", "").toString ();
  eqsl_nickname_ = settings_->value ("EQSLNick", "").toString ();
  send_to_eqsl_ = settings_->value ("EQSLSend", false).toBool ();
  id_after_73_ = settings_->value ("After73", false).toBool ();
  tx_frequency_corrections_allowed_ = settings_->value ("TxQSYAllowed", false).toBool ();
  progressBar_red_ = settings_->value ("ProgressBarRed", true).toBool ();

  macros_.setStringList (settings_->value ("Macros", QStringList {"TNX 73 GL"}).toStringList ());

  LOG_INFO(QString{"Reading frequencies"});

  if (settings_->contains ("FrequenciesForRegionModes_v2"))
    {
      LOG_INFO(QString{"read_settings found FrequenciesForRegionModes_v2"});
      if (settings_->contains ("FrequenciesForRegionModes"))
        {
          LOG_INFO(QString{"read_settings ALSO found FrequenciesForRegionModes"});
        }

      auto const& v = settings_->value ("FrequenciesForRegionModes_v2");
      if (v.isValid ())
        {
          frequencies_.frequency_list (v.value<FrequencyList_v2_101::FrequencyItems> ());
        }
      else
        {
          frequencies_.reset_to_defaults ();
        }
    }
  else
    {
      LOG_INFO(QString{"read_settings looking for FrequenciesForRegionModes"});
      if (settings_->contains ("FrequenciesForRegionModes")) // has the old ones.
        {
          LOG_INFO(QString{"found FrequenciesForRegionModes"});
          auto const& v = settings_->value("FrequenciesForRegionModes");
          LOG_INFO(QString{"v is %1"}.arg(v.typeName()));
          if (v.isValid())
            {
              LOG_INFO(QString{"read_settings found VALID FrequenciesForRegionModes"});
              FrequencyList_v2_101::FrequencyItems list;
              FrequencyList_v2::FrequencyItems v100 = v.value<FrequencyList_v2::FrequencyItems>();
              LOG_INFO(QString{"read_settings read %1 old_format items from FrequenciesForRegionModes"}.arg(v100.size()));

              Q_FOREACH (auto const& item, v100)
              {
                list << FrequencyList_v2_101::Item{item.frequency_, item.mode_, item.region_, QString(), QString(), QDateTime(),
                                               QDateTime(), false};
              }
              LOG_INFO(QString{"converted %1 items to FrequenciesForRegionModes_v2"}.arg(list.size()));

              frequencies_.frequency_list(list);
            }
            else
            {
              LOG_INFO(QString{"read_settings INVALID FrequenciesForRegionModes"});
              frequencies_.reset_to_defaults();
            }
        }
      else
        {
          frequencies_.reset_to_defaults();
        }
    }

  stations_.station_list (settings_->value ("stations").value<StationList::Stations> ());

  auto highlight_items = settings_->value ("DecodeHighlighting", QVariant::fromValue (DecodeHighlightingModel::default_items ())).value<DecodeHighlightingModel::HighlightItems> ();
  if (!highlight_items.size ()) highlight_items = DecodeHighlightingModel::default_items ();
  decode_highlighing_model_.items (decode_rule_profile_.builtins.colors);
  update_highlighting_rules ();
  auto selection_setting = [&] (char const * key, DecodeHighlightingModel::Highlight type) {
    if (!settings_->contains (key))
      {
        auto const enabled = !settings_->contains ("DecodeHighlighting") || std::any_of (
          highlight_items.cbegin (), highlight_items.cend (), [type] (auto const& item) {
            return item.type_ == type && item.enabled_;
          });
        settings_->setValue (key, enabled);
      }
    return settings_->value (key).toBool ();
  };
  best_sp_new_dxcc_ = selection_setting ("BestSPNewDXCC", DecodeHighlightingModel::Highlight::DXCC);
  best_sp_new_call_on_band_ = selection_setting ("BestSPNewCallOnBand", DecodeHighlightingModel::Highlight::CallBand);
  highlight_73_ = settings_->value("Highlight73", true).toBool ();
  alternate_erase_button_ = settings_->value("AlternateEraseButtonBehavior", true).toBool ();
  show_country_names_ = settings_->value("AlwaysShowCountryNames", false).toBool ();
  LotW_days_since_upload_ = settings_->value ("LotWDaysSinceLastUpload", 365).toInt ();
  lotw_users_.set_age_constraint (LotW_days_since_upload_);

  rig_params_.rig_name = settings_->value ("Rig", TransceiverFactory::basic_transceiver_name_).toString ();
  rig_is_dummy_ = TransceiverFactory::basic_transceiver_name_ == rig_params_.rig_name;
  is_tci_ = rig_available (rig_params_.rig_name) && rig_params_.rig_name.startsWith ("TCI Cli");
  radio_iq_rig_ = HamlibIqReceiver::supported () && transceiver_factory_.may_have_radio_iq (rig_params_.rig_name);
  rig_params_.tci_port = settings_->value ("CATTCIPort","").toString ();
  rig_params_.network_port = settings_->value ("CATNetworkPort").toString ();
  bool const matching_credentials =
    transceiver_factory_.has_network_credentials (rig_params_.rig_name)
    && settings_->value ("CATNetworkCredentialsRig").toString () == rig_params_.rig_name
    && settings_->value ("CATNetworkCredentialsEndpoint").toString () == rig_params_.network_port;
  rig_params_.network_username = matching_credentials
    ? settings_->value ("CATNetworkUsername").toString () : QString {};
  remember_network_password_ = matching_credentials
    && settings_->value ("CATNetworkRememberPassword", false).toBool ();
  rig_params_.network_password = remember_network_password_
    ? settings_->value ("CATNetworkPassword").toString () : QString {};
  rig_params_.usb_port = settings_->value ("CATUSBPort").toString ();
  rig_params_.serial_port = settings_->value ("CATSerialPort").toString ();
  rig_params_.baud = settings_->value ("CATSerialRate", 4800).toInt ();
  rig_params_.data_bits = settings_->value ("CATDataBits", QVariant::fromValue (TransceiverFactory::default_data_bits)).value<TransceiverFactory::DataBits> ();
  rig_params_.stop_bits = settings_->value ("CATStopBits", QVariant::fromValue (TransceiverFactory::default_stop_bits)).value<TransceiverFactory::StopBits> ();
  rig_params_.handshake = settings_->value ("CATHandshake", QVariant::fromValue (TransceiverFactory::handshake_default)).value<TransceiverFactory::Handshake> ();
  rig_params_.force_dtr = settings_->value ("CATForceDTR", false).toBool ();
  rig_params_.dtr_high = settings_->value ("DTR", false).toBool ();
  rig_params_.force_rts = settings_->value ("CATForceRTS", false).toBool ();
  rig_params_.rts_high = settings_->value ("RTS", false).toBool ();
  rig_params_.ptt_type = settings_->value ("PTTMethod", QVariant::fromValue (TransceiverFactory::PTT_method_VOX)).value<TransceiverFactory::PTTMethod> ();
  rig_params_.audio_source = settings_->value ("TXAudioSource", QVariant::fromValue (TransceiverFactory::TX_audio_source_front)).value<TransceiverFactory::TXAudioSource> ();
#if HAVE_HAMLIB_STREAM_API
  rig_params_.hamlib_audio_rx = transceiver_factory_.may_have_hamlib_audio_rx (rig_params_.rig_name)
    && settings_->value ("HamlibAudioRx", false).toBool ();
  rig_params_.hamlib_audio_tx = transceiver_factory_.may_have_hamlib_audio_tx (rig_params_.rig_name)
    && settings_->value ("HamlibAudioTx", false).toBool ();
#else
  rig_params_.hamlib_audio_rx = false;
  rig_params_.hamlib_audio_tx = false;
#endif
  hamlib_audio_choice_ = {settings_->value ("HamlibAudioRx", false).toBool (),
                          settings_->value ("HamlibAudioTx", false).toBool ()};
  rig_params_.ptt_port = settings_->value ("PTTport").toString ();
  data_mode_ = settings_->value ("DataMode", QVariant::fromValue (data_mode_none)).value<Configuration::DataMode> ();
  bLowSidelobes_ = settings_->value("LowSidelobes",true).toBool();
  decodes_from_top_ = settings_->value ("DecodesFromTop", false).toBool ();
  insert_blank_ = settings_->value ("InsertBlank", true).toBool ();
  detailed_blank_ = settings_->value ("DetailedBlank", true).toBool ();
  DXCC_ = settings_->value ("DXCCEntity", true).toBool ();
  gridMap_ = settings_->value("MapGridEntity", true).toBool();
  gridMapAll_ = settings_->value("MapGridAllEntity", true).toBool();
  ppfx_ = settings_->value ("PrincipalPrefix", false).toBool ();
  miles_ = settings_->value ("Miles", false).toBool ();
  quick_call_ = settings_->value ("QuickCall", true).toBool ();
  disable_TX_on_73_ = settings_->value ("73TxDisable", true).toBool ();
  force_call_1st_ = settings_->value ("ForceCallFirst", false).toBool ();
  alternate_bindings_ = settings_->value ("AlternateBindings", false).toBool ();
  watchdog_ = settings_->value ("TxWatchdog", 6).toInt ();
  tune_watchdog_ = settings_->value("TuneWatchdog",true).toBool ();
  footswitch_enabled_ = settings_->value ("FootswitchEnabled", false).toBool ();
  footswitch_port_ = settings_->value ("FootswitchPort").toString ();
  footswitch_pin_ = qBound (0, settings_->value ("FootswitchPin", 0).toInt (), 3);
  tune_watchdog_time_ = settings_->value ("TuneWatchdogTime", 90).toInt ();
  TX_messages_ = settings_->value ("Tx2QSO", true).toBool ();
  enable_VHF_features_ = settings_->value("VHFUHF",false).toBool ();
  decode_at_52s_ = settings_->value("Decode52",false).toBool ();
  kHz_without_k_ = settings_->value("kHzWithoutK",false).toBool ();
  button_coloring_disabled_ = settings_->value("TxWarningDisabled",false).toBool ();
  Wait_features_enabled_ = settings_->value("WaitFeaturesEnabled",true).toBool ();
  showDistance_ = settings_->value("showDistance", false).toBool();
  showAzimuth_ = settings_->value("showAzimuth", false).toBool();
  align_ = settings_->value("AlignDistanceAzimuth", true).toBool();
  repeat_Tx_ = settings_->value("RepeatTx",false).toBool ();
  repeat_Tx_limit_ = qBound (1, settings_->value ("RepeatTxLimit", 30).toInt (), 60);
  auto_astro_ = settings_->value("AutoAstroWindow",false).toBool ();
  single_decode_ = settings_->value("SingleDecode",false).toBool ();
  twoPass_ = settings_->value("TwoPass",true).toBool ();
  bSuperFox_ = settings_->value("SuperFox",true).toBool ();
  Individual_Contest_Name_ = settings_->value("Individual_Contest_Name",false).toBool ();
  NCCC_Sprint_ = settings_->value("NCCC_Sprint",false).toBool ();
  bSpecialOp_ = settings_->value("SpecialOpActivity",false).toBool ();
  bCloudLog_ = settings_->value("CloudLog",false).toBool ();
  cloudLogApiUrl_ = settings_->value ("CloudLogApiUrl", QString {}).toString ();
  cloudLogApiKey_ = settings_->value ("CloudLogApiKey", QString {}).toString ();
  cloudLogStationID_ = settings_->value("CloudLogStationID",1).toInt ();
  cloudLogRadioEnabled_ = settings_->value ("CloudLogRadioEnabled", false).toBool ();
  cloudLogRadioName_ = settings_->value ("CloudLogRadioName", QStringLiteral ("WSJT-X")).toString ();
  SelectedActivity_ = settings_->value("SelectedActivity",1).toInt ();
  x2ToneSpacing_ = settings_->value("x2ToneSpacing",false).toBool ();
  x4ToneSpacing_ = settings_->value("x4ToneSpacing",false).toBool ();
  if (x4ToneSpacing_) x2ToneSpacing_ = false;
  rig_params_.poll_interval = settings_->value ("Polling", 0).toInt ();
  rig_params_.split_mode = settings_->value ("SplitMode", QVariant::fromValue (TransceiverFactory::split_mode_none)).value<TransceiverFactory::SplitMode> ();
  udp_server_name_ = settings_->value ("UDPServer", "127.0.0.1").toString ();
  udp_interface_names_ = settings_->value ("UDPInterface").toStringList ();
  udp_TTL_ = settings_->value ("UDPTTL", 1).toInt ();
  udp_server_port_ = settings_->value ("UDPServerPort", 2237).toUInt ();
  n1mm_server_name_ = settings_->value ("N1MMServer", "127.0.0.1").toString ();
  auto clear_psk_reporter_destination = [this] (QString& host, char const * key) {
      if (is_psk_reporter_destination (host))
        {
          host.clear ();
          // A missing key would restore localhost rather than disable the feed.
          settings_->setValue (key, host);
        }
    };
  clear_psk_reporter_destination (udp_server_name_, "UDPServer");
  clear_psk_reporter_destination (n1mm_server_name_, "N1MMServer");
  n1mm_server_port_ = settings_->value ("N1MMServerPort", 2333).toUInt ();
  if (rig_params_.rig_name.startsWith ("TCI Cli") && tci_audio_)
    {
      rig_params_.hamlib_audio_rx = false;
      rig_params_.hamlib_audio_tx = false;
    }
  else if (radio_iq_rig_)
    {
      iq_audio_ = true;
      rig_params_.hamlib_audio_rx = false;
      rig_params_.hamlib_audio_tx = true;
    }
  broadcast_to_n1mm_ = settings_->value ("BroadcastToN1MM", false).toBool ();
  accept_udp_requests_ = settings_->value ("AcceptUDPRequests", false).toBool ();
  udpWindowToFront_ = settings_->value ("udpWindowToFront",false).toBool ();
  udpWindowRestore_ = settings_->value ("udpWindowRestore",false).toBool ();
  calibration_.intercept = settings_->value ("CalibrationIntercept", 0.).toDouble ();
  calibration_.slope_ppm = settings_->value ("CalibrationSlopePPM", 0.).toDouble ();
  sortAlphabetically_ = settings_->value("SortAlphabetically",true).toBool ();
  hideCARD_ = settings_->value("HideCARD",true).toBool ();
  AzElExtraLines_ = settings_->value("AzElExtraLines",false).toBool ();
  pwrBandTxMemory_ = settings_->value("pwrBandTxMemory",false).toBool ();
  pwrBandTuneMemory_ = settings_->value("pwrBandTuneMemory",false).toBool ();
  clear_DXcall_ = settings_->value("clear_DXcall",false).toBool ();
  clear_DXgrid_ = settings_->value("clear_DXgrid",false).toBool ();
  erase_BandActivity_ = settings_->value("erase_BandActivity",false).toBool ();
  set_RXtoTX_ = settings_->value("set_RXtoTX",false).toBool ();
  alert_Enabled_ = settings_->value("alert_Enabled",false).toBool ();
  sounds_.load (writeable_data_dir_, app_voice_manifest_path ());
  auto const sound_set_id = settings_->value ("AlertSoundSet").toString ();
  sound_set_ = sounds_.selection (sound_set_id, settings_->value ("Voice", 0).toInt ());
  sound_set_unavailable_ = !sounds_.error.isEmpty () && !sound_set_id.isEmpty ();
  alert_output_pin_.name = settings_->value ("AlertSoundOutName").toString ();
  alert_output_pin_.id = settings_->value ("AlertSoundOutId").toByteArray ();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  if (!alert_output_pin_.name.isEmpty () && alert_output_pin_.id.isEmpty ())
    {
      auto const device = alert_target (alert_output_pin_);
      if (!device.isNull ()) alert_output_pin_ = alert_pin (device);
    }
#endif
  // Reset Rig to None if TCI was selected but no IP address was specified
  if (is_tci_ && settings_->value("CATTCIPort")=="") {
    rig_params_.rig_name = "None";
    if (rig_params_.ptt_type == TransceiverFactory::PTT_method_CAT) rig_params_.ptt_type = TransceiverFactory::PTT_method_VOX;
  }
#ifdef WIN32
  if (!self_->hamlib_updates_supported ())
    {
      auto const reason = tr ("Hamlib updates are supplied with this WSJT-X build. Install an updated WSJT-X package to update Hamlib.");
      for (auto button : {ui_->hamlib_download_button, ui_->revert_update_button})
        {
          button->setEnabled (false);
          button->setToolTip (reason);
          button->setAccessibleDescription (reason);
        }
      ui_->rbHamlib64->setEnabled (false);
      ui_->rbHamlib32->setEnabled (false);
    }
#else
  ui_->hamlib_groupBox->setTitle("Hamlib Version");
  ui_->rbHamlib64->setVisible(false);
  ui_->rbHamlib32->setVisible(false);
  ui_->hamlib_download_button->setVisible(false);
  ui_->revert_update_button->setVisible(false);
  ui_->backed_up_text->setVisible(false);
  ui_->backed_up->setVisible(false);
#endif
}

void Configuration::impl::find_audio_devices ()
{
  //
  // retrieve audio input device
  //
  auto saved_name = settings_->value ("SoundInName").toString ();
  if (is_tci_ && tci_audio_) saved_name = "TCI audio";  // TCI
  if (audio_device_settings_name (next_audio_input_device_) != saved_name || next_audio_input_device_.isNull ())
    {
      next_audio_input_device_ = find_audio_device (AudioDirection::Input, ui_->sound_input_combo_box, saved_name);
      next_audio_input_channel_ = AudioDevice::fromString (settings_->value ("AudioInputChannel", "Mono").toString ());
      update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);
      ui_->sound_input_channel_combo_box->setCurrentIndex (next_audio_input_channel_);
    }
  //
  // retrieve audio output device
  //
  saved_name = settings_->value("SoundOutName").toString();
  if (is_tci_ && tci_audio_) saved_name = "TCI audio";  // TCI
  auto * output = ui_->sound_output_combo_box;
  if (!next_audio_output_device_.isNull () && audio_device_settings_name (next_audio_output_device_) == saved_name
      && output->currentData ().value<audio_info_type> ().first != next_audio_output_device_)
    {
      // Cancel must restore the exact endpoint even when two outputs share a name.
      for (int i = 0; i < output->count (); ++i)
        if (output->itemData (i).value<audio_info_type> ().first == next_audio_output_device_)
          {
            output->setCurrentIndex (i);
            break;
          }
    }
  if (audio_device_settings_name (next_audio_output_device_) != saved_name || next_audio_output_device_.isNull ()
      || output->currentData ().value<audio_info_type> ().first != next_audio_output_device_)
    {
      if (!saved_name.isEmpty () || output->currentData ().isValid ()) output->clear ();
      next_audio_output_device_ = find_audio_device (AudioDirection::Output, output, saved_name);
      next_audio_output_channel_ = AudioDevice::fromString (settings_->value ("AudioOutputChannel", "Mono").toString ());
      restore_output_audio_channel (next_audio_output_channel_);
    }
  else
    {
      if (ui_->sound_output_channel_combo_box->currentIndex () != next_audio_output_channel_)
        {
          ui_->sound_output_channel_combo_box->setCurrentIndex (next_audio_output_channel_);
        }
      update_output_channel_status ();
    }
}

void Configuration::impl::write_settings ()
{
  settings_->setValue (interface_theme_key, static_cast<int> (interface_theme_));
  history_settings_.save (*settings_);
  station_identity_.save (*settings_);
  logging_preferences_.save (*settings_);
  SettingsGroup g {settings_, "Configuration"};

  settings_->setValue ("Field_Day_Exchange", FD_exchange_);
  settings_->setValue ("RTTY_Exchange", RTTY_exchange_);
  settings_->setValue ("Contest_Name", Contest_Name_);
  settings_->setValue ("PWRandSWR", PWR_and_SWR_);
  settings_->setValue ("CheckSWR", check_SWR_);

  set_font_setting (*settings_, "Font", font_);
  set_font_setting (*settings_, "DecodedTextFont", decoded_text_font_);
  settings_->setValue ("IDint", id_interval_);
  settings_->setValue ("AlignSteps", align_steps_);
  settings_->setValue ("AlignSteps2", align_steps2_);
  settings_->setValue ("nTrials", ntrials_);
  settings_->setValue ("volume", volume_);
  settings_->setValue ("HamlibAudioRxAttenuation", hamlib_audio_rx_attenuation_db_);
  settings_->remove ("HamlibAudioRxGain");
  settings_->setValue ("TxDelay", txDelay_);
  settings_->setValue ("Aggressive", aggressive_);
  settings_->setValue ("RxBandwidth", RxBandwidth_);
  settings_->setValue ("TCIAudio", tci_audio_);
  settings_->setValue ("IQAudio", iq_audio_);
  settings_->setValue ("CATTCIPort", rig_params_.tci_port);
  settings_->setValue ("PTTMethod", QVariant::fromValue (rig_params_.ptt_type));
  settings_->setValue ("PTTport", rig_params_.ptt_port);
  settings_->setValue ("SaveDir", save_directory_.absolutePath ());
  settings_->setValue ("AzElDir", azel_directory_.absolutePath ());
  if (!rig_params_.hamlib_audio_rx && !audio_input_device_.isNull ()) {
      settings_->setValue ("SoundInName", audio_device_settings_name (audio_input_device_));
      settings_->setValue ("AudioInputChannel", AudioDevice::toString (audio_input_channel_));
  } else if (is_tci_ && tci_audio_) {
    settings_->setValue ("SoundInName", "TCI audio");
    settings_->setValue ("AudioInputChannel", "TCI audio");
  }
  if (!rig_params_.hamlib_audio_tx && !audio_output_device_.isNull ()) {
    settings_->setValue ("SoundOutName", audio_device_settings_name (audio_output_device_));
    settings_->setValue ("AudioOutputChannel", AudioDevice::toString (audio_output_channel_));
  } else if (is_tci_ && tci_audio_) {
    settings_->setValue ("SoundOutName", "TCI audio");
    settings_->setValue ("AudioOutputChannel", "TCI audio");
  }
  settings_->setValue ("Type2MsgGen", QVariant::fromValue (type_2_msg_gen_));
  settings_->setValue ("MonitorOFF", monitor_off_at_startup_);
  settings_->setValue ("MonitorLastUsed", monitor_last_used_);
  settings_->setValue ("PSKReporter", spot_to_psk_reporter_);
  settings_->setValue ("PSKReporterTCPIP", psk_reporter_tcpip_);
  settings_->setValue ("EQSLSend", send_to_eqsl_);
  settings_->setValue ("EQSLUser", eqsl_username_);
  settings_->setValue ("EQSLPasswd", eqsl_passwd_);
  settings_->setValue ("EQSLNick", eqsl_nickname_);
  settings_->setValue ("After73", id_after_73_);
  settings_->setValue ("TxQSYAllowed", tx_frequency_corrections_allowed_);
  settings_->setValue ("ProgressBarRed", progressBar_red_);
  settings_->setValue ("Macros", macros_.stringList ());
  settings_->setValue ("stations", QVariant::fromValue (stations_.station_list ()));
  settings_->setValue ("FrequenciesForRegionModes_v2", QVariant::fromValue (frequencies_.frequency_list ()));
  settings_->setValue ("BestSPNewDXCC", best_sp_new_dxcc_);
  settings_->setValue ("BestSPNewCallOnBand", best_sp_new_call_on_band_);
  settings_->setValue ("Highlight73", highlight_73_);
  settings_->setValue ("AlternateEraseButtonBehavior", alternate_erase_button_);
  settings_->setValue ("AlwaysShowCountryNames", show_country_names_);
  settings_->setValue ("LotWDaysSinceLastUpload", LotW_days_since_upload_);
  settings_->setValue ("Rig", rig_params_.rig_name);
  settings_->setValue ("CATNetworkPort", rig_params_.network_port);
  // An unavailable backend cannot load these options. Leave the saved
  // values and their original destination intact until the rig is replaced.
  if (rig_available (rig_params_.rig_name))
    {
      settings_->setValue ("CATNetworkCredentialsRig", rig_params_.rig_name);
      settings_->setValue ("CATNetworkCredentialsEndpoint", rig_params_.network_port);
      settings_->setValue ("CATNetworkUsername", rig_params_.network_username);
      settings_->setValue ("CATNetworkRememberPassword", remember_network_password_);
      if (remember_network_password_)
        settings_->setValue ("CATNetworkPassword", rig_params_.network_password);
      else
        settings_->remove ("CATNetworkPassword");
      // a radio IQ rig does not use the stored choice, so what is stored stays that of the other rigs
      bool const iq_rig = HamlibIqReceiver::supported () && transceiver_factory_.may_have_radio_iq (rig_params_.rig_name);
      settings_->setValue ("HamlibAudioRx", iq_rig ? hamlib_audio_choice_.rx : rig_params_.hamlib_audio_rx);
      settings_->setValue ("HamlibAudioTx", iq_rig ? hamlib_audio_choice_.tx : rig_params_.hamlib_audio_tx);
    }
  settings_->setValue ("CATUSBPort", rig_params_.usb_port);
  settings_->setValue ("CATSerialPort", rig_params_.serial_port);
  settings_->setValue ("CATSerialRate", rig_params_.baud);
  settings_->setValue ("CATDataBits", QVariant::fromValue (rig_params_.data_bits));
  settings_->setValue ("CATStopBits", QVariant::fromValue (rig_params_.stop_bits));
  settings_->setValue ("CATHandshake", QVariant::fromValue (rig_params_.handshake));
  settings_->setValue ("DataMode", QVariant::fromValue (data_mode_));
  settings_->setValue ("LowSidelobes",bLowSidelobes_);
  settings_->setValue ("DecodesFromTop", decodes_from_top_);
  settings_->setValue ("InsertBlank", insert_blank_);
  settings_->setValue ("DetailedBlank", detailed_blank_);
  settings_->setValue ("DXCCEntity", DXCC_);
  settings_->setValue ("MapGridEntity", gridMap_);
  settings_->setValue ("MapGridAllEntity", gridMapAll_);
  settings_->setValue ("PrincipalPrefix", ppfx_);
  settings_->setValue ("Miles", miles_);
  settings_->setValue ("QuickCall", quick_call_);
  settings_->setValue ("73TxDisable", disable_TX_on_73_);
  settings_->setValue ("ForceCallFirst", force_call_1st_);
  settings_->setValue ("AlternateBindings", alternate_bindings_);
  settings_->setValue ("TxWatchdog", watchdog_);
  settings_->setValue ("TuneWatchdog", tune_watchdog_);
  settings_->setValue ("FootswitchEnabled", footswitch_enabled_);
  settings_->setValue ("FootswitchPort", footswitch_port_);
  settings_->setValue ("FootswitchPin", footswitch_pin_);
  settings_->remove ("FootswitchInvert"); // option withdrawn: normally open switch only
  settings_->setValue ("TuneWatchdogTime", tune_watchdog_time_);
  settings_->setValue ("Tx2QSO", TX_messages_);
  settings_->setValue ("CATForceDTR", rig_params_.force_dtr);
  settings_->setValue ("DTR", rig_params_.dtr_high);
  settings_->setValue ("CATForceRTS", rig_params_.force_rts);
  settings_->setValue ("RTS", rig_params_.rts_high);
  settings_->setValue ("TXAudioSource", QVariant::fromValue (rig_params_.audio_source));
  settings_->setValue ("Polling", rig_params_.poll_interval);
  settings_->setValue ("SplitMode", QVariant::fromValue (rig_params_.split_mode));
  settings_->setValue ("VHFUHF", enable_VHF_features_);
  settings_->setValue ("Decode52", decode_at_52s_);
  settings_->setValue ("kHzWithoutK", kHz_without_k_);
  settings_->setValue ("TxWarningDisabled", button_coloring_disabled_);
  settings_->setValue ("WaitFeaturesEnabled", Wait_features_enabled_);
  settings_->setValue ("showDistance", showDistance_);
  settings_->setValue ("showAzimuth", showAzimuth_);
  settings_->setValue ("AlignDistanceAzimuth", align_);
  settings_->setValue ("RepeatTx", repeat_Tx_);
  settings_->setValue ("RepeatTxLimit", repeat_Tx_limit_);
  settings_->setValue ("AutoAstroWindow", auto_astro_);
  settings_->setValue ("SingleDecode", single_decode_);
  settings_->setValue ("TwoPass", twoPass_);
  settings_->setValue ("SuperFox", bSuperFox_);
  settings_->setValue ("Individual_Contest_Name", Individual_Contest_Name_);
  settings_->setValue ("NCCC_Sprint", NCCC_Sprint_);
  settings_->setValue ("SelectedActivity", SelectedActivity_);
  settings_->setValue ("SpecialOpActivity", bSpecialOp_);
  settings_->setValue ("CloudLog", bCloudLog_);
  settings_->setValue ("CloudLogApiUrl", cloudLogApiUrl_);
  settings_->setValue ("CloudLogApiKey", cloudLogApiKey_);
  settings_->setValue ("CloudLogStationID", cloudLogStationID_);
  settings_->setValue ("CloudLogRadioEnabled", cloudLogRadioEnabled_);
  settings_->setValue ("CloudLogRadioName", cloudLogRadioName_);
  settings_->setValue ("x2ToneSpacing", x2ToneSpacing_);
  settings_->setValue ("x4ToneSpacing", x4ToneSpacing_);
  settings_->setValue ("UDPServer", udp_server_name_);
  settings_->setValue ("UDPServerPort", udp_server_port_);
  settings_->setValue ("UDPInterface", QVariant::fromValue (udp_interface_names_));
  settings_->setValue ("UDPTTL", udp_TTL_);
  settings_->setValue ("N1MMServer", n1mm_server_name_);
  settings_->setValue ("N1MMServerPort", n1mm_server_port_);
  settings_->setValue ("BroadcastToN1MM", broadcast_to_n1mm_);
  settings_->setValue ("AcceptUDPRequests", accept_udp_requests_);
  settings_->setValue ("udpWindowToFront", udpWindowToFront_);
  settings_->setValue ("udpWindowRestore", udpWindowRestore_);
  settings_->setValue ("CalibrationIntercept", calibration_.intercept);
  settings_->setValue ("CalibrationSlopePPM", calibration_.slope_ppm);
  settings_->setValue ("SortAlphabetically", sortAlphabetically_);
  settings_->setValue ("HideCARD", hideCARD_);
  settings_->setValue ("AzElExtraLines", AzElExtraLines_);
  settings_->setValue ("pwrBandTxMemory", pwrBandTxMemory_);
  settings_->setValue ("pwrBandTuneMemory", pwrBandTuneMemory_);
  settings_->setValue ("clear_DXcall", clear_DXcall_);
  settings_->setValue ("OTPinterval", OTPinterval_);
  settings_->setValue ("OTPUrl", OTPUrl_);
  settings_->setValue ("OTPSeed", OTPSeed_);
  settings_->setValue ("OTPEnabled", OTPEnabled_);
  settings_->setValue ("ShowOTP", ShowOTP_);
  settings_->setValue ("clear_DXgrid", clear_DXgrid_);
  settings_->setValue ("erase_BandActivity", erase_BandActivity_);
  settings_->setValue ("set_RXtoTX", set_RXtoTX_);
  set_settings_values (*settings_, alert_preferences (alert_Enabled_, alert_output_pin_, sounds_, sound_set_, sound_set_unavailable_));
  settings_->sync ();
}

void Configuration::impl::set_serial_cat_port (QList<QSerialPortInfo> const& ports)
{
  fill_port_combo_box (ui_->CAT_port_combo_box, ports);
  ui_->CAT_port_combo_box->addItem ("USB");
  ui_->CAT_port_combo_box->setItemData (ui_->CAT_port_combo_box->count () - 1, "Custom USB device", Qt::ToolTipRole);
  ui_->CAT_port_combo_box->setCurrentText (rig_params_.serial_port);
  if (ui_->CAT_port_combo_box->currentText ().isEmpty () && ui_->CAT_port_combo_box->count ())
    {
      ui_->CAT_port_combo_box->setCurrentText (ui_->CAT_port_combo_box->itemText (0));
    }
  ui_->CAT_port_label->setText (tr ("Serial Port:"));
  ui_->CAT_port_combo_box->setToolTip (tr ("Serial port used for CAT control"));
  ui_->CAT_port_combo_box->setEnabled (true);
}

void Configuration::impl::normalize_rig_selections (bool restore, QList<QSerialPortInfo> const * ports)
{
  QSignalBlocker cat_signals {ui_->CAT_port_combo_box};
  QSignalBlocker ptt_signals {ui_->PTT_port_combo_box};
  auto const rig = ui_->rig_combo_box->currentText ();
  // Settings OK reads the serial CAT field even when CAT control is disabled.
  auto const port_type = rig == TransceiverFactory::basic_transceiver_name_
    ? TransceiverFactory::Capabilities::serial : transceiver_factory_.CAT_port_type (rig);
  if (restore || port_type != last_port_type_)
    {
      last_port_type_ = port_type;
      switch (port_type)
        {
        case TransceiverFactory::Capabilities::serial:
          set_serial_cat_port (ports ? *ports : available_serial_ports ());
          break;

        case TransceiverFactory::Capabilities::tci:
          ui_->CAT_port_combo_box->clear ();
          ui_->CAT_port_combo_box->setCurrentText (rig_params_.tci_port);
          ui_->CAT_port_label->setText (tr ("TCI Server:"));
          ui_->CAT_port_combo_box->setToolTip (tr ("Optional hostname and port of TCI service.\n"
                                                 "Leave blank for a sensible default on this machine.\n"
                                                 "Formats:\n"
                                                 "\thostname:port\n"
                                                 "\tIPv4-address:port\n"
                                                 "\t[IPv6-address]:port"));
          ui_->CAT_port_combo_box->setEnabled (true);
          break;

        case TransceiverFactory::Capabilities::network:
          ui_->CAT_port_combo_box->clear ();
          ui_->CAT_port_combo_box->setCurrentText (rig_params_.network_port);
          ui_->CAT_port_label->setText (tr ("Network Server:"));
          ui_->CAT_port_combo_box->setToolTip (tr ("Optional hostname and port of network service.\n"
                                                   "Leave blank for a sensible default on this machine.\n"
                                                   "Formats:\n"
                                                   "\thostname:port\n"
                                                   "\tIPv4-address:port\n"
                                                   "\t[IPv6-address]:port"));
          ui_->CAT_port_combo_box->setEnabled (true);
          break;

        case TransceiverFactory::Capabilities::usb:
          ui_->CAT_port_combo_box->clear ();
          ui_->CAT_port_combo_box->setCurrentText (rig_params_.usb_port);
          ui_->CAT_port_label->setText (tr ("USB Device:"));
          ui_->CAT_port_combo_box->setToolTip (tr ("Optional device identification.\n"
                                                   "Leave blank for a sensible default for the rig.\n"
                                                   "Format:\n"
                                                   "\t[VID[:PID[:VENDOR[:PRODUCT]]]]"));
          ui_->CAT_port_combo_box->setEnabled (true);
          break;

        default:
          ui_->CAT_port_combo_box->clear ();
          ui_->CAT_port_combo_box->setEnabled (false);
          break;
        }
    }
  auto const indirect_ptt = transceiver_factory_.has_CAT_indirect_serial_PTT (rig);
  ui_->PTT_port_combo_box->setItemData (ui_->PTT_port_combo_box->findText ("CAT")
                                     , indirect_ptt ? combo_box_item_enabled : combo_box_item_disabled
                                     , Qt::UserRole - 1);
  auto const ptt_port = ui_->PTT_port_combo_box->currentText ();
  if (("CAT" == ptt_port && !indirect_ptt) || "USB" == ptt_port)
    {
      ui_->PTT_port_combo_box->setCurrentIndex (-1);
      ui_->PTT_port_combo_box->clearEditText ();
    }
}

void Configuration::impl::update_network_credentials (bool commit_endpoint)
{
  auto const rig = ui_->rig_combo_box->currentText ();
  auto const endpoint = ui_->CAT_port_combo_box->currentText ();
  auto const supported = transceiver_factory_.has_network_credentials (rig);
  ui_->network_credentials_group_box->setVisible (supported);
  if (network_credentials_rig_ == rig
      && (network_credentials_endpoint_ == endpoint || !commit_endpoint))
    return;

  network_credentials_rig_ = rig;
  network_credentials_endpoint_ = endpoint;
  bool const restore = supported && rig == rig_params_.rig_name
    && endpoint == rig_params_.network_port;
  ui_->network_username_line_edit->setText (restore ? rig_params_.network_username : QString {});
  ui_->network_password_line_edit->setText (restore ? rig_params_.network_password : QString {});
  ui_->remember_network_password_check_box->setChecked (restore && remember_network_password_);
}

void Configuration::impl::set_rig_invariants ()
{
  if (initializing_models_) return;

  stop_test_ptt ();

  normalize_rig_selections ();
  update_rigctld_browsing ();
  update_network_credentials ();
  auto const& rig = ui_->rig_combo_box->currentText ();
  bool const available = rig_available (rig);
  auto const notice = ui_->rig_combo_box->currentData (Qt::ToolTipRole).toString ();
  ui_->rig_combo_box->setToolTip (notice);
  ui_->rig_combo_box->setAccessibleDescription (notice);
  ui_->rig_label->setText (available ? QCoreApplication::translate ("configuration_dialog", "Rig:")
                                     : tr ("Rig unavailable:"));
  ui_->PTT_method_group_box->setEnabled (available);
  bool const audio_rx = available && HAVE_HAMLIB_STREAM_API && transceiver_factory_.may_have_hamlib_audio_rx (rig);
  bool const audio_tx = available && HAVE_HAMLIB_STREAM_API && transceiver_factory_.may_have_hamlib_audio_tx (rig);
  radio_iq_rig_ = HamlibIqReceiver::supported () && transceiver_factory_.may_have_radio_iq (rig);
  if (radio_iq_rig_ != hamlib_audio_fixed_)
    {
      hamlib_audio_fixed_ = radio_iq_rig_;      // first: changing a box calls this function again
      if (radio_iq_rig_)
        {
          next_hamlib_audio_choice_ = {ui_->hamlib_audio_rx_check_box->isChecked (),
                                       ui_->hamlib_audio_tx_check_box->isChecked ()};
        }
      else
        {
          auto const choice = next_hamlib_audio_choice_;
          ui_->hamlib_audio_rx_check_box->setChecked (audio_rx && choice.rx);
          ui_->hamlib_audio_tx_check_box->setChecked (audio_tx && choice.tx);
        }
    }
  ui_->hamlib_audio_rx_check_box->setEnabled (audio_rx);
  ui_->hamlib_audio_tx_check_box->setEnabled (audio_tx);
  if (!audio_rx) ui_->hamlib_audio_rx_check_box->setChecked (false);
  if (!audio_tx) ui_->hamlib_audio_tx_check_box->setChecked (false);
  auto const& ptt_port = ui_->PTT_port_combo_box->currentText ();
  auto ptt_method = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());

  auto CAT_PTT_enabled = available && transceiver_factory_.has_CAT_PTT (rig);
  auto asynchronous_CAT = available && transceiver_factory_.has_asynchronous_CAT (rig);
  bool const was_tci = is_tci_;
  is_tci_ = available && ui_->rig_combo_box->currentText().startsWith("TCI Cli");
  ui_->tci_audio_check_box->setVisible(is_tci_);
  ui_->iq_audio_check_box->setVisible (radio_iq_rig_);
  // A radio IQ rig always receives from its IQ stream and transmits through Hamlib network audio.
  ui_->iq_audio_check_box->setEnabled (!radio_iq_rig_);
  if (radio_iq_rig_)
    {
      ui_->iq_audio_check_box->setChecked (true);
      ui_->hamlib_audio_rx_check_box->setChecked (false);
      ui_->hamlib_audio_rx_check_box->setEnabled (false);
      ui_->hamlib_audio_tx_check_box->setChecked (audio_tx);
      ui_->hamlib_audio_tx_check_box->setEnabled (false);
    }
  // no sound card input is used; the input attenuation applies to the IQ audio
  ui_->sound_input_combo_box->setEnabled (!radio_iq_rig_);
  ui_->sound_input_channel_combo_box->setEnabled (!radio_iq_rig_);
  if (radio_iq_rig_) ui_->hamlib_audio_rx_attenuation_spin_box->setEnabled (true);
  ui_->TCI_spin_box->setVisible(is_tci_);
//  ui_->refresh_push_button->setVisible(is_tci_);
  if (is_tci_ && tci_audio_) {
    find_audio_devices ();
    ui_->sound_input_channel_combo_box->setCurrentIndex (0);
    ui_->sound_output_channel_combo_box->setCurrentIndex (0);
    update_output_channel_status ();
  }
  if (was_tci != is_tci_)
    {
      update_output_channel_status ();
      update_alert_audio_status ();
    }
  set_cat_test_state (Theme::State::Normal);
  ui_->CAT_poll_interval_label->setEnabled (available && !asynchronous_CAT);
  ui_->CAT_poll_interval_spin_box->setEnabled (available && !asynchronous_CAT);

  auto port_type = transceiver_factory_.CAT_port_type (rig);

  bool is_serial_CAT (TransceiverFactory::Capabilities::serial == port_type);
  auto const is_hw_handshake = is_serial_CAT
    && TransceiverFactory::handshake_hardware == static_cast<TransceiverFactory::Handshake> (ui_->CAT_handshake_button_group->checkedId ());
  auto const& cat_port = ui_->CAT_port_combo_box->currentText ();

  // only enable CAT option if transceiver has CAT PTT
  ui_->PTT_CAT_radio_button->setEnabled (CAT_PTT_enabled);
  ui_->PTT_VOX_radio_button->setEnabled (!is_tci_);
  ui_->PTT_DTR_radio_button->setEnabled (!is_tci_);

  auto enable_ptt_port = TransceiverFactory::PTT_method_CAT != ptt_method && TransceiverFactory::PTT_method_VOX != ptt_method;
  ui_->PTT_port_combo_box->setEnabled (enable_ptt_port);
  ui_->PTT_port_label->setEnabled (enable_ptt_port);

  ui_->PTT_RTS_radio_button->setEnabled (!((is_serial_CAT && ptt_port == cat_port && is_hw_handshake) || is_tci_));

  if (!available || TransceiverFactory::basic_transceiver_name_ == rig)
    {
      // makes no sense with rig as "None"
      ui_->monitor_last_used_check_box->setEnabled (false);

      ui_->CAT_control_group_box->setEnabled (false);
      ui_->test_CAT_push_button->setEnabled (false);
      ui_->test_PTT_push_button->setEnabled (available
                                             && (TransceiverFactory::PTT_method_DTR == ptt_method
                                                 || TransceiverFactory::PTT_method_RTS == ptt_method));
      ui_->TX_audio_source_group_box->setEnabled (false);
      ui_->PWR_and_SWR_check_box->setChecked (false);
      ui_->PWR_and_SWR_check_box->setEnabled (false);
      ui_->check_SWR_check_box->setChecked (false);
      ui_->check_SWR_check_box->setEnabled (false);
    }
  else
    {
      ui_->monitor_last_used_check_box->setEnabled (true);
      ui_->CAT_control_group_box->setEnabled (true);
      if(!ui_->rig_combo_box->currentText().startsWith("OmniRig") && !ui_->rig_combo_box->currentText().startsWith("DX Lab") &&
         !ui_->rig_combo_box->currentText().startsWith("Ham Radio") && !ui_->rig_combo_box->currentText().startsWith("Kenwood TS-480") &&
         !ui_->rig_combo_box->currentText().startsWith("Kenwood TS-850") &&
         !ui_->rig_combo_box->currentText().startsWith("Kenwood TS-870")) {
         ui_->PWR_and_SWR_check_box->setEnabled (true);
      }
      ui_->test_CAT_push_button->setEnabled (true);
      ui_->test_PTT_push_button->setEnabled (false);
      ui_->TX_audio_source_group_box->setEnabled (transceiver_factory_.has_CAT_PTT_mic_data (rig) && TransceiverFactory::PTT_method_CAT == ptt_method);
      ui_->CAT_serial_port_parameters_group_box->setEnabled (is_serial_CAT);
      ui_->force_DTR_combo_box->setEnabled (is_serial_CAT
                                            && (cat_port != ptt_port
                                                || !ui_->PTT_DTR_radio_button->isEnabled ()
                                                || !ui_->PTT_DTR_radio_button->isChecked ()));
      ui_->force_RTS_combo_box->setEnabled (is_serial_CAT
                                            && !is_hw_handshake
                                            && (cat_port != ptt_port
                                                || !ui_->PTT_RTS_radio_button->isEnabled ()
                                                || !ui_->PTT_RTS_radio_button->isChecked ()));
    }
  ui_->mode_group_box->setEnabled (available
                                   && (WSJT_RIG_NONE_CAN_SPLIT
                                       || TransceiverFactory::basic_transceiver_name_ != rig));
  ui_->split_operation_group_box->setEnabled (available
                                              && (WSJT_RIG_NONE_CAN_SPLIT
                                                  || TransceiverFactory::basic_transceiver_name_ != rig));
}

// The type of the announced services that the chosen rig can connect to; empty
// when there is none.
QString Configuration::impl::announced_service_type () const
{
  auto const rig = ui_->rig_combo_box->currentText ();
  if (transceiver_factory_.supported_transceivers ()[rig].model_number_ == RIG_MODEL_NETRIGCTL)
    {
      return RigctldServiceList::serviceType ();
    }
  // not is_tci_, which set_rig_invariants brings up to date only after this is asked
  if (TransceiverFactory::Capabilities::tci == transceiver_factory_.CAT_port_type (rig))
    {
      return TciServerList::serviceType ();
    }
  return {};
}

// What the list for the chosen rig has for the CAT port box.
auto Configuration::impl::announced_entries () const -> QList<AnnouncedEntry>
{
  QList<AnnouncedEntry> entries;
  auto const add = [&entries] (auto const& list) {
    for (auto const& entry : list.entries ()) entries.append ({entry.text, entry.toolTip, entry.endpoint});
  };
  auto const type = announced_service_type ();
  if (type == RigctldServiceList::serviceType ()) add (rigctld_list_);
  if (type == TciServerList::serviceType ()) add (tci_list_);
  return entries;
}

// The lists share one browser, which looks for one type at a time: only the
// list for this type hears it. The others are emptied, since nobody would say
// when their services go. An empty type leaves none.
void Configuration::impl::use_service_list (QString const& type)
{
  auto const use = [this, &type] (auto& list) {
    bool const wanted = type == list.serviceType ();
    list.setBrowser (wanted ? rigctld_browser_ : nullptr);
    if (!wanted) list.clear ();
  };
  use (rigctld_list_);
  use (tci_list_);
}

// Announced services are looked for only while the dialog is shown with a rig
// that connects to one.
void Configuration::impl::update_rigctld_browsing ()
{
  if (!rigctld_browser_) return;

  auto * const box = ui_->CAT_port_combo_box;
  auto const type = announced_service_type ();
  if (isVisible () && !type.isEmpty ())
    {
      // The completer would turn a typed beginning of an announced name into
      // that daemon's entry.
      if (auto * const completer = box->completer ())
        {
          completer->setParent (this);  // or the line edit deletes it
          completer->disconnect (box);  // setCompleter connects it again
          box->setCompleter (nullptr);
          rigctld_completer_ = completer;
        }
      // This runs on every change of the radio settings: after a failure each
      // of them would open a new connection and log a new failure.
      if (!rigctld_browsing_failed_)
        {
          use_service_list (type);
          rigctld_browser_->start (type);
        }
    }
  else
    {
      rigctld_browser_->stop ();
      use_service_list ({});
      if (rigctld_completer_)
        {
          rigctld_completer_->setParent (box->lineEdit ());
          box->setCompleter (rigctld_completer_);
          rigctld_completer_ = nullptr;
        }
    }
}

// Replace the daemon entries of the CAT port box, which are the items with an
// endpoint. What the operator has in the box stays as it is. An open list
// keeps its rows, so that a pick takes the entry the operator sees; the
// entries are replaced when the list has closed.
void Configuration::impl::fill_rigctld_entries ()
{
  auto * const box = ui_->CAT_port_combo_box;
  rigctld_refill_due_ = box->view ()->isVisible ();
  if (rigctld_refill_due_) return;

  // a change of the text would run set_rig_invariants
  QSignalBlocker signals_blocker {box};
  auto * const edit = box->lineEdit ();
  auto const text = edit->text ();
  auto const cursor = edit->cursorPosition ();
  auto const selection_start = edit->selectionStart ();
  auto const selection_length = edit->selectedText ().size ();

  QList<int> old_rows;
  for (int index = 0; index < box->count (); ++index)
    {
      if (box->itemData (index, Qt::UserRole).isValid ()) old_rows.prepend (index);
    }
  // For another rig the box may already hold other items, its serial ports for
  // one: with nothing to take out or put in, leave them and the current one be.
  auto const entries = announced_entries ();
  if (old_rows.isEmpty () && entries.isEmpty ()) return;

  // The new ones first: Qt replaces the text when the box becomes empty and
  // when it gets its first item.
  for (auto const& entry : entries)
    {
      box->addItem (entry.text, entry.endpoint);
      box->setItemData (box->count () - 1, entry.toolTip, Qt::ToolTipRole);
    }
  for (auto const index : old_rows)  // the last one first
    {
      box->removeItem (index);
    }

  // Only when needed: setting the text ends an input method's composition and
  // forgets the undo history, and setCurrentIndex (-1) clears the text.
  if (box->currentIndex () != -1) box->setCurrentIndex (-1);
  if (edit->text () != text)
    {
      box->setEditText (text);
      if (selection_start >= 0) edit->setSelection (selection_start, selection_length);
      else edit->setCursorPosition (cursor);
    }
}

// The list of the CAT port box has closed, and a pick made in it has been
// dealt with.
void Configuration::impl::rigctld_list_closed ()
{
  if (ui_->CAT_port_combo_box->view ()->isVisible ()) return;  // opened again

  rigctld_list_used_ = false;
  if (rigctld_refill_due_) fill_rigctld_entries ();
}

auto Configuration::impl::validate_radio_settings () -> RadioValidationError
{
  set_rig_invariants ();
  if (!rig_available (ui_->rig_combo_box->currentText ()))
    return RadioValidationError::none;

  if (!ui_->PTT_method_button_group->checkedButton ()->isEnabled ())
    {
      return RadioValidationError::invalid_ptt_method;
    }

  auto ptt_method = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());
  auto ptt_port = ui_->PTT_port_combo_box->currentText ();
  auto const ptt_port_index = ui_->PTT_port_combo_box->findText (ptt_port);
  if ((TransceiverFactory::PTT_method_DTR == ptt_method || TransceiverFactory::PTT_method_RTS == ptt_method)
      && (ptt_port.trimmed ().isEmpty ()
          || (ptt_port_index >= 0
              && combo_box_item_disabled == ui_->PTT_port_combo_box->itemData (ptt_port_index, Qt::UserRole - 1))))
    {
      return RadioValidationError::invalid_ptt_port;
    }

  if (ui_->footswitch_enable_check_box->isChecked ())
    {
      auto const serial_CAT = TransceiverFactory::Capabilities::serial
        == transceiver_factory_.CAT_port_type (ui_->rig_combo_box->currentText ());
      auto const footswitch_port = ui_->footswitch_port_combo_box->currentText ().trimmed ();
      if (footswitch_port.isEmpty ()
          || footswitch_port_clashes (footswitch_port,
                                      serial_CAT ? ui_->CAT_port_combo_box->currentText () : QString {},
                                      ptt_method, ptt_port))
        {
          return RadioValidationError::invalid_footswitch_port;
        }
    }

  return RadioValidationError::none;
}

bool Configuration::impl::footswitch_port_clashes (QString const& footswitch_port,
                                                   QString const& cat_serial_port,
                                                   TransceiverFactory::PTTMethod ptt_method,
                                                   QString const& ptt_port)
{
  // Reduce a port name to the device it identifies, so different names for
  // the same adapter match: \\.\COM4 and COM4 on Windows; on Linux and
  // macOS symlinks such as /dev/serial/by-id/... resolve to /dev/ttyUSB0.
  auto device = [] (QString port) {
    port = port.trimmed ().remove (QRegularExpression {R"(^\\\\\.\\)"});
#ifndef Q_OS_WIN
    if (!port.isEmpty () && !port.startsWith ('/')) port.prepend ("/dev/");
    auto const canonical = QFileInfo {port}.canonicalFilePath ();
    if (!canonical.isEmpty ()) port = canonical;
#endif
    return port;
  };
#ifdef Q_OS_WIN
  auto constexpr case_sensitivity = Qt::CaseInsensitive;
#else
  auto constexpr case_sensitivity = Qt::CaseSensitive;
#endif
  auto same = [&] (QString const& a, QString const& b) {
    return !b.trimmed ().isEmpty ()
      && 0 == QString::compare (device (a), device (b), case_sensitivity);
  };
  if (footswitch_port.trimmed ().isEmpty ()) return false;
  if (same (footswitch_port, cat_serial_port)) return true;
  return (TransceiverFactory::PTT_method_DTR == ptt_method
          || TransceiverFactory::PTT_method_RTS == ptt_method)
    && same (footswitch_port, ptt_port);
}

void Configuration::impl::update_footswitch_controls ()
{
  auto const enabled = ui_->footswitch_enable_check_box->isChecked ();
  ui_->footswitch_port_label->setEnabled (enabled);
  ui_->footswitch_port_combo_box->setEnabled (enabled);
  ui_->footswitch_pin_label->setEnabled (enabled);
  ui_->footswitch_pin_combo_box->setEnabled (enabled);
}

bool Configuration::impl::validate ()
{
  auto const primary_invalid = update_udp_destination_error (ui_->udp_server_line_edit, ui_->udp_server_error_label);
  auto const adif_invalid = update_udp_destination_error (ui_->n1mm_server_name_line_edit, ui_->n1mm_server_error_label);
  if (primary_invalid || adif_invalid)
    {
      find_tab (primary_invalid ? ui_->udp_server_line_edit : ui_->n1mm_server_name_line_edit);
      auto error = primary_invalid ? ui_->udp_server_error_label : ui_->n1mm_server_error_label;
      // Focus scrolling and the expanded layout must settle before revealing the explanation.
      QTimer::singleShot (0, this, [this, error] {
          if (error->isVisible ())
            if (auto scroll = SettingsDialogLayout::pageScrollArea (ui_->reporting_tab))
              scroll->ensureWidgetVisible (error);
        });
      return false;
    }

  auto const radio_error = validate_radio_settings ();
#if !HAVE_HAMLIB_STREAM_API
  if (ui_->hamlib_audio_rx_check_box->isChecked () || ui_->hamlib_audio_tx_check_box->isChecked ())
    {
      find_tab (ui_->hamlib_audio_tx_check_box);
      MessageBox::critical_message (this, tr ("Hamlib network audio is unavailable"),
                                    tr ("This build of Hamlib does not provide audio streaming. Select local soundcard audio or install a streaming-enabled build."));
      return false;
    }
#endif
  if ((ui_->hamlib_audio_rx_check_box->isChecked () || ui_->hamlib_audio_tx_check_box->isChecked ())
      && is_tci_ && ui_->tci_audio_check_box->isChecked ())
    {
      MessageBox::critical_message (this, tr ("Select either Hamlib network audio or TCI audio"));
      return false;
    }

  // Latitude/longitude are conventional signed decimal degrees.  Allow both
  // fields to be empty (legacy/grid-only configuration), but if either is
  // supplied require a complete, in-range pair before accepting Settings.
  auto const latitude_text = ui_->latitude_line_edit->text ().trimmed ();
  auto const longitude_text = ui_->longitude_line_edit->text ().trimmed ();
  if (!latitude_text.isEmpty () || !longitude_text.isEmpty ())
    {
      if (!ui_->latitude_line_edit->hasAcceptableInput ()
          || !ui_->longitude_line_edit->hasAcceptableInput ())
        {
          find_tab (ui_->latitude_line_edit);
          MessageBox::critical_message (this, tr ("Invalid station coordinates"),
                                        tr ("Latitude must be between -90 and +90 degrees, "
                                            "and longitude between -180 and +180 degrees."));
          return false;
        }
    }

  // Do not rely on editingFinished having synchronized My Grid with the
  // coordinate fields before OK is clicked.  A valid coordinate pair must
  // lie inside the displayed six-character locator.
  if (!latitude_text.isEmpty () && !longitude_text.isEmpty ())
    {
      bool lat_ok {false};
      bool lon_ok {false};
      auto lat = latitude_text.toDouble (&lat_ok);
      auto lon = longitude_text.toDouble (&lon_ok);
      QString coordinate_grid;
      auto grid = ui_->grid_line_edit->text ().trimmed ().left (6);
      if (grid.size () < 6) grid += "mm";
      if (lat_ok && lon_ok && coordinates_to_grid (lat, lon, coordinate_grid)
          && coordinate_grid.compare (grid, Qt::CaseInsensitive) != 0)
        {
          find_tab (ui_->grid_line_edit);
          MessageBox::critical_message (this, tr ("Inconsistent station location"),
                                        tr ("Latitude and longitude must lie within the My Grid locator."));
          return false;
        }
    }

  // The sound card input is not the receive source with Hamlib network audio or radio IQ.
  bool const sound_input_unused = ui_->hamlib_audio_rx_check_box->isChecked ()
    || (radio_iq_rig_ && ui_->iq_audio_check_box->isChecked ());
  if (!sound_input_unused && ui_->sound_input_combo_box->currentIndex () < 0
      && next_audio_input_device_.isNull ())
    {
      find_tab (ui_->sound_input_combo_box);
      MessageBox::critical_message (this, tr ("Invalid audio input device"));
      return false;
    }

  if (!sound_input_unused && ui_->sound_input_channel_combo_box->currentIndex () < 0
      && next_audio_input_device_.isNull ())
    {
      find_tab (ui_->sound_input_combo_box);
      MessageBox::critical_message (this, tr ("Invalid audio input device"));
      return false;
    }

  if (!ui_->hamlib_audio_tx_check_box->isChecked ()
      && ui_->sound_output_combo_box->currentIndex () < 0
      && next_audio_output_device_.isNull ())
    {
      find_tab (ui_->sound_output_combo_box);
      MessageBox::information_message (this, tr ("Invalid audio output device"));
      // don't reject as we can work without an audio output
    }

  if (is_local_audio_output_active ())
    {
      auto const output_index = ui_->sound_output_combo_box->currentIndex ();
      auto const output_data = ui_->sound_output_combo_box->itemData (output_index);
      auto const output_info = output_data.canConvert<audio_info_type> ()
        ? output_data.value<audio_info_type> () : audio_info_type {};
      auto const selected_output_device = output_info.first;
      auto const selected_channel_index = ui_->sound_output_channel_combo_box->currentIndex ();
      auto const selected_output_channel = static_cast<AudioDevice::Channel> (selected_channel_index);
      bool const has_output_capabilities = !selected_output_device.isNull () && !output_info.second.isEmpty ();
      bool const output_channel_missing = has_output_capabilities
        && (selected_channel_index < AudioDevice::Mono || selected_channel_index > AudioDevice::Both);
      QString const output_channel_error = output_channel_missing
        ? tr ("Select a supported audio output channel for %1.")
            .arg (ui_->sound_output_combo_box->itemText (output_index))
        : output_channel_issue (output_index, selected_output_channel);
      bool const switched_to_local = committed_tx_output_.kind != TxOutputKind::Local;
      bool const output_route_changed = selected_output_device != audio_output_device_
        || selected_output_channel != audio_output_channel_;
      if (!output_channel_error.isEmpty ()
          && (output_route_changed || switched_to_local
              || ui_->configuration_tabs->currentWidget () == ui_->audio_tab))
        {
          find_tab (ui_->sound_output_channel_combo_box);
          MessageBox::warning_message (this, tr ("Unsupported audio output channel"),
                                       output_channel_error);
          return false;
        }
    }

  if (RadioValidationError::invalid_ptt_method == radio_error)
    {
      find_tab (ui_->PTT_method_button_group->checkedButton ());
      MessageBox::critical_message (this, tr ("Invalid PTT method"));
      return false;
    }

  if (RadioValidationError::invalid_ptt_port == radio_error)
    {
      find_tab (ui_->PTT_port_combo_box);
      MessageBox::critical_message (this, tr ("Invalid PTT port"));
      return false;
    }

  if (RadioValidationError::invalid_footswitch_port == radio_error)
    {
      find_tab (ui_->footswitch_port_combo_box);
      MessageBox::critical_message (this, tr ("Invalid footswitch port"),
                                    tr ("Select a serial port for the footswitch that is not "
                                        "used for CAT or PTT."));
      return false;
    }

  if (ui_->rbField_Day->isEnabled () && ui_->rbField_Day->isChecked () &&
      !ui_->Field_Day_Exchange->hasAcceptableInput ())
    {
      find_tab (ui_->Field_Day_Exchange);
      MessageBox::critical_message (this, tr ("Invalid Contest Exchange")
                                    , tr ("You must input a valid ARRL Field Day exchange"));
      return false;
    }

  if (ui_->rbRTTY_Roundup->isEnabled () && ui_->rbRTTY_Roundup->isChecked () &&
      !ui_->RTTY_Exchange->hasAcceptableInput ())
    {
      find_tab (ui_->RTTY_Exchange);
      MessageBox::critical_message (this, tr ("Invalid Contest Exchange")
                                    , tr ("You must input a valid ARRL RTTY Roundup exchange"));
      return false;
    }

  if (dns_lookup_id_ > -1)
    {
      find_tab (ui_->udp_server_line_edit);
      MessageBox::information_message (this, tr ("Pending DNS lookup, please try again later"));
      return false;
    }

  return true;
}

int Configuration::impl::exec ()
{
  // macros can be modified in the main window
  next_macros_.setStringList (macros_.stringList ());

  have_rig_ = rig_active_ || pending_rig_open_;
  if (recovery_.active ()) have_rig_ = true;
  recovery_manual_replacement_ = false;
  rig_changed_ = false;

  // pick up USB serial adapters plugged in since the dialog was last shown
  auto const ports = available_serial_ports ();
  fill_port_combo_box (ui_->footswitch_port_combo_box, ports);

  initialize_models (&ports);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  checked_alert_output ();
  // Qt 5 has no device-change signal. Only poll pages that show the route.
  QTimer refresh_outputs;
  connect (&refresh_outputs, &QTimer::timeout, this, &Configuration::impl::update_alert_audio_status);
  auto update_polling = [this, &refresh_outputs] {
    auto const page = ui_->configuration_tabs->currentWidget ();
    if (page == ui_->audio_tab || page == ui_->decode_rules_tab)
      refresh_outputs.start (2000);
    else
      refresh_outputs.stop ();
  };
  update_polling ();
  connect (ui_->configuration_tabs, &QTabWidget::currentChanged, &refresh_outputs,
           [this, update_polling, &refresh_outputs] {
             update_polling ();
             if (refresh_outputs.isActive ()) update_alert_audio_status ();
           });
#endif
  // The Windows Hamlib backup is created after construction, so read file details on each open.
  display_file_information ();

  // Rig recovery can open Settings while the direct editor owns the rule draft.
  if (!direct_rule_editor_active_) return QDialog::exec ();
  auto * tabs = ui_->configuration_tabs;
  auto const index = tabs->indexOf (ui_->decode_rules_tab);
  tabs->setTabEnabled (index, false);
  auto const result = QDialog::exec ();
  tabs->setTabEnabled (index, true);
  return result;
}

TransceiverFactory::ParameterPack Configuration::impl::gather_rig_data ()
{
  update_network_credentials (true);
  return current_rig_data ();
}

TransceiverFactory::ParameterPack Configuration::impl::current_rig_data () const
{
  TransceiverFactory::ParameterPack result;
  result.rig_name = ui_->rig_combo_box->currentText ();
  if (!rig_available (result.rig_name) && result.rig_name == rig_params_.rig_name)
    return rig_params_;

  switch (transceiver_factory_.CAT_port_type (result.rig_name))
    {
    case TransceiverFactory::Capabilities::tci:
      result.tci_port = ui_->CAT_port_combo_box->currentText ();
      result.network_port = rig_params_.network_port;
      result.usb_port = rig_params_.usb_port;
      result.serial_port = rig_params_.serial_port;
      break;

    case TransceiverFactory::Capabilities::network:
      result.network_port = ui_->CAT_port_combo_box->currentText ();
      result.tci_port = rig_params_.tci_port;
      result.usb_port = rig_params_.usb_port;
      result.serial_port = rig_params_.serial_port;
      break;

    case TransceiverFactory::Capabilities::usb:
      result.usb_port = ui_->CAT_port_combo_box->currentText ();
      result.tci_port = rig_params_.tci_port;
      result.network_port = rig_params_.network_port;
      result.serial_port = rig_params_.serial_port;
      break;

    default:
      result.serial_port = ui_->CAT_port_combo_box->currentText ();
      result.tci_port = rig_params_.tci_port;
      result.network_port = rig_params_.network_port;
      result.usb_port = rig_params_.usb_port;
      break;
    }

  if (transceiver_factory_.has_network_credentials (result.rig_name)
      && result.rig_name == network_credentials_rig_
      && result.network_port == network_credentials_endpoint_)
    {
      result.network_username = ui_->network_username_line_edit->text ();
      result.network_password = ui_->network_password_line_edit->text ();
    }
  result.baud = ui_->CAT_serial_baud_combo_box->currentText ().toInt ();
  result.data_bits = static_cast<TransceiverFactory::DataBits> (ui_->CAT_data_bits_button_group->checkedId ());
  result.stop_bits = static_cast<TransceiverFactory::StopBits> (ui_->CAT_stop_bits_button_group->checkedId ());
  result.handshake = static_cast<TransceiverFactory::Handshake> (ui_->CAT_handshake_button_group->checkedId ());
  result.force_dtr = ui_->force_DTR_combo_box->isEnabled () && ui_->force_DTR_combo_box->currentIndex () > 0;
  result.dtr_high = ui_->force_DTR_combo_box->isEnabled () && 1 == ui_->force_DTR_combo_box->currentIndex ();
  result.force_rts = ui_->force_RTS_combo_box->isEnabled () && ui_->force_RTS_combo_box->currentIndex () > 0;
  result.rts_high = ui_->force_RTS_combo_box->isEnabled () && 1 == ui_->force_RTS_combo_box->currentIndex ();
  result.poll_interval = ui_->CAT_poll_interval_spin_box->value ();
  if (ui_->PWR_and_SWR_check_box->isChecked ()) result.poll_interval |= do__pwr;
  if (is_tci_ && ui_->tci_audio_check_box->isChecked ()) result.poll_interval |= tci__audio;
  bool const radio_iq = radio_iq_rig_ && ui_->iq_audio_check_box->isChecked ();
  if (radio_iq) result.poll_interval |= iq__audio;
  result.ptt_type = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());
  result.ptt_port = ui_->PTT_port_combo_box->currentText ();
  result.audio_source = static_cast<TransceiverFactory::TXAudioSource> (ui_->TX_audio_source_button_group->checkedId ());
  result.hamlib_audio_rx = HAVE_HAMLIB_STREAM_API
    && !radio_iq
    && transceiver_factory_.may_have_hamlib_audio_rx (result.rig_name)
    && ui_->hamlib_audio_rx_check_box->isChecked ();
  result.hamlib_audio_tx = HAVE_HAMLIB_STREAM_API
    && transceiver_factory_.may_have_hamlib_audio_tx (result.rig_name)
    && ui_->hamlib_audio_tx_check_box->isChecked ();
  result.split_mode = static_cast<TransceiverFactory::SplitMode> (ui_->split_mode_button_group->checkedId ());
  return result;
}

void Configuration::impl::accept ()
{
  stop_test_ptt ();
  // Called when OK button is clicked.
  if (!validate ())
    {
      return;			// not accepting
    }

  bool const edit_rules = !direct_rule_editor_active_ && simple_decode_settings_
    && decode_rule_profile_.status == DecodeRules::RuleSettingsStatus::Valid;
  if (edit_rules)
    {
      next_builtin_rules_ = simple_decode_settings_->builtins ();
    }

  std::optional<DecodeRules::RuleSettings> updated_decode_rules;
  if (edit_rules && (next_decode_rules_ != decode_rule_profile_.custom.rules || next_builtin_rules_ != decode_rule_profile_.builtins))
    {
      updated_decode_rules = DecodeRules::compile_rule_settings (next_decode_rules_);
      if (updated_decode_rules->status != DecodeRules::RuleSettingsStatus::Valid)
        {
          ui_->configuration_tabs->setCurrentWidget (ui_->decode_rules_tab);
          MessageBox::warning_message (this, tr ("Could not save decode rules"), updated_decode_rules->errors.value (0));
          return;
        }
    }

  auto const temp_rig_params = gather_rig_data ();
  // Keep the actual connection profile when the widgets only supply display defaults.
  auto const current = pending_rig_open_ ? pending_rig_parameters_
    : rig_active_ ? opened_rig_params_
    : recovery_.active () ? recovery_parameters_ : presented_rig_params_;
  bool const matches_current = rig_params_match (temp_rig_params, current);
  if (!matches_current)
    {
      if (tx_inhibit_blocks_rig_restart (temp_rig_params, false))
        {
          warn_tx_inhibit_restart_blocked ();
          return;
        }
      recovery_qualification_suspended_ = true;
      cancel_recovery ();
      radio_iq_open_retries_ = 0;
      if (!open_rig ()) return;
    }

  if (updated_decode_rules && !save_decode_rules (*updated_decode_rules, next_builtin_rules_, this))
    {
      ui_->configuration_tabs->setCurrentWidget (ui_->decode_rules_tab);
      return;
    }

  auto const sound_error = next_sounds_.save (sounds_);
  if (!sound_error.isEmpty ())
    {
      ui_->configuration_tabs->setCurrentWidget (ui_->decode_rules_tab);
      MessageBox::warning_message (this, tr ("Could not save alert sounds"), sound_error);
      return;
    }

  QDialog::accept();            // do this before accessing custom
                                // models so that any changes in
                                // delegates in views get flushed to
                                // the underlying models before we
                                // access them

  sync_transceiver (true);	// force an update

  //
  // from here on we are bound to accept the new configuration
  // parameters so extract values from models and make them live
  //

  interface_theme_ = selected_interface_theme ();
  if (next_font_ != font_)
    {
      font_ = next_font_;
      Q_EMIT self_->text_font_changed (font_);
    }

  if (next_decoded_text_font_ != decoded_text_font_)
    {
      decoded_text_font_ = next_decoded_text_font_;
      Q_EMIT self_->decoded_text_font_changed (decoded_text_font_);
    }

  remember_network_password_ = transceiver_factory_.has_network_credentials (temp_rig_params.rig_name)
    && ui_->remember_network_password_check_box->isChecked ();
  if (temp_rig_params.rig_name != rig_params_.rig_name && !rig_available (rig_params_.rig_name))
    {
      // Keep the disabled entry until OK so Cancel can restore the saved rig.
      QSignalBlocker blocker {ui_->rig_combo_box};
      ui_->rig_combo_box->removeItem (ui_->rig_combo_box->findText (rig_params_.rig_name));
    }
  rig_params_ = matches_current ? current : temp_rig_params;
  presented_rig_params_ = temp_rig_params;
  rig_is_dummy_ = TransceiverFactory::basic_transceiver_name_ == rig_params_.rig_name;
  is_tci_ = rig_available (rig_params_.rig_name) && rig_params_.rig_name.startsWith ("TCI Cli");
  radio_iq_rig_ = HamlibIqReceiver::supported () && transceiver_factory_.may_have_radio_iq (rig_params_.rig_name);
  if (radio_iq_rig_) hamlib_audio_choice_ = next_hamlib_audio_choice_;

  // Qt 6 compares devices by ID and direction. A renamed device still
  // needs its new description saved even when the stream can keep running.
  next_audio_input_device_ = ui_->sound_input_combo_box->currentData ().value<audio_info_type> ().first;
  next_audio_output_device_ = ui_->sound_output_combo_box->currentData ().value<audio_info_type> ().first;

  if (next_audio_input_channel_ != static_cast<AudioDevice::Channel> (ui_->sound_input_channel_combo_box->currentIndex ()))
    {
      next_audio_input_channel_ = static_cast<AudioDevice::Channel> (ui_->sound_input_channel_combo_box->currentIndex ());
    }
  Q_ASSERT (next_audio_input_channel_ <= AudioDevice::Right);

  auto const selected_output_channel_index = ui_->sound_output_channel_combo_box->currentIndex ();
  if (selected_output_channel_index >= AudioDevice::Mono
      && selected_output_channel_index <= AudioDevice::Both
      && next_audio_output_channel_ != static_cast<AudioDevice::Channel> (selected_output_channel_index))
    {
      next_audio_output_channel_ = static_cast<AudioDevice::Channel> (selected_output_channel_index);
    }
  Q_ASSERT (next_audio_output_channel_ <= AudioDevice::Both);

  if (audio_input_device_ != next_audio_input_device_ || next_audio_input_device_.isNull ())
    {
      restart_sound_input_device_ = true;
    }
  audio_input_device_ = next_audio_input_device_;
  if (audio_input_channel_ != next_audio_input_channel_)
    {
      audio_input_channel_ = next_audio_input_channel_;
      restart_sound_input_device_ = true;
    }
  if (audio_output_device_ != next_audio_output_device_ || next_audio_output_device_.isNull ())
    {
      restart_sound_output_device_ = true;
    }
  audio_output_device_ = next_audio_output_device_;
  if (audio_output_channel_ != next_audio_output_channel_)
    {
      audio_output_channel_ = next_audio_output_channel_;
      restart_sound_output_device_ = true;
    }
  // qDebug () << "Configure::accept: audio i/p:" << audio_device_settings_name (audio_input_device_)
  //           << "chan:" << audio_input_channel_
  //           << "o/p:" << audio_device_settings_name (audio_output_device_)
  //           << "chan:" << audio_output_channel_
  //           << "reset i/p:" << restart_sound_input_device_
  //           << "reset o/p:" << restart_sound_output_device_;

  auto next_identity = station_identity_.settings ();
  next_identity.my_callsign = ui_->callsign_line_edit->text ();
  next_identity.my_grid = ui_->grid_line_edit->text ();
  bool lat_ok {false};
  bool lon_ok {false};
  auto lat = ui_->latitude_line_edit->text ().toDouble (&lat_ok);
  auto lon = ui_->longitude_line_edit->text ().toDouble (&lon_ok);
  next_identity.have_home_coordinates = lat_ok && lon_ok
    && std::isfinite (lat) && std::isfinite (lon)
    && lat >= -90. && lat <= 90. && lon >= -180. && lon <= 180.;
  if (next_identity.have_home_coordinates)
    {
      next_identity.home_latitude = lat;
      next_identity.home_longitude = lon;
    }
  next_identity.op_call = ui_->opCallEntry->text ();
  auto const region_key = ui_->region_combo_box->currentData (Qt::EditRole);
  if (region_key.userType () == qMetaTypeId<IARURegions::Region> ())
    {
      auto const region = region_key.value<IARURegions::Region> ();
      if (region >= IARURegions::ALL && region < IARURegions::SENTINAL) next_identity.region = region;
    }
  next_identity.use_dynamic_grid = ui_->use_dynamic_grid->isChecked ();
  bool const region_changed = next_identity.region != station_identity_.region ();
  station_identity_.commit (std::move (next_identity));
  if (region_changed) Q_EMIT self_->region_changed (station_identity_.region ());
  FD_exchange_= ui_->Field_Day_Exchange->text ().toUpper ();
  RTTY_exchange_= ui_->RTTY_Exchange->text ().toUpper ();
  Contest_Name_= ui_->Contest_Name->text ().toUpper ();
  if (rig_available (rig_params_.rig_name))
    {
      PWR_and_SWR_ = ui_->PWR_and_SWR_check_box->isChecked ();
      check_SWR_ = ui_->check_SWR_check_box->isChecked ();
    }

  sounds_ = next_sounds_;
  int const selected_sound = ui_->voices_combo_box->currentIndex ();
  if (selected_sound >= 0 && selected_sound < sounds_.sets.size ())
    {
      sound_set_ = selected_sound;
      sound_set_unavailable_ = false;
    }
  alert_output_pin_ = current_alert_pin ();
  committed_tx_output_ = current_tx_output ();

  auto const previous_decodes_from_top = decodes_from_top_;

  spot_to_psk_reporter_ = ui_->psk_reporter_check_box->isChecked ();
  psk_reporter_tcpip_ = ui_->psk_reporter_tcpip_check_box->isChecked ();
  eqsl_username_ = ui_->eqsluser_edit->text ();
  eqsl_passwd_ = ui_->eqslpasswd_edit->text ();
  eqsl_nickname_ = ui_->eqslnick_edit->text ();
  id_interval_ = ui_->CW_id_interval_spin_box->value ();
  align_steps_ = ui_->align_spin_box->value ();
  align_steps2_ = ui_->align_spin_box2->value ();
  ntrials_ = ui_->sbNtrials->value ();
  volume_ = ui_->TCI_spin_box->value ();
  hamlib_audio_rx_attenuation_db_ = ui_->hamlib_audio_rx_attenuation_spin_box->value ();
  // it may have been changed while the dialog showed another rig
  if (radio_iq_rig_open ()) transceiver_iq_attenuation (hamlib_audio_rx_attenuation_db_);
  txDelay_ = ui_->sbTxDelay->value ();
  aggressive_ = ui_->sbAggressive->value ();
  degrade_ = ui_->sbDegrade->value ();
  RxBandwidth_ = ui_->sbBandwidth->value ();
  tci_audio_ = ui_->tci_audio_check_box->isChecked ();
  iq_audio_ = ui_->iq_audio_check_box->isChecked ();
  id_after_73_ = ui_->CW_id_after_73_check_box->isChecked ();
  tx_frequency_corrections_allowed_ = ui_->tx_frequency_corrections_check_box->isChecked ();
  progressBar_red_ = ui_->progress_bar_check_box->isChecked ();
  monitor_off_at_startup_ = ui_->monitor_off_check_box->isChecked ();
  monitor_last_used_ = ui_->monitor_last_used_check_box->isChecked ();
  type_2_msg_gen_ = static_cast<Type2MsgGen> (ui_->type_2_msg_gen_combo_box->currentIndex ());
  logging_preferences_.log_as_rtty = ui_->log_as_RTTY_check_box->isChecked ();
  logging_preferences_.report_in_comments = ui_->report_in_comments_check_box->isChecked ();
  logging_preferences_.spec_op_in_comments = ui_->specOp_in_comments_check_box->isChecked ();
  logging_preferences_.prompt_to_log = ui_->prompt_to_log_check_box->isChecked ();
  logging_preferences_.auto_log = ui_->cbAutoLog->isChecked ();
  logging_preferences_.contesting_only = ui_->cbContestingOnly->isChecked ();
  logging_preferences_.zz00 = ui_->cbZZ00->isChecked ();
  logging_preferences_.log_4_digit_grids = ui_->cbLog4digitGrids->isChecked ();
  decodes_from_top_ = ui_->decodes_from_top_check_box->isChecked ();
  insert_blank_ = ui_->insert_blank_check_box->isChecked ();
  detailed_blank_ = ui_->cb_detailed_blank_line->isChecked ();
  DXCC_ = ui_->DXCC_check_box->isChecked ();
  gridMap_= ui_->Map_Grid_to_State->isChecked ();
  gridMapAll_ = ui_->Map_All_Messages->isChecked();
  ppfx_ = ui_->ppfx_check_box->isChecked ();
  miles_ = ui_->miles_check_box->isChecked ();
  quick_call_ = ui_->quick_call_check_box->isChecked ();
  disable_TX_on_73_ = ui_->disable_TX_on_73_check_box->isChecked ();
  force_call_1st_ = ui_->force_call_1st_check_box->isChecked ();
  alternate_bindings_ = ui_->alternate_bindings_check_box->isChecked ();
  watchdog_ = ui_->tx_watchdog_spin_box->value ();
  tune_watchdog_ = ui_->tune_watchdog_check_box->isChecked ();
  footswitch_enabled_ = ui_->footswitch_enable_check_box->isChecked ();
  footswitch_port_ = ui_->footswitch_port_combo_box->currentText ().trimmed ();
  footswitch_pin_ = qMax (0, ui_->footswitch_pin_combo_box->currentIndex ());
  tune_watchdog_time_ = ui_->tune_watchdog_spin_box->value ();
  TX_messages_ = ui_->TX_messages_check_box->isChecked ();
  data_mode_ = static_cast<DataMode> (ui_->TX_mode_button_group->checkedId ());
  auto const previous_mode_control = radio_mode_policy_.state ();
  radio_mode_policy_.configure (expected_rig_mode ());
  notify_mode_control (previous_mode_control);
  bLowSidelobes_ = ui_->rbLowSidelobes->isChecked();
  save_directory_.setPath (ui_->save_path_display_label->text ());
  azel_directory_.setPath (ui_->azel_path_display_label->text ());
  enable_VHF_features_ = ui_->enable_VHF_features_check_box->isChecked ();
  decode_at_52s_ = ui_->decode_at_52s_check_box->isChecked ();
  kHz_without_k_ = ui_->kHz_without_k_check_box->isChecked ();
  button_coloring_disabled_ = ui_->disable_button_coloring_check_box->isChecked ();
  Wait_features_enabled_ = ui_->enable_Wait_features_check_box->isChecked ();
  showDistance_ = ui_->cb_showDistance->isChecked();
  showAzimuth_ = ui_->cb_showAzimuth->isChecked();
  align_ = ui_->cb_Align->isChecked();
  repeat_Tx_ = ui_->repeat_Tx_check_box->isChecked ();
  repeat_Tx_limit_ = ui_->repeat_Tx_limit_spin_box->value ();
  auto_astro_ = ui_->auto_astro_check_box->isChecked ();
  single_decode_ = ui_->single_decode_check_box->isChecked ();
  twoPass_ = ui_->cbTwoPass->isChecked ();
  bSuperFox_ = ui_->cbSuperFox->isChecked ();
  Individual_Contest_Name_ = ui_->cbContestName->isChecked ();
  NCCC_Sprint_ = ui_->cb_NCCC_Sprint->isChecked ();
  bSpecialOp_ = ui_->cbSpecialOpActivity->isChecked ();
  bCloudLog_ = ui_->cbCloudlog->isChecked ();
  send_to_eqsl_ = ui_->cbEQSL->isChecked ();
  cloudLogApiUrl_ = ui_->leCloudlogApiUrl->text ();
  cloudLogApiKey_ = ui_->leCloudlogApiKey->text ();
  cloudLogStationID_ = cloudlog_station_profile_id ();
  cloudLogRadioEnabled_ = ui_->cbCloudlogRadio->isChecked ();
  cloudLogRadioName_ = ui_->leCloudlogRadioName->text ().trimmed ();
  if (cloudLogRadioName_.isEmpty ())
    {
      cloudLogRadioName_ = QStringLiteral ("WSJT-X");
    }
  SelectedActivity_ = ui_->special_op_activity_button_group->checkedId();
  x2ToneSpacing_ = ui_->cbx2ToneSpacing->isChecked ();
  x4ToneSpacing_ = ui_->cbx4ToneSpacing->isChecked ();
  auto const calibration_changed = calibration_.intercept != ui_->calibration_intercept_spin_box->value ()
    || calibration_.slope_ppm != ui_->calibration_slope_ppm_spin_box->value ();
  calibration_.intercept = ui_->calibration_intercept_spin_box->value ();
  calibration_.slope_ppm = ui_->calibration_slope_ppm_spin_box->value ();
  if (calibration_changed) reproject_frequencies ();
  sortAlphabetically_ = ui_->cbSortAlphabetically->isChecked ();
  hideCARD_ = ui_->cbHideCARD->isChecked ();
  AzElExtraLines_ = ui_->checkBoxAzElExtraLines->isChecked ();
  pwrBandTxMemory_ = ui_->checkBoxPwrBandTxMemory->isChecked ();
  pwrBandTuneMemory_ = ui_->checkBoxPwrBandTuneMemory->isChecked ();
  OTPinterval_=ui_->sbOTPinterval->value();
  OTPSeed_=ui_->OTPSeed->text();
  auto const otp_url = FoxVerifier::normalize_url (ui_->OTPUrl->text ());
  OTPUrl_ = otp_url.isEmpty () ? FoxVerifier::default_url () : otp_url;
  ui_->OTPUrl->setText (OTPUrl_);
  OTPEnabled_=ui_->cbOTP->isChecked();
  ShowOTP_=ui_->cbShowOTP->isChecked();

  auto new_server = ui_->udp_server_line_edit->text ().trimmed ();
  auto new_interfaces = get_selected_network_interfaces (ui_->udp_interfaces_combo_box);
  if (new_server != udp_server_name_ || new_interfaces != udp_interface_names_)
    {
      udp_server_name_ = new_server;
      udp_interface_names_ = new_interfaces;
      Q_EMIT self_->udp_server_changed (udp_server_name_, udp_interface_names_);
    }

  auto new_port = ui_->udp_server_port_spin_box->value ();
  if (new_port != udp_server_port_)
    {
      udp_server_port_ = new_port;
      Q_EMIT self_->udp_server_port_changed (udp_server_port_);
    }

  auto new_TTL = ui_->udp_TTL_spin_box->value ();
  if (new_TTL != udp_TTL_)
    {
      udp_TTL_ = new_TTL;
      Q_EMIT self_->udp_TTL_changed (udp_TTL_);
    }

  if (ui_->accept_udp_requests_check_box->isChecked () != accept_udp_requests_)
    {
      accept_udp_requests_ = ui_->accept_udp_requests_check_box->isChecked ();
      Q_EMIT self_->accept_udp_requests_changed (accept_udp_requests_);
    }

  n1mm_server_name_ = ui_->n1mm_server_name_line_edit->text ();
  n1mm_server_port_ = ui_->n1mm_server_port_spin_box->value ();
  broadcast_to_n1mm_ = ui_->enable_n1mm_broadcast_check_box->isChecked ();

  udpWindowToFront_ = ui_->udpWindowToFront->isChecked ();
  udpWindowRestore_ = ui_->udpWindowRestore->isChecked ();

  if (macros_.stringList () != next_macros_.stringList ())
    {
      macros_.setStringList (next_macros_.stringList ());
    }

  if (frequencies_.frequency_list () != next_frequencies_.frequency_list ())
    {
      frequencies_.frequency_list (next_frequencies_.frequency_list ());
      frequencies_.sort (FrequencyList_v2_101::frequency_column);
    }

  if (stations_.station_list () != next_stations_.station_list ())
    {
      stations_.station_list (next_stations_.station_list ());
      stations_.sort (StationList::band_column);
    }

  best_sp_new_dxcc_ = ui_->best_sp_new_dxcc_check_box->isChecked ();
  best_sp_new_call_on_band_ = ui_->best_sp_new_call_on_band_check_box->isChecked ();
  highlight_73_ = ui_->highlight_73_check_box->isChecked ();
  alternate_erase_button_ = ui_->alternate_erase_button_check_box->isChecked ();
  show_country_names_ = ui_->show_country_names_check_box->isChecked ();
  LotW_days_since_upload_ = ui_->LotW_days_since_upload_spin_box->value ();
  lotw_users_.set_age_constraint (LotW_days_since_upload_);

  clear_DXcall_ = ui_->cbClearDXcall->isChecked();
  clear_DXgrid_ = ui_->cbClearDXgrid->isChecked();
  erase_BandActivity_ = ui_->cbEraseBandActivity->isChecked();
  set_RXtoTX_ = ui_->cbRxToTxAfterQSO->isChecked();
  NCCC_Sprint_ = ui_->cb_NCCC_Sprint->isChecked();
  alert_Enabled_ = ui_->pbAlerts->isChecked();
  checked_alert_output ();

  auto const language = ui_->language_combo_box->currentData ().toString ();
  if (language != ui_language_preference_)
    {
      ui_language_preference_ = language;
      Q_EMIT self_->ui_language_preference_changed (language);
    }

  bool const update_enabled = ui_->auto_update_check_box->isChecked ();
  auto const update_channel = ui_->update_channel_combo_box->currentData ().toString ();
  if (update_enabled != update_check_enabled_ || update_channel != update_check_channel_)
    {
      update_check_enabled_ = update_enabled;
      update_check_channel_ = update_channel;
      Q_EMIT self_->update_check_preferences_changed (update_enabled, update_channel);
    }

  HistorySettings next_history;
  next_history.adif_log_file = next_adif_log_file_;
  next_history.supplemental_history_files = next_supplemental_history_files_;
  next_history.supplemental_history_folders = next_supplemental_history_folders_;
  next_history.highlight_by_mode = ui_->highlight_by_mode_check_box->isChecked ();
  next_history.highlight_only_fields = ui_->only_fields_check_box->isChecked ();
  next_history.include_WAE_entities = ui_->include_WAE_check_box->isChecked ();
  history_settings_.commit (std::move (next_history), [&] {
      next_adif_log_file_ = history_settings_.custom_adif_log_file ();
      next_supplemental_history_files_ = history_settings_.supplemental_history_files ();
      next_supplemental_history_folders_ = history_settings_.supplemental_history_folders ();
      if (updated_decode_rules)
        apply_decode_rules (std::move (*updated_decode_rules), next_builtin_rules_);
      write_settings ();		// make visible to all
    });
  if (previous_decodes_from_top != decodes_from_top_)
    {
      Q_EMIT self_->decodes_from_top_changed (decodes_from_top_);
    }
  if (suggestion_notice_state_.commit (FrequencyList_v2_101::default_items (),
                                       frequencies_.frequency_list ()))
    persist_seen_suggestions ();
}

void Configuration::impl::reject ()
{
  stop_test_ptt ();
  suggestion_notice_state_.cancel ();
  if (dns_lookup_id_ > -1)
    {
      QHostInfo::abortHostLookup (dns_lookup_id_);
      dns_lookup_id_ = -1;
    }

  initialize_models ();		// reverts to settings as at exec ()

  // check if the Transceiver instance changed, in which case we need
  // to re open any prior Transceiver type
  if (!recovery_.active () && !recovery_stopped_
      && (rig_changed_ || recovery_manual_replacement_))
    {
      pending_rig_open_ = false;
      if (have_rig_)
        {
          // we have to do this since the rig has been opened since we
          // were exec'ed even though it might fail
          open_rig ();
        }
      else
        {
          close_rig ();
        }
    }

  // qDebug () << "Configure::reject: audio i/p:" << audio_device_settings_name (audio_input_device_)
  //           << "chan:" << audio_input_channel_
  //           << "o/p:" << audio_device_settings_name (audio_output_device_)
  //           << "chan:" << audio_output_channel_
  //           << "reset i/p:" << restart_sound_input_device_
  //           << "reset o/p:" << restart_sound_output_device_;

  QDialog::reject ();
}

void Configuration::impl::on_font_push_button_clicked ()
{
  next_font_ = QFontDialog::getFont (nullptr, next_font_, this, QString {}, font_dialog_options ());
}

bool Configuration::impl::save_decode_rules (DecodeRules::RuleSettings const& rules,
                                             DecodeRules::BuiltinRuleSettings const& builtins, QWidget * parent)
{
  if (rules.status == DecodeRules::RuleSettingsStatus::Valid
      && DecodeRules::save_decode_rule_profile (*settings_, rules.rules, builtins)) return true;
  MessageBox::warning_message (parent, tr ("Could not save decode rules"),
                               rules.errors.value (0, tr ("The decode rules could not be written to this profile.")));
  return false;
}

void Configuration::impl::apply_decode_rules (DecodeRules::RuleSettings rules, DecodeRules::BuiltinRuleSettings const& builtins)
{
  decode_rule_profile_.custom = std::move (rules);
  decode_rule_profile_.builtins = builtins;
  next_decode_rules_ = decode_rule_profile_.custom.rules;
  next_builtin_rules_ = builtins;
  refresh_decode_rule_summary ();
  update_highlighting_rules ();
  if (decode_highlighing_model_.items () != builtins.colors)
    {
      decode_highlighing_model_.items (builtins.colors);
      Q_EMIT self_->decode_highlighting_changed (decode_highlighing_model_);
    }
  Q_EMIT self_->decode_rules_changed ();
}

void Configuration::impl::recover_decode_rules ()
{
  if (decode_rule_profile_.status == DecodeRules::RuleSettingsStatus::MigrationPending)
    {
      auto profile = DecodeRules::load_decode_rule_profile (
        *settings_, writeable_data_dir_.absoluteFilePath (QStringLiteral ("ignore.list")));
      if (profile.status == DecodeRules::RuleSettingsStatus::MigrationPending)
        {
          MessageBox::warning_message (this, tr ("Could not migrate decode rules"),
                                       tr ("Check that the profile is writable. If ignore.list exists, "
                                           "check that it is readable and contains no more than 4,096 distinct stations."));
          return;
        }
      decode_rule_profile_.status = profile.status;
      decode_rule_profile_.imported_paused_ignore_entries = profile.imported_paused_ignore_entries;
      apply_decode_rules (std::move (profile.custom), profile.builtins);
      return;
    }
  if (decode_rule_profile_.status != DecodeRules::RuleSettingsStatus::Invalid) return;
  if (MessageBox::Yes != MessageBox::query_message (
        this, tr ("Rebuild Decode Rules"),
        tr ("Rebuild this profile's decode rules from its older settings? "
            "Edits made since migration may be missing. WSJT-X keeps the unreadable data in the profile. "
            "The rebuild takes effect immediately."),
        {}, MessageBox::Yes | MessageBox::No, MessageBox::No))
    return;
  auto recovered = DecodeRules::recover_decode_rule_profile (
    *settings_, writeable_data_dir_.absoluteFilePath (QStringLiteral ("ignore.list")));
  if (!recovered)
    {
      MessageBox::warning_message (this, tr ("Could not rebuild decode rules"),
                                   tr ("Check that the profile is writable. If ignore.list exists, "
                                       "check that it is readable and contains no more than 4,096 distinct stations."));
      return;
    }
  decode_rule_profile_.status = recovered->status;
  decode_rule_profile_.imported_paused_ignore_entries = recovered->imported_paused_ignore_entries;
  apply_decode_rules (std::move (recovered->custom), recovered->builtins);
}

void Configuration::impl::bind_rule_preview (DecodeRulesEditorWidget& editor, QString const& key)
{
  if (settings_->contains (key)) editor.set_preview_visible (settings_->value (key).toBool ());
  connect (&editor, &DecodeRulesEditorWidget::preview_toggled, this, [this, key] (bool visible) {
    settings_->setValue (key, visible);
  });
}

QStringList Configuration::impl::country_abbreviated_names (std::optional<bool> include_wae) const
{
  return country_abbreviated_names_provider_ ? country_abbreviated_names_provider_ (include_wae) : QStringList {};
}

bool Configuration::impl::is_known_dxcc_prefix (QString const& token, std::optional<bool> include_wae) const
{
  return known_dxcc_prefix_resolver_ && known_dxcc_prefix_resolver_ (token, include_wae);
}

int Configuration::impl::enabled_custom_rule_count (QList<DecodeRules::PolicyRule> const& rules) const
{
  int count = 0;
  for (auto const& rule : rules)
    if (rule.definition_.enabled_) ++count;
  return count;
}

bool Configuration::impl::open_staged_advanced_rules (QWidget * parent,
                                                      QList<DecodeRules::PolicyRule>& rules,
                                                      DecodeRules::BuiltinRuleSettings& builtins,
                                                      bool audio_enabled,
                                                      QFont const& decode_font,
                                                      QString const& preview_key)
{
  DecodeRulesDialog dialog {rules, decode_rule_samples_ ? decode_rule_samples_ () : QList<DecodeRules::EditorSample> {},
                            parent, builtins, builtin_rule_preview_, audio_enabled, decode_font};
  dialog.setWindowModality (Qt::WindowModal);
  bind_rule_preview (dialog.editor (), preview_key);
  if (dialog.exec () != QDialog::Accepted) return false;
  rules = dialog.rules ();
  builtins = dialog.builtins ();
  return true;
}

void Configuration::impl::refresh_decode_rule_summary ()
{
  using DecodeRules::RuleSettingsStatus;
  auto const status = decode_rule_profile_.status;
  bool const editable = status == RuleSettingsStatus::Valid;
  ui_->decode_rules_editor_host->setVisible (editable);
  ui_->decode_rules_summary_label->setVisible (!editable);
  bool const retry = status == RuleSettingsStatus::MigrationPending;
  ui_->decode_rules_recover_button->setVisible (retry || status == RuleSettingsStatus::Invalid);
  ui_->decode_rules_recover_button->setText (retry ? tr ("&Retry Migration") : tr ("&Rebuild from Older Settings…"));

  if (editable)
    {
      ui_->decode_rules_summary_label->clear ();
      if (simple_decode_settings_)
        simple_decode_settings_->reset (next_builtin_rules_, enabled_custom_rule_count (next_decode_rules_),
                                        ui_->pbAlerts->isChecked (), next_decoded_text_font_,
                                        decode_rule_profile_.imported_paused_ignore_entries > 0);
      return;
    }

  QString summary;
  switch (status)
    {
    case RuleSettingsStatus::Valid:
      break;
    case RuleSettingsStatus::Invalid:
      summary = tr ("Saved decode rules could not be read. Rebuild from this profile's older settings to edit rules again.");
      break;
    case RuleSettingsStatus::MigrationPending:
      summary = tr ("Your older decode rules are still active. Check that the profile is writable and any ignore.list is readable, then retry migration.");
      break;
    case RuleSettingsStatus::UnsupportedVersion:
      summary = tr ("Saved decode rules use a newer format. Open this profile in a newer version of WSJT-X to edit them.");
      break;
    }
  ui_->decode_rules_summary_label->setText (summary);
}

void Configuration::impl::on_rescan_log_push_button_clicked (bool /*clicked*/)
{
  Q_EMIT self_->rescan_log_requested ();
}

void Configuration::impl::on_history_sources_push_button_clicked (bool /*clicked*/)
{
  // These outlive the dialog's child widgets, whose handlers refer to them.
  QString primary_path = adif_log_path (next_adif_log_file_);
  QString chosen_log = next_adif_log_file_;
  QDialog dialog {this};
  dialog.setWindowTitle (tr ("Worked-before history sources"));
  auto outer_layout = new QVBoxLayout {&dialog};
  auto scroll = new QScrollArea {&dialog};
  scroll->setWidgetResizable (true);
  scroll->setFrameShape (QFrame::NoFrame);
  auto content = new QWidget;
  auto layout = new QVBoxLayout {content};
  scroll->setWidget (content);
  outer_layout->addWidget (scroll);
  auto explanation = new QLabel {tr ("The WSJT-X log receives new QSOs. Additional ADIF sources supply read-only "
                                    "worked-before history; contacts are not copied into the WSJT-X log. "
                                    "Aliases of the primary log refer to the same writable file. "
                                    "Source and log file changes take effect after Settings OK."), &dialog};
  explanation->setWordWrap (true);
  layout->addWidget (explanation);

  auto primary_label = new QLabel {tr ("WSJT-X log (new QSOs are saved here):"), &dialog};
  primary_label->setWordWrap (true);
  layout->addWidget (primary_label);
  auto primary = new QLineEdit {QDir::toNativeSeparators (primary_path), &dialog};
  primary->setReadOnly (true);
  primary->setAccessibleName (tr ("Writable WSJT-X ADIF log"));
  primary_label->setBuddy (primary);
  auto primary_layout = new QHBoxLayout;
  primary_layout->addWidget (primary);
  auto primary_folder = new QPushButton {tr ("Open folder"), &dialog};
  primary_folder->setAutoDefault (false);
  primary_folder->setFocusPolicy (Qt::StrongFocus);
  primary_folder->setAccessibleName (tr ("Open writable log folder"));
  primary_layout->addWidget (primary_folder);
  layout->addLayout (primary_layout);
  connect (primary_folder, &QPushButton::clicked, &dialog, [primary] {
      QDesktopServices::openUrl (QUrl::fromLocalFile (QFileInfo {QDir::fromNativeSeparators (primary->text ())}.absolutePath ()));
    });
  auto log_actions = new QHBoxLayout;
  auto change_log = new QPushButton {tr ("Change &log..."), &dialog};
  auto default_log = new QPushButton {tr ("Default log"), &dialog};
  change_log->setObjectName ("adif_log_change");
  default_log->setObjectName ("adif_log_default");
  change_log->setAccessibleName (tr ("Choose a different writable ADIF log file"));
  default_log->setAccessibleName (tr ("Use the default writable ADIF log file"));
  for (auto button : {change_log, default_log})
    {
      button->setAutoDefault (false);
      button->setFocusPolicy (Qt::StrongFocus);
    }
  default_log->setEnabled (!chosen_log.isEmpty ());
  log_actions->addWidget (change_log);
  log_actions->addWidget (default_log);
  log_actions->addStretch ();
  layout->addLayout (log_actions);
  change_log->setToolTip (tr ("Choose the file that receives new QSOs. To share one log between WSJT-X instances, "
                             "choose the same file in each. Appends use a lock file next to it, so that folder must be writable."));
  default_log->setToolTip (tr ("Go back to wsjtx_log.adi in the log directory."));
  change_log->setAccessibleDescription (change_log->toolTip ());
  default_log->setAccessibleDescription (default_log->toolTip ());

  auto sources_label = new QLabel {tr ("Additional ADIF &history sources (read-only):"), &dialog};
  sources_label->setWordWrap (true);
  layout->addWidget (sources_label);
  auto sources = new QListWidget {&dialog};
  sources->setObjectName ("history_sources_list");
  sources->setAccessibleName (tr ("Additional read-only ADIF history sources"));
  sources->setAccessibleDescription (tr ("Source types, full paths, and folder scope. Removing a source does not delete its files."));
  sources->setSelectionMode (QAbstractItemView::ExtendedSelection);
  sources->setTextElideMode (Qt::ElideNone);
  sources->setHorizontalScrollBarPolicy (Qt::ScrollBarAsNeeded);
  sources->setMinimumHeight (sources->fontMetrics ().lineSpacing () * 4 + sources->frameWidth () * 2);
  sources->setMaximumHeight (140);
  sources_label->setBuddy (sources);
  auto update_item = [&primary_path] (QListWidgetItem * item) {
      auto const path = item->data (Qt::UserRole).toString ();
      auto const is_folder = item->data (Qt::UserRole + 1).toBool ();
      auto label = (is_folder ? tr ("Folder") : tr ("File")) + " — " + QDir::toNativeSeparators (path);
      if (is_folder)
        label += " — " + (item->data (Qt::UserRole + 2).toBool ()
                            ? tr ("Includes subfolders") : tr ("This folder only"));
      else
        {
          auto const primary_canonical = QFileInfo {primary_path}.canonicalFilePath ();
          auto const canonical = QFileInfo {path}.canonicalFilePath ();
#ifdef Q_OS_WIN
          bool const same_primary = !primary_canonical.isEmpty ()
            && canonical.compare (primary_canonical, Qt::CaseInsensitive) == 0;
#else
          bool const same_primary = !primary_canonical.isEmpty () && canonical == primary_canonical;
#endif
          if (same_primary) label += " — " + tr ("Same file as primary log");
        }
      item->setText (label);
      item->setData (Qt::AccessibleTextRole, label);
      item->setToolTip (label);
    };
  auto append_item = [sources, update_item] (QString const& path, bool is_folder, bool recursive) {
      auto item = new QListWidgetItem {sources};
      item->setData (Qt::UserRole, path);
      item->setData (Qt::UserRole + 1, is_folder);
      item->setData (Qt::UserRole + 2, recursive);
      update_item (item);
      return item;
    };
  auto selected_paths = [sources] {
      QStringList paths;
      for (int row = 0; row != sources->count (); ++row)
        if (!sources->item (row)->data (Qt::UserRole + 1).toBool ())
          paths.append (sources->item (row)->data (Qt::UserRole).toString ());
      return paths;
    };
  auto selected_folders = [sources] {
      HistoryFolders folders;
      for (int row = 0; row != sources->count (); ++row)
        {
          auto const item = sources->item (row);
          if (item->data (Qt::UserRole + 1).toBool ())
            folders.append ({item->data (Qt::UserRole).toString (), item->data (Qt::UserRole + 2).toBool ()});
        }
      return folders;
    };
  for (auto const& path : next_supplemental_history_files_) append_item (path, false, false);
  for (auto const& folder : next_supplemental_history_folders_)
    append_item (folder.path, true, folder.include_subfolders);
  layout->addWidget (sources);
  auto recursive = new QCheckBox {tr ("Include &subfolders"), &dialog};
  recursive->setObjectName ("history_include_subfolders");
  recursive->setAccessibleName (tr ("Include subfolders"));
  recursive->setToolTip (tr ("Also include ADIF files in folders beneath the selected folder."));
  recursive->setAccessibleDescription (recursive->toolTip ());
  recursive->setFocusPolicy (Qt::StrongFocus);
  layout->addWidget (recursive);
  auto discovery_hint = new QLabel {tr ("All .adi and .adif files in added folders are used for worked-before history. "
                                       "New files in added folders are included at startup, when you rescan, or when another change triggers a reload."), &dialog};
  discovery_hint->setWordWrap (true);
  auto actions = new QHBoxLayout;
  auto add = new QPushButton {tr ("Add &files..."), &dialog};
  auto add_folder = new QPushButton {tr ("Add f&older..."), &dialog};
  auto remove = new QPushButton {tr ("&Remove"), &dialog};
  auto folder = new QPushButton {tr ("Open fol&der"), &dialog};
  add->setObjectName ("history_add_files");
  add_folder->setObjectName ("history_add_folder");
  remove->setObjectName ("history_remove");
  folder->setObjectName ("history_open_folder");
  add->setAccessibleName (tr ("Add read-only ADIF history files"));
  add_folder->setAccessibleName (tr ("Add read-only ADIF history folder"));
  remove->setAccessibleName (tr ("Remove selected history sources"));
  folder->setAccessibleName (tr ("Open selected history source folder"));
  for (auto button : {add, add_folder, remove, folder})
    {
      button->setAutoDefault (false);
      button->setFocusPolicy (Qt::StrongFocus);
    }
  actions->addWidget (add);
  actions->addWidget (add_folder);
  actions->addStretch ();
  layout->addLayout (actions);
  auto selection_actions = new QHBoxLayout;
  selection_actions->addWidget (remove);
  selection_actions->addWidget (folder);
  selection_actions->addStretch ();
  layout->addLayout (selection_actions);
  layout->addWidget (discovery_hint);
  auto hint = new QLabel {&dialog};
  hint->setWordWrap (true);
  layout->addWidget (hint);
  auto update_actions = [sources, remove, folder, recursive] {
      auto const selected = sources->selectedItems ();
      remove->setEnabled (!selected.isEmpty ());
      folder->setEnabled (selected.size () == 1);
      QSignalBlocker blocker {recursive};
      bool const single_folder = selected.size () == 1 && selected.first ()->data (Qt::UserRole + 1).toBool ();
      recursive->setEnabled (single_folder);
      recursive->setChecked (single_folder && selected.first ()->data (Qt::UserRole + 2).toBool ());
    };
  connect (sources, &QListWidget::itemSelectionChanged, &dialog, update_actions);
  update_actions ();
  connect (recursive, &QCheckBox::toggled, &dialog, [sources, update_item] (bool checked) {
      auto const selected = sources->selectedItems ();
      if (selected.size () == 1 && selected.first ()->data (Qt::UserRole + 1).toBool ())
        {
          selected.first ()->setData (Qt::UserRole + 2, checked);
          update_item (selected.first ());
        }
    });
  connect (add, &QPushButton::clicked, &dialog, [&dialog, sources, hint, append_item, selected_paths, &primary_path] {
      auto paths = QFileDialog::getOpenFileNames (&dialog, tr ("Add read-only ADIF history"),
                                                 QFileInfo {primary_path}.absolutePath (),
                                                 tr ("ADIF files (*.adi *.adif);;All files (*)"), nullptr,
                                                 Theme::fileDialogOptions ());
      if (paths.isEmpty ()) return;
      auto const existing = selected_paths ();
      auto const proposed = existing + paths;
      auto const normalized = normalize_history_files (proposed, primary_path);
      for (auto const& path : normalized)
        if (!existing.contains (path)) append_item (path, false, false);
      hint->setText (normalized.size () < proposed.size ()
        ? tr ("Already selected files and the writable WSJT-X log were skipped.") : QString {});
      if (sources->count ()) sources->setCurrentRow (sources->count () - 1);
      sources->setFocus ();
    });
  connect (add_folder, &QPushButton::clicked, &dialog,
           [&dialog, sources, hint, append_item, selected_folders, &primary_path] {
      auto const path = QFileDialog::getExistingDirectory (&dialog, tr ("Add read-only ADIF history folder"),
                                                          QFileInfo {primary_path}.absolutePath (),
                                                          Theme::fileDialogOptions (QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks));
      if (path.isEmpty ()) return;
      auto const existing = selected_folders ();
      auto proposed = existing;
      proposed.append ({path, false});
      auto const normalized = normalize_history_folders (proposed);
      QListWidgetItem * item = nullptr;
      if (normalized.size () > existing.size ())
        item = append_item (normalized.last ().path, true, false);
      else
        {
          auto const normalized_path = normalize_history_folders ({{path, false}}).first ().path;
          for (int row = 0; row != sources->count (); ++row)
            {
              auto candidate = sources->item (row);
              if (!candidate->data (Qt::UserRole + 1).toBool ()) continue;
#ifdef Q_OS_WIN
              if (candidate->data (Qt::UserRole).toString ().compare (normalized_path, Qt::CaseInsensitive) == 0)
#else
              if (candidate->data (Qt::UserRole).toString () == normalized_path)
#endif
                { item = candidate; break; }
            }
        }
      sources->setCurrentItem (item, QItemSelectionModel::ClearAndSelect);
      hint->setText (normalized.size () == existing.size () ? tr ("This folder is already selected.") : QString {});
      sources->setFocus ();
    });
  connect (remove, &QPushButton::clicked, &dialog, [sources, hint] {
      for (auto item : sources->selectedItems ()) delete item;
      hint->setText (tr ("Removed from this selection. The files have not been deleted."));
      sources->setFocus ();
    });
  connect (folder, &QPushButton::clicked, &dialog, [sources] {
      auto const selected = sources->selectedItems ();
      if (selected.size () == 1)
        {
          auto const item = selected.first ();
          auto const path = item->data (Qt::UserRole).toString ();
          QDesktopServices::openUrl (QUrl::fromLocalFile (
            item->data (Qt::UserRole + 1).toBool () ? path : QFileInfo {path}.absolutePath ()));
        }
    });

  auto status_label = new QLabel {tr ("Last scan of saved sources:"), &dialog};
  status_label->setWordWrap (true);
  layout->addWidget (status_label);
  auto status = new QTextEdit {&dialog};
  status->setReadOnly (true);
  status->setMaximumHeight (130);
  status->setMinimumHeight (status->fontMetrics ().lineSpacing () * 3 + status->frameWidth () * 2);
  status->setAccessibleName (tr ("Worked-before scan result and source errors"));
  status_label->setBuddy (status);
  auto update_status = [this, status] {
      auto summary = worked_before_status_.isEmpty () ? tr ("Worked-before history has not been scanned.") : worked_before_status_;
      status->setPlainText (summary + (worked_before_errors_.isEmpty () ? QString {} : "\n\n" + worked_before_errors_));
    };
  update_status ();
  connect (self_, &Configuration::worked_before_status_changed, &dialog, update_status);
  layout->addWidget (status);
  auto rescan = new QPushButton {tr ("Rescan saved sources"), &dialog};
  rescan->setAutoDefault (false);
  rescan->setFocusPolicy (Qt::StrongFocus);
  rescan->setEnabled (log_rescan_available_);
  rescan->setToolTip (tr ("Scan the currently saved sources. This dialog's source changes take effect after Settings OK."));
  connect (rescan, &QPushButton::clicked, &dialog, [this] { on_rescan_log_push_button_clicked (false); });
  layout->addWidget (rescan);
  auto apply_log_choice = [this, primary, default_log, sources, update_item, hint, &primary_path, &chosen_log] {
      auto const previous = primary_path;
      primary_path = adif_log_path (chosen_log);
      if (primary_path != previous)
        hint->setText (tr ("The previous log is no longer read for worked-before status unless you add it as a history source."));
      primary->setText (QDir::toNativeSeparators (primary_path));
      primary->setCursorPosition (0);
      default_log->setEnabled (!chosen_log.isEmpty ());
      for (int row = 0; row != sources->count (); ++row) update_item (sources->item (row));
    };
  connect (change_log, &QPushButton::clicked, &dialog, [this, &dialog, primary, apply_log_choice, &chosen_log] {
      auto const path = QFileDialog::getSaveFileName (&dialog, tr ("Writable WSJT-X ADIF log"),
                                                     QDir::fromNativeSeparators (primary->text ()),
                                                     tr ("ADIF files (*.adi *.adif);;All files (*)"),
                                                     nullptr, Theme::fileDialogOptions (QFileDialog::DontConfirmOverwrite));
      if (path.isEmpty ()) return;
      auto absolute = [] (QString const& file) {return QDir::cleanPath (QFileInfo {file}.absoluteFilePath ());};
      chosen_log = absolute (path);
      auto const default_path = absolute (adif_log_path ({}));
#ifdef Q_OS_WIN
      if (chosen_log.compare (default_path, Qt::CaseInsensitive) == 0) chosen_log.clear ();
#else
      if (chosen_log == default_path) chosen_log.clear ();
#endif
      apply_log_choice ();
    });
  connect (default_log, &QPushButton::clicked, &dialog, [apply_log_choice, &chosen_log] {
      chosen_log.clear ();
      apply_log_choice ();
    });
  auto buttons = new QDialogButtonBox {QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog};
  buttons->button (QDialogButtonBox::Ok)->setFocusPolicy (Qt::StrongFocus);
  buttons->button (QDialogButtonBox::Cancel)->setFocusPolicy (Qt::StrongFocus);
  connect (buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect (buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  outer_layout->addWidget (buttons);
  dialog.resize (650, 680);
  auto screen = windowHandle () ? windowHandle ()->screen () : QGuiApplication::primaryScreen ();
  if (screen) dialog.resize (dialog.size ().boundedTo (screen->availableGeometry ().size () - QSize {40, 60}));
  primary->setCursorPosition (0);
  sources->setFocus ();
  if (dialog.exec () == QDialog::Accepted)
    {
      next_adif_log_file_ = chosen_log;
      next_supplemental_history_files_ = selected_paths ();
      next_supplemental_history_folders_ = selected_folders ();
    }
}

void Configuration::impl::on_CTY_download_button_clicked (bool /*clicked*/)
{
  ui_->CTY_download_button->setEnabled (false); // disable button until download is complete
  QDir dataPath {ApplicationPaths::data ()};
  cty_download_.configure(network_manager_,
                          "https://www.country-files.com/bigcty/cty.dat",
                          dataPath.absoluteFilePath("cty.dat"),
                          "WSJT-X CTY Downloader");

  connect (&cty_download_, &FileDownload::complete, this, &Configuration::impl::after_CTY_downloaded, Qt::UniqueConnection);
  connect (&cty_download_, &FileDownload::error, this, &Configuration::impl::error_during_CTY_download, Qt::UniqueConnection);
  cty_download_.start_download();
}

void Configuration::impl::set_CTY_DAT_version(QString const& version)
{
  ui_->CTY_file_label->setText (tr ("Country data (CTY.dat)\nVersion: %1").arg (version));
}

void Configuration::impl::error_during_CTY_download (QString const& reason)
{
  MessageBox::warning_message (this, tr ("Error Loading CTY.DAT"), reason);
  after_CTY_downloaded();
}

void Configuration::impl::after_CTY_downloaded ()
{
  ui_->CTY_download_button->setEnabled (true);
  Q_EMIT self_->rescan_log_requested ();
}

void Configuration::impl::on_CALL3_download_button_clicked (bool /*clicked*/)
{
  start_CALL3_download ("CALL3.TXT");
}

void Configuration::impl::on_CALL3_EME_download_button_clicked (bool /*clicked*/)
{
  start_CALL3_download ("CALL3_EME.TXT");
}

void Configuration::impl::start_CALL3_download (QString const& filename)
{
  if (call3_download_active_) return;
  call3_download_active_ = true;
  call3_download_error_.clear ();
  ui_->CALL3_download_button->setEnabled (false);
  ui_->CALL3_EME_download_button->setEnabled (false);

  auto const current = writeable_data_dir_.absoluteFilePath ("CALL3.TXT");
  auto const backup = writeable_data_dir_.absoluteFilePath ("CALL3_backup.TXT");
  auto const previous = writeable_data_dir_.absoluteFilePath ("CALL3_backup.tmp");
  if (QFile::exists (backup)) QFile::rename (backup, previous);
  if (QFile::exists (current)) QFile::rename (current, backup);
  call3_download_.configure (network_manager_, "https://wsjt-x-improved.sourceforge.io/" + filename,
                            current, "Downloading latest CALL3.TXT file");
  ui_->CALL3_file_label->setText (tr ("Callsigns (CALL3.TXT)\nDownloading…"));
  call3_download_.start_download ();
}

void Configuration::impl::finish_CALL3_download (bool saved)
{
  if (!call3_download_active_) return;
  auto const current = writeable_data_dir_.absoluteFilePath ("CALL3.TXT");
  auto const backup = writeable_data_dir_.absoluteFilePath ("CALL3_backup.TXT");
  auto const previous = writeable_data_dir_.absoluteFilePath ("CALL3_backup.tmp");
  if (!saved && !QFile::exists (current)) QFile::copy (backup, current);
  if (QFile::exists (previous))
    {
      if (QFile::exists (backup)) QFile::remove (previous);
      else QFile::rename (previous, backup);
    }
  read_CALL3_version ();
  call3_download_active_ = false;
  ui_->CALL3_download_button->setEnabled (true);
  ui_->CALL3_EME_download_button->setEnabled (true);
  if (!saved)
    {
      auto const reason = call3_download_error_;
      QMetaObject::invokeMethod (this, [this, reason] {
        MessageBox::warning_message (this, tr ("Error Loading CALL3.TXT file"), reason);
      }, Qt::QueuedConnection);
    }
}

void Configuration::impl::read_CALL3_version ()
{
  QString text;
  QFile call3file {writeable_data_dir_.absoluteFilePath ("CALL3.TXT")};
    QTextStream call3stream(&call3file);
    if(call3file.open (QIODevice::ReadOnly | QIODevice::Text)) {
        while (!call3stream.atEnd()) {
            text = call3stream.readLine();
            if (text.contains("// Version:")) break;
        }
        call3stream.flush();
        call3file.close();
    }
  auto const version = text.contains ("// Version:") ? text.mid (11, 30).trimmed () : QString {};
  ui_->CALL3_file_label->setText (tr ("Callsigns (CALL3.TXT)\nVersion: %1")
                                .arg (version.isEmpty () ? tr ("not available") : version));
}

void Configuration::impl::on_LotW_CSV_fetch_push_button_clicked (bool /*checked*/)
{
  lotw_users_.load (ui_->LotW_CSV_URL_line_edit->text (), true, true);
  ui_->LotW_CSV_fetch_push_button->setEnabled (false);
}

void Configuration::impl::on_decoded_text_font_push_button_clicked ()
{
  next_decoded_text_font_ = QFontDialog::getFont (nullptr, next_decoded_text_font_, this,
                                                 tr ("WSJT-X Decoded Text Font Chooser"),
                                                 font_dialog_options (QFontDialog::MonospacedFonts));
  if (simple_decode_settings_) simple_decode_settings_->set_decode_font (next_decoded_text_font_);
}

void Configuration::impl::on_hamlib_download_button_clicked (bool /*clicked*/)
{
  if (!self_->hamlib_updates_supported ()) return;
#ifdef WIN32
  if (!hamlib_ || hamlib_update_files_ || hamlib_->update_requires_exit ()) return;

  auto files = std::make_unique<HamlibLibraryFiles> (hamlib_->directory ());
  auto error = files->acquire ();
  if (error.isEmpty ())
    {
      using Installed = HamlibUpdateState::Installed;
      switch (hamlib_->installed_library (*files))
        {
        case Installed::Current: break;
        case Installed::RestartNeeded:
          error = tr ("Restart WSJT-X to load the installed Hamlib before updating it.");
          break;
        case Installed::Unknown:
          error = tr ("Could not verify that the installed Hamlib DLL is the one in use.");
          break;
        }
    }
  if (!error.isEmpty ())
    {
      files.reset ();
      display_file_information ();
      MessageBox::warning_message (this, tr ("Hamlib update unavailable"), error);
      return;
    }

  auto const url = ui_->rbHamlib32->isChecked ()
    ? "https://hamlib.sourceforge.net/snapshots-4.7/dll32/libhamlib-4.dll"
    : "https://hamlib.sourceforge.net/snapshots-4.7/dll64/libhamlib-4.dll";
  hamlib_download_.configure (network_manager_, url, files->staged_path (), "Downloading latest libhamlib-4.dll");
  hamlib_update_files_ = std::move (files);
  hamlib_download_error_.clear ();
  display_file_information ();
  hamlib_download_.start_download ();
#else
  MessageBox::warning_message (this, tr ("Hamlib update only available on Windows."));
#endif
}

#ifdef WIN32
void Configuration::impl::finish_hamlib_download (bool saved)
{
  if (!hamlib_update_files_) return;
  using Outcome = HamlibLibraryFiles::Outcome;
  auto const result = saved ? hamlib_update_files_->install_staged ()
    : HamlibLibraryFiles::Result {Outcome::Failed, hamlib_download_error_};
  if (result.outcome == Outcome::Changed)
    {
      SettingsGroup g {settings_, "Configuration"};
      settings_->setValue ("HamlibBackedUp", Configuration::hamlib_version_string ());
      hamlib_->record_update ();
      hamlib_->installed_library (*hamlib_update_files_);
    }
  hamlib_update_files_.reset ();
  display_file_information ();
  QMetaObject::invokeMethod (this, [this, result] {
    switch (result.outcome)
      {
      case Outcome::Changed:
        MessageBox::information_message (this, tr ("Hamlib update installed successfully."));
        break;
      case Outcome::AlreadyMatches:
        MessageBox::information_message (this, tr ("Hamlib is already up to date."));
        break;
      case Outcome::Failed:
        MessageBox::warning_message (this, tr ("Hamlib update failed"), result.detail);
        break;
      }
  }, Qt::QueuedConnection);
}
#endif

void Configuration::impl::on_revert_update_button_clicked (bool /*clicked*/)
{
  if (!self_->hamlib_updates_supported ()) return;
#ifdef WIN32
  if (!hamlib_ || hamlib_update_files_) return;
  using Outcome = HamlibLibraryFiles::Outcome;
  using Installed = HamlibUpdateState::Installed;
  auto installed = Installed::Unknown;
  auto const result = [&] {
    HamlibLibraryFiles const files {hamlib_->directory ()};
    auto const restored = files.restore_backup ();
    if (restored.outcome == Outcome::Changed) installed = hamlib_->installed_library (files);
    return restored;
  }();
  display_file_information ();
  switch (result.outcome)
    {
    case Outcome::AlreadyMatches:
      MessageBox::information_message (this, tr ("The installed Hamlib DLL already matches the backup."));
      break;
    case Outcome::Failed:
      MessageBox::warning_message (this, tr ("Hamlib revert failed"), result.detail);
      break;
    case Outcome::Changed:
      if (installed == Installed::Current)
        MessageBox::information_message (this, tr ("Hamlib backup restored. WSJT-X is already using this version."));
      else if (installed == Installed::RestartNeeded)
        MessageBox::information_message (this, tr ("Hamlib backup restored. Restart WSJT-X to use it."));
      else
        MessageBox::information_message (this, tr ("Hamlib backup restored on disk."));
      break;
    }
#else
  MessageBox::warning_message (this, tr ("Hamlib update only available on Windows."));
#endif
}

void Configuration::impl::display_file_information ()
{
  ui_->in_use->setText (Configuration::hamlib_version_string ());
#ifdef WIN32
  if (!hamlib_ || !self_->hamlib_updates_supported ())
    {
      ui_->hamlib_download_button->setEnabled (false);
      ui_->revert_update_button->setEnabled (false);
      ui_->backed_up->clear ();
      return;
    }
  HamlibLibraryFiles const files {hamlib_->directory ()};
  using Installed = HamlibUpdateState::Installed;
  auto const downloading = bool (hamlib_update_files_);
  auto const installed = downloading ? Installed::Unknown : hamlib_->installed_library (files);
  auto const update_requires_exit = hamlib_->update_requires_exit ();
  ui_->hamlib_download_button->setEnabled (!downloading && !update_requires_exit
                                          && installed != Installed::RestartNeeded);
  ui_->revert_update_button->setEnabled (!downloading);
  if (downloading)
    ui_->in_use->setText (tr ("Downloading ..."));
  else if (installed == Installed::RestartNeeded)
    ui_->in_use->setText (tr ("Restart WSJT-X to use the installed Hamlib DLL."));
  else if (installed == Installed::Current && update_requires_exit)
    ui_->in_use->setText (tr ("%1 (restart WSJT-X before updating again)").arg (ui_->in_use->text ()));

  QFileInfo const backup {files.backup_path ()};
  if (backup.exists ())
    {
      SettingsGroup g {settings_, "Configuration"};
      auto const version = settings_->value ("HamlibBackedUp").toString ();
      ui_->backed_up->setText (version.isEmpty ()
          ? tr ("no hamlib data available, file saved %1").arg (backup.birthTime ().toString ("yyyy-MM-dd hh:mm"))
          : version);
    }
  else
    {
      ui_->backed_up->clear ();
    }
#endif
}

void Configuration::impl::on_DXCC_check_box_toggled (bool)
{
  update_DXCC_control_availability ();
}

void Configuration::impl::update_DXCC_control_availability ()
{
  auto const enabled = ui_->DXCC_check_box->isChecked ();
  ui_->ppfx_check_box->setEnabled (enabled);
  ui_->show_country_names_check_box->setEnabled (enabled);
}

void Configuration::impl::on_PTT_port_combo_box_currentTextChanged (QString const& /* text */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_CAT_port_combo_box_currentTextChanged (QString const& /* text */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_CAT_serial_baud_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::apply_rig_power_restrictions ()
{
  if(ui_->rig_combo_box->currentText().startsWith("OmniRig") || ui_->rig_combo_box->currentText().startsWith("DX Lab") ||
     ui_->rig_combo_box->currentText().startsWith("Ham Radio") || ui_->rig_combo_box->currentText().startsWith("Kenwood TS-480") ||
     ui_->rig_combo_box->currentText().startsWith("Kenwood TS-850") ||
     ui_->rig_combo_box->currentText().startsWith("Kenwood TS-870")) {
     ui_->PWR_and_SWR_check_box->setChecked (false);
     ui_->PWR_and_SWR_check_box->setEnabled (false);
     ui_->check_SWR_check_box->setChecked (false);
     ui_->check_SWR_check_box->setEnabled (false);
  }
}

void Configuration::impl::on_PWR_and_SWR_check_box_toggled (bool)
{
  update_PWR_and_SWR_control_availability ();
}

void Configuration::impl::update_PWR_and_SWR_control_availability ()
{
  ui_->check_SWR_check_box->setEnabled (ui_->PWR_and_SWR_check_box->isChecked ());
}

void Configuration::impl::on_CAT_poll_interval_spin_box_valueChanged (int /* value */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_test_CAT_push_button_clicked ()
{
  if (!validate ())
    {
      return;
    }

  if (tx_inhibit_blocks_rig_restart (gather_rig_data (), true))
    {
      warn_tx_inhibit_restart_blocked ();
      return;
    }
  recovery_manual_replacement_ = recovery_manual_replacement_ || recovery_.active () || recovery_stopped_;
  recovery_qualification_suspended_ = true;
  cancel_recovery ();
  set_cat_test_state (Theme::State::Normal);
  if (open_rig (true))
    {
       // Q_EMIT sync (true);
    }

  set_rig_invariants ();
}

void Configuration::impl::on_pbTestCloudlog_clicked ()
{
  cloudlog_.checkConnection ({ui_->leCloudlogApiUrl->text (),
                              ui_->leCloudlogApiKey->text (),
                              cloudlog_station_profile_id (), ui_->cbCloudlogRadio->isChecked (),
                              ui_->cbCloudlog->isChecked ()});
}

void Configuration::impl::handle_cloudlog_connection_check_result (Cloudlog::ConnectionCheckResult const& result)
{
  if (!result.stationProfiles.isEmpty ())
    {
      set_cloudlog_station_profiles (result.stationProfiles);
    }

  set_cloudlog_test_state (cloudlog_connection_check_state (result.status));

  auto tooltip = result.message;
  if (!result.detail.isEmpty ())
    {
      tooltip += QStringLiteral ("\n") + result.detail;
    }
  ui_->pbTestCloudlog->setToolTip (tooltip);
}

void Configuration::impl::set_cloudlog_station_profiles (QList<Cloudlog::StationProfile> const& profiles)
{
  auto const current_id = cloudlog_station_profile_id ();
  ui_->cbCloudlogStationProfile->clear ();
  for (auto const& profile : profiles)
    {
      ui_->cbCloudlogStationProfile->addItem (Cloudlog::stationProfileDisplayText (profile), profile.id);
    }

  if (current_id > 0)
    {
      auto const index = ui_->cbCloudlogStationProfile->findData (current_id);
      if (index >= 0)
        {
          ui_->cbCloudlogStationProfile->setCurrentIndex (index);
        }
      else
        {
          ui_->cbCloudlogStationProfile->insertItem (0, QString::number (current_id), current_id);
          ui_->cbCloudlogStationProfile->setCurrentIndex (0);
        }
    }
  else if (ui_->cbCloudlogStationProfile->count () > 0)
    {
      ui_->cbCloudlogStationProfile->setCurrentIndex (0);
    }
}

qint32 Configuration::impl::cloudlog_station_profile_id () const
{
  bool ok {false};
  auto const current_text = ui_->cbCloudlogStationProfile->currentText ().trimmed ();
  auto const current_index = ui_->cbCloudlogStationProfile->currentIndex ();
  if (current_index >= 0 && ui_->cbCloudlogStationProfile->itemText (current_index).trimmed () == current_text)
    {
      auto const data = ui_->cbCloudlogStationProfile->itemData (current_index);
      auto const id = data.toInt (&ok);
      if (ok && id > 0)
        {
          return id;
        }
    }

  auto const prefix = current_text.section (QStringLiteral (" - "), 0, 0).trimmed ();
  auto const text_id = prefix.toInt (&ok);
  return ok && text_id > 0 ? text_id : 0;
}

void Configuration::impl::on_cbCloudlog_toggled (bool checked)
{
  auto const radio_enabled = ui_->cbCloudlogRadio->isChecked ();
  auto const enabled = checked || radio_enabled;
  ui_->api_url_label->setEnabled (enabled);
  ui_->api_key_label->setEnabled (enabled);
  ui_->station_profile_label->setEnabled (checked);
  ui_->leCloudlogApiUrl->setEnabled (enabled);
  ui_->leCloudlogApiKey->setEnabled (enabled);
  ui_->cbCloudlogStationProfile->setEnabled (checked);
  ui_->pbTestCloudlog->setEnabled (enabled);
  ui_->cloudlog_radio_name_label->setEnabled (radio_enabled);
  ui_->leCloudlogRadioName->setEnabled (radio_enabled);
  set_cloudlog_test_state (Theme::State::Normal);
}

void Configuration::impl::on_cbCloudlogRadio_toggled (bool)
{
  on_cbCloudlog_toggled (ui_->cbCloudlog->isChecked ());
}

void Configuration::impl::on_cbEQSL_toggled (bool checked)
{
  ui_->eqsluser_label->setEnabled (checked);
  ui_->eqslpasswd_label->setEnabled (checked);
  ui_->eqslnick_label->setEnabled (checked);
  ui_->eqsluser_edit->setEnabled (checked);
  ui_->eqslpasswd_edit->setEnabled (checked);
  ui_->eqslnick_edit->setEnabled (checked);
}

void Configuration::impl::on_test_PTT_push_button_clicked (bool checked)
{
  if (test_ptt_state_ != TestPttState::Idle || !checked)
    {
      bool const active = test_ptt_state_ == TestPttState::Active;
      stop_test_ptt ();
      if (!checked && !active) self_->transceiver_ptt (false);
      return;
    }
  auto const showing_requested_ptt = tx_inhibit_active_;
  if (!showing_requested_ptt)
    {
      ui_->test_PTT_push_button->setChecked (!checked);
    }
  if (!validate ())
    {
      if (showing_requested_ptt) ui_->test_PTT_push_button->setChecked (!checked);
      return;
    }

  auto const rig_data = gather_rig_data ();
  if (tx_inhibit_blocks_rig_restart (rig_data, false))
    {
      ui_->test_PTT_push_button->setChecked (cached_rig_state_.ptt ());
      if (!showing_requested_ptt)
        {
          ui_->test_PTT_push_button->setChecked (!checked);
        }
      MessageBox::warning_message (
        this, tr ("Cannot test PTT while TX inhibit is active"),
        tr ("Wait for the current inhibit hold to clear before testing "
            "changed radio settings or changing PTT state."));
      return;
    }

  if (open_rig ())
    {
      if (!rig_reported_online ())
        set_test_ptt_state (TestPttState::Opening,
          tr ("Opening the radio. Click Cancel PTT test to cancel."));
      else if (self_->tx_start_held ())
        {
          set_test_ptt_state (TestPttState::Idle,
            tx_hold_text ());
        }
      else if (self_->radio_mode_ready ())
        {
          set_test_ptt_state (TestPttState::Active);
          self_->transceiver_ptt (true);
        }
      else prepare_test_ptt ();
    }
  else if (showing_requested_ptt)
    {
      ui_->test_PTT_push_button->setChecked (!checked);
    }
}

void Configuration::impl::set_test_ptt_state (TestPttState state, QString const& status)
{
  auto const previous = test_ptt_state_;
  test_ptt_state_ = state;
  test_ptt_refusal_pending_ = false;
  bool const waiting = state == TestPttState::Opening || state == TestPttState::Preparing;
  ui_->test_PTT_push_button->setText (waiting ? tr ("Cancel PTT test") : tr ("Test PTT"));
  if (waiting) ui_->test_PTT_push_button->setEnabled (true);
  else if (previous == TestPttState::Opening && !rig_reported_online ()
           && ui_->rig_combo_box->currentText () != TransceiverFactory::basic_transceiver_name_)
    ui_->test_PTT_push_button->setEnabled (false);
  if (state != TestPttState::Active) ui_->test_PTT_push_button->setChecked (false);
  ui_->test_PTT_push_button->setAccessibleDescription (status);
  ui_->test_PTT_status_label->setText (status);
  ui_->test_PTT_status_label->setVisible (!status.isEmpty ());
}

void Configuration::impl::stop_test_ptt ()
{
  if (test_ptt_state_ == TestPttState::Idle
      && ui_->test_PTT_status_label->text ().isEmpty ()
      && !test_ptt_refusal_pending_)
    return;
  bool const active = test_ptt_state_ == TestPttState::Active;
  set_test_ptt_state (TestPttState::Idle);
  if (active)
    {
      auto const before = transceiver_command_number_;
      self_->transceiver_ptt (false);
      if (transceiver_command_number_ != before)
        test_ptt_cancel_sequence_ = transceiver_command_number_;
    }
}

void Configuration::impl::prepare_test_ptt ()
{
  set_test_ptt_state (TestPttState::Preparing,
    tr ("Preparing radio mode. Click Cancel PTT test to cancel."));
  if (self_->radio_mode_ready () || prepare_radio_mode ()) finish_test_ptt_preparation ();
  else set_test_ptt_state (TestPttState::Idle,
    tr ("Cannot prepare the radio mode for the PTT test. Check CAT and wait for transmit activity to stop, then try again."));
}

QString Configuration::impl::tx_hold_text () const
{
  if (refused_rx_frequency_)
    return tr ("The radio does not accept %1 MHz. Correct the station offset or choose another band first.")
      .arg (Radio::frequency_MHz_string (refused_rx_frequency_, 6));
  if (station_offset_hold_)
    return tr ("The radio is not yet on the frequency for the new station offset. "
               "Turn Monitor on to send it, then try again.");
  if (iq_audio_ && transceiver_factory_.may_have_radio_iq (rig_params_.rig_name))
    return tr ("The transmit antenna for this band is not chosen, or the radio has not reported it yet. "
               "Choose or confirm it in the Radio IQ Spectrum window first.");
  // the window belongs to the accepted radio, and this one was only opened by Test CAT
  return tr ("The transmit antenna for this band is not chosen, or the radio has not reported it yet. "
             "Click OK, then choose or confirm it in the Radio IQ Spectrum window.");
}

void Configuration::impl::finish_test_ptt_preparation ()
{
  if (test_ptt_state_ != TestPttState::Preparing) return;
  if (self_->radio_mode_yielded ())
    {
      set_test_ptt_state (TestPttState::Idle,
        tr ("The radio mode could not be confirmed. Check the radio mode and CAT settings, then try Test PTT again."));
      return;
    }
  if (self_->tx_start_held ())
    {
      set_test_ptt_state (TestPttState::Idle,
        tx_hold_text ());
      return;
    }
  if (!self_->radio_mode_ready ()) return;
  if (!isVisible () || !rig_reported_online () || tx_inhibit_active_
      || rig_restart_required (gather_rig_data (), false)
      || !frequency_change_allowed (RigFrequencyChangePolicy::ChangeKind::NominalQsy))
    {
      set_test_ptt_state (TestPttState::Idle,
        tr ("PTT test canceled because the radio is no longer ready to transmit."));
      return;
    }
  set_test_ptt_state (TestPttState::Active);
  self_->transceiver_ptt (true);
}

void Configuration::impl::handle_transceiver_key_down_refused ()
{
  if (test_ptt_state_ == TestPttState::Active && !test_ptt_cancel_sequence_)
    {
      set_test_ptt_state (TestPttState::Idle,
        tr ("The radio refused to transmit."));
      test_ptt_refusal_pending_ = true;
      // Release logical PTT so the transceiver stack clears ptt_refused_,
      // Fake It dial shift, and TxInhibit state without keying down or sending
      // a physical PTT-off command.
      self_->transceiver_ptt (false);
    }
  Q_EMIT self_->transceiverKeyDownRefused ();
}

void Configuration::impl::handle_transceiver_receive_status (QString const& message)
{
  if (test_ptt_refusal_pending_)
    {
      test_ptt_refusal_pending_ = false;
      if (test_ptt_state_ == TestPttState::Idle)
        set_test_ptt_state (TestPttState::Idle, message);
    }
  Q_EMIT self_->transceiverReceiveStatus (message);
}

void Configuration::impl::on_force_DTR_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_force_RTS_combo_box_currentIndexChanged (int /* index */)
{
  set_rig_invariants ();
}

void Configuration::impl::on_refresh_push_button_clicked ()
{
  //
  // load combo boxes with audio setup choices
  //
//  default_audio_input_device_selected_ = load_audio_devices (AudioDirection::Input, ui_->sound_input_combo_box, &audio_input_device_);
//  default_audio_output_device_selected_ = load_audio_devices (AudioDirection::Output, ui_->sound_output_combo_box, &audio_output_device_);

  update_audio_channels (ui_->sound_input_combo_box, ui_->sound_input_combo_box->currentIndex (), ui_->sound_input_channel_combo_box, false);

  ui_->sound_input_channel_combo_box->setCurrentIndex (audio_input_channel_);
  restore_output_audio_channel (audio_output_channel_);

  restart_sound_input_device_ = false;
  restart_sound_output_device_ = false;
  restart_tci_device_ = false;
  update_alert_audio_status ();
}

void Configuration::impl::on_tci_audio_check_box_clicked(bool checked)
{
  tci_audio_ = checked;
  if (is_tci_ && checked) {
    find_audio_devices ();
    ui_->sound_input_channel_combo_box->setCurrentIndex (0);
    ui_->sound_output_channel_combo_box->setCurrentIndex (0);
  }
  update_output_channel_status ();
}

void Configuration::impl::on_hamlib_audio_rx_attenuation_spin_box_valueChanged (
  int attenuationDb)
{
  Q_EMIT self_->hamlib_audio_rx_attenuation_changed (attenuationDb);
  // the audio made from the radio IQ stream takes the same setting, at once and without a restart
  // (the open rig decides: Test CAT can have opened one that is not accepted yet, and Cancel puts
  // the old value back while the dialog may still show another rig)
  if (radio_iq_rig_open () && (radio_iq_rig_ || initializing_models_))
    transceiver_iq_attenuation (attenuationDb);
}

void Configuration::impl::on_grid_line_edit_editingFinished ()
{
  double centre_lat, centre_lon;
  if (!grid_centre (ui_->grid_line_edit->text (), centre_lat, centre_lon))
    {
      update_home_coordinates_style ();
      return;
    }
  auto grid = ui_->grid_line_edit->text ().trimmed ().left (6);
  if (grid.size () < 6) grid += "mm";

  // If the currently displayed precise coordinates already lie in this
  // six-character square, re-entering the same locator must not discard
  // their extra precision.
  bool lat_ok {false};
  bool lon_ok {false};
  auto current_lat = ui_->latitude_line_edit->text ().toDouble (&lat_ok);
  auto current_lon = ui_->longitude_line_edit->text ().toDouble (&lon_ok);
  if (lat_ok && lon_ok && current_lat >= -90. && current_lat <= 90.
      && current_lon >= -180. && current_lon <= 180.)
    {
      QString coordinate_grid;
      coordinates_to_grid (current_lat, current_lon, coordinate_grid);
      if (coordinate_grid.compare (grid, Qt::CaseInsensitive) == 0)
        {
          update_home_coordinates_style ();
          return;
        }
    }

  ui_->latitude_line_edit->setText (QString::number (centre_lat, 'f', 6));
  ui_->longitude_line_edit->setText (QString::number (centre_lon, 'f', 6));
  update_home_coordinates_style ();
}

void Configuration::impl::update_home_coordinates_style ()
{
  // Highlight coordinates entered by the user; those derived from the
  // centre of My Grid keep the normal appearance.
  bool lat_ok {false};
  bool lon_ok {false};
  auto lat = ui_->latitude_line_edit->text ().toDouble (&lat_ok);
  auto lon = ui_->longitude_line_edit->text ().toDouble (&lon_ok);
  bool user_entered = lat_ok && lon_ok
    && !coordinates_are_grid_centre (ui_->grid_line_edit->text (), lat, lon);
  for (auto edit : {ui_->latitude_line_edit, ui_->longitude_line_edit})
    {
      QPalette pal;
      if (user_entered && !Theme::systemContrast ())
        {
          auto const themed = Theme::nightRendering () || Theme::activeId () == Theme::Id::ColorblindSafe;
          auto const colors = themed ? Theme::colors (Theme::State::Information)
            : StateColors {QColor {"#ffffcc"}, Qt::black};
          pal.setColor (QPalette::Base, colors.background);
          pal.setColor (QPalette::Text, colors.foreground);
        }
      edit->setPalette (pal);
    }
  auto tip = user_entered ? tr ("Precise coordinates entered by user; used for astronomical calculations.")
                          : tr ("Centre of the My Grid locator; enter precise coordinates for more accurate astronomical calculations.");
  ui_->latitude_line_edit->setToolTip (tr ("Home-station latitude in decimal degrees. North is positive; south is negative.") + '\n' + tip);
  ui_->longitude_line_edit->setToolTip (tr ("Home-station longitude in decimal degrees. East is positive; west is negative.") + '\n' + tip);
}

void Configuration::impl::on_latitude_line_edit_editingFinished ()
{
  on_longitude_line_edit_editingFinished ();
}

void Configuration::impl::on_longitude_line_edit_editingFinished ()
{
  // Clearing both fields reverts to the My Grid position, so show it.
  if (ui_->latitude_line_edit->text ().trimmed ().isEmpty ()
      && ui_->longitude_line_edit->text ().trimmed ().isEmpty ())
    {
      on_grid_line_edit_editingFinished ();
      return;
    }

  bool lat_ok {false};
  bool lon_ok {false};
  auto lat = ui_->latitude_line_edit->text ().toDouble (&lat_ok);
  auto lon = ui_->longitude_line_edit->text ().toDouble (&lon_ok);
  if (!lat_ok || !lon_ok || lat < -90. || lat > 90. || lon < -180. || lon > 180.) return;

  QString grid;
  if (!coordinates_to_grid (lat, lon, grid)) return;
  ui_->grid_line_edit->setText (grid);
  update_home_coordinates_style ();
}

void Configuration::impl::on_add_macro_line_edit_editingFinished ()
{
  ui_->add_macro_line_edit->setText (ui_->add_macro_line_edit->text ().toUpper ());
}

void Configuration::impl::on_delete_macro_push_button_clicked (bool /* checked */)
{
  delete_macro ();
}

void Configuration::impl::delete_macro ()
{
  auto selection_model = ui_->macros_list_view->selectionModel ();
  if (!selection_model->hasSelection ())
    {
      // delete item under cursor if any
      auto index = selection_model->currentIndex ();
      if (index.isValid ())
        {
          next_macros_.removeRow (index.row ());
        }
    }
  else
    {
      // delete the whole selection
      delete_selected_macros (selection_model->selectedRows ());
    }
}

void Configuration::impl::delete_selected_macros (QModelIndexList selected_rows)
{
  // sort in reverse row order so that we can delete without changing
  // indices underneath us
  std::sort (selected_rows.begin (), selected_rows.end (), [] (QModelIndex const& lhs, QModelIndex const& rhs)
             {
               return rhs.row () < lhs.row (); // reverse row ordering
             });

  // now delete them
  Q_FOREACH (auto index, selected_rows)
    {
      next_macros_.removeRow (index.row ());
    }
}

void Configuration::impl::move_selected_macros (int delta)
{
  auto selection_model = ui_->macros_list_view->selectionModel ();
  QModelIndexList selected_rows = selection_model->selectedRows ();
  if (!selection_model->hasSelection () && selection_model->currentIndex ().isValid ())
    {
      selected_rows.append (selection_model->currentIndex ());
    }

  QList<int> rows;
  Q_FOREACH (auto const& index, selected_rows)
    {
      if (index.isValid ())
        {
          rows.append (index.row ());
        }
    }

  std::sort (rows.begin (), rows.end ());
  rows.erase (std::unique (rows.begin (), rows.end ()), rows.end ());
  if (rows.isEmpty ())
    {
      return;
    }

  auto const row_count = next_macros_.rowCount ();
  if ((delta < 0 && rows.first () == 0)
      || (delta > 0 && rows.last () >= row_count - 1))
    {
      return;
    }

  auto messages = next_macros_.stringList ();
  QList<int> moved_rows;
  if (delta < 0)
    {
      Q_FOREACH (auto row, rows)
        {
          qSwap (messages[row], messages[row - 1]);
          moved_rows.append (row - 1);
        }
    }
  else if (delta > 0)
    {
      for (auto row = rows.crbegin (); row != rows.crend (); ++row)
        {
          qSwap (messages[*row], messages[*row + 1]);
          moved_rows.append (*row + 1);
        }
      std::sort (moved_rows.begin (), moved_rows.end ());
    }
  else
    {
      return;
    }

  next_macros_.setStringList (messages);

  selection_model = ui_->macros_list_view->selectionModel ();
  selection_model->clearSelection ();
  Q_FOREACH (auto row, moved_rows)
    {
      auto index = next_macros_.index (row);
      selection_model->select (index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
  ui_->macros_list_view->setCurrentIndex (next_macros_.index (moved_rows.first ()));
}

void Configuration::impl::on_move_macro_up_push_button_clicked (bool /* checked */)
{
  move_selected_macros (-1);
}

void Configuration::impl::on_move_macro_down_push_button_clicked (bool /* checked */)
{
  move_selected_macros (1);
}

void Configuration::impl::update_highlighting_rules ()
{
  auto const& builtins = decode_rule_profile_.builtins;
  HighlightingRules::HighlightingRuleItems rules;
  bool const blue_highlight = builtins.enabled (QStringLiteral ("HighlightBlue"));
  bool const blue_wanted = builtins.enabled (QStringLiteral ("WantedBlue"));
  if (blue_highlight || blue_wanted)
    rules.append (HighlightingRules::parseLegacyEntries (
      builtins.text (QStringLiteral ("HighlightBlueCallsigns")),
      blue_highlight ? HighlightingRules::Color::Blue : HighlightingRules::Color::None,
      blue_wanted));
  bool const orange_highlight = builtins.enabled (QStringLiteral ("HighlightOrange"));
  bool const orange_wanted = builtins.enabled (QStringLiteral ("WantedOrange"));
  if (orange_highlight || orange_wanted)
    rules.append (HighlightingRules::parseLegacyEntries (
      builtins.text (QStringLiteral ("HighlightOrangeCallsigns")),
      orange_highlight ? HighlightingRules::Color::Orange : HighlightingRules::Color::None,
      orange_wanted));
  if (rules == highlighting_rule_items_) return;
  highlighting_rule_items_ = rules;
  highlighting_rules_ = HighlightingRules::RuleSet {HighlightingRules::definitions_for (rules)};
}

void Configuration::impl::on_add_macro_push_button_clicked (bool /* checked */)
{
  if (next_macros_.insertRow (next_macros_.rowCount ()))
    {
      auto index = next_macros_.index (next_macros_.rowCount () - 1);
      ui_->macros_list_view->setCurrentIndex (index);
      next_macros_.setData (index, ui_->add_macro_line_edit->text ());
      ui_->add_macro_line_edit->clear ();
    }
}

void Configuration::impl::on_udp_server_line_edit_textChanged (QString const&)
{
  udp_server_name_edited_ = true;
  if (dns_lookup_id_ > -1)
    {
      QHostInfo::abortHostLookup (dns_lookup_id_);
      dns_lookup_id_ = -1;
    }
  update_udp_destination_error (ui_->udp_server_line_edit, ui_->udp_server_error_label);
}

bool Configuration::impl::update_udp_destination_error (QLineEdit * edit, QLabel * error)
{
  auto const invalid = is_psk_reporter_destination (edit->text ());
  error->setVisible (invalid);
  edit->setAccessibleDescription (invalid ? error->text () : QString {});
  return invalid;
}

void Configuration::impl::on_udp_server_line_edit_editingFinished ()
{
  if (update_udp_destination_error (ui_->udp_server_line_edit, ui_->udp_server_error_label)) return;
  if (!isVisible ()) return;

  if (udp_server_name_edited_)
    {
      auto const& server = ui_->udp_server_line_edit->text ().trimmed ();
      QHostAddress ha {server};
      if (server.size () && ha.isNull ())
        {
          // queue a host address lookup
          // qDebug () << "server host DNS lookup:" << server;
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
          dns_lookup_id_ = QHostInfo::lookupHost (server, this, &Configuration::impl::host_info_results);
#else
          dns_lookup_id_ = QHostInfo::lookupHost (server, this, SLOT (host_info_results (QHostInfo)));
#endif
        }
      else
        {
          check_multicast (ha);
        }
    }
}

void Configuration::impl::host_info_results (QHostInfo host_info)
{
  if (host_info.lookupId () != dns_lookup_id_) return;
  dns_lookup_id_ = -1;
  if (QHostInfo::NoError != host_info.error ())
    {
      MessageBox::critical_message (this, tr ("UDP server DNS lookup failed"), host_info.errorString ());
    }
  else
    {
      auto const& server_addresses = host_info.addresses ();
      // qDebug () << "message server addresses:" << server_addresses;
      if (server_addresses.size ())
        {
          check_multicast (server_addresses[0]);
        }
    }
}

void Configuration::impl::check_multicast (QHostAddress const& ha)
{
  auto is_multicast = is_multicast_address (ha);
  ui_->udp_interfaces_label->setVisible (is_multicast);
  ui_->udp_interfaces_combo_box->setVisible (is_multicast);
  ui_->udp_TTL_label->setVisible (is_multicast);
  ui_->udp_TTL_spin_box->setVisible (is_multicast);
  if (isVisible ())
    {
      if (is_MAC_ambiguous_multicast_address (ha))
        {
          MessageBox::warning_message (this, tr ("MAC-ambiguous multicast groups addresses not supported"));
          find_tab (ui_->udp_server_line_edit);
          ui_->udp_server_line_edit->clear ();
        }
    }
  udp_server_name_edited_ = false;
}

void Configuration::impl::size_frequency_table_columns()
{
  ui_->frequencies_table_view->setVisible(false);
  ui_->frequencies_table_view->resizeColumnsToContents();
  ui_->frequencies_table_view->setVisible(true);
}

void Configuration::impl::delete_frequencies ()
{
  auto selection_model = ui_->frequencies_table_view->selectionModel ();
  selection_model->select (selection_model->selection (), QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
  next_frequencies_.removeDisjointRows (selection_model->selectedRows ());
  ui_->frequencies_table_view->resizeColumnToContents (FrequencyList_v2_101::mode_column);
  size_frequency_table_columns ();
}

void Configuration::impl::load_frequencies ()
{
  auto file_name = QFileDialog::getOpenFileName (this, tr ("Load Working Frequencies"), writeable_data_dir_.absolutePath (), tr ("Frequency files (*.qrg *.qrg.json);;All files (*.*)"),
                                                 nullptr, Theme::fileDialogOptions ());
  if (!file_name.isNull ())
    {
      auto const list = read_frequencies_file (file_name);
      if (list.size ()
          && (!next_frequencies_.frequency_list ().size ()
              || MessageBox::Yes == MessageBox::query_message (this
                                                               , tr ("Replace Working Frequencies")
                                                               , tr ("Are you sure you want to discard your current "
                                                                     "working frequencies and replace them with the "
                                                                     "loaded ones?"))))
        {
          next_frequencies_.frequency_list (list); // update the model
        }
      size_frequency_table_columns();
    }
}

void Configuration::impl::merge_frequencies ()
{
  auto file_name = QFileDialog::getOpenFileName (this, tr ("Merge Working Frequencies"), writeable_data_dir_.absolutePath (), tr ("Frequency files (*.qrg *.qrg.json);;All files (*.*)"),
                                                 nullptr, Theme::fileDialogOptions ());
  if (!file_name.isNull ())
    {
      next_frequencies_.frequency_list_merge (read_frequencies_file (file_name)); // update the model
      size_frequency_table_columns();
    }
}

FrequencyList_v2_101::FrequencyItems Configuration::impl::read_frequencies_file (QString const& file_name)
{
  QFile frequencies_file {file_name};
  if (!frequencies_file.open (QFile::ReadOnly))
    {
      MessageBox::critical_message (this, tr ("Error reading frequency file"),
                                    frequencies_file.errorString ());
      return {};
    }
  QDataStream ids {&frequencies_file};
  FrequencyList_v2_101::FrequencyItems list;
  FrequencyList_v2::FrequencyItems list_v100;

  // read file as json if ends with qrg.json.
  if (file_name.endsWith(".qrg.json", Qt::CaseInsensitive))
    {
      try
        {
          FrequencyList_v2_101::ImportReport report;
          list = FrequencyList_v2_101::from_json_file (&frequencies_file, &report);
          if (report.skipped ())
            {
              QStringList reasons;
              if (report.invalid_frequency)
                reasons << tr ("Invalid frequency: %1").arg (report.invalid_frequency);
              if (report.invalid_region)
                reasons << tr ("Unknown region: %1").arg (report.invalid_region);
              if (!report.unknown_modes.isEmpty ())
                {
                  QStringList examples;
                  int unknown_count = 0;
                  for (auto it = report.unknown_modes.cbegin (); it != report.unknown_modes.cend (); ++it)
                    {
                      unknown_count += it.value ();
                      if (examples.size () < 3)
                        examples << tr ("%1 (%2)").arg (it.key ()).arg (it.value ());
                    }
                  reasons << tr ("Unknown mode: %1 (%2)").arg (unknown_count).arg (examples.join (", "));
                }
              if (report.invalid_item)
                reasons << tr ("Invalid dates: %1").arg (report.invalid_item);
              MessageBox::warning_message (this, tr ("Some working frequencies were skipped"),
                                           tr ("Imported %1 of %2 entries. Skipped %3:\n%4")
                                             .arg (report.imported).arg (report.entries).arg (report.skipped ())
                                             .arg (reasons.join ("\n")));
            }
        }
      catch (ReadFileException const &e)
        {
          MessageBox::critical_message(this, tr("Error reading frequency file"), e.message_);
        }
      return list;
    }

  quint32 magic;
  ids >> magic;
  if (qrg_magic != magic)
    {
      MessageBox::warning_message (this, tr ("Not a valid frequencies file"), tr ("Incorrect file magic"));
      return list;
    }
  quint32 version;
  ids >> version;
  // handle version checks and QDataStream version here if
  // necessary
  if (version > qrg_version)
    {
      MessageBox::warning_message (this, tr ("Not a valid frequencies file"), tr ("Version is too new"));
      return list;
    }

  // de-serialize the data using version if necessary to
  // handle old schema
  if (version == qrg_version_100)
    {
      ids >> list_v100;
      Q_FOREACH (auto const& item, list_v100)
        {
          list << FrequencyList_v2_101::Item{item.frequency_, item.mode_, item.region_, QString(), QString(), QDateTime(),
                                         QDateTime(), false};
        }
    }
    else
    {
      ids >> list;
    }

  if (ids.status () != QDataStream::Ok || !ids.atEnd ())
    {
      MessageBox::warning_message (this, tr ("Not a valid frequencies file"), tr ("Contents corrupt"));
      list.clear ();
      return list;
    }
  return list;
}

void Configuration::impl::save_frequencies ()
{
  auto file_name = QFileDialog::getSaveFileName (this, tr ("Save Working Frequencies"), writeable_data_dir_.absolutePath (), tr ("Frequency files (*.qrg *.qrg.json);;All files (*.*)"),
                                                 nullptr, Theme::fileDialogOptions ());
  if (!file_name.isNull ())
    {
      bool b_write_json = file_name.endsWith(".qrg.json", Qt::CaseInsensitive);

      QFile frequencies_file {file_name};
      if (!frequencies_file.open (QFile::WriteOnly))
        {
          MessageBox::critical_message (this, tr ("Error saving frequency file"),
                                        frequencies_file.errorString ());
          return;
        }

      QDataStream ods {&frequencies_file};

      auto selection_model = ui_->frequencies_table_view->selectionModel ();
      if (selection_model->hasSelection ()
          && MessageBox::Yes == MessageBox::query_message (this
                                                           , tr ("Only Save Selected  Working Frequencies")
                                                           , tr ("Are you sure you want to save only the "
                                                                 "working frequencies that are currently selected? "
                                                                 "Click No to save all.")))
        {
          selection_model->select (selection_model->selection (), QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
          if (b_write_json)
            {
              next_frequencies_.to_json_file(&frequencies_file, "0x" + QString::number(qrg_magic, 16).toUpper(),
                                               "0x" + QString::number(qrg_version, 16).toUpper(),
                                               next_frequencies_.frequency_list(selection_model->selectedRows()));
            } else
            {
              ods << qrg_magic << qrg_version << next_frequencies_.frequency_list(selection_model->selectedRows());
            }
        }
      else
        {
          if (b_write_json)
            {
              next_frequencies_.to_json_file(&frequencies_file,
                                               "0x" + QString::number(qrg_magic, 16).toUpper(),
                                               "0x" + QString::number(qrg_version, 16).toUpper(),
                                                             next_frequencies_.frequency_list());
            } else
            {
              ods << qrg_magic << qrg_version << next_frequencies_.frequency_list();
            }
        }
    }
}

void Configuration::impl::reset_frequencies ()
{
  if (MessageBox::Yes == MessageBox::query_message (this, tr ("Reset Working Frequencies")
                                                    , tr ("Are you sure you want to discard your current "
                                                          "working frequencies and replace them with default "
                                                          "ones?")))
    {
      next_frequencies_.reset_to_defaults ();
    }
    size_frequency_table_columns ();
    refresh_suggestion_notice ();
}

void Configuration::impl::persist_seen_suggestions ()
{
  SettingsGroup g {settings_, "Configuration"};
  settings_->setValue ("SeenSuggestedFrequencyKeys", suggestion_notice_state_.seen_keys ());
}

void Configuration::impl::dismiss_suggestions ()
{
  suggestion_notice_state_.dismiss (FrequencyList_v2_101::default_items ());
  persist_seen_suggestions ();
  suggestions_notice_->hide ();
}

void Configuration::impl::refresh_suggestion_notice ()
{
  auto const visibility = suggestion_notice_state_.visibility (
    FrequencyList_v2_101::default_items (), next_frequencies_.frequency_list ());
  suggestions_notice_label_->setText (
    visibility == FrequencySuggestions::NoticeState::Visibility::New
      ? tr ("New suggested frequencies are available. Choose any you want to add without resetting your list.")
      : tr ("Suggested frequencies are available. Choose any you want to add without resetting your list."));
  suggestions_notice_->setVisible (visibility != FrequencySuggestions::NoticeState::Visibility::Hidden);
}

void Configuration::impl::show_suggested_frequencies ()
{
  QSet<QString> new_keys;
  {
    SettingsGroup g {settings_, "Configuration"};
    if (settings_->contains ("SeenSuggestedFrequencyKeys"))
      {
        auto const seen = settings_->value ("SeenSuggestedFrequencyKeys").toStringList ();
        for (auto const& item : FrequencyList_v2_101::default_items ())
          {
            auto const key = FrequencySuggestions::key (item);
            if (!seen.contains (key)) new_keys.insert (key);
          }
      }
  }

  SuggestedFrequenciesDialog dialog {FrequencyList_v2_101::default_items (),
                                     next_frequencies_.frequency_list (), bands_,
                                     new_keys, this};
  if (dialog.exec () == QDialog::Accepted)
    {
      auto additions = FrequencySuggestions::prepare_additions (
        dialog.selected_items (), next_frequencies_.frequency_list (), bands_);
      suggestion_notice_state_.selected_additions (additions);
      next_frequencies_.frequency_list_merge (additions);
      size_frequency_table_columns ();
    }
  refresh_suggestion_notice ();
}

void Configuration::impl::insert_frequency ()
{
  if (QDialog::Accepted == frequency_dialog_->exec ())
    {
      auto const index = next_frequencies_.add (frequency_dialog_->item ());
      ui_->frequencies_table_view->setCurrentIndex (index);
      ui_->frequencies_table_view->selectionModel ()->select (index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      ui_->frequencies_table_view->resizeColumnToContents (FrequencyList_v2_101::mode_column);
      size_frequency_table_columns();
    }
}

void Configuration::impl::delete_stations ()
{
  auto selection_model = ui_->stations_table_view->selectionModel ();
  selection_model->select (selection_model->selection (), QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
  next_stations_.removeDisjointRows (selection_model->selectedRows ());
  ui_->stations_table_view->resizeColumnToContents (StationList::band_column);
  ui_->stations_table_view->resizeColumnToContents (StationList::offset_column);
}

void Configuration::impl::insert_station ()
{
  if (QDialog::Accepted == station_dialog_->exec ())
    {
      auto const index = next_stations_.add (station_dialog_->station ());
      ui_->stations_table_view->setCurrentIndex (index);
      ui_->stations_table_view->selectionModel ()->select (index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      ui_->stations_table_view->resizeColumnToContents (StationList::band_column);
      ui_->stations_table_view->resizeColumnToContents (StationList::offset_column);
    }
}

void Configuration::impl::on_save_path_select_push_button_clicked (bool /* checked */)
{
  QFileDialog fd {this};
  fd.setOptions (Theme::fileDialogOptions ());
  fd.setWindowTitle (tr ("Save Directory"));
  fd.setDirectory (ui_->save_path_display_label->text ());
  fd.setFileMode (QFileDialog::Directory);
  fd.setOption (QFileDialog::ShowDirsOnly);
  if (fd.exec ())
    {
      if (fd.selectedFiles ().size ())
        {
          ui_->save_path_display_label->setText (fd.selectedFiles ().at (0));
        }
    }
}

void Configuration::impl::on_azel_path_select_push_button_clicked (bool /* checked */)
{
  QFileDialog fd {this};
  fd.setOptions (Theme::fileDialogOptions ());
  fd.setWindowTitle (tr ("AzEl Directory"));
  fd.setDirectory (ui_->azel_path_display_label->text ());
  fd.setFileMode (QFileDialog::Directory);
  fd.setOption (QFileDialog::ShowDirsOnly);
  if (fd.exec ()) {
    if (fd.selectedFiles ().size ()) {
      ui_->azel_path_display_label->setText(fd.selectedFiles().at(0));
    }
  }
}

void Configuration::impl::on_calibration_intercept_spin_box_valueChanged (double)
{
  // a radio IQ rig stays open: a reopened one has lost its dial, and OK applies the calibration anyway
  if (!radio_iq_rig_open ()) rig_active_ = false;          // force reset
}

void Configuration::impl::on_calibration_slope_ppm_spin_box_valueChanged (double)
{
  if (!radio_iq_rig_open ()) rig_active_ = false;          // force reset
}

void Configuration::impl::on_prompt_to_log_check_box_toggled (bool checked)
{
  if (checked) ui_->cbAutoLog->setChecked (false);
  update_logging_control_availability ();
}

void Configuration::impl::on_cbAutoLog_toggled (bool checked)
{
  if (checked) ui_->prompt_to_log_check_box->setChecked (false);
  update_logging_control_availability ();
}

void Configuration::impl::update_logging_control_availability ()
{
  ui_->cbContestingOnly->setEnabled (!ui_->prompt_to_log_check_box->isChecked ());
}

void Configuration::impl::on_cbx2ToneSpacing_toggled (bool checked)
{
  if (checked) ui_->cbx4ToneSpacing->setChecked (false);
}

void Configuration::impl::on_cbx4ToneSpacing_toggled (bool checked)
{
  if (checked) ui_->cbx2ToneSpacing->setChecked (false);
}

void Configuration::impl::check_visibility ()
{
  auto const special_op_enabled = ui_->cbSpecialOpActivity->isChecked ();
  QWidget *activity_controls[] {
    ui_->rbFox,
    ui_->cbSuperFox,
    ui_->rbHound,
    ui_->cbOTP,
    ui_->lblOTPSeed,
    ui_->OTPSeed,
    ui_->lblOTPEvery,
    ui_->sbOTPinterval,
    ui_->cbShowOTP,
    ui_->lblOTPUrl,
    ui_->OTPUrl,
    ui_->rbNA_VHF_Contest,
    ui_->cb_NCCC_Sprint,
    ui_->rbField_Day,
    ui_->labFD,
    ui_->Field_Day_Exchange,
    ui_->rbEU_VHF_Contest,
    ui_->rbRTTY_Roundup,
    ui_->labRTTY,
    ui_->RTTY_Exchange,
    ui_->rbWW_DIGI,
    ui_->rbARRL_Digi,
    ui_->rbQ65pileup,
    ui_->cbContestName,
    ui_->labCN,
    ui_->Contest_Name,
  };
  for (auto control : activity_controls)
    {
      control->setEnabled (special_op_enabled);
    }

  if (ui_->rbField_Day->isChecked() and special_op_enabled) {
    ui_->labFD->setEnabled (true);
    ui_->Field_Day_Exchange->setEnabled (true);
  } else {
    ui_->labFD->setEnabled (false);
    ui_->Field_Day_Exchange->setEnabled (false);
  }
  if (ui_->rbRTTY_Roundup->isChecked() and special_op_enabled) {
    ui_->labRTTY->setEnabled (true);
    ui_->RTTY_Exchange->setEnabled (true);
  } else {
    ui_->labRTTY->setEnabled (false);
    ui_->RTTY_Exchange->setEnabled (false);
  }
  if (ui_->cbContestName->isChecked() and !ui_->rbFox->isChecked() and !ui_->rbHound->isChecked()
      and  !ui_->rbQ65pileup->isChecked() and special_op_enabled) {
    ui_->labCN->setEnabled (true);
    ui_->Contest_Name->setEnabled (true);
  } else {
    ui_->labCN->setEnabled (false);
    ui_->Contest_Name->setEnabled (false);
  }
  if ((ui_->rbFox->isChecked() or ui_->rbHound->isChecked()) and special_op_enabled) {
    ui_->cbSuperFox->setEnabled (true);
    ui_->cbOTP->setEnabled (true);
  } else {
    ui_->cbSuperFox->setEnabled (false);
    ui_->cbOTP->setEnabled (false);
    ui_->cbShowOTP->setEnabled(false);
  }
  if (!ui_->rbFox->isChecked() and !ui_->rbHound->isChecked() and !ui_->rbQ65pileup->isChecked()
      and special_op_enabled) {
    ui_->cbContestName->setEnabled (true);
  } else {
    ui_->cbContestName->setEnabled (false);
  }
  if (ui_->rbNA_VHF_Contest->isChecked() and special_op_enabled) {
    ui_->cb_NCCC_Sprint->setEnabled (true);
  } else {
    ui_->cb_NCCC_Sprint->setEnabled (false);
  }
  if (!ui_->cbOTP->isChecked() or !special_op_enabled) {
    ui_->OTPSeed->setEnabled(false);
    ui_->OTPUrl->setEnabled(false);
    ui_->sbOTPinterval->setEnabled(false);
    ui_->lblOTPSeed->setEnabled(false);
    ui_->lblOTPUrl->setEnabled(false);
    ui_->lblOTPEvery->setEnabled(false);
    ui_->cbShowOTP->setEnabled(false);
  } else {
    if (ui_->rbHound->isChecked()) {
      if (ui_->OTPUrl->text().isEmpty())
      {
        ui_->OTPUrl->setText(FoxVerifier::default_url());
      }
      ui_->OTPUrl->setEnabled(true);
      ui_->lblOTPUrl->setEnabled(true);
      ui_->cbShowOTP->setEnabled(true);
    } else {
      ui_->OTPUrl->setEnabled(false);
      ui_->lblOTPUrl->setEnabled(false);
    }
    if (ui_->rbFox->isChecked()) {
      ui_->sbOTPinterval->setEnabled(true);
      ui_->OTPSeed->setEnabled(true);
      ui_->lblOTPSeed->setEnabled(true);
      ui_->lblOTPEvery->setEnabled(true);
      ui_->cbShowOTP->setEnabled(false);
    } else {
      ui_->OTPSeed->setEnabled(false);
      ui_->lblOTPSeed->setEnabled(false);
      ui_->lblOTPEvery->setEnabled(false);
      ui_->sbOTPinterval->setEnabled(false);
    }
  }
}
void Configuration::impl::on_OTPUrl_textEdited (QString const& url){
    auto text = url;
    if (text.size() == 0)
    {
      ui_->OTPUrl->setText(FoxVerifier::default_url());
    }
}
void Configuration::impl::on_OTPSeed_textEdited (QString const& url){
    ui_->OTPSeed->setText(url.toUpper());
}

void Configuration::impl::on_Field_Day_Exchange_editingFinished ()
{
  QString text = ui_->Field_Day_Exchange->text().toUpper();
  auto class_pos = text.indexOf (QRegularExpression {R"([A-H])"});
  if (class_pos >= 0 && text.size () >= class_pos + 2 && text.at (class_pos + 1) != QChar {' '})
    {
      text.insert (class_pos + 1, QChar {' '});
    }
  ui_->Field_Day_Exchange->setText (text);
}

void Configuration::impl::on_RTTY_Exchange_editingFinished ()
{
  ui_->RTTY_Exchange->setText (ui_->RTTY_Exchange->text ().toUpper ());
}

void Configuration::impl::on_Contest_Name_editingFinished ()
{
  ui_->Contest_Name->setText (ui_->Contest_Name->text ().toUpper ());
}

void Configuration::impl::on_cbSortAlphabetically_clicked (bool)
{
  sortAlphabetically_ = ui_->cbSortAlphabetically->isChecked();
  ui_->cbHideCARD->setEnabled(sortAlphabetically_);
}

void Configuration::impl::on_cbHideCARD_clicked (bool)
{
  hideCARD_ = ui_->cbHideCARD->isChecked();
}

void Configuration::impl::show_sound_sets (int index)
{
  auto * combo = ui_->voices_combo_box;
  combo->clear ();
  for (int i = 0; i < next_sounds_.sets.size (); ++i)
    combo->addItem (next_sounds_.sets.at (i).name, next_sounds_.file (i, "Testing123.wav"));
  if (sound_set_unavailable_)
    {
      combo->addItem (tr ("Unavailable (using %1)").arg (combo->itemText (index)), combo->itemData (index));
      index = combo->count () - 1;
      combo->setItemData (index, next_sounds_.error, Qt::ToolTipRole);
    }
  combo->setCurrentIndex (index);
}

void Configuration::impl::on_manage_alert_sounds_clicked ()
{
  if (!next_sounds_.error.isEmpty ())
    {
      MessageBox::warning_message (this, tr ("Cannot manage alert sounds"), next_sounds_.error);
      return;
    }
  AlertSoundsDialog dialog {next_sounds_, ui_->voices_combo_box->currentIndex (), this};
  connect (&dialog, &AlertSoundsDialog::preview, this, [this, &dialog] (QString const& file) {
    for (auto * sound : dialog.findChildren<QSoundEffect *> (QString {}, Qt::FindDirectChildrenOnly))
      sound->stop ();
    test_alert_sound (file, &dialog, current_alert_pin (), current_tx_output ());
  });
  if (dialog.exec () == QDialog::Accepted)
    {
      next_sounds_ = dialog.library ();
      show_sound_sets (dialog.selection ());
    }
}

void Configuration::impl::on_pb_test_alerts_clicked (bool)
{
  test_alert_sound (ui_->voices_combo_box->currentData ().toString (), this, current_alert_pin (), current_tx_output ());
}

void Configuration::impl::test_alert_sound (QString const& file, QWidget * parent,
                                            AlertOutputPin const& pin, std::optional<TxOutputInfo> const& proposed_tx) const
{
  auto const device = alert_target (pin);
  if (device.isNull ())
    {
      if (proposed_tx)
        MessageBox::warning_message (parent, tr ("The selected alert output is unavailable."));
      return;
    }

  // The active radio route is unchanged until the user accepts Settings.
  bool const active = alert_collides_with_tx (committed_tx_output_, device);
  bool const selected = proposed_tx && alert_collides_with_tx (*proposed_tx, device);
  if (active || selected)
    {
      auto const name = audio_device_single_display_name (device);
      QString explanation;
      if (!active)
        explanation = tr ("The alert output (%1) matches the Radio TX output you selected in Settings.").arg (name);
      else if (proposed_tx && !selected)
        explanation = tr ("The alert output (%1) matches your active Radio TX output. "
                          "Your new audio settings have not been applied yet.").arg (name);
      else
        explanation = tr ("The alert output (%1) matches your Radio TX output.").arg (name);
      auto const choice = MessageBox::warning_message (
        parent,
        tr ("Alert output matches Radio TX"),
        explanation + "\n\n" + tr ("Playing a test sound could trigger VOX or transmit audio over the air.\n\n"
                                    "Play the test sound anyway?"),
        QString {},
        MessageBox::Yes | MessageBox::Cancel,
        MessageBox::Cancel);
      if (choice != MessageBox::Yes) return;
      // The device list can change while the confirmation dialog is open.
      auto const checked = alert_target (alert_pin (device));
      if (checked != device) return;
    }
  playAlertSound (file, parent, device);
}

Configuration::impl::TxOutputInfo Configuration::impl::current_tx_output () const
{
  if (ui_->hamlib_audio_tx_check_box->isChecked ())
    {
      return {TxOutputKind::HamlibNetwork, {}, {}};
    }
  if (is_tci_ && ui_->tci_audio_check_box->isChecked ())
    {
      return {TxOutputKind::Tci, {}, {}};
    }
  auto const data = ui_->sound_output_combo_box->currentData ();
  AudioDeviceInfo device;
  if (data.canConvert<audio_info_type> ())
    {
      device = data.value<audio_info_type> ().first;
    }
  auto const settings_name = device.isNull ()
    ? ui_->sound_output_combo_box->currentData (missing_audio_name_role).toString ()
    : audio_device_settings_name (device);
  return {TxOutputKind::Local, device, settings_name};
}

AlertOutputPin Configuration::impl::current_alert_pin () const
{
  return ui_->alert_sound_output_combo_box->currentData ().value<AlertOutputPin> ();
}

bool Configuration::impl::alert_collides_with_tx (TxOutputInfo const& tx, AudioDeviceInfo const& device)
{
  if (tx.kind != TxOutputKind::Local || device.isNull ()) return false;
  if (tx.device.isNull ())
    return !tx.settings_name.isEmpty () && tx.settings_name == audio_device_settings_name (device);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  return tx.device.id () == device.id ();
#else
  return tx.device == device || tx.settings_name == audio_device_settings_name (device);
#endif
}

AudioDeviceInfo Configuration::impl::checked_alert_output () const
{
  auto const device = alert_Enabled_ ? alert_target (alert_output_pin_) : AudioDeviceInfo {};
  QString issue;
  if (alert_Enabled_ && device.isNull ())
    issue = tr ("Audio alerts paused. The selected output is unavailable.");
  else if (alert_collides_with_tx (committed_tx_output_, device))
    issue = tr ("Audio alerts paused. The output matches Radio TX.");

  if (issue != alert_audio_issue_)
    {
      alert_audio_issue_ = issue;
      Q_EMIT self_->alert_audio_issue_changed (issue);
    }
  return issue.isEmpty () ? device : AudioDeviceInfo {};
}

QString Configuration::impl::alert_output_label (AlertOutputPin const& pin, AudioDeviceInfo const& device,
                                                 QList<AudioDeviceInfo> const& devices, bool matches_tx) const
{
  if (device.isNull ())
    return pin.is_default () ? tr ("Follow system default (unavailable)")
      : pin.display_name () + " (" + tr ("Not found", "audio device missing") + ')';

  auto const name = alert_device_name (device, devices);
  if (pin.is_default ())
    return matches_tx ? tr ("Follow system default (%1 — Radio TX)").arg (name)
                      : tr ("Follow system default (%1)").arg (name);
  return matches_tx ? tr ("%1 (Radio TX)").arg (name) : name;
}

void Configuration::impl::populate_alert_output_combo (QComboBox * combo, AlertOutputPin const& selected,
                                                       TxOutputInfo const& tx) const
{
  Q_EMIT self_->enumerating_audio_devices ();
  auto devices = available_audio_devices (AudioDirection::Output);
  auto const resolved = resolve_alert_pin (selected, devices);
  auto const default_device = default_audio_output_device ();
  if (sortAlphabetically_)
    {
      std::stable_sort (devices.begin (), devices.end (), [] (AudioDeviceInfo const& a, AudioDeviceInfo const& b) {
        return audio_device_single_display_name (a).compare (audio_device_single_display_name (b), Qt::CaseInsensitive) < 0;
      });
    }

  QSignalBlocker block {combo};
  combo->clear ();
  auto add_output = [&] (AlertOutputPin const& pin, AudioDeviceInfo const& device) {
    combo->addItem (alert_output_label (pin, device, devices, alert_collides_with_tx (tx, device)),
                    QVariant::fromValue (pin));
  };
  add_output ({}, default_device);
  if (!selected.is_default () && resolved.isNull ())
    {
      add_output (selected, {});
      combo->setCurrentIndex (1);
    }
  for (auto const& device : devices)
    {
      if (device.isNull ()) continue;
      bool const current = !resolved.isNull () && device == resolved;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
      if (!current && !device.supportedCodecs ().contains ("audio/pcm")) continue;
#endif
#ifndef WIN32
      if (!current && sortAlphabetically_ && hideCARD_ && audio_device_settings_name (device).contains ("CARD=")) continue;
#endif
      add_output (current && !selected.id.isEmpty () ? selected : alert_pin (device), device);
      if (current) combo->setCurrentIndex (combo->count () - 1);
    }
}

void Configuration::impl::load_alert_audio_devices ()
{
  populate_alert_output_combo (ui_->alert_sound_output_combo_box, current_alert_pin (), current_tx_output ());
  update_alert_audio_status ();
}

void Configuration::impl::update_alert_audio_status ()
{
  if (initializing_models_) return;
  auto const tx = current_tx_output ();
  auto const alert = current_alert_pin ();
  QList<AudioDeviceInfo> devices;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  if (!alert.is_default ())
#endif
    devices = available_audio_devices (AudioDirection::Output);
  auto const effective_device = alert.is_default () ? default_audio_output_device () : resolve_alert_pin (alert, devices);
  bool const collides = alert_collides_with_tx (tx, effective_device);
  bool const missing = effective_device.isNull ();

  auto * combo = ui_->alert_sound_output_combo_box;
  if (int const idx = combo->currentIndex (); idx >= 0)
    {
      QSignalBlocker const block {combo};
      auto const label = alert_output_label (alert, effective_device, devices, collides);
      if (combo->itemText (idx) != label) combo->setItemText (idx, label);
    }

  auto * notice = ui_->decode_rule_audio_notice;
  bool const enabled = ui_->pbAlerts->isChecked ();
  notice->setVisible (enabled && (collides || missing));
  ui_->pb_test_alerts->setEnabled (!missing);
  ui_->pb_test_alerts->setToolTip (missing ? tr ("The selected output is unavailable.")
                                           : tr ("Play the standard test recording. Use Edit sounds… to hear individual alerts."));

  ui_->alert_audio_conflict_widget->setVisible (enabled && collides);
  if (enabled && (collides || missing))
    {
      auto const name = collides ? alert_device_name (effective_device, devices) : QString {};
      auto const metrics = notice->fontMetrics ();
      auto const shortened = metrics.elidedText (name.simplified (), Qt::ElideMiddle, 32 * metrics.averageCharWidth ());
      auto const warning = collides
        ? tr ("Audio alerts paused. %1 is used for Radio TX. Choose another alert output.").arg (shortened)
        : tr ("Audio alerts paused. Choose an available output.");
      for (auto * label : {notice, ui_->alert_audio_conflict_label})
        {
          label->setTextFormat (Qt::PlainText);
          label->setText (warning);
          label->setToolTip (shortened == name ? QString {} : "<qt>" + name.toHtmlEscaped () + "</qt>");
          label->setAccessibleDescription (name);
          Theme::setState (label, Theme::State::Warning);
          label->setMargin (4);
        }
    }
}

bool Configuration::impl::have_rig ()
{
  // A radio IQ rig that is open is used as it is. Opening it again starts a new slice at the radio's
  // defaults, which only the restore after OK puts right, so changes made in the dialog wait for OK.
  if (rig_active_ && opened_rig_has_radio_iq ()) return true;
  auto const& rig = ui_->rig_combo_box->currentText ();
  if (!rig_available (rig))
    {
      LOG_WARN ("Rig control remains offline because the saved rig is unavailable: " << rig);
      return false;
    }
  if (!open_rig ())
    {
      MessageBox::critical_message (this, tr ("Rig control error")
                                    , tr ("Failed to open connection to rig"));
    }
  return rig_active_;
}

bool Configuration::impl::can_control_rig (char const * command) const
{
  if (rig_active_) return true;

  LOG_TRACE ("suppressing " << command << " because rig is not active");
  return false;
}

qint64 Configuration::impl::recovery_now ()
{
  return std::chrono::duration_cast<std::chrono::milliseconds> (
    std::chrono::steady_clock::now ().time_since_epoch ()).count ();
}

void Configuration::impl::cancel_recovery (bool close)
{
  auto const was_active = recovery_.active ();
  recovery_.cancel ();
  recovery_terminal_reason_.clear ();
  pending_rig_open_ = false;
  recovery_established_ = false;
  recovery_stopped_ = false;
  recovery_ready_ = false;
  if (close && was_active) close_rig ();
  recovery_publish ();
  update_recovery_timer ();
}

void Configuration::impl::recovery_publish ()
{
  RecoveryStatus status {RecoveryStatus::Inactive};
  QString text;
  if (recovery_stopped_)
    {
      status = RecoveryStatus::Stopped;
      text = tr ("Radio offline");
    }
  else if (recovery_.active ())
    {
      if (recovery_ready_)
        {
          status = RecoveryStatus::Reconnected;
          text = tr ("Radio reconnected");
        }
      else
        {
          status = recovery_.paused () ? RecoveryStatus::Paused : RecoveryStatus::Recovering;
          text = (recovery_.paused ()
            ? tr ("Radio recovery paused — attempt %1 of %2")
            : tr ("Recovering radio — attempt %1 of %2"))
            .arg (recovery_.attempts ()).arg (DirectHamlibRecovery::maximumAttempts);
          if (rig_teardown_pending_ && teardown_reported_) text = tr ("Radio recovery is waiting for backend shutdown");
        }
    }
  if (status == recovery_status_ && text == recovery_status_text_) return;
  recovery_status_ = status;
  recovery_status_text_ = text;
  Q_EMIT self_->recovery_status (text, status);
}

void Configuration::impl::recover (QString const& reason)
{
  if (!recovery_.active ())
    {
      recovery_parameters_ = rig_params_;
      recovery_.begin ();
      Q_EMIT self_->recovery_started (reason);
    }
  recovery_reason_ = reason;
  recovery_ready_ = false;
  close_rig (true);
  // Every close: a recovery stays active until its connection has been healthy for a while, and
  // a failure in that time opens the rig on another new slice.
  if (opened_rig_has_radio_iq ()) Q_EMIT self_->radio_closed_for_recovery ();
  update_recovery_timer ();
  recovery_publish ();
  if (!rig_teardown_pending_) recovery_teardown_complete ();
}

void Configuration::impl::recovery_terminal (QString const& reason)
{
  auto const was_active = recovery_.active ();
  recovery_.cancel ();
  recovery_established_ = false;
  pending_rig_open_ = false;
  recovery_terminal_reason_ = reason;
  if (!was_active) Q_EMIT self_->recovery_started (reason);
  close_rig (true);
  recovery_publish ();
  if (!recovery_.paused ())
    {
      Q_EMIT self_->recovery_failed (reason);
      recovery_terminal_reason_.clear ();
    }
}

void Configuration::impl::recovery_teardown_complete ()
{
  if (pending_rig_open_)
    {
      auto const parameters = pending_rig_parameters_;
      pending_rig_open_ = false;
      open_rig (true, &parameters);
    }
  else if (recovery_.active () && !recovery_.schedule (recovery_now ()))
    {
      recovery_terminal (tr ("Radio recovery exhausted after %1 attempts.\n%2")
        .arg (DirectHamlibRecovery::maximumAttempts).arg (recovery_reason_));
    }
}

bool Configuration::impl::recovery_session_proven () const
{
  return !recovery_qualification_suspended_ && hamlib_stream_session_ && recovery_cat_online_
    && (opened_rig_parameters_.hamlib_audio_rx || opened_rig_parameters_.hamlib_audio_tx)
    && (!(opened_rig_parameters_.hamlib_audio_rx && recovery_rx_requested_
          && !hamlib_stream_session_->isTransmitting ())
        || hamlib_stream_session_->hasReceivedPcm ());
}

bool Configuration::impl::recovery_session_ready () const
{
  if (!hamlib_stream_session_ || !hamlib_stream_session_->isValid () || !recovery_cat_online_)
    return false;
  if (!(opened_rig_parameters_.hamlib_audio_rx || opened_rig_parameters_.hamlib_audio_tx))
    return false;
  if (!opened_rig_parameters_.hamlib_audio_rx || !recovery_rx_requested_
      || hamlib_stream_session_->isTransmitting ()) return true;
  auto const progress = hamlib_stream_session_->rxProgress ();
  return progress > 0 && recovery_now () - progress < 8000;
}

void Configuration::impl::update_recovery_timer ()
{
  bool const needed = recovery_.active () || (hamlib_stream_session_
    && (opened_rig_parameters_.hamlib_audio_rx || opened_rig_parameters_.hamlib_audio_tx));
  if (needed && !recovery_timer_.isActive ()) recovery_timer_.start ();
  else if (!needed) recovery_timer_.stop ();
}

void Configuration::impl::recovery_tick ()
{
  auto const now = recovery_now ();
  if (!recovery_qualification_suspended_ && hamlib_stream_session_ && recovery_cat_online_
      && (opened_rig_parameters_.hamlib_audio_rx || opened_rig_parameters_.hamlib_audio_tx))
    {
      bool const healthy = recovery_session_ready ();
      if (healthy && !recovery_ready_ && recovery_.active ())
        LOG_INFO ("Direct Hamlib reception ready: rig=" << rig_instance_generation_
          << " pcm_progress_ms=" << hamlib_stream_session_->rxProgress ());
      recovery_ready_ = healthy;
      if (healthy) recovery_established_ = true;
      if (recovery_.active () && recovery_.healthy (healthy, now))
        {
          recovery_.cancel ();
        }
    }
  else recovery_.healthy (false, now);
  if (rig_teardown_pending_ && recovery_.active () && !teardown_reported_
      && now - teardown_started_ >= 30000)
    {
      teardown_reported_ = true;
      LOG_ERROR ("Direct Hamlib recovery is blocked waiting for backend teardown");
    }
  if (!rig_teardown_pending_ && recovery_.dispatch (now))
    {
      recovery_publish ();
      open_rig (true, &recovery_parameters_);
    }
  recovery_publish ();
  update_recovery_timer ();
}

void Configuration::impl::mark_rig_offline ()
{
  cached_rig_state_.online (false);
  cached_rig_state_.ptt (false);
  ptt_command_sent_ = false;
  tx_plan_vfo_a_ = 0;
  observed_rig_tx_.reset ();
  observed_rig_tx_serial_ = 0;
  observed_rig_split_.reset ();
  dispatched_rx_ = {};
  dispatched_tx_ = {};
  refused_rx_frequency_ = 0;
  mode_awaits_frequency_ = false;
  mode_held_by_deferral_ = false;
  cached_rig_state_.tune (false);
  cached_rig_state_.audio (false);
  cached_rig_state_.tx_audio (false);
}

QString Configuration::impl::summarize_transceiver_failure (QString const& reason)
{
  auto lines = reason.split (QRegularExpression {"[\\r\\n]+"}, SkipEmptyParts);
  for (auto& line: lines)
    {
      line = line.simplified ();
    }
  lines.removeAll (QString {});

  auto summary = lines.isEmpty () ? reason.simplified () : lines.front ();
  if (lines.size () > 1 && lines.back () != summary)
    {
      summary += " | " + lines.back ();
    }

  constexpr int max_summary_length {500};
  if (summary.size () > max_summary_length)
    {
      summary = summary.left (max_summary_length - 3) + "...";
    }
  return summary;
}

void Configuration::impl::handle_recovery_failure (HamlibStreamSession::FailureKind kind,
    QString const& operation, int result, quint64 stream_generation,
    quint64 stream_lifetime, QString const& message)
{
  auto const session = hamlib_stream_session_.get ();
  if (!session) return;
  if (!session->acceptsRecoveryFailure (stream_generation, stream_lifetime)) return;
  if (kind == HamlibStreamSession::FailureKind::Watchdog
      && (!recovery_rx_requested_ || !session->watchdogFailureCurrent ())) return;
  LOG_ERROR ("Direct Hamlib " << operation << " result=" << result << ": " << message);
  if (kind == HamlibStreamSession::FailureKind::LocalTx) return;
  recovery_established_ = recovery_established_ || recovery_session_proven ();
  if (!recovery_.active () && !recovery_established_)
    {
      if (stream_generation)
        {
          auto const failed_session = hamlib_stream_session_;
          QMetaObject::invokeMethod (rig_instance_,
            [failed_session, stream_generation, stream_lifetime] {
              failed_session->stopFailedAudioRx (stream_generation, stream_lifetime);
            }, Qt::QueuedConnection);
          Q_EMIT self_->hamlib_audio_error (message);
        }
      return;
    }
  if (kind == HamlibStreamSession::FailureKind::Authentication
      || kind == HamlibStreamSession::FailureKind::LocalConfiguration)
    {
      recovery_terminal (message);
      return;
    }
  recover (message);
}

// The rig that is open or, once closed, the one that was open last.
bool Configuration::impl::opened_rig_has_radio_iq () const
{
  return HamlibIqReceiver::supported () && transceiver_factory_.may_have_radio_iq (opened_rig_params_.rig_name);
}

bool Configuration::impl::radio_iq_rig_open () const
{
  return rig_active_ && (opened_rig_params_.poll_interval & iq__audio) == iq__audio;
}

bool Configuration::impl::open_rig (bool force, TransceiverFactory::ParameterPack const * parameters)
{
  if (recovery_stopped_) return false;
  auto result = false;

  auto const rig_data = parameters ? *parameters : gather_rig_data ();
  if (!rig_available (rig_data.rig_name))
    {
      LOG_WARN ("Refusing to open unavailable rig: " << rig_data.rig_name);
      return false;
    }
  if (tx_inhibit_blocks_rig_restart (rig_data, force))
    {
      LOG_INFO ("refusing to restart the rig while TX inhibit is active");
      return false;
    }
  if (rig_restart_required (rig_data, force))
    {
      try
        {
          if (rig_active_ && ((is_tci_ && tci_audio_) || (radio_iq_rig_ && iq_audio_))) restart_tci_device_ = true;
          // The running footswitch still holds its saved port, which the
          // settings being opened (e.g. Test CAT) may now use for CAT or PTT.
          if (footswitch_enabled_
              && footswitch_port_clashes (footswitch_port_,
                                          TransceiverFactory::Capabilities::serial
                                          == transceiver_factory_.CAT_port_type (rig_data.rig_name)
                                          ? rig_data.serial_port : QString {},
                                          rig_data.ptt_type, rig_data.ptt_port))
            {
              Q_EMIT self_->footswitch_port_needed ();
            }
          // Not when a radio IQ rig is opened again with the parameters it had: a Cancel in the dialog
          // must leave that connection alone.
          if (!parameters || !transceiver_factory_.may_have_radio_iq (rig_data.rig_name)) rig_changed_ = true;
          if (!parameters && rig_active_) Q_EMIT self_->rig_replaced ();
          if (!parameters && radio_iq_rig_open ()) Q_EMIT self_->radio_iq_rig_replaced ();
          // Deferred opens and recovery retries already closed the old connection.
          // Closing again would also cancel a PTT test waiting for this replacement.
          if (!parameters || rig_active_) close_rig ();
          if (rig_teardown_pending_)
            {
              pending_rig_parameters_ = rig_data;
              pending_rig_open_ = true;
              return true;
            }
          if (radio_iq_closed_at_.isValid ())
            {
              qint64 const remaining = radio_iq_reopen_pause_ms - radio_iq_closed_at_.elapsed ();
              if (remaining > 0 && transceiver_factory_.may_have_radio_iq (rig_data.rig_name))
                {
                  pending_rig_parameters_ = rig_data;
                  pending_rig_open_ = true;
                  QTimer::singleShot (static_cast<int> (remaining) + 20, this, [this] {
                      if (pending_rig_open_ && !rig_teardown_pending_) recovery_teardown_complete ();
                    });
                  return true;
                }
              radio_iq_closed_at_.invalidate ();
            }
          frequency_adapter_.default_projection (
            {0, calibration_.intercept, calibration_.slope_ppm, !frequency_calibration_disabled_});

          auto const txvolume = cached_rig_state_.txvolume ();
          auto const period = cached_rig_state_.period ();
          auto const receive_policy = cached_rig_state_.receive_policy ();
          auto const receive_context = cached_rig_state_.receive_context ();

          // TCI can receive audio as soon as its stream opens.
          std::shared_ptr<HamlibStreamSession> stream_session;
          auto rig = transceiver_factory_.create (
            rig_data, transceiver_thread_, &stream_session, period);
          auto const generation = ++rig_generation_;
          rig_instance_generation_ = generation;
          opened_rig_parameters_ = rig_data;
          rig_instance_ = rig.get ();
          recovery_cat_online_ = false;
          if ((rig_data.hamlib_audio_rx || rig_data.hamlib_audio_tx) && !stream_session)
            throw std::runtime_error {"Selected radio does not support Hamlib network audio"};
          hamlib_stream_session_ = std::move (stream_session);
          if (hamlib_stream_session_ && (rig_data.hamlib_audio_rx || rig_data.hamlib_audio_tx))
            {
              auto const session = hamlib_stream_session_.get ();
              session->setRecoveryErrorsManaged (true);
              rig_connections_ << connect (session, &HamlibStreamSession::recoveryFailure,
                this, [this, generation, session] (HamlibStreamSession::FailureKind kind,
                    QString operation, int result, quint64 stream_generation,
                    quint64 stream_lifetime, QString message) {
                  if (generation != rig_generation_ || session != hamlib_stream_session_.get ()) return;
                  handle_recovery_failure (kind, operation, result,
                    stream_generation, stream_lifetime, message);
                }, Qt::QueuedConnection);
            }
          Q_EMIT self_->hamlib_stream_session_changed (
            hamlib_stream_session_);
          cached_rig_state_ = Transceiver::TransceiverState {};
          cached_rig_state_.txvolume (txvolume);
          cached_rig_state_.period (period);
          cached_rig_state_.receive_policy (receive_policy);
          cached_rig_state_.receive_context (receive_context);
          // the control's value, which outside Settings is the accepted one: Test CAT opens the rig
          // before OK accepts it
          bool const radio_iq = (rig_data.poll_interval & iq__audio) == iq__audio;
          if (radio_iq)
            cached_rig_state_.iq_attenuation (ui_->hamlib_audio_rx_attenuation_spin_box->value ());
          // A radio IQ rig keys only once the application has judged its transmit antenna, and no
          // other rig waits for a judgement made about the one before it.
          tx_antenna_hold_ = radio_iq;

          // hook up Configuration transceiver control signals to Transceiver slots
          //
          // these connections cross the thread boundary
          rig_connections_ << connect (this, &Configuration::impl::set_transceiver,
                                       rig.get (), &Transceiver::set);
          rig_connections_ << connect (this, &Configuration::impl::enqueue_jtty_pcm,
                                       rig.get (), &Transceiver::enqueue_jtty_pcm);
          rig_connections_ << connect (this, &Configuration::impl::clear_jtty_pcm,
                                       rig.get (), &Transceiver::clear_jtty_pcm);
          rig_connections_ << connect (this, &Configuration::impl::receive_discontinuity,
                                       rig.get (), &Transceiver::receive_discontinuity);
          rig_connections_ << connect (this, &Configuration::impl::receive_stop_reason,
                                       rig.get (), &Transceiver::receive_stop_reason);
          rig_connections_ << connect (this, &Configuration::impl::receive_drain,
                                       rig.get (), &Transceiver::requestContinuousReceiveDrain);

          // hook up Transceiver signals to Configuration signals
          //
          // these connections cross the thread boundary
          rig_connections_ << connect (rig.get (), &Transceiver::resolution, this, [=] (int resolution) {
              if (generation != rig_generation_) return;
              rig_resolution_ = resolution;
              frequency_adapter_.resolution (FrequencyAdapter::resolution_hz (resolution));
            });
          rig_connections_ << connect (rig.get (), &Transceiver::tciframeswritten, this, &Configuration::impl::handle_transceiver_tciframeswritten);
          rig_connections_ << connect (rig.get (), &Transceiver::receiveAudio, self_, &Configuration::transceiverReceiveAudio);
          rig_connections_ << connect (rig.get (), &Transceiver::receiveStatus, this,
            [this, generation] (QString const& message) {
              if (generation == rig_generation_) handle_transceiver_receive_status (message);
            });
          rig_connections_ << connect (rig.get (), &Transceiver::keyDownRefused, this,
            [this, generation] {
              if (generation == rig_generation_) handle_transceiver_key_down_refused ();
            });
          rig_connections_ << connect (rig.get (), &Transceiver::tunerUnavailable, self_, &Configuration::transceiverTunerUnavailable);
          rig_connections_ << connect (rig.get (), &Transceiver::tunerRefused, self_, &Configuration::transceiverTunerRefused);
          rig_connections_ << connect (rig.get (), &Transceiver::antennasReported, self_, &Configuration::transceiverAntennas);
          qRegisterMetaType<IqSpectrumRow> ("IqSpectrumRow");
          rig_connections_ << connect (rig.get (), &Transceiver::iqSpectrum, self_, &Configuration::transceiverIqSpectrum);
          rig_connections_ << connect (rig.get (), &Transceiver::continuousAudioAvailable,
                                       self_, &Configuration::continuousAudioAvailable);
          rig_connections_ << connect (rig.get (), &Transceiver::continuousReceptionStopped,
                                       self_, &Configuration::continuousReceptionStopped);
          rig_connections_ << connect (rig.get (), &Transceiver::continuousReceiveDrained,
                                       self_, &Configuration::continuousReceiveDrained);
          rig_connections_ << connect (rig.get (), &Transceiver::tci_mod_active, this,
            [this, generation] (bool active) {
              if (generation == rig_generation_) Q_EMIT self_->transceiver_TCImodActive (active);
            });
          rig_connections_ << connect (rig.get (), &Transceiver::txSourceCommitted, self_, &Configuration::txSourceCommitted);
          rig_connections_ << connect (rig.get (), &Transceiver::rawTxPlayoutSnapshot, self_, &Configuration::rawTxPlayoutSnapshot);
          rig_connections_ << connect (rig.get (), &Transceiver::jtty_drained, self_, &Configuration::transceiver_jtty_drained);
          rig_connections_ << connect (rig.get (), &Transceiver::jtty_progress, self_, &Configuration::transceiver_jtty_progress);
          rig_connections_ << connect (rig.get (), &Transceiver::jtty_enqueue_accepted, self_, &Configuration::transceiver_jtty_enqueue_accepted);
          rig_connections_ << connect (rig.get (), &Transceiver::jtty_enqueue_failed, self_, &Configuration::transceiver_jtty_enqueue_failed);
          auto const frequency_generation = frequency_adapter_.generation ();
          rig_connections_ << connect (rig.get (), &Transceiver::mode_status, this,
            [this, frequency_generation, generation] (Transceiver::ModeStatus const& status, unsigned sequence) {
              if (generation == rig_generation_ && frequency_generation == frequency_adapter_.generation ()) handle_mode_status (status, sequence);
            });
          rig_connections_ << connect (rig.get (), &Transceiver::update, this,
            [this, frequency_generation, generation] (TransceiverState const& state, unsigned sequence) {
              if (generation == rig_generation_ && frequency_generation == frequency_adapter_.generation ()) handle_transceiver_update (state, sequence);
            });
          rig_connections_ << connect (rig.get (), &Transceiver::frequency_result, this,
            [this, frequency_generation, generation] (RigFrequency::Result const& result) {
              if (generation == rig_generation_ && frequency_generation == frequency_adapter_.generation ()) handle_frequency_result (result);
            });
          rig_connections_ << connect (rig.get (), &Transceiver::frequency_observation, this,
            [this, frequency_generation, generation] (RigFrequency::Evidence evidence) {
              if (generation != rig_generation_ || frequency_generation != frequency_adapter_.generation ()) return;
              if (!evidence.generation && !evidence.operation) evidence.generation = frequency_generation;
              handle_frequency_observation (evidence);
            });
          rig_connections_ << connect (rig.get (), &Transceiver::failure, this,
            [this, frequency_generation, generation] (QString const& reason) {
              if (generation == rig_generation_ && frequency_generation == frequency_adapter_.generation ()) handle_transceiver_failure (reason);
            });
          if (auto inhibit = qobject_cast<TxInhibitTransceiver *> (rig.get ()))
            {
              auto const generation = tx_inhibit_generation_;
              rig_connections_ << connect (self_, &Configuration::tx_inhibit_command,
                inhibit, &TxInhibitTransceiver::tx_inhibit_command, Qt::QueuedConnection);
              rig_connections_ << connect (self_, &Configuration::tx_inhibit_invalid,
                inhibit, &TxInhibitTransceiver::tx_inhibit_invalid, Qt::QueuedConnection);
              rig_connections_ << connect (
                inhibit, &TxInhibitTransceiver::statusChanged, this,
                [this, generation] (bool supported, bool inhibited,
                        QString const& holder,
                        quint32 hold_rx, quint32 release_rx,
                        quint32 expiries, quint32 invalid) {
                  if (generation != tx_inhibit_generation_) return;
                  tx_inhibit_active_ = inhibited;
                  if (inhibited && (test_ptt_state_ == TestPttState::Opening
                                    || test_ptt_state_ == TestPttState::Preparing))
                    set_test_ptt_state (TestPttState::Idle,
                      tr ("PTT test canceled because TX inhibit is active."));
                  if (inhibited)
                    {
                      ui_->test_PTT_push_button->setChecked (cached_rig_state_.ptt ());
                    }
                  tx_inhibit_status_forwarded_ = true;
                  Q_EMIT self_->tx_inhibit_status_changed (
                    supported, inhibited, holder,
                    hold_rx, release_rx, expiries, invalid);
                }, Qt::QueuedConnection);
            }

          // setup thread safe startup and close down semantics
          rig_connections_ << connect (this, &Configuration::impl::start_transceiver, rig.get (), &Transceiver::start);
          rig_connections_ << connect (this, &Configuration::impl::stop_transceiver, rig.get (), &Transceiver::stop);

          auto p = rig.release ();	// take ownership
          connect (p, &QObject::destroyed, this, [this, generation] {
              if (!rig_teardown_pending_ || teardown_generation_ != generation) return;
              rig_teardown_pending_ = false;
              recovery_teardown_complete ();
            }, Qt::QueuedConnection);

          // schedule destruction on thread quit
          connect (transceiver_thread_, &QThread::finished, p, &QObject::deleteLater);

          // schedule eventual destruction for non-closing situations
          //
          // must   be   queued    connection   to   avoid   premature
          // self-immolation  since finished  signal  is  going to  be
          // emitted from  the object that  will get destroyed  in its
          // own  stop  slot  i.e.  a   same  thread  signal  to  slot
          // connection which by  default will be reduced  to a method
          // function call.
          connect (p, &Transceiver::finished, p, &Transceiver::deleteLater, Qt::QueuedConnection);

          set_cat_test_state (Theme::State::Normal);
          opened_rig_params_ = rig_data;
          rig_active_ = true;
          update_recovery_timer ();
          LOG_TRACE ("emitting startup_transceiver");
          Q_EMIT start_transceiver (++transceiver_command_number_); // start rig on its thread
          result = true;
        }
      catch (std::exception const& e)
        {
          if (recovery_.active ()) recovery_terminal (e.what ());
          else handle_transceiver_failure (e.what ());
        }
    }
  else
    {
      result = true;
    }
  return result;
}

bool Configuration::impl::rig_params_match (
  TransceiverFactory::ParameterPack const& draft,
  TransceiverFactory::ParameterPack const& active) const
{
  return draft == active || (active == rig_params_ && draft == presented_rig_params_);
}

bool Configuration::impl::rig_restart_required (
  TransceiverFactory::ParameterPack const& rig_data, bool force) const
{
  return force || !rig_active_ || !rig_params_match (rig_data, opened_rig_params_);
}

bool Configuration::impl::tx_inhibit_blocks_rig_restart (
  TransceiverFactory::ParameterPack const& rig_data, bool force) const
{
  return tx_inhibit_active_ && rig_restart_required (rig_data, force);
}

void Configuration::impl::warn_tx_inhibit_restart_blocked ()
{
  MessageBox::warning_message (
    this, tr ("Cannot change radio settings while TX inhibit is active"),
    tr ("Wait for the current inhibit hold to clear before applying "
        "settings that require restarting the radio."));
}

auto Configuration::impl::configured_mode () const -> MODE
{
  switch (data_mode_)
    {
    case data_mode_USB: return Transceiver::USB;
    case data_mode_data: return Transceiver::DIG_U;
    default: return Transceiver::UNK;
    }
}

void Configuration::impl::notify_mode_control (RadioModePolicy::State previous)
{
  if (radio_mode_policy_.yielded () && previous != RadioModePolicy::State::Yielded)
    {
      auto const cancelled = frequency_adapter_.cancel_pending ();
      mode_awaits_frequency_ = false;
      mode_held_by_deferral_ = false;
      cached_rig_state_.frequency_request (RigFrequency::Path::Rx, {});
      cached_rig_state_.frequency_request (RigFrequency::Path::Tx, {});
      if (rig_rx_frequency_) cached_rig_state_.frequency (rig_rx_frequency_);
      if (test_ptt_state_ == TestPttState::Active) stop_test_ptt ();
      for (auto const& request : cancelled)
        Q_EMIT self_->frequency_result (
          {request, RigFrequency::Outcome::Deferred, RigFrequency::Basis::Retained, 0});
    }
  if (previous != radio_mode_policy_.state ())
    Q_EMIT self_->radio_mode_control_changed (
      radio_mode_policy_.yielded (), radio_mode_policy_.ready ());
}

void Configuration::impl::send_transceiver (MODE mode, MODE tx_mode,
                                            RigFrequency::Request const& rx_request,
                                            RigFrequency::Request const& tx_request)
{
  auto command = cached_rig_state_;
  command.mode (mode);
  command.tx_mode (tx_mode);
  command.rx_mode (effective_receive_mode ());
  command.rx_frequency_command (bool (rx_request));
  command.frequency_request (RigFrequency::Path::Rx, rx_request);
  if (rx_request)
    {
      command.frequency (rx_request.target);
    }
  command.tx_frequency_command (bool (tx_request));
  command.frequency_request (RigFrequency::Path::Tx, tx_request);
  if (tx_request)
    {
      command.tx_frequency (tx_request.target);
      command.split (tx_request.target != 0);
    }
  auto const sequence = ++transceiver_command_number_;
  bool const ptt_edge = command.ptt () && !ptt_command_sent_;
  bool const keying = ptt_edge && test_ptt_state_ == TestPttState::Idle;
  ptt_command_sent_ = command.ptt ();
  auto const radio_tx_showing = [&] () -> Radio::Frequency {
    if (operating_rig_params ().split_mode == TransceiverFactory::split_mode_emulate)
      return command.tx_frequency ();
    if (!command.tx_frequency ())
      return 0;
    if (observed_rig_split_ && !*observed_rig_split_)
      return 0;
    return observed_rig_tx_ ? *observed_rig_tx_ : command.tx_frequency ();
  };
  if (keying)
    {
      // The command that turns PTT on carries the Tx frequency of the latest
      // accepted Tx request. That can be newer than the request being
      // completed, which keeps its own bookkeeping and is not carried by this
      // command when the two differ. The Rx frequency is left to the normal
      // dispatch, which holds a queued nominal QSY while transmitting is
      // requested. The Test PTT button keys on what the radio shows. A Tx
      // request that has finished is used only while VFO A is where the
      // application put it: at its latest Rx request, or, with none, where it
      // was when the Tx request was accepted. An unfinished Rx request that
      // VFO A has not reached also counts as not there.
      auto const rx_plan = frequency_adapter_.snapshot (RigFrequency::Path::Rx);
      bool const rx_requested = rx_plan.queued || rx_plan.pending || rx_plan.established;
      // While an Rx request is unfinished, judge VFO A by the radio's last
      // report when available; fall back to an active dispatch target only when
      // the rig has not reported a dial frequency yet.
      bool const rx_unfinished = rx_plan.queued || rx_plan.pending;
      auto const vfo_a = rx_unfinished
        ? (rig_rx_frequency_ ? rig_rx_frequency_
                             : (dispatched_rx_ ? dispatched_rx_.target : command.frequency ()))
        : command.frequency ();
      bool const rx_follows_plan = rx_requested
        ? !frequency_adapter_.intent (RigFrequency::Path::Rx, vfo_a, true)
        : tx_plan_vfo_a_
          && RigFrequency::within_resolution (
               command.frequency (), tx_plan_vfo_a_,
               FrequencyAdapter::resolution_hz (rig_resolution_));
      auto const showing = radio_tx_showing ();
      // A pending split-off still needs to reach the radio when a deferred
      // split-on has enabled split without applying its frequency.
      auto tx = frequency_adapter_.latest_target (RigFrequency::Path::Tx, false);
      if (!tx && rx_follows_plan)
        {
          // Split can be on even when there is no frequency readback for VFO B.
          if (!showing && operating_rig_params ().split_mode == TransceiverFactory::split_mode_rig
              && observed_rig_split_.value_or (false))
            tx = frequency_adapter_.latest_target (RigFrequency::Path::Tx, true);
          else
            tx = frequency_adapter_.intent (RigFrequency::Path::Tx, showing, true);
        }
      if (tx)
        {
          // A request that carries another target would be rejected next to
          // this value, so the key-down and the commands after it drop it.
          command.frequency_request (RigFrequency::Path::Tx, {});
          command.tx_frequency (*tx);
          command.split (*tx != 0);
          command.tx_frequency_command (true);
          cached_rig_state_.tx_frequency (*tx);
          cached_rig_state_.split (*tx != 0);
          observed_rig_tx_.reset ();
          observed_rig_split_.reset ();
          dispatched_tx_ = {};
        }
      else
        {
          command.tx_frequency (showing);
          command.split (showing != 0);
          command.tx_frequency_command (showing != 0);
          command.restore_partial_split (!showing);
        }
    }
  else if (command.ptt () && !tx_request)
    {
      auto const showing = radio_tx_showing ();
      command.tx_frequency (showing);
      command.split (showing != 0);
      command.tx_frequency_command (false);
    }
  if (mode != Transceiver::UNK && !command.ptt ())
    {
      auto const previous = radio_mode_policy_.state ();
      radio_mode_policy_.configure (expected_rig_mode ());
      radio_mode_policy_.prepare (sequence);
      notify_mode_control (previous);
    }
  Q_EMIT set_transceiver (command, sequence);
}

bool Configuration::impl::prepare_radio_mode ()
{
  auto const previous = radio_mode_policy_.state ();
  auto const desired = configured_mode ();
  radio_mode_policy_.configure (expected_rig_mode ());
  notify_mode_control (previous);
  if (desired == Transceiver::UNK || operating_rig_is_dummy ()) return true;
  if (radio_mode_policy_.state () == RadioModePolicy::State::Preparing) return true;
  // The rig reports the Rx VFO's mode, which with an override is not desired.
  if (radio_mode_policy_.ready () && radio_mode_policy_.has_prepared ()
      && cached_rig_state_.mode () == expected_rig_mode ()) return true;
  if (!frequency_change_allowed (RigFrequencyChangePolicy::ChangeKind::NominalQsy)
      || !have_rig () || !cached_rig_state_.frequency ()) return false;
  cached_rig_state_.online (true);
  send_transceiver (desired);
  return true;
}

void Configuration::impl::handle_mode_status (Transceiver::ModeStatus const& status,
                                               unsigned sequence)
{
  auto const previous = radio_mode_policy_.state ();
  radio_mode_policy_.configure (expected_rig_mode ());
  radio_mode_policy_.observe (status, sequence);
  if (radio_mode_policy_.ready () && status.mode == expected_rig_mode ()
      && (status.kind == Transceiver::ModeStatusKind::Observed
          || status.kind == Transceiver::ModeStatusKind::Applied))
    cached_rig_state_.mode (status.mode);
  notify_mode_control (previous);
  finish_test_ptt_preparation ();
}

RigFrequencyChangePolicy::Activity Configuration::impl::frequency_change_activity () const
{
  if (frequency_activity_provider_) return frequency_activity_provider_ ();
  return {false, false, false, false, false, false, false,
          cached_rig_state_.ptt (), cached_rig_state_.tune ()};
}

bool Configuration::impl::frequency_change_allowed (RigFrequencyChangePolicy::ChangeKind kind) const
{
  return RigFrequencyChangePolicy::evaluate (
    kind, frequency_change_activity (), tx_frequency_corrections_allowed_).allowed;
}

bool Configuration::impl::transceiver_frequency (
  Frequency f, RigFrequencyChangePolicy::ChangeKind kind)
{
  return request_frequency ({frequency_adapter_.generation (), ++legacy_frequency_id_,
                             RigFrequency::Path::Rx, f}, kind);
}

bool Configuration::impl::transceiver_tx_frequency (
  Frequency f, RigFrequencyChangePolicy::ChangeKind kind)
{
  return request_frequency ({frequency_adapter_.generation (), ++legacy_frequency_id_,
                             RigFrequency::Path::Tx, f}, kind);
}

bool Configuration::impl::request_frequency (
  RigFrequency::Request const& request, RigFrequencyChangePolicy::ChangeKind kind)
{
  if (radio_mode_policy_.yielded () || !frequency_change_allowed (kind)
      || (request.path == RigFrequency::Path::Tx
          && !RigFrequencyChangePolicy::tx_path_frequency_supported (request.target != 0, split_mode ())))
    return false;
  FrequencyAdapter::Projection projection;
  projection.offset = request.target ? stations_.offset (request.target) : 0;
  projection.intercept = calibration_.intercept;
  projection.slope_ppm = calibration_.slope_ppm;
  projection.calibrated = !frequency_calibration_disabled_;
  if (!frequency_adapter_.submit (request, projection)) return false;
  if (request.path == RigFrequency::Path::Tx) tx_plan_vfo_a_ = cached_rig_state_.frequency ();
  frequency_kinds_[request.path == RigFrequency::Path::Rx ? 0 : 1] = kind;
  dispatch_frequencies ();
  return true;
}

void Configuration::impl::dispatch_frequencies ()
{
  for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx})
    {
      if (radio_mode_policy_.yielded ()
          || !frequency_change_allowed (frequency_kinds_[path == RigFrequency::Path::Rx ? 0 : 1])) continue;
      auto command = frequency_adapter_.take_dispatch (path);
      if (!command) continue;
      cached_rig_state_.online (true);
      if (path == RigFrequency::Path::Rx)
        {
          dispatched_rx_ = *command;
        }
      else
        {
          dispatched_tx_ = *command;
          observed_rig_tx_.reset ();
          observed_rig_split_.reset ();
        }
      // The transceiver holds the mode while the Rx request is deferred, so
      // the mode goes with every Rx request after a nominal QSY until one is
      // established, a replacement included, unless the radio already reports
      // the configured mode.
      auto const index = path == RigFrequency::Path::Rx ? 0 : 1;
      auto mode = Transceiver::UNK;
      if (frequency_kinds_[index] == RigFrequencyChangePolicy::ChangeKind::NominalQsy)
        {
          mode = configured_mode ();
          if (path == RigFrequency::Path::Rx) mode_awaits_frequency_ = true;
        }
      else if (path == RigFrequency::Path::Rx && mode_awaits_frequency_)
        {
          if (mode_policy_ready ()) mode_awaits_frequency_ = false;
          else mode = configured_mode ();
        }
      if (path == RigFrequency::Path::Rx && mode != Transceiver::UNK) mode_held_by_deferral_ = false;
      // A split-frequency correction may need to prepare VFO B after band recall.
      // Keep that mode separate from receive-mode preparation and its readiness gate.
      auto const& rig = operating_rig_params ();
      auto const prepare_tx = path == RigFrequency::Path::Tx && command->target
        && !cached_rig_state_.ptt () && rig.split_mode == TransceiverFactory::split_mode_rig
        && transceiver_factory_.supported_transceivers ()[rig.rig_name].can_set_split_mode_;
      send_transceiver (mode, prepare_tx ? configured_mode () : Transceiver::UNK,
                        path == RigFrequency::Path::Rx ? *command : RigFrequency::Request {},
                        path == RigFrequency::Path::Tx ? *command : RigFrequency::Request {});
    }
}

void Configuration::impl::handle_frequency_result (RigFrequency::Result const& result)
{
  auto translated = frequency_adapter_.complete (result);
  LOG_LOG_LOCATION (transceiver_factory_.logger (), trace,
    "frequency result generation=" << result.request.generation << " id=" << result.request.id
    << " path=" << (result.request.path == RigFrequency::Path::Rx ? "RX" : "TX")
    << " target=" << result.request.target << " applied=" << result.applied
    << " basis=" << frequency_basis_name (result.basis)
    << " start_serial=" << (result.start_serial ? std::to_string (*result.start_serial) : "unknown")
    << " backend=" << frequency_outcome_name (result.outcome)
    << " adapter=" << (translated ? frequency_outcome_name (translated->outcome) : "ignored"));
  if (result.request.path == RigFrequency::Path::Rx
      && result.request.generation == frequency_adapter_.generation ()
      && RigFrequency::same_operation (result.request, dispatched_rx_)
      && result.outcome != RigFrequency::Outcome::Pending)
    {
      // Mode yield can cancel adapter bookkeeping before the CAT thread
      // acknowledges a write. Only a confirmed application changes the cache.
      if (result.outcome == RigFrequency::Outcome::Established
          && (!translated || translated->outcome == RigFrequency::Outcome::Established)
          && result.basis != RigFrequency::Basis::Retained
          && RigFrequency::within_resolution (result.applied, dispatched_rx_.target,
                                               frequency_adapter_.resolution ()))
        {
          cached_rig_state_.frequency (result.applied ? result.applied : dispatched_rx_.target);
        }
      dispatched_rx_ = {};
    }
  if (result.request.path == RigFrequency::Path::Tx
      && result.request.generation == frequency_adapter_.generation ()
      && RigFrequency::same_operation (result.request, dispatched_tx_)
      && result.outcome != RigFrequency::Outcome::Pending)
    {
      // Mode yield can cancel adapter bookkeeping before the CAT thread
      // acknowledges a write. Only a confirmed application changes the cache.
      if (result.outcome == RigFrequency::Outcome::Established
          && (!translated || translated->outcome == RigFrequency::Outcome::Established)
          && result.basis != RigFrequency::Basis::Retained
          && RigFrequency::within_resolution (result.applied, dispatched_tx_.target,
                                               frequency_adapter_.resolution ()))
        {
          cached_rig_state_.tx_frequency (dispatched_tx_.target);
          cached_rig_state_.split (dispatched_tx_.target != 0);
        }
      dispatched_tx_ = {};
    }
  if (!translated) return;
  // The flag is cleared before the result is emitted: a QSY dispatched from the
  // signal sets it again. A mode the transceiver held while the Rx request
  // waited is applied by the retry; when the request is established some other
  // way (the radio caught up), the mode is sent on its own.
  auto send_held_mode = false;
  if (translated->request.path == RigFrequency::Path::Rx)
    {
      // A retry is pending for a moment, which does not end the refusal.
      if (translated->refused) refused_rx_frequency_ = result.request.target;
      else if (translated->outcome == RigFrequency::Outcome::Established)
        {
          refused_rx_frequency_ = 0;
          // A request from before the offset change does not end the hold. The Tx request need not
          // be confirmed: a key-down carries the latest one.
          if (!station_offset_outdated (frequency_adapter_.snapshot (RigFrequency::Path::Rx).established)
              && !station_offset_outdated (frequency_adapter_.latest (RigFrequency::Path::Tx)))
            station_offset_hold_ = false;
        }
      if (translated->outcome == RigFrequency::Outcome::Deferred)
        mode_held_by_deferral_ = !radio_mode_policy_.ready () && !radio_mode_policy_.yielded ();
      else if (translated->outcome == RigFrequency::Outcome::Established)
        {
          mode_awaits_frequency_ = false;
          send_held_mode = std::exchange (mode_held_by_deferral_, false);
        }
    }
  if (translated->outcome == RigFrequency::Outcome::Established
      && result.request.path == RigFrequency::Path::Rx
      && result.applied && result.start_serial && *result.start_serial >= rig_rx_frequency_serial_)
    {
      // A successful write supersedes readback from before its attempt.
      rig_rx_frequency_ = result.applied;
      rig_rx_frequency_serial_ = *result.start_serial;
    }
  if (result.outcome != RigFrequency::Outcome::Pending
      && RigFrequency::same_operation (cached_rig_state_.frequency_request (result.request.path), result.request))
    cached_rig_state_.frequency_request (result.request.path, {});
  Q_EMIT self_->frequency_result (*translated);
  if (send_held_mode && !mode_awaits_frequency_
      && !radio_mode_policy_.ready () && !radio_mode_policy_.yielded ())
    send_transceiver (configured_mode ());
  if (translated->outcome == RigFrequency::Outcome::Deferred && !deferred_frequency_retry_scheduled_)
    {
      deferred_frequency_retry_scheduled_ = true;
      auto const generation = frequency_adapter_.generation ();
      QTimer::singleShot (500, this, [this, generation] {
        if (generation != frequency_adapter_.generation ()) return;
        deferred_frequency_retry_scheduled_ = false;
        frequency_adapter_.resume_deferred ();
        dispatch_frequencies ();
      });
    }
  if (translated->outcome == RigFrequency::Outcome::Failed
      || translated->outcome == RigFrequency::Outcome::Rejected)
    {
      auto const is_tx = result.request.path == RigFrequency::Path::Tx;
      auto const resolution_hz = frequency_adapter_.resolution ();
      auto const& rig = operating_rig_params ();
      char const * observed_split_text = nullptr;
      if (rig.split_mode != TransceiverFactory::split_mode_emulate)
        {
          auto const& source_split = is_tx ? result.observed_split : observed_rig_split_;
          if (source_split) observed_split_text = *source_split ? "ON" : "OFF";
        }
      std::string observed_tx_field;
      if (!is_tx)
        observed_tx_field = " observed_tx=" + (observed_rig_tx_ ? std::to_string (*observed_rig_tx_) : std::string {"unknown"});
      auto const backend_error = summarize_transceiver_failure (result.failure_reason);
      auto const backend_error_field = backend_error.isEmpty () ? QString {}
        : QStringLiteral (" error=\"%1\"").arg (backend_error);
      LOG_LOG_LOCATION (transceiver_factory_.logger (), error,
        "frequency application failed rig=\"" << rig.rig_name
        << "\" split_mode=" << split_mode_name (rig.split_mode)
        << " generation=" << result.request.generation
        << " id=" << result.request.id
        << " path=" << (is_tx ? "TX" : "RX")
        << " nominal_target=" << translated->request.target
        << " rig_target=" << result.request.target
        << " applied=" << result.applied
        << " basis=" << frequency_basis_name (result.basis)
        << " observed_rx=" << rig_rx_frequency_
        << observed_tx_field
        << " observed_split=" << (observed_split_text ? observed_split_text : "unknown")
        << " resolution_hz=" << resolution_hz
        << " backend=" << frequency_outcome_name (result.outcome)
        << " adapter=" << frequency_outcome_name (translated->outcome)
        << backend_error_field.toStdString ());
      auto const format_mhz = [] (Radio::Frequency value) {
        return Radio::frequency_MHz_string (value, 6, QLocale::c ()) + QStringLiteral (" MHz");
      };
      QStringList details;
      details << QStringLiteral ("Path: %1").arg (is_tx ? QStringLiteral ("TX") : QStringLiteral ("RX"));
      auto target_detail = QStringLiteral ("Target: %1").arg (format_mhz (translated->request.target));
      if (result.request.target != translated->request.target)
        target_detail += QStringLiteral (" (rig: %1)").arg (format_mhz (result.request.target));
      details << target_detail;
      auto const basis_text = QString::fromLatin1 (frequency_basis_name (result.basis));
      if (result.basis == RigFrequency::Basis::Readback)
        details << QStringLiteral ("Last readback: %1").arg (format_mhz (result.applied));
      else if (result.basis == RigFrequency::Basis::Retained && result.applied)
        details << QStringLiteral ("Last readback: none (prior: %1, %2)").arg (format_mhz (result.applied), basis_text);
      else if (result.applied)
        details << QStringLiteral ("Last readback: none (reported: %1, %2)").arg (format_mhz (result.applied), basis_text);
      else
        details << QStringLiteral ("Last readback: none (%1)").arg (basis_text);
      if (is_tx && observed_split_text)
        details << QStringLiteral ("Split: %1").arg (QString::fromLatin1 (observed_split_text));
      details << QStringLiteral ("Resolution: %1 Hz").arg (resolution_hz);
      details << QStringLiteral ("Outcome: backend=%1, adapter=%2")
        .arg (QString::fromLatin1 (frequency_outcome_name (result.outcome)),
              QString::fromLatin1 (frequency_outcome_name (translated->outcome)));
      auto reason = tr ("Frequency application could not be established.")
        + '\n' + details.join (QStringLiteral (" | "));
      if (!result.failure_reason.isEmpty ()) reason += '\n' + result.failure_reason;
      close_rig (true);
      Q_EMIT self_->frequency_failure (reason);
      return;
    }
  dispatch_frequencies ();
}

void Configuration::impl::handle_frequency_observation (RigFrequency::Evidence const& evidence)
{
  if (evidence.generation == frequency_adapter_.generation ()
      && evidence.path == RigFrequency::Path::Rx
      && evidence.basis == RigFrequency::Basis::Readback && evidence.value
      && (!evidence.serial || evidence.serial > rig_rx_frequency_serial_))
    {
      // Mode yield needs dial readback even while a frequency request is pending.
      rig_rx_frequency_ = evidence.value;
      rig_rx_frequency_serial_ = std::max (rig_rx_frequency_serial_, evidence.serial);
    }
  auto translated = frequency_adapter_.observe (evidence);
  LOG_LOG_LOCATION (transceiver_factory_.logger (), trace,
    "frequency observation generation=" << evidence.generation << " id=" << evidence.operation.id
    << " path=" << (evidence.path == RigFrequency::Path::Rx ? "RX" : "TX")
    << " serial=" << evidence.serial << " value=" << evidence.value
    << " basis=" << frequency_basis_name (evidence.basis));
  if (!translated) return;
  if (!translated->operation)
    {
      if (evidence.path == RigFrequency::Path::Rx)
        {
          cached_rig_state_.frequency (evidence.value);
          cached_rig_state_.frequency_request (RigFrequency::Path::Rx, {});
        }
      else if (operating_rig_params ().split_mode == TransceiverFactory::split_mode_emulate)
        {
          if (cached_rig_state_.ptt () && cached_rig_state_.split ())
            cached_rig_state_.tx_frequency (evidence.value);
        }
      else if (evidence.generation == frequency_adapter_.generation ()
               && (!evidence.serial || evidence.serial >= observed_rig_tx_serial_))
        {
          observed_rig_tx_ = evidence.value;
          observed_rig_tx_serial_ = std::max (observed_rig_tx_serial_, evidence.serial);
        }
    }
  Q_EMIT self_->frequency_observation (*translated);
}

void Configuration::impl::reproject_frequencies ()
{
  frequency_adapter_.default_projection (
    {0, calibration_.intercept, calibration_.slope_ppm, !frequency_calibration_disabled_});
  if (!rig_active_) return;
  for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx}) resubmit_frequency (path, false);
  dispatch_frequencies ();
}

void Configuration::impl::resubmit_frequency (RigFrequency::Path path, bool present_offset)
{
  auto const mapping = frequency_adapter_.latest (path);
  if (!mapping) return;
  auto const target = mapping->request.target;
  FrequencyAdapter::Projection projection;
  projection.offset = !present_offset ? mapping->projection.offset : target ? stations_.offset (target) : 0;
  projection.intercept = calibration_.intercept;
  projection.slope_ppm = calibration_.slope_ppm;
  projection.calibrated = !frequency_calibration_disabled_;
  frequency_adapter_.submit (
    {frequency_adapter_.generation (), ++legacy_frequency_id_, path, target}, projection);
  frequency_kinds_[path == RigFrequency::Path::Rx ? 0 : 1] = RigFrequencyChangePolicy::ChangeKind::TxPathCorrection;
}

bool Configuration::impl::station_offset_outdated (std::optional<FrequencyAdapter::Mapping> const& mapping) const
{
  return mapping && mapping->request.target
    && mapping->projection.offset != stations_.offset (mapping->request.target);
}

void Configuration::impl::transceiver_mode (MODE m)
{
  cached_rig_state_.online (true); // we want the rig online
  send_transceiver (m);
}

void Configuration::impl::transceiver_ptt (bool on)
{
  if (on && !self_->radio_mode_ready ()) return;
  cached_rig_state_.online (true); // we want the rig online
  cached_rig_state_.ptt (on);
  // qDebug () << "Configuration::impl::transceiver_ptt: n:" << transceiver_command_number_ + 1 << "on:" << on;
  LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
  send_transceiver (on ? configured_mode () : Transceiver::UNK);
  if (!on)
    {
      frequency_adapter_.resume_deferred ();
      dispatch_frequencies ();
    }
}

void Configuration::impl::transceiver_audio (bool on)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.audio() != on)
  {
    cached_rig_state_.audio (on);
//    printf("%s(%0.1f) Configuration #:%d audio: %d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,on);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_tune (bool on)
{
  if (on && !self_->radio_mode_ready ()) return;
  cached_rig_state_.online (true); // we want the rig online
  //cached_rig_state_.ptt (on);
  cached_rig_state_.tune (on);
  // qDebug () << "Configuration::impl::transceiver_ptt: n:" << transceiver_command_number_ + 1 << "on:" << on;
  LOG_TRACE ("emitting set_transceiver: requested state:" << cached_rig_state_);
  send_transceiver ();
}


void Configuration::impl::transceiver_period (double period)
{
  cached_rig_state_.period (period);
  if (!rig_active_) return;
  cached_rig_state_.online (true);
  send_transceiver ();
}

void Configuration::impl::transceiver_blocksize (qint32 blocksize)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.blocksize() != blocksize)
  {
//    printf("%s(%0.1f) Configuration #:%d blocksize: %d cached:%d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,blocksize,cached_rig_state_.blocksize());
    cached_rig_state_.blocksize (blocksize);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_rx_antenna (int antenna)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.rx_antenna () != antenna)
    {
      cached_rig_state_.rx_antenna (antenna);
      send_transceiver ();
    }
}

void Configuration::impl::transceiver_iq_center (double hz)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.iq_center () != hz)
    {
      cached_rig_state_.iq_center (hz);
      send_transceiver ();
    }
}

void Configuration::impl::transceiver_iq_attenuation (int db)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.iq_attenuation () != db)
    {
      cached_rig_state_.iq_attenuation (db);
      send_transceiver ();
    }
}

void Configuration::impl::transceiver_tx_antenna (int antenna)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.tx_antenna () != antenna)
    {
      cached_rig_state_.tx_antenna (antenna);
      send_transceiver ();
    }
}

void Configuration::impl::transceiver_spread (double spread)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.spread() != spread)
  {
//    printf("%s(%0.1f) Configuration #:%d spread: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,spread,cached_rig_state_.spread());
    cached_rig_state_.spread (spread);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_nsym (int nsym)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.nsym() != nsym)
  {
//    printf("%s(%0.1f) Configuration #:%d nsym: %d cached:%d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,nsym,cached_rig_state_.nsym());
    cached_rig_state_.nsym (nsym);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_trfrequency (double trfrequency)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.trfrequency() != trfrequency)
  {
//    printf("%s(%0.1f) Configuration #:%d trfrequency: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,trfrequency,cached_rig_state_.trfrequency());
    cached_rig_state_.trfrequency (trfrequency);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_txvolume (double txvolume, bool force)
{
  cached_rig_state_.online (true); // we want the rig online
  if (force || cached_rig_state_.txvolume() != txvolume)
  {
//    printf("%s(%0.1f) Configuration #:%d txvolume: %0.1f cached: %0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,txvolume,cached_rig_state_.txvolume());
    cached_rig_state_.txvolume (txvolume);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_volume (double volume)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.volume() != volume)
  {
    //printf("In Configuration::transceiver_volume, volume: %f cached: %f\n",volume,cached_rig_state_.volume());
    cached_rig_state_.volume (volume);
    send_transceiver ();
  }
}

void Configuration::impl::transceiver_modulator_start (TxEvidence::TxRequest const& request)
{
  cached_rig_state_.online (true); // we want the rig online
  if (!cached_rig_state_.tx_audio())
  {
    cached_rig_state_.tx_audio (true);
    cached_rig_state_.tx_request (request);
    //    printf("%s(%0.1f) Configuration #:%d modulator_start: symbolslength=%d framespersymbol=%0.1f frequency=%0.1f tonespacing=%0.1f synchronize= %d dbsnr=%0.1f trperiod=%0.1f\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,symbolslength,framespersymbol,frequency,tonespacing,synchronize,dbsnr,trperiod);
    send_transceiver ();
  }
//  else printf("%s(%0.1f) Configuration modulator_start: WAS ALLREADY RUNNING\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
}

void Configuration::impl::transceiver_enqueue_jtty_pcm (QByteArray const& samples,
                                                         TxAudioQueueEpoch epoch,
                                                         qint64 enqueueId)
{
  if (!can_control_rig ("transceiver_enqueue_jtty_pcm"))
    {
      // Without an active transceiver nothing consumes the enqueue signal.
      // Report the failure so the submission is rejected instead of hanging.
      Q_EMIT self_->transceiver_jtty_enqueue_failed (
        epoch, enqueueId, TxAudioQueueEnqueueFailure::BackendUnavailable);
      return;
    }
  Q_EMIT enqueue_jtty_pcm (samples, epoch, enqueueId);
}

void Configuration::impl::transceiver_clear_jtty_pcm (TxAudioQueueEpoch epoch)
{
  Q_EMIT clear_jtty_pcm (epoch);
}

void Configuration::impl::transceiver_modulator_stop (bool on)
{
  cached_rig_state_.online (true); // we want the rig online
  if (cached_rig_state_.tx_audio())
  {
    cached_rig_state_.tx_audio (false);
    cached_rig_state_.quick (on);
//    printf("%s(%0.1f) Configuration #:%d modulator_stop: quick=%d\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str(),transceiver_command_number_+1,on);
    send_transceiver ();
  }
//  else printf("%s(%0.1f) Configuration modulator_stop: WAS NOT RUNNING\n",QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz").toStdString().c_str());
}

void Configuration::impl::sync_transceiver (bool /*force_signal*/)
{
  // pass this on as cache must be ignored
  // Q_EMIT sync (force_signal);
}

void Configuration::impl::handle_transceiver_tciframeswritten (qint64 count)
{
  Q_EMIT self_->transceiver_TCIframesWritten (count);
}

void Configuration::impl::handle_leavingSettings ()
{
  Q_EMIT self_->leavingSettings (true);
}

void Configuration::impl::handle_transceiver_update (TransceiverState const& state,
                                                     unsigned sequence_number)
{
  LOG_TRACE ("#: " << sequence_number << ' ' << state);
  if (test_ptt_cancel_sequence_ && sequence_number >= test_ptt_cancel_sequence_)
    test_ptt_cancel_sequence_ = 0;
  recovery_cat_online_ = state.online ();
  if (state.online ()) radio_iq_open_retries_ = 0;
  recovery_established_ = recovery_established_ || recovery_session_proven ();

  // only follow rig on some information, ignore other stuff
  cached_rig_state_.online (state.online ());
  if(!is_tci_) cached_rig_state_.mode (state.mode ());  //was not present in jtdx

  if (state.online ())
    {
      if (state.split_known ()) observed_rig_split_ = state.split ();
      if (!rig_ranges_fixed_) rig_tuning_ranges_ = state.tuning_ranges ();
      rig_ranges_known_ = true;
      ui_->test_PTT_push_button->setChecked (
        tx_inhibit_active_ ? cached_rig_state_.ptt () : state.ptt ());

      if (isVisible () && rig_params_match (current_rig_data (), opened_rig_params_))
        {
          set_cat_test_state (Theme::State::Active);

          auto const& rig = ui_->rig_combo_box->currentText ();
          auto ptt_method = static_cast<TransceiverFactory::PTTMethod> (ui_->PTT_method_button_group->checkedId ());
          auto CAT_PTT_enabled = transceiver_factory_.has_CAT_PTT (rig);
          ui_->test_PTT_push_button->setEnabled ((TransceiverFactory::PTT_method_CAT == ptt_method && CAT_PTT_enabled)
                                                 || TransceiverFactory::PTT_method_DTR == ptt_method
                                                 || TransceiverFactory::PTT_method_RTS == ptt_method);
        }
    }
  else
    {
      if (is_tci_) {
      	if (sequence_number == transceiver_command_number_)  close_rig (); 
      }
      else close_rig();
    }

  // pass on to clients if current command is processed
  if (sequence_number == transceiver_command_number_)
    {
      TransceiverState reported_state {state};
      // take off calibration & offset
      reported_state.frequency (frequency_adapter_.decode (RigFrequency::Path::Rx, reported_state.frequency ()));

      if (reported_state.tx_frequency ())
        {
          // take off calibration & offset
          reported_state.tx_frequency (frequency_adapter_.decode (RigFrequency::Path::Tx, reported_state.tx_frequency ()));
        }

      auto const generation = frequency_adapter_.generation ();
      auto const activity_before = frequency_change_activity ();
      Q_EMIT self_->transceiver_update (reported_state);
      if (generation == frequency_adapter_.generation ())
        {
          auto const activity_after = frequency_change_activity ();
          if (activity_before.rigPtt != activity_after.rigPtt || activity_before.rigTune != activity_after.rigTune)
            frequency_adapter_.resume_deferred ();
          dispatch_frequencies ();
        }
    }
  if (state.online () && test_ptt_state_ == TestPttState::Opening) prepare_test_ptt ();
}

void Configuration::impl::handle_transceiver_failure (QString const& reason)
{
  LOG_ERROR ("handle_transceiver_failure: " << summarize_transceiver_failure (reason));
  if (opened_rig_has_radio_iq () && reason.startsWith (Transceiver::connection_lost_prefix ()))
    {
      // A new connection to this radio gets a new slice at the radio's defaults: the rig is closed
      // and opened again after the pause, and the application restores what it had.
      close_rig (true);
      Q_EMIT self_->radio_connection_lost (reason);
      // A close or a newer open before the timer fires (the application closing, OK) replaces it.
      QTimer::singleShot (0, this, [this, generation = rig_generation_] {
          if (generation == rig_generation_ && !rig_active_ && !pending_rig_open_)
            open_rig (true, &opened_rig_params_);
        });
      return;
    }
  if (opened_rig_has_radio_iq () && rig_active_ && radio_iq_open_retries_ < radio_iq_open_retry_limit
      && (reason.contains (QLatin1String ("maximum number of connected clients"))
          || reason.contains (QLatin1String ("0xf3000001"))))
    {
      // The radio had not yet dropped the old client; open again shortly instead of asking the operator.
      ++radio_iq_open_retries_;
      LOG_WARN ("radio client limit reached while opening, retry " << radio_iq_open_retries_);
      close_rig (true);
      QTimer::singleShot (radio_iq_open_retry_ms, this, [this, generation = rig_generation_] {
          if (generation == rig_generation_ && !rig_active_ && !pending_rig_open_)
            open_rig (true, &opened_rig_params_);
        });
      return;
    }
  recovery_established_ = recovery_established_ || recovery_session_proven ();
  if (recovery_.active () || (hamlib_stream_session_ && recovery_established_
                            && !recovery_qualification_suspended_
                            && (opened_rig_parameters_.hamlib_audio_rx || opened_rig_parameters_.hamlib_audio_tx)))
    {
      recover (reason);
      return;
    }
  close_rig (true);
  ui_->test_PTT_push_button->setChecked (false);

  if (isVisible ())
    {
      MessageBox::critical_message (this, tr ("Rig failure"), reason);
    }
  else
    {
      // pass on if our dialog isn't active
      Q_EMIT self_->transceiver_failure (reason);
    }
}

void Configuration::impl::close_rig (bool failed)
{
  test_ptt_cancel_sequence_ = 0;
  set_test_ptt_state (TestPttState::Idle);
  frequency_adapter_.new_connection ();
  deferred_frequency_retry_scheduled_ = false;
  if (!rig_ranges_fixed_) rig_tuning_ranges_.clear ();
  rig_ranges_known_ = false;

  ++rig_generation_;
  recovery_cat_online_ = false;
  recovery_ready_ = false;
  if (hamlib_stream_session_) hamlib_stream_session_->invalidate ();
  ui_->test_PTT_push_button->setEnabled (false);

  // revert to no rig configured
  if (rig_active_)
    {
      rig_active_ = false;
      if (opened_rig_has_radio_iq ())
        radio_iq_closed_at_.start ();
      if (transceiver_factory_.CAT_port_type (opened_rig_params_.rig_name) == TransceiverFactory::Capabilities::tci)
        Q_EMIT self_->transceiver_TCImodActive (false);
      Q_EMIT self_->transceiver_closing (failed);
      set_cat_test_state (Theme::State::Error);
      LOG_TRACE ("emitting stop_transceiver");
      rig_teardown_pending_ = !rig_instance_.isNull ();
      teardown_generation_ = rig_instance_generation_;
      teardown_started_ = recovery_now ();
      teardown_reported_ = false;
      rig_instance_.clear ();
      Q_EMIT stop_transceiver ();
      if (is_tci_) QThread::msleep (100);
      for (auto const& connection: rig_connections_)
        {
          disconnect (connection);
        }
      rig_connections_.clear ();
    }
  if (hamlib_stream_session_)
    {
      hamlib_stream_session_.reset ();
      Q_EMIT self_->hamlib_stream_session_changed ({});
    }
  mark_rig_offline ();
  // Frequency owners must record an interrupted request before mode yield cancels it.
  if (radio_mode_policy_.state () == RadioModePolicy::State::Preparing)
    handle_mode_status ({Transceiver::UNK, Transceiver::ModeStatusKind::Unavailable}, transceiver_command_number_);
  rig_rx_frequency_ = 0;
  rig_rx_frequency_serial_ = 0;
  observed_rig_tx_.reset ();
  observed_rig_tx_serial_ = 0;
  observed_rig_split_.reset ();
  dispatched_rx_ = {};
  dispatched_tx_ = {};
  update_recovery_timer ();
  ++tx_inhibit_generation_;
  tx_inhibit_active_ = false;
  if (tx_inhibit_status_forwarded_)
    {
      Q_EMIT self_->tx_inhibit_status_changed (false, false, {}, 0, 0, 0, 0);
      tx_inhibit_status_forwarded_ = false;
    }
}

// find the audio device that matches the specified name, also
// populate into the selection combo box with any devices we find in
// the search
AudioDeviceInfo Configuration::impl::find_audio_device (AudioDirection mode, QComboBox * combo_box
                                                         , QString const& device_name)
{
  using std::copy;
  using std::back_inserter;

  if (device_name.size ())
    {
      Q_EMIT self_->enumerating_audio_devices ();
      auto const& devices = available_audio_devices (mode);
      auto selected = std::find_if (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& device) {
        return audio_device_settings_name (device) == device_name;
      });
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_LINUX)
      if (selected == devices.cend () && unique_audio_description (device_name, devices))
        selected = std::find_if (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& device) {
          return device.description () == device_name;
        });
#endif
      if (selected != devices.cend ())
        {
          QList<QVariant> channel_counts;
          auto const scc = mode == AudioDirection::Output
            ? AudioOutputFormat::supportedChannelCounts (*selected, AudioOutputFormat::default_sample_rate_hz)
            : audio_channel_counts (*selected, input_sample_rate_);
          copy (scc.cbegin (), scc.cend (), back_inserter (channel_counts));
          combo_box->insertItem (0, audio_device_display_name (*selected, devices),
                                 QVariant::fromValue (audio_info_type {*selected, channel_counts}));
          combo_box->setCurrentIndex (0);
          return *selected;
        }
      // insert a place holder for the not found device
      if (!tci_audio_)
        {
          combo_box->insertItem (0, device_name + " (" + tr ("Not found", "audio device missing") + ")", QVariant::fromValue (audio_info_type {}));
          combo_box->setItemData (0, device_name, missing_audio_name_role);
        }
      else {
          combo_box->insertItem (0, "TCI audio", QVariant::fromValue (audio_info_type {}));
      }
      combo_box->setCurrentIndex (0);
    }
  return {};
}

// load the available audio devices into the selection combo box
void Configuration::impl::load_audio_devices(AudioDirection mode, QComboBox * combo_box, AudioDeviceInfo * device)
{
  Q_EMIT self_->enumerating_audio_devices ();
  if (sortAlphabetically_ && is_tci_ && tci_audio_)
    {
      combo_box->clear ();
      QList<QVariant> channel_counts;
      channel_counts.append (1);
      combo_box->addItem ("TCI audio", channel_counts);
      return;
    }
  auto const devices = available_audio_devices (mode);
  populate_audio_devices (mode, combo_box, device, devices);
}

void Configuration::impl::populate_audio_devices (AudioDirection mode, QComboBox * combo_box,
                                                  AudioDeviceInfo * device,
                                                  QList<AudioDeviceInfo> const& devices)
{
  using std::copy;
  using std::back_inserter;

  auto const sample_rate = mode == AudioDirection::Input ? input_sample_rate_ : 48000;
  QString const selected_device_name = combo_box->currentText();
  auto const missing_name = combo_box->currentData (missing_audio_name_role).toString ();
  auto const selected_data = combo_box->currentData ();
  auto const selected_device = selected_data.canConvert<audio_info_type> ()
    ? selected_data.value<audio_info_type> ().first : *device;
  combo_box->clear();

  auto select_current_device = [&] (int index) {
    if (index < 0 && !selected_device_name.isEmpty ())
      {
        auto label = selected_device_name;
        if (!selected_device.isNull ())
          label = selected_device_name + " (" + tr ("Not found", "audio device missing") + ')';
        combo_box->insertItem (0, label, QVariant::fromValue (audio_info_type {}));
        combo_box->setItemData (0, selected_device.isNull () ? missing_name : audio_device_settings_name (selected_device),
                                missing_audio_name_role);
        index = 0;
      }
    combo_box->setCurrentIndex (index);
  };

  if (sortAlphabetically_) {
    printf ("rig_active_ is: %d and tci_audio_ is %d\n", rig_active_, tci_audio_);
    qDebug () << "qDebug says rig_active_ is: " << rig_active_ << '\n';
    qDebug () << "qDebug says tci_audio_ is: " << tci_audio_ << '\n';
    int current_index = -1;
    // Use a vector to store device names and associated audio_info_type
    std::vector<std::pair<QString, audio_info_type>> device_items;

    Q_FOREACH(auto const& p, devices) {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
      if (!p.supportedCodecs ().contains ("audio/pcm")) continue;
#endif
#ifndef WIN32
      if (hideCARD_ && audio_device_settings_name (p).contains("CARD=")) {
          continue; // skip ALSA devices on Linux -- we never use them
      }
#endif
      // Convert supported channel counts into something we can store in the item model
      QList<QVariant> channel_counts;
      auto const scc = mode == AudioDirection::Output
        ? AudioOutputFormat::supportedChannelCounts (p, sample_rate)
        : audio_channel_counts (p, sample_rate);
      // Keep the currently selected output device even when capabilities are empty/unknown.
      if (scc.isEmpty () && !(mode == AudioDirection::Output && p == selected_device)) continue;
      copy(scc.cbegin(), scc.cend(), back_inserter(channel_counts));

      audio_info_type info = qMakePair(p, channel_counts);
      device_items.emplace_back(audio_device_display_name (p, devices), info);
    }
    // Sort the device items by device name
      std::sort(device_items.begin(), device_items.end(), [](const std::pair<QString, audio_info_type>& a, const std::pair<QString, audio_info_type>& b) {
          return a.first.toLower() < b.first.toLower();
      });
    // Add the sorted items back to the combo box
    for (int i = 0; i < static_cast<int>(device_items.size()); ++i)
    {
      const auto& item = device_items[i];
      combo_box->addItem(item.first, QVariant::fromValue(item.second));
      if (item.second.first == selected_device) {
        current_index = i;
      }
    }
    select_current_device (current_index);
  } else {
    int current_index = -1;
    Q_FOREACH (auto const& p, devices) {

      // convert supported channel counts into something we can store in the item model
      QList<QVariant> channel_counts;
      auto const scc = mode == AudioDirection::Output
        ? AudioOutputFormat::supportedChannelCounts (p, sample_rate)
        : audio_channel_counts (p, sample_rate);
      copy (scc.cbegin (), scc.cend (), back_inserter (channel_counts));

      combo_box->addItem (audio_device_display_name (p, devices), QVariant::fromValue (audio_info_type {p, channel_counts}));
      if (p == selected_device) {
          current_index = combo_box->count () - 1;
      }
    }
    select_current_device (current_index);
  }
}


// load the available network interfaces into the selection combo box
void Configuration::impl::load_network_interfaces (CheckableItemComboBox * combo_box, QStringList current)
{
  combo_box->clear ();
  for (auto const& net_if : QNetworkInterface::allInterfaces ())
    {
      auto flags = QNetworkInterface::IsUp | QNetworkInterface::CanMulticast;
      if ((net_if.flags () & flags) == flags)
        {
          bool check_it = current.contains (net_if.name ());
          if (net_if.flags () & QNetworkInterface::IsLoopBack)
            {
              loopback_interface_name_ = net_if.name ();
              if (!current.size ())
                {
                  check_it = true;
                }
            }
          auto item = combo_box->addCheckItem (net_if.humanReadableName ()
                                               , net_if.name ()
                                               , check_it ? Qt::Checked : Qt::Unchecked);
          auto tip = QString {"name(index): %1(%2) - %3"}.arg (net_if.name ()).arg (net_if.index ())
                       .arg (net_if.flags () & QNetworkInterface::IsUp ? "Up" : "Down");
          auto hw_addr = net_if.hardwareAddress ();
          if (hw_addr.size ())
            {
              tip += QString {"\nhw: %1"}.arg (net_if.hardwareAddress ());
            }
          auto aes = net_if.addressEntries ();
          if (aes.size ())
            {
              tip += "\naddresses:";
              for (auto const& ae : aes)
                {
                  tip += QString {"\n  ip: %1/%2"}.arg (ae.ip ().toString ()).arg (ae.prefixLength ());
                }
            }
          item->setToolTip (tip);
        }
    }
}

// get the select network interfaces from the selection combo box
void Configuration::impl::validate_network_interfaces (QString const& /*text*/)
{
  auto model = static_cast<QStandardItemModel *> (ui_->udp_interfaces_combo_box->model ());
  bool has_checked {false};
  int loopback_row {-1};
  for (int row = 0; row < model->rowCount (); ++row)
    {
      if (model->item (row)->data ().toString () == loopback_interface_name_)
        {
          loopback_row = row;
        }
      else if (Qt::Checked == model->item (row)->checkState ())
        {
          has_checked = true;
        }
    }
  if (loopback_row >= 0)
    {
      if (!has_checked)
        {
          model->item (loopback_row)->setCheckState (Qt::Checked);
        }
      model->item (loopback_row)->setEnabled (has_checked);
    }
}

// get the select network interfaces from the selection combo box
QStringList Configuration::impl::get_selected_network_interfaces (CheckableItemComboBox * combo_box)
{
  QStringList interfaces;
  auto model = static_cast<QStandardItemModel *> (combo_box->model ());
  for (int row = 0; row < model->rowCount (); ++row)
    {
      if (Qt::Checked == model->item (row)->checkState ())
        {
          interfaces << model->item (row)->data ().toString ();
        }
    }
  return interfaces;
}

// enable only the channels that are supported by the selected audio device
void Configuration::impl::update_audio_channels (QComboBox const * source_combo_box, int index, QComboBox * combo_box, bool allow_both)
{
  auto const data = source_combo_box->itemData (index);
  auto const supported = data.canConvert<audio_info_type> ()
    ? data.value<audio_info_type> ().second : QList<QVariant> {};
  bool const output_channel = combo_box == ui_->sound_output_channel_combo_box;

  // disable all items
  for (int i (0); i < combo_box->count (); ++i)
    {
      combo_box->setItemData (i, combo_box_item_disabled, Qt::UserRole - 1);
      if (output_channel)
        {
          combo_box->setItemData (i, supported.isEmpty ()
                                    ? QString {}
                                    : tr ("Not supported by the selected output device at 48 kHz, 16-bit PCM."),
                                  Qt::ToolTipRole);
        }
    }

  Q_FOREACH (QVariant const& v, supported)
    {
      // enable valid options
      int n {v.toInt ()};
      if (2 == n)
        {
          combo_box->setItemData (AudioDevice::Left, combo_box_item_enabled, Qt::UserRole - 1);
          combo_box->setItemData (AudioDevice::Right, combo_box_item_enabled, Qt::UserRole - 1);
          if (output_channel)
            {
              combo_box->setItemData (AudioDevice::Left, QString {}, Qt::ToolTipRole);
              combo_box->setItemData (AudioDevice::Right, QString {}, Qt::ToolTipRole);
            }
          if (allow_both)
            {
              combo_box->setItemData (AudioDevice::Both, combo_box_item_enabled, Qt::UserRole - 1);
              if (output_channel)
                {
                  combo_box->setItemData (AudioDevice::Both, QString {}, Qt::ToolTipRole);
                }
            }
        }
      else if (1 == n)
        {
          combo_box->setItemData (AudioDevice::Mono, combo_box_item_enabled, Qt::UserRole - 1);
          if (output_channel)
            {
              combo_box->setItemData (AudioDevice::Mono, QString {}, Qt::ToolTipRole);
            }
        }
    }
  if (output_channel)
    {
      update_output_channel_status ();
    }
}

bool Configuration::impl::is_local_audio_output_active () const
{
  return !ui_->hamlib_audio_tx_check_box->isChecked ()
    && !(is_tci_ && ui_->tci_audio_check_box->isChecked ());
}

QString Configuration::impl::output_channel_issue (int device_index, AudioDevice::Channel channel) const
{
  if (!is_local_audio_output_active ()) return {};
  if (device_index < 0 || device_index >= ui_->sound_output_combo_box->count ()) return {};
  if (channel < AudioDevice::Mono || channel > AudioDevice::Both) return {};
  auto const data = ui_->sound_output_combo_box->itemData (device_index);
  if (!data.canConvert<audio_info_type> ()) return {};
  auto const info = data.value<audio_info_type> ();
  // Missing devices and empty capability lists provide no definitive channel mismatch.
  if (info.first.isNull () || info.second.isEmpty ()) return {};

  int const required = AudioDevice::Mono == channel ? 1 : 2;
  bool has_mono {false};
  bool has_stereo {false};
  for (QVariant const& v : info.second)
    {
      int const count = v.toInt ();
      if (count == required) return {};
      if (count == 1) has_mono = true;
      else if (count == 2) has_stereo = true;
    }

  auto const channel_name = QString::fromLatin1 (AudioDevice::toString (channel));
  auto const device_name = ui_->sound_output_combo_box->itemText (device_index);
  if (required == 2 && has_mono)
    {
      return tr ("Output channel \"%1\" is not supported by %2 at 48 kHz, 16-bit PCM (only mono is reported). Select Mono to transmit, or choose a stereo-capable device.")
        .arg (channel_name, device_name);
    }
  if (required == 1 && has_stereo)
    {
      return tr ("Output channel \"Mono\" is not supported by %1 at 48 kHz, 16-bit PCM (only stereo is reported). Select Left, Right, or Both to transmit, or choose a mono-capable device.")
        .arg (device_name);
    }
  return tr ("Output channel \"%1\" is not supported by %2 at 48 kHz, 16-bit PCM. Select a supported channel or choose another output device.")
    .arg (channel_name, device_name);
}

void Configuration::impl::update_output_channel_status ()
{
  auto const channel_index = ui_->sound_output_channel_combo_box->currentIndex ();
  auto const issue = output_channel_issue (ui_->sound_output_combo_box->currentIndex (),
                                           static_cast<AudioDevice::Channel> (channel_index));
  auto * label = ui_->sound_output_channel_warning_label;
  auto * combo = ui_->sound_output_channel_combo_box;
  label->setVisible (!issue.isEmpty ());
  if (!issue.isEmpty ())
    {
      label->setTextFormat (Qt::PlainText);
      label->setText (issue);
      label->setToolTip (issue);
      label->setAccessibleDescription (issue);
      label->setMargin (4);
      Theme::setState (label, Theme::State::Warning);
      combo->setToolTip (issue);
      combo->setAccessibleDescription (issue);
      Theme::setState (combo, Theme::State::Warning);
    }
  else
    {
      label->clear ();
      label->setToolTip ({});
      label->setAccessibleDescription ({});
      combo->setToolTip (default_output_channel_tooltip_);
      combo->setAccessibleDescription ({});
      Theme::setState (combo, Theme::State::Normal);
    }
}

void Configuration::impl::restore_output_audio_channel (AudioDevice::Channel channel)
{
  update_audio_channels (ui_->sound_output_combo_box, ui_->sound_output_combo_box->currentIndex (),
                         ui_->sound_output_channel_combo_box, true);
  if (ui_->sound_output_channel_combo_box->currentIndex () != int (channel))
    {
      ui_->sound_output_channel_combo_box->setCurrentIndex (int (channel));
    }
  update_output_channel_status ();
}

void Configuration::impl::find_tab (QWidget * target)
{
  for (auto * parent = target->parentWidget (); parent; parent = parent->parentWidget ())
    {
      auto index = ui_->configuration_tabs->indexOf (parent);
      if (index != -1)
        {
          ui_->configuration_tabs->setCurrentIndex (index);
          break;
        }
    }
  target->setFocus ();
}

void Configuration::impl::populate_rig_selector (QComboBox& combo, TransceiverFactory::Transceivers const& rigs,
                                                 QString const& saved_rig)
{
  QSignalBlocker blocker {&combo};
  combo.clear ();
  combo.setToolTip ({});
  combo.setAccessibleDescription ({});

  struct RigItem
  {
    QString name;
    QString sort_key;
    unsigned model;
  };
  std::vector<RigItem> items;
  items.reserve (rigs.size ());
  auto const none = rigs.constFind (TransceiverFactory::basic_transceiver_name_);
  for (auto rig = rigs.cbegin (); rig != rigs.cend (); ++rig)
    {
      if (rig != none)
        items.push_back ({rig.key (), rig.key ().toLower (), rig.value ().model_number_});
    }

  std::sort (items.begin (), items.end (), [] (RigItem const& a, RigItem const& b) {
      return a.sort_key == b.sort_key ? a.name > b.name : a.sort_key < b.sort_key;
    });
  if (none != rigs.cend ())
    combo.addItem (none.key (), none.value ().model_number_);
  for (auto const& item : items)
    combo.addItem (item.name, item.model);

  if (rigs.contains (saved_rig))
    {
      combo.setCurrentText (saved_rig);
    }
  else if (!saved_rig.isEmpty ())
    {
      auto const unavailable = tr ("This saved rig is not available in this version. Select a supported rig to enable radio control.");
      auto const index = none != rigs.cend () ? 1 : 0;
      combo.insertItem (index, saved_rig);
      combo.setItemData (index, combo_box_item_disabled, Qt::UserRole - 1);
      combo.setItemData (index, unavailable, Qt::ToolTipRole);
      combo.setCurrentIndex (index);
      combo.setToolTip (unavailable);
      combo.setAccessibleDescription (unavailable);
    }
  else if (none != rigs.cend ())
    {
      combo.setCurrentText (none.key ());
    }
  else
    {
      combo.setCurrentIndex (-1);
    }
}

bool Configuration::impl::rig_available (QString const& rig) const
{
  return transceiver_factory_.supported_transceivers ().contains (rig);
}

QList<QSerialPortInfo> Configuration::impl::available_serial_ports () const
{
    // Retrieve available ports and filter out ones with "NULL"
    QList<QSerialPortInfo> ports;
    foreach (const QSerialPortInfo &p, enumerate_ports_ ())
    {
        if (!p.portName().contains("NULL")) // virtual serial port pairs
        {
            ports.append(p);
        }
    }

    std::sort(ports.begin(), ports.end(), [](const QSerialPortInfo& a, const QSerialPortInfo& b) {
        return serial_port_name_less(a.portName(), b.portName());
    });

    return ports;
}

void Configuration::impl::fill_port_combo_box (QComboBox * cb, QList<QSerialPortInfo> const& ports)
{
    auto current_text = cb->currentText();
    cb->clear();
    for (const auto& p : ports)
    {
        // Remove possibly confusing Windows device path (OK because it gets added back by Hamlib)
        cb->addItem(p.systemLocation().remove(QRegularExpression{R"(^\\\\\.\\)"}));

        auto tip = QString{"%1 %2 %3"}.arg(p.manufacturer()).arg(p.serialNumber()).arg(p.description()).trimmed();
        if (tip.size())
        {
            cb->setItemData(cb->count() - 1, tip, Qt::ToolTipRole);
        }
    }

    cb->setEditText(current_text);
}

ENUM_QDATASTREAM_OPS_IMPL (Configuration, DataMode);
ENUM_QDATASTREAM_OPS_IMPL (Configuration, Type2MsgGen);

ENUM_CONVERSION_OPS_IMPL (Configuration, DataMode);
ENUM_CONVERSION_OPS_IMPL (Configuration, Type2MsgGen);
