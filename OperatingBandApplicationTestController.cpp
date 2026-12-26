// SPDX-License-Identifier: GPL-3.0-or-later
#include "OperatingBandApplicationTestController.hpp"
#include "GuiTestTrace.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <memory>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QProcessEnvironment>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QSpinBox>
#include <QStatusBar>
#include <QThread>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QToolButton>
#include <QVector>
#include <QWheelEvent>

#include "Audio/AudioInputSource.hpp"
#include "Audio/AudioOutputSink.hpp"
#include "Audio/WavFile.hpp"
#include "BestSPApplicationTestController.hpp"
#include "DecodeRuleSettings.hpp"
#include "DecoderBackend.hpp"
#include "DecodedMessageReaction.hpp"
#include "DockWidget.h"
#include "Modulator/Modulator.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "commons.h"
#include "models/Bands.hpp"
#include "models/FrequencyList.hpp"
#include "models/StationList.hpp"
#include "ui_mainwindow.h"
#include "widgets/CallRosterWidget.hpp"
#include "widgets/Theme.hpp"
#include "DockManager.h"
#include "DockWidget.h"
#include "DockAreaWidget.h"
#include "widgets/DockWorkspace.hpp"
#include "widgets/activeStations.h"
#include "widgets/astro.h"
#include "widgets/echograph.h"
#include "widgets/fastgraph.h"
#include "widgets/mainwindow.h"
#include "widgets/plotter.h"
#include "widgets/widegraph.h"

extern "C" void wspr_downsample_silence_ (int *);
extern bool m_displayBand;
extern bool no_decodes_to_UDP;
extern bool m_band_changed;
extern bool programStart;
extern int m_msk144_tr2;
extern int m_msk144_tr6;
extern dec_data_t& dec_data;
extern QSet<QString> earlyDecodeKeys;

namespace
{
  using Frequency = Radio::Frequency;
  using Frequencies = FrequencyList_v2_101;

  // Split = Rig needs rigctld to tell the VFOs apart: without --vfo it answers for VFO A when asked
  // about VFO B. Its commands then name the VFO.
  bool offsetSplitRig ()
  {
    return qEnvironmentVariableIntValue ("WSJT_OPERATING_BAND_OFFSET_SPLIT") == TransceiverFactory::split_mode_rig;
  }

  // A real Hamlib rigctld serving its dummy radio over the network, so the
  // application sees a non-dummy backend: "Monitor returns to last used
  // frequency" is then the user's choice instead of forced on. The executable
  // comes from WSJT_RIGCTLD_EXECUTABLE (CMake sets it when it finds one).
  struct RigctldFixture
  {
    QProcess process;
    ~RigctldFixture () {stop ();}
    void stop ()
    {
      if (process.state () != QProcess::NotRunning)
        {
          process.kill ();
          process.waitForFinished (2000);
        }
    }
    // Returns host:port, or an empty string if rigctld could not be started.
    QString start (QString const& executable)
    {
      quint16 port {0};
      {
        QTcpServer probe;
        if (!probe.listen (QHostAddress::LocalHost, 0)) return {};
        port = probe.serverPort ();
      }
      QStringList arguments {"-m", "1", "-T", "127.0.0.1", "-t", QString::number (port)};
      if (offsetSplitRig ()) arguments << "--vfo";
      process.start (executable, arguments);
      if (!process.waitForStarted (5000)) return {};
      for (int i = 0; i < 50; ++i)
        {
          QTcpSocket socket;
          socket.connectToHost (QHostAddress::LocalHost, port);
          if (socket.waitForConnected (100)) return QString {"127.0.0.1:%1"}.arg (port);
          QThread::msleep (100);
        }
      return {};
    }
  };
  RigctldFixture& rigctld ()
  {
    static RigctldFixture fixture;
    return fixture;
  }

  // Stands between the application and rigctld like a radio whose range is
  // limited: a set-frequency request above the limit is answered "RPRT -1"
  // (error) and never reaches the radio; everything else is passed through.
  struct RefusingProxy
  {
    QTcpServer server;
    quint16 upstream {0};
    double limit_hz {200e6};
    int refused {0};

    bool refuses (QByteArray const& line) const
    {
      auto words = QString::fromLatin1 (line).trimmed ().split (' ', Qt::SkipEmptyParts);
      if (words.isEmpty ()) return false;
      auto command = words.takeFirst ();
      while (command.startsWith ('+') || command.startsWith (';') || command.startsWith ('|'))
        command.remove (0, 1);
      if (command != "F" && command != "\\set_freq" && command != "I" && command != "\\set_split_freq")
        return false;
      return !words.isEmpty () && words.last ().toDouble () > limit_hz;
    }

    // Returns host:port to give the application.
    QString start (quint16 radio_port)
    {
      upstream = radio_port;
      if (!server.listen (QHostAddress::LocalHost, 0)) return {};
      QObject::connect (&server, &QTcpServer::newConnection, &server, [this] {
        while (auto * client = server.nextPendingConnection ())
          {
            auto * radio = new QTcpSocket {client};
            radio->connectToHost (QHostAddress::LocalHost, upstream);
            radio->waitForConnected (2000);
            QObject::connect (radio, &QTcpSocket::readyRead, client, [client, radio] {
              client->write (radio->readAll ());
            });
            // The radio went away: so does the connection the application holds.
            QObject::connect (radio, &QTcpSocket::disconnected, client, [client] {
              client->disconnectFromHost ();
            });
            auto buffer = std::make_shared<QByteArray> ();
            QObject::connect (client, &QTcpSocket::readyRead, client, [this, client, radio, buffer] {
              buffer->append (client->readAll ());
              int end;
              while ((end = buffer->indexOf ('\n')) >= 0)
                {
                  auto const line = buffer->left (end + 1);
                  buffer->remove (0, end + 1);
                  if (refuses (line))
                    {
                      ++refused;
                      client->write ("RPRT -1\n");
                    }
                  else radio->write (line);
                }
            });
          }
      });
      return QString {"127.0.0.1:%1"}.arg (server.serverPort ());
    }
  };
  RefusingProxy& refusingProxy ()
  {
    static RefusingProxy proxy;
    return proxy;
  }
  // Probe (not a CTest): a saved dial the radio refuses, as with a transverter
  // offset that puts the IF out of the radio's range.
  constexpr Radio::Frequency unreachable_dial {10489540000ull};

  constexpr int qso_offset {1200};
  // A 10 GHz transverter: a 145.54 MHz IF radio below a 10 489.54 MHz dial.
  constexpr Radio::Frequency transverter_dial {10489540000ull};
  // Away from the 3cm table entry, as when the operator moved the dial
  // before closing.
  constexpr Radio::Frequency transverter_off_table_dial {10489500000ull};
  // An Echo session closed on 144.174 MHz, which is not an Echo table entry.
  constexpr Radio::Frequency saved_echo_dial {144174000ull};
  // Not the saved dial and not a table entry: where an Echo session ends.
  constexpr Radio::Frequency echo_tuned_dial {432065000ull};
  Radio::Frequency savedTransverterDial ()
  {
    return qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_OFF_TABLE")
      ? transverter_off_table_dial : transverter_dial;
  }
  constexpr Radio::FrequencyDelta transverter_offset {-10344000000ll};
  constexpr int fst4w_center {1850};
  constexpr int edited_fst4w_center {1800};
  constexpr Frequency unavailable_mode_saved_dial {14076000};
  constexpr Frequency unavailable_mode_ft8_working_frequency {14074000};

  Frequencies::Item item (Frequency frequency, Modes::Mode mode,
                          IARURegions::Region region = IARURegions::ALL)
  {
    return {frequency, mode, region, {}, {}, {}, {}, true};
  }

  void key (QLineEdit * editor, int code, QString const& text = {})
  {
    QKeyEvent press {QEvent::KeyPress, code, Qt::NoModifier, text};
    QApplication::sendEvent (editor, &press);
    QKeyEvent release {QEvent::KeyRelease, code, Qt::NoModifier, text};
    QApplication::sendEvent (editor, &release);
  }

  void sendWheel (QWidget * target, QPoint angle_delta, Qt::ScrollPhase phase = Qt::NoScrollPhase)
  {
    auto const local = QPointF {target->rect ().center ()};
    auto const global = QPointF {target->mapToGlobal (local.toPoint ())};
    QWheelEvent event {local, global, {}, angle_delta,
                       Qt::NoButton, Qt::NoModifier, phase, false};
    QApplication::sendEvent (target, &event);
  }

  void sendMouse (QWidget * target, QEvent::Type type, Qt::MouseButton button)
  {
    auto const local = QPointF {target->rect ().center ()};
    auto const global = QPointF {target->mapToGlobal (local.toPoint ())};
    QMouseEvent event {type, local, global, button, button, Qt::NoModifier};
    QApplication::sendEvent (target, &event);
  }

  class HeldTimerExpiry final : public QObject
  {
  public:
    explicit HeldTimerExpiry (QTimer& timer) : timer_ {timer}
    {
      timer_.stop ();
      timer_.installEventFilter (this);
    }

    ~HeldTimerExpiry () override {timer_.removeEventFilter (this);}

    bool intercepted () const {return intercepted_;}

    bool hold ()
    {
      if (timer_.isActive ())
        {
          armed_ = true;
          timer_.stop ();
        }
      return armed_;
    }

  protected:
    bool eventFilter (QObject * watched, QEvent * event) override
    {
      if (watched != &timer_ || event->type () != QEvent::Timer
          || static_cast<QTimerEvent *> (event)->timerId () != timer_.timerId ()) return false;
      intercepted_ = true;
      hold ();
      return true;
    }

  private:
    QTimer& timer_;
    bool armed_ {false};
    bool intercepted_ {false};
  };
}

void OperatingBandApplicationTestController::stopFixtures ()
{
  auto& server = refusingProxy ().server;
  server.close ();
  qDeleteAll (server.findChildren<QTcpSocket *> (QString {}, Qt::FindDirectChildrenOnly));
  rigctld ().stop ();
}

QString OperatingBandApplicationTestController::prepareSettings (QSettings * settings)
{
  auto const error = BestSPApplicationTestController::prepareSettings (settings);
  if (!error.isEmpty ()) return error;
  bool const echo_startup = qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_ECHO");
  auto const rx_offset_mode = qEnvironmentVariable ("WSJT_OPERATING_BAND_RX_OFFSET_MODE");
  settings->setValue ("Common/Mode", echo_startup ? "Echo" : "FT8");
  if (qEnvironmentVariableIsSet ("WSJT_ECHO_TUNE_TEST"))
    {
      settings->setValue ("Common/EchoMessage", "K1ABC");
      settings->setValue ("Common/EchoFixedTone", false);
      settings->setValue ("Common/EchoMessageRB", true);
      settings->setValue ("Common/EchoToneSpacing", 10);
    }
  if (qEnvironmentVariableIsSet ("WSJT_ECHO_TUNE_TEST") || qEnvironmentVariableIsSet ("WSJT_ECHO_MEASUREMENT_TEST"))
    {
      settings->setValue ("Common/TxFreq", 1500);
      settings->setValue ("Configuration/TxDelay", 0.);
    }
  if (!rx_offset_mode.isEmpty ())
    {
      settings->setValue ("Common/Mode", rx_offset_mode);
      settings->setValue ("Configuration/MonitorOFF", true);
      settings->setValue ("Common/RxFreq", qso_offset);
      settings->setValue ("Common/TxFreq", qso_offset);
      settings->setValue ("Common/FST4W_RxFreq", fst4w_center);
      settings->setValue ("Common/FST4W_FTol", 5);
      settings->setValue ("Configuration/SingleDecode", false);
      settings->setValue ("RxFreq_old", qso_offset);
      settings->setValue ("TxFreq_old", qso_offset);
    }
  settings->setValue ("Common/DialFreq", QVariant::fromValue<Frequency> (
    echo_startup ? saved_echo_dial : 14074000));
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_DOPPLER"))
    {
      auto const address = rigctld ().start (qEnvironmentVariable ("WSJT_RIGCTLD_EXECUTABLE"));
      if (address.isEmpty ()) return "Cannot start rigctld for Doppler tracking.";
      settings->setValue ("Configuration/Rig", "Hamlib NET rigctl");
      settings->setValue ("Configuration/CATNetworkPort", address);
      settings->setValue ("Configuration/MonitorOFF", false);
      settings->setValue ("Configuration/MonitorLastUsed", true);
      auto const split = qEnvironmentVariable ("WSJT_OPERATING_BAND_DOPPLER") == "no-split"
        ? TransceiverFactory::split_mode_none : TransceiverFactory::split_mode_rig;
      settings->setValue ("Configuration/SplitMode", QVariant::fromValue (split));
      settings->setValue ("Common/Mode", "Q65");
      settings->setValue ("Common/DialFreq", QVariant::fromValue (saved_echo_dial));
      settings->setValue ("MainWindow/AstroDisplayed", false);
      settings->setValue ("Astro/DopplerTracking", true);
      settings->setValue ("Astro/DopplerMethod", 2);
    }
  if (echo_startup)
    {
      auto frequencies = Frequencies::default_items ();
      frequencies.append (item (14076000, Modes::Echo));
      settings->setValue ("Configuration/FrequenciesForRegionModes_v2", QVariant::fromValue (frequencies));
    }
  if (echo_startup && qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_ECHO_NO_RESTORE"))
    {
      // Echo saved on 144.174 MHz, "Monitor returns to last used frequency"
      // off, a radio that is not the dummy and starts elsewhere: the dial must
      // follow the radio and nothing may be sent to it.
      auto const address = rigctld ().start (qEnvironmentVariable ("WSJT_RIGCTLD_EXECUTABLE"));
      if (address.isEmpty ()) return "Cannot start rigctld for the Echo no-restore scenario.";
      settings->setValue ("Configuration/Rig", "Hamlib NET rigctl");
      settings->setValue ("Configuration/CATNetworkPort", address);
      settings->setValue ("Configuration/MonitorOFF", false);
      settings->setValue ("Configuration/MonitorLastUsed", false);
    }
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_UNREACHABLE_DIAL_PROBE"))
    {
      auto const direct = rigctld ().start (qEnvironmentVariable ("WSJT_RIGCTLD_EXECUTABLE"));
      if (direct.isEmpty ()) return "Cannot start rigctld for the unreachable-dial probe.";
      auto const address = refusingProxy ().start (direct.section (':', 1).toUShort ());
      if (address.isEmpty ()) return "Cannot start the refusing proxy.";
      settings->setValue ("Common/Mode", "FT8");
      settings->setValue ("Common/DialFreq", QVariant::fromValue<Frequency> (unreachable_dial));
      settings->setValue ("Configuration/Rig", "Hamlib NET rigctl");
      settings->setValue ("Configuration/CATNetworkPort", address);
      settings->setValue ("Configuration/MonitorOFF", false);
      settings->setValue ("Configuration/MonitorLastUsed", true);
    }
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_UNAVAILABLE_MODE"))
    {
      settings->setValue ("Common/Mode", "ISCAT");
      settings->setValue ("Common/DialFreq", QVariant::fromValue (unavailable_mode_saved_dial));
      settings->setValue ("Configuration/FrequenciesForRegionModes_v2",
                          QVariant::fromValue (Frequencies::FrequencyItems {
                            item (unavailable_mode_ft8_working_frequency, Modes::FT8)}));
    }
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_TRANSVERTER"))
    {
      // Saved from an earlier session: FT8 at 10 489.54 MHz behind a 3cm
      // transverter. The 2m FT8 entry from the default list is still there.
      // WSJT_OPERATING_BAND_TRANSVERTER_MODE=Echo runs the same session in Echo.
      auto const transverter_mode = qEnvironmentVariable ("WSJT_OPERATING_BAND_TRANSVERTER_MODE", "FT8");
      settings->setValue ("Common/Mode", transverter_mode);
      settings->setValue ("Common/DialFreq", QVariant::fromValue<Frequency> (savedTransverterDial ()));
      auto frequencies = Frequencies::default_items ();
      frequencies.append (item (transverter_dial, Modes::FT8));
      settings->setValue ("Configuration/FrequenciesForRegionModes_v2", QVariant::fromValue (frequencies));
      settings->setValue ("Configuration/stations", QVariant::fromValue (
        StationList::Stations {{QStringLiteral ("3cm"), transverter_offset, {}}}));
      settings->setValue ("Configuration/MonitorOFF", false);
      settings->setValue ("Configuration/MonitorLastUsed", true);
      // Optional: a network rigctld (host:port) in place of the instant dummy
      // radio, so a test can give the radio a realistic response time.
      auto rigctl = qEnvironmentVariable ("WSJT_OPERATING_BAND_RIGCTL");
      if (rigctl.isEmpty () && qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_OFFSET_CHANGE"))
        {
          // The offset-change scenario asks the radio itself, so it brings its own.
          rigctl = rigctld ().start (qEnvironmentVariable ("WSJT_RIGCTLD_EXECUTABLE"));
          if (rigctl.isEmpty ()) return "Cannot start rigctld for the offset-change scenario.";
          qputenv ("WSJT_OPERATING_BAND_RIGCTL", rigctl.toUtf8 ());
        }
      if (!rigctl.isEmpty ())
        {
          if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_OFFSET_CHANGE"))
            {
              // The application's radio refuses frequencies above 200 MHz; the test asks rigctld directly.
              rigctl = refusingProxy ().start (rigctl.section (':', 1).toUShort ());
              if (rigctl.isEmpty ()) return "Cannot start the refusing proxy.";
              // PTT by CAT: with VOX nothing could key the radio and the test would prove nothing.
              settings->setValue ("Configuration/PTTMethod", QVariant::fromValue (TransceiverFactory::PTT_method_CAT));
              settings->setValue ("Configuration/SplitMode", QVariant::fromValue (
                TransceiverFactory::SplitMode (qEnvironmentVariableIntValue ("WSJT_OPERATING_BAND_OFFSET_SPLIT"))));
            }
          settings->setValue ("Configuration/Rig", "Hamlib NET rigctl");
          settings->setValue ("Configuration/CATNetworkPort", rigctl);
        }
    }
  settings->setValue ("Configuration/WaitFeaturesEnabled", true);
  settings->setValue ("Configuration/QuickCall", false);
  settings->setValue ("Configuration/VHFUHF", true);
  settings->setValue ("Configuration/pwrBandTxMemory", true);
  settings->setValue ("Configuration/pwrBandTuneMemory", true);
  settings->setValue ("Common/pwrBandTxMemory", QHash<QString, QVariant> {{"20m", 17}, {"40m", 93}});
  settings->setValue ("Common/pwrBandTuneMemory", QHash<QString, QVariant> {{"20m", 27}, {"40m", 103}});
  GuiTestTrace::phase ("seed.sync");
  settings->sync ();
  if (settings->status () != QSettings::NoError || QFileInfo::exists (settings->fileName () + ".lock"))
    return "Cannot synchronize the isolated settings.";
  GuiTestTrace::phase ("seed.synced");
  {
    auto profile = DecodeRules::load_decode_rule_profile (*settings);
    DecodeRules::Expression callPredicate;
    callPredicate.kind_ = DecodeRules::Expression::Kind::Predicate;
    callPredicate.condition_.field_ = DecodeRules::Field::FullCallsign;
    callPredicate.condition_.operator_ = DecodeRules::Operator::EqualsAny;
    callPredicate.condition_.values_ = QStringList {QStringLiteral ("JA2HIDE")};
    DecodeRules::PolicyRule hideRule;
    hideRule.definition_.id_ = QStringLiteral ("hide-ja2hide");
    hideRule.definition_.name_ = QStringLiteral ("Hide JA2HIDE");
    hideRule.definition_.mode_ = DecodeRules::PatternMode::Structured;
    hideRule.definition_.expression_.kind_ = DecodeRules::Expression::Kind::All;
    hideRule.definition_.expression_.children_ = {callPredicate};
    hideRule.actions_ = {{QStringLiteral ("hide"), DecodeRules::PolicyActionKind::SuppressVisibility,
                          DecodeRules::ActionScope::Decode, QStringLiteral ("band-activity"), {}}};
    profile.custom.rules.append (hideRule);
    if (!DecodeRules::save_decode_rule_profile (*settings, profile.custom.rules, profile.builtins))
      return "Could not save custom Hide from Band Activity decode rule fixture.";
  }
  GuiTestTrace::phase ("seed.sync");
  settings->sync ();
  if (settings->status () != QSettings::NoError || QFileInfo::exists (settings->fileName () + ".lock"))
    return "Cannot synchronize the isolated settings.";
  GuiTestTrace::phase ("seed.synced");
  return {};
}

OperatingBandApplicationTestController::OperatingBandApplicationTestController (
  MainWindow * window, DecoderBackend * backend, QObject * parent)
  : QObject {parent}, window_ {window}, backend_ {backend}
  , echo_startup_ {qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_ECHO")}
  , echo_no_restore_ {qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_ECHO_NO_RESTORE")}
  , unavailable_mode_startup_ {qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_UNAVAILABLE_MODE")}
  , transverter_startup_ {qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_START_TRANSVERTER")}
  , rx_offset_mode_ {qEnvironmentVariable ("WSJT_OPERATING_BAND_RX_OFFSET_MODE")}
{
  // The probe's radio reports a range that excludes the saved 10 GHz dial, as
  // a real radio's does for an IF it cannot tune.
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_UNREACHABLE_DIAL_PROBE"))
    window_->m_config.set_rig_tuning_ranges_for_test ({{100000, 200000000}});
  sampler_.setInterval (5);
  connect (&sampler_, &QTimer::timeout, this, [this] {pollTransverterStartup ();});
  retry_.setSingleShot (true);
  retry_.setInterval (20);
  connect (&retry_, &QTimer::timeout, this, [this] {prepare ();});
  timeout_.setSingleShot (true);
  timeout_.setInterval (10000);
  connect (&timeout_, &QTimer::timeout, this, [this] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    std::cerr << "Operating-band preparation: programStart=" << programStart
              << " backendReady=" << backend_->ready ()
              << " country=" << window_->m_logBook.countries ()->lookup ("W1AW")
                   .identity (AD1CCty::EntityView::DXCC).name.toStdString ()
              << " mode=" << window_->m_mode.toStdString ()
              << " rx=" << state.rx << " tx=" << state.tx
              << " correctedRx=" << state.correctedRx
              << " rigRx=" << window_->m_rigState.frequency ()
              << " rigOnline=" << window_->m_rigState.online ()
              << " configOnline=" << window_->m_config.is_transceiver_online ()
              << " pending=" << state.pendingRx << '/' << state.pendingTx
              << " pendingMode=" << window_->m_pendingModeRetune.pending ()
              << " modeActive=" << window_->m_modeEntries.active ()
              << " recovery=" << state.recoveryRequired
              << " monitor=" << window_->m_monitoring << std::endl;
    finish (false, "Timed out preparing isolated operating-band fixtures.");
  });
}

void OperatingBandApplicationTestController::begin ()
{
  GuiTestTrace::phase ("controller.begin");
  window_->m_guiTimer.stop ();
  if (transverter_startup_)
    {
      startTransverterStartup ();
      return;
    }
  if (echo_startup_
      && !require (window_->m_mode == "Echo" && !window_->m_monitoring,
                   "Saved Echo startup returned with the wrong mode or Monitor enabled.")) return;
  if (!rx_offset_mode_.isEmpty () && !startupRxOffset ()) return;
  if (unavailable_mode_startup_)
    {
      scenario_ = "unavailable saved mode at startup";
      if (!require (window_->m_mode == "FT8" && window_->ui->actionFT8->isChecked ()
                    && !DockWorkspace::isHidden (window_->m_wideGraphDock) && DockWorkspace::isHidden (window_->m_fastGraphDock)
                    && DockWorkspace::isHidden (window_->m_echoGraphDock),
                    "Unavailable saved mode did not start in FT8 with Wide Graph.")) return;
    }
  timeout_.start ();
  prepare ();
}

// A transverter user closes WSJT-X on 10 489.54 MHz with the radio on its
// 145.54 MHz IF. At the next start the radio first reports the IF; the saved
// dial must still win. The sampler records every state change so a failure
// shows the order of events.
void OperatingBandApplicationTestController::startTransverterStartup ()
{
  scenario_ = "saved transverter dial at startup";
  sample_start_ms_ = QDateTime::currentMSecsSinceEpoch ();
  last_change_ms_ = sample_start_ms_;
  sampler_.start ();
}

void OperatingBandApplicationTestController::sampleTransverterStartup ()
{
  auto const state = window_->m_operatingFrequency.snapshot ();
  auto const sample = QStringLiteral ("rx=%1 rig=%2 online=%3 pending=%4/%5 recovery=%6 retunePending=%7 modeActive=%8 monitor=%9 dial=%10")
    .arg (static_cast<qulonglong> (state.rx))
    .arg (static_cast<qulonglong> (window_->m_rigState.frequency ()))
    .arg (static_cast<int> (window_->m_rigState.online ()))
    .arg (static_cast<int> (state.pendingRx)).arg (static_cast<int> (state.pendingTx))
    .arg (static_cast<int> (state.recoveryRequired))
    .arg (static_cast<int> (window_->m_pendingModeRetune.pending ()))
    .arg (static_cast<int> (window_->m_modeEntries.active ()))
    .arg (static_cast<int> (window_->m_monitoring))
    .arg (static_cast<qulonglong> (window_->displayedDialFrequency ()));
  if (sample == last_sample_) return;
  last_sample_ = sample;
  auto const now = QDateTime::currentMSecsSinceEpoch ();
  last_change_ms_ = now;
  sample_log_ += QStringLiteral ("  +%1 ms  %2\n").arg (now - sample_start_ms_, 5).arg (sample);
}

// Finish once the radio is online and nothing has changed for a while; a slow
// radio can take many seconds to answer, so there is no fixed settling time.
void OperatingBandApplicationTestController::pollTransverterStartup ()
{
  if (finished_ || !transverter_startup_) return;
  sampleTransverterStartup ();
  auto const now = QDateTime::currentMSecsSinceEpoch ();
  auto const state = window_->m_operatingFrequency.snapshot ();
  bool const settled = window_->m_rigState.online () && !state.pendingRx && !state.pendingTx
    && now - last_change_ms_ > 2000;
  // Give up before CTest's TIMEOUT (30 s) kills the run, so the state-change
  // log below is printed.
  if (settled || now - sample_start_ms_ > 25000) finishTransverterStartup ();
}

void OperatingBandApplicationTestController::finishTransverterStartup ()
{
  sampler_.stop ();
  auto const state = window_->m_operatingFrequency.snapshot ();
  auto const settled_ms = QDateTime::currentMSecsSinceEpoch () - last_change_ms_;
  std::cerr << "Transverter startup, state changes:\n" << sample_log_.toStdString ();
  auto const saved = savedTransverterDial ();
  auto const kept = state.rx == saved
    && window_->m_rigState.frequency () == saved // decoded: the radio is on the IF
    && window_->displayedDialFrequency () == saved
    && window_->m_rigState.online () && !state.pendingRx && !state.recoveryRequired
    && settled_ms > 2000;
  if (kept && qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_OFFSET_CHANGE"))
    {
      // The operator changes the 3cm station offset in Settings. The dial stays
      // on the same RF frequency, so the radio has to move by the difference.
      if (!require (window_->m_monitoring || window_->m_mode == "Echo", "The offset-change scenario needs Monitor on or Echo.")) return;
      auto const dial = state.rx;
      // The radio's own frequency, asked of the rigctld the application talks to.
      auto const rigctl = qEnvironmentVariable ("WSJT_OPERATING_BAND_RIGCTL");
      if (!require (!rigctl.isEmpty (), "The offset-change scenario needs WSJT_OPERATING_BAND_RIGCTL.")) return;
      auto const radio_frequency = [&rigctl] () -> Frequency {
        QTcpSocket socket;
        socket.connectToHost (QHostAddress::LocalHost, rigctl.section (':', 1).toUShort ());
        if (!socket.waitForConnected (1000)) {std::cerr << "radio query: no connection to [" << rigctl.toStdString () << "]: " << socket.errorString ().toStdString () << "\n"; return 0;}
        socket.write (offsetSplitRig () ? "f VFOA\n" : "f\n");
        socket.flush ();
        if (!socket.waitForReadyRead (2000)) {std::cerr << "radio query: no answer\n"; return 0;}
        auto const line = socket.readLine ().trimmed ();
        std::cerr << "radio query: [" << line.toStdString () << "]\n";
        return line.toULongLong ();
      };
      auto const command_before = radio_frequency ();
      StationList const stations_before {window_->m_config.bands (), window_->m_config.stations ()->station_list ()};
      window_->m_config.stations ()->station_list (
        {{QStringLiteral ("3cm"), transverter_offset + 100000, {}}});
      // Control: without the reapply this scenario must fail, or it proves nothing.
      bool sent {false};
      if (!qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_OFFSET_NO_REAPPLY"))
        sent = window_->reapplyDialAfterStationOffsetChange (stations_before);
      std::cerr << "Reapply sent=" << sent << " online=" << window_->m_config.is_transceiver_online () << " mode=" << window_->m_mode.toStdString () << "\n";
      QEventLoop wait;
      QTimer poll;
      int polls {0};
      bool followed {false};
      connect (&poll, &QTimer::timeout, &wait, [&] {
        auto const s = window_->m_operatingFrequency.snapshot ();
        followed = s.rx == dial && window_->m_rigState.frequency () == dial
          && !s.pendingRx && !s.recoveryRequired;
        // Give the radio's next status report time to arrive: a stale state that
        // still equals the dial must not count as the radio having followed.
        if (++polls < 25) { followed = false; return; }
        if (followed || polls > 80) wait.quit ();
      });
      poll.start (100);
      wait.exec ();
      poll.stop ();
      auto const after = window_->m_operatingFrequency.snapshot ();
      auto const command_after = radio_frequency ();
      // The radio's frequency for this dial must have moved by the offset change.
      bool const moved = command_after == command_before + 100000;
      std::cerr << "Radio frequency before=" << command_before << " after=" << command_after << "\n";
      std::cerr << "Offset change: dial=" << after.rx << " rig(decoded)=" << window_->m_rigState.frequency ()
                << " expected=" << dial << " pendingRx=" << after.pendingRx
                << " recoveryRequired=" << after.recoveryRequired << "\n";
      followed = followed && moved;
      bool const checked = !followed || window_->m_mode != "FT8" || refusedStationOffset ();
      // Before the radio goes away, so that closing the rig at exit finds nothing to wait for.
      stopFixtures ();
      if (!checked) return;
      finish (followed, followed
              ? "After a station offset change the dial stayed and the radio moved by the difference."
              : "After a station offset change the radio did not follow: the dial and the radio disagree.");
      return;
    }
  finish (kept, kept
          ? "The saved transverter dial survived startup."
          : "The saved transverter dial did not survive startup: the radio's IF replaced it.");
}

// The operator enters a station offset that puts the radio on a frequency it refuses. The dial is
// unchanged, so there is no dial to go back to.
bool OperatingBandApplicationTestController::refusedStationOffset ()
{
  scenario_ = "refused station offset";
  auto& config = window_->m_config;
  auto * ui = window_->ui.data ();
  auto const dial = window_->m_operatingFrequency.rx ();
  auto const good = config.stations ()->offset (dial);
  auto const bad = good + 60000000;
  auto const setOffset = [&] (Radio::FrequencyDelta offset) {
    StationList const before {config.bands (), config.stations ()->station_list ()};
    config.stations ()->station_list ({{QStringLiteral ("3cm"), offset, {}}});
    return window_->reapplyDialAfterStationOffsetChange (before);
  };
  // One connection for all questions: opening one per question can stall the simulated radio.
  QTcpSocket socket;
  auto const ask = [&socket] (QByteArray question) {
    if (socket.state () != QAbstractSocket::ConnectedState)
      {
        socket.abort ();
        socket.connectToHost (QHostAddress::LocalHost, qEnvironmentVariable ("WSJT_OPERATING_BAND_RIGCTL").section (':', 1).toUShort ());
        if (!socket.waitForConnected (1000)) return QByteArray {};
      }
    socket.readAll ();
    if (offsetSplitRig ()) question.insert (1, " VFOA");
    socket.write (question);
    return socket.waitForReadyRead (2000) ? socket.readLine ().trimmed () : QByteArray {};
  };
  auto const radioFor = [&] (Radio::FrequencyDelta offset) {return QByteArray::number (static_cast<qulonglong> (dial + offset));};
  auto const released = [&] {return !config.tx_start_held () && config.radio_mode_ready ();};
  // Keys the radio and asks it where it transmits.
  auto const keysOn = [&] (Radio::FrequencyDelta offset) {
    bool const split = config.split_mode () && window_->m_monitoring; // Monitor off leaves split
    config.transceiver_ptt (true);
    if (!waitUntil ([&] {return ask ("t\n") == "1";}, "The radio was not keyed.")) return false;
    auto const on = ask (offsetSplitRig () && split ? "i\n" : "f\n");
    config.transceiver_ptt (false);
    if (!waitUntil ([&] {return ask ("t\n") == "0" && !window_->m_rigState.ptt () && ask ("f\n") == radioFor (offset);},
                    "The radio did not go back to receive.")) return false;
    auto const tx = split ? window_->m_operatingFrequency.tx () : dial;
    std::cerr << "Keyed on " << on.toStdString () << ", offset " << offset << "\n";
    return require (on == QByteArray::number (static_cast<qulonglong> (tx + offset)) && split == (tx != dial),
                    "The radio transmitted on a frequency from before the offset change.");
  };

  // Stopped so that no period can start between Enable Tx and the refusal.
  window_->m_guiTimer.stop ();
  // A transmit dial of its own: rigctld answers for VFO A when asked about VFO B, so Hamlib would
  // take an equal one as already set.
  ui->TxFreqSpinBox->setValue (700);
  if (!keysOn (good)) return false;
  if (!require (window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local) && window_->m_auto,
                "Enable Tx did not switch on.")) return false;
  if (!require (setOffset (bad), "The new offset was not sent.")) return false;
  if (!waitUntil ([&] {return config.refused_rx_frequency () == dial + bad;},
                  "The refusal was not noticed.")) return false;
  if (!require (config.is_transceiver_online () && !window_->m_operatingFrequency.recoveryRequired ()
                && window_->m_operatingFrequency.rx () == dial,
                "The refusal closed rig control or moved the dial.")) return false;
  if (!require (window_->statusBar ()->currentMessage ().contains ("Tx is held")
                && window_->statusBar ()->currentMessage ().contains (
                     Radio::frequency_MHz_string (dial + bad, 6) + " MHz (" + Radio::frequency_MHz_string (dial, 6) + " MHz on the dial)")
                && window_->tx_status_label.text ().contains ("Tx is held"),
                "The operator was not told.")) return false;
  if (!require (!window_->m_auto && !ui->autoButton->isChecked (), "Enable Tx stayed on.")) return false;

  ui->tuneButton->click ();
  bool const tuning = window_->m_tune || ui->tuneButton->isChecked ();
  bool const enabled = window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local);
  config.transceiver_ptt (true);
  window_->statusBar ()->clearMessage ();
  auto const refusals = refusingProxy ().refused;
  if (!waitUntil ([&] {return refusingProxy ().refused >= refusals + 2;},
                  "The request was not retried.")) return false;
  if (!require (!tuning && !enabled, "Tune or Enable Tx started while Tx was held.")) return false;
  if (!require (ask ("t\n") == "0", "The radio was keyed.")) return false;
  if (!require (window_->statusBar ()->currentMessage ().isEmpty (), "A retry was reported again.")) return false;
  // A Doppler correction changes the refused frequency, which is not another refusal to report.
  window_->m_operatingFrequency.setDesiredCorrection (10, 0);
  if (!waitUntil ([&] {
        if (config.refused_rx_frequency () != dial + bad + 10) window_->reapplyCurrentRigFrequencyCorrection ();
        return config.refused_rx_frequency () == dial + bad + 10;
      }, "The corrected frequency was not refused.")) return false;
  window_->m_operatingFrequency.setDesiredCorrection (0, 0);
  if (!require (window_->statusBar ()->currentMessage ().isEmpty (), "A new correction was reported again.")) return false;
  // A dial step is tried, and refused, rather than left waiting behind the retries: at once between
  // two retries, otherwise when the one on its way is refused.
  auto const stepRefused = [&] {
    if (!waitUntil ([&] {return window_->statusBar ()->currentMessage ().contains (Radio::frequency_MHz_string (dial + 1000, 6));},
                    "The dial step was not tried.")) return false;
    if (!waitUntil ([&] {return window_->m_operatingFrequency.rx () == dial && config.refused_rx_frequency () == dial + bad;},
                    "The dial did not go back after a refused step.")) return false;
    window_->statusBar ()->clearMessage ();
    return true;
  };
  if (!waitUntil ([&] {return !window_->m_operatingFrequency.snapshot ().pendingRx;}, "The retry stayed pending.")) return false;
  window_->stepDial (1000, MainWindow::FrequencyChangeIntent::NominalRequest);
  if (!require (window_->m_operatingFrequency.rx () == dial + 1000, "The dial step waited for a retry.")) return false;
  if (!stepRefused ()) return false;
  bool stepped {false};
  auto const step = connect (&config, &Configuration::frequency_result, this, [&] (RigFrequency::Result const& result) {
    if (stepped || result.outcome != RigFrequency::Outcome::Pending || result.request.path != RigFrequency::Path::Rx) return;
    stepped = true;
    window_->stepDial (1000, MainWindow::FrequencyChangeIntent::NominalRequest);
  });
  bool const tried = waitUntil ([&] {return stepped;}, "The request was not retried.") && stepRefused ();
  disconnect (step);
  if (!tried) return false;

  // Corrected at the worst moment: while a retry is on its way, so that it cannot be sent yet.
  bool corrected {false};
  bool sent_at_once {false};
  auto const in_flight = connect (&config, &Configuration::frequency_result, this, [&] (RigFrequency::Result const& result) {
    if (corrected || result.outcome != RigFrequency::Outcome::Pending || result.request.path != RigFrequency::Path::Rx) return;
    corrected = true;
    sent_at_once = setOffset (good);
  });
  bool const recovered = waitUntil ([&] {return corrected && released ();}, "Tx stayed held after the offset was corrected.");
  disconnect (in_flight);
  if (!recovered) return false;
  if (!require (!sent_at_once, "The offset was not corrected during a retry.")) return false;
  if (!require (!window_->m_auto && window_->m_operatingFrequency.rx () == dial
                && !window_->statusBar ()->currentMessage ().contains ("Tx is held"),
                "Enable Tx came back by itself, the dial moved or the good frequency was reported as refused.")) return false;

  // The radio is tuned while Settings is open, before the offset is changed there.
  scenario_ = "station offset after the radio was tuned";
  auto const tuned = dial + 1000;
  StationList const before {config.bands (), config.stations ()->station_list ()};
  ask ("F " + QByteArray::number (static_cast<qulonglong> (tuned + good)) + '\n');
  if (!waitUntil ([&] {return window_->m_operatingFrequency.rx () == tuned;}, "The dial did not follow the radio.")) return false;
  config.stations ()->station_list ({{QStringLiteral ("3cm"), good + 50000, {}}});
  if (!require (window_->reapplyDialAfterStationOffsetChange (before) && config.tx_start_held (),
                "The new offset was not sent or Tx not held.")) return false;
  if (!waitUntil ([&] {return released () && ask ("f\n") == radioFor (good + 51000);},
                  "The radio did not follow the new offset on the tuned dial.")) return false;
  if (!require (window_->requestBandChange (dial, MainWindow::FrequencyRequestOrigin::User), "The dial was not changed back.")) return false;
  if (!waitUntil ([&] {return released () && ask ("f\n") == radioFor (good + 50000);}, "The radio did not come back.")) return false;
  setOffset (good);
  if (!waitUntil ([&] {return released () && ask ("f\n") == radioFor (good);}, "The offset was not put back.")) return false;
  if (!keysOn (good)) return false;

  // Without Monitor the radio is left alone, and not keyed, until the operator asks for it.
  scenario_ = "station offset without Monitor";
  ui->monitorButton->click ();
  if (!require (!window_->m_monitoring && !setOffset (good + 50000), "An offset was sent without Monitor.")) return false;
  config.transceiver_ptt (true);
  if (!require (config.tx_start_held () && ask ("t\n") == "0" && ask ("f\n") == radioFor (good),
                "Tx was not held, or the radio moved.")) return false;
  ui->tuneButton->click ();
  if (!require (!window_->m_tune && !ui->tuneButton->isChecked (), "Tune started before the radio had moved.")) return false;
  if (!waitUntil (released, "Tune did not send the new offset.")) return false;
  if (!keysOn (good + 50000)) return false;
  if (!require (!setOffset (bad) && !window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local),
                "Enable Tx started before the radio had moved.")) return false;
  if (!waitUntil ([&] {return config.refused_rx_frequency () == dial + bad;}, "Enable Tx did not send the new offset.")) return false;
  setOffset (good + 50000);
  if (!waitUntil (released, "Without Monitor a corrected offset did not end the hold.")) return false;

  // So does another band, although without Monitor the dial alone is not sent.
  setOffset (bad);
  window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local);
  if (!waitUntil ([&] {return config.refused_rx_frequency () == dial + bad;}, "Enable Tx did not send the refused offset.")) return false;
  if (!require (window_->requestNominalFrequencyChange (144174000, MainWindow::FrequencyRequestOrigin::User),
                "The dial was not changed.")) return false;
  window_->m_guiTimer.start ();
  if (!waitUntil ([&] {return released () && ask ("f\n") == "144174000";}, "Another band did not end the hold.")) return false;
  window_->m_guiTimer.stop ();
  config.stations ()->station_list ({{QStringLiteral ("3cm"), good + 50000, {}}});
  if (!require (window_->requestBandChange (dial, MainWindow::FrequencyRequestOrigin::User), "The dial was not changed back.")) return false;
  if (!waitUntil ([&] {return released () && ask ("f\n") == radioFor (good + 50000);}, "The radio did not come back.")) return false;

  // The rig is closed and opened again, and the radio is still on the frequency of the old offset.
  window_->setMonitorEnabled (false);
  setOffset (good);
  config.transceiver_offline ();
  window_->on_readFreq_clicked ();
  if (!require (config.tx_start_held (), "Closing the rig ended the hold.")) return false;
  if (!waitUntil ([&] {return config.is_transceiver_online () && !window_->m_operatingFrequency.recoveryRequired ();}, "The rig did not open again.")) return false;
  config.transceiver_ptt (true);
  if (!require (ask ("t\n") == "0" && ask ("f\n") == radioFor (good + 50000), "The radio was keyed or moved after the rig was opened again.")) return false;
  ui->tuneButton->click ();
  if (!waitUntil (released, "Tune did not send the new offset after the rig was opened again.")) return false;
  if (!keysOn (good)) return false;
  setOffset (good + 50000);
  if (!require (!setOffset (good), "An offset was sent without Monitor.")) return false;
  ui->monitorButton->click ();
  window_->m_guiTimer.start ();
  if (!waitUntil (released, "Monitor did not send the new offset.")) return false;
  window_->m_guiTimer.stop ();
  if (!keysOn (good)) return false;

  // After a refused band the dial goes back, which ends the hold.
  scenario_ = "refused band";
  // The refusal is over as soon as the dial is back, so it is listened for.
  bool band_refused {false};
  auto const refusal = connect (&config, &Configuration::frequency_result, this, [&] {
    if (config.refused_rx_frequency () == 432065000) band_refused = true;
  });
  if (!require (window_->requestBandChange (432065000, MainWindow::FrequencyRequestOrigin::User),
                "The band change was not requested.")) return false;
  bool const noticed = waitUntil ([&] {return band_refused;}, "The refusal was not noticed.");
  disconnect (refusal);
  if (!noticed) return false;
  if (!waitUntil ([&] {return !config.refused_rx_frequency ();}, "Tx stayed held after the dial went back.")) return false;
  if (!require (window_->m_operatingFrequency.rx () == dial && config.radio_mode_ready ()
                && !window_->statusBar ()->currentMessage ().contains ("Tx is held"),
                "The dial did not go back, or Tx was reported as held.")) return false;

  // Changed during a transmission: that one goes on, and the radio moves when it ends.
  scenario_ = "station offset during a transmission";
  config.transceiver_ptt (true);
  if (!waitUntil ([&] {return window_->m_rigState.ptt ();}, "The radio was not keyed.")) return false;
  auto const keyed_on = ask ("f\n");
  if (!require (!setOffset (good + 50000) && ask ("f\n") == keyed_on, "The radio moved during a transmission.")) return false;
  config.transceiver_ptt (false);
  window_->m_guiTimer.start ();
  if (!waitUntil (released, "The new offset was not sent after the transmission.")) return false;
  window_->m_guiTimer.stop ();
  if (!keysOn (good + 50000)) return false;
  window_->m_guiTimer.start ();
  return true;
}

void OperatingBandApplicationTestController::prepare ()
{
  if (finished_) return;
  if (programStart || !backend_->ready () || window_->m_logBook.countries ()->lookup ("W1AW")
      .identity (AD1CCty::EntityView::DXCC).name.isEmpty ())
    {
      retry_.start ();
      return;
    }
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_UNREACHABLE_DIAL_PROBE"))
    {
      // Wait for the radio to answer, let startup settle, report what the
      // application did, then try the pulldown's job: a reachable dial.
      if (!probe_start_)
        {
          probe_start_ = QDateTime::currentMSecsSinceEpoch ();
          timeout_.stop ();
        }
      if (QDateTime::currentMSecsSinceEpoch () - probe_start_ < 5000)
        {
          retry_.start ();
          return;
        }
      timeout_.stop ();
      auto report = [this] (char const * when) {
        auto const s = window_->m_operatingFrequency.snapshot ();
        std::cerr << "PROBE " << when << ": rx=" << s.rx << " rigRx=" << window_->m_rigState.frequency ()
                  << " rigOnline=" << window_->m_rigState.online ()
                  << " pendingRx=" << s.pendingRx << " recoveryRequired=" << s.recoveryRequired
                  << " refusedByRadio=" << refusingProxy ().refused << "\n";
      };
      report ("after startup");
      bool const accepted = window_->requestNominalFrequencyChange (
        144100000, MainWindow::FrequencyRequestOrigin::User);
      std::cerr << "PROBE user request for a reachable dial accepted=" << accepted << "\n";
      QEventLoop wait;
      QTimer::singleShot (3000, &wait, &QEventLoop::quit);
      wait.exec ();
      report ("3 s after the user request");
      auto const final_state = window_->m_operatingFrequency.snapshot ();
      bool const ok = accepted && !final_state.recoveryRequired && refusingProxy ().refused == 0
        && final_state.rx == 144100000 && window_->m_rigState.frequency () == 144100000;
      // Drop the proxy's connections before the radio, so closing the rig at
      // exit finds nothing to wait for.
      stopFixtures ();
      finish (ok, ok ? "A saved dial outside the radio's range was not sent; the dial followed the radio "
                       "and a later request was accepted."
                     : "A saved dial outside the radio's range was sent or locked out later requests.");
      return;
    }
  if (qEnvironmentVariableIsSet ("WSJT_OPERATING_BAND_DOPPLER"))
    {
      auto const state = window_->m_operatingFrequency.snapshot ();
      if (!window_->m_monitoring || state.pendingRx || state.pendingTx
          || state.rx != saved_echo_dial || window_->m_rigState.frequency () != saved_echo_dial)
        {
          retry_.start ();
          return;
        }
      timeout_.stop ();
      if (dopplerTracking ())
        finish (true, "Doppler tracking followed the Moon with Astronomical Data closed.");
      return;
    }
  if (echo_no_restore_)
    {
      if (!require (!window_->m_config.is_dummy_rig (), "The no-restore scenario needs a non-dummy radio.")
          || !require (!window_->m_config.monitor_last_used (), "Restore must be off in this scenario."))
        return;
    }
  else if (!require (window_->m_config.is_dummy_rig (), "The test requires the dummy radio.")
           || !require (window_->m_config.transceiver_online (), "Cannot open the dummy radio.")) return;
  if (!window_->m_rigState.online ())
    {
      retry_.start ();
      return;
    }
  if (unavailable_mode_startup_)
    {
      auto const state = window_->m_operatingFrequency.snapshot ();
      if (!state.rx || state.pendingRx || state.pendingTx || window_->m_pendingModeRetune.pending ())
        {
          retry_.start ();
          return;
        }
      timeout_.stop ();
      if (require (state.rx == unavailable_mode_saved_dial
                   && window_->m_rigState.frequency () == unavailable_mode_saved_dial,
                   "Recovering an unavailable saved mode retuned the radio."))
        finish (true, "Unavailable saved mode recovered to FT8 with the saved dial frequency.");
      return;
    }
  if (echo_startup_)
    {
      auto const state = window_->m_operatingFrequency.snapshot ();
      // The saved dial (144.174, not an Echo table entry, the dummy radio
      // starts on 145.000) must reach the radio and stay, not move to an Echo
      // table entry, for long enough that a late startup retune would show.
      // The radio's own reported dial counts too: the application can hold the
      // saved dial without ever having told the radio.
      auto const now = QDateTime::currentMSecsSinceEpoch ();
      auto const radio_dial = window_->m_rigState.frequency ();
      // Restore off: the dial is whatever the radio reports, and never the
      // saved one, which the radio was not told about.
      bool const at_expected = echo_no_restore_
        ? state.rx && state.rx == radio_dial && radio_dial != saved_echo_dial
        : state.rx == saved_echo_dial && radio_dial == saved_echo_dial;
      if (!at_expected || state.pendingRx || state.pendingTx)
        {
          echo_stable_since_ = 0;
          retry_.start ();
          return;
        }
      if (!echo_stable_since_) echo_stable_since_ = now;
      if (now - echo_stable_since_ < 2000)
        {
          retry_.start ();
          return;
        }
      timeout_.stop ();
      if (!require (window_->m_mode == "Echo" && !window_->m_monitoring
                    && window_->ui->bandComboBox->currentText () == window_->nominalRxBand (),
                    "Radio readiness changed saved Echo monitoring or band presentation.")) return;
      // Closing: the dial Echo was tuned to with Monitor stopped, not the last
      // monitored one, is what is saved for the next start.
      if (!require (window_->requestNominalFrequencyChange (
                      echo_tuned_dial, MainWindow::FrequencyRequestOrigin::User),
                    "Cannot tune Echo with Monitor stopped.")) return;
      window_->writeSettings ();
      window_->m_settings->beginGroup ("Common");
      auto const saved = window_->m_settings->value ("DialFreq").value<Radio::Frequency> ();
      window_->m_settings->endGroup ();
      rigctld ().stop ();
      if (require (saved == echo_tuned_dial,
                   "Echo did not save the dial it was tuned to."))
        finish (true, "Saved Echo startup kept its saved dial with Monitor stopped, "
                      "and the dial it was tuned to is what is saved.");
      return;
    }
  if (qEnvironmentVariableIsSet ("WSJT_WSPR_RECORDING_TEST"))
    {
      timeout_.stop ();
      if (wsprRecording ()) finish (true, "WSPR preserved recordings across mode and decoder changes.");
      return;
    }
  if (!rx_offset_mode_.isEmpty ())
    {
      timeout_.stop ();
      if (!require (window_->m_operatingFrequency.rx () == 14074000,
                    "Rig None lost the saved dial with Monitor stopped.")) return;
      if (startupRxOffset () && (rx_offset_mode_ == "FST4W" || rxOffsetTransitions ()))
        finish (true, "Receive offsets stayed in sync with the active mode.");
      return;
    }

  auto const state = window_->m_operatingFrequency.snapshot ();
  if (state.pendingRx || state.pendingTx)
    {
      retry_.start ();
      return;
    }
  if (state.rx != 14074000 || window_->m_rigState.frequency () != 14074000)
    {
      if (!require (window_->requestBandChange (
                      14074000, MainWindow::FrequencyRequestOrigin::User),
                    "Cannot initialize the dummy radio frequency.")) return;
      retry_.start ();
      return;
    }
  timeout_.stop ();
  if (qEnvironmentVariableIsSet ("WSJT_ECHO_MEASUREMENT_TEST"))
    {
      if (echoMeasurements ()) finish (true, "Echo reported the last return and started a fresh monitor average.");
      return;
    }
  if (qEnvironmentVariableIsSet ("WSJT_ECHO_TUNE_TEST"))
    {
      if (echoTune () && tuneAndSettings ())
        finish (true, "Tune stayed independent of the Echo waveform and stopped with the rig.");
      return;
    }
  if (qEnvironmentVariableIsSet ("WSJT_SPECTRUM_GRAPHS_TEST"))
    {
      if (spectrumGraphs ()) finish (true, "Spectrum graphs followed mode changes.");
      return;
    }
  if (run ()) finish (true, "All operating-band application scenarios passed.");
}

bool OperatingBandApplicationTestController::dopplerTracking ()
{
  scenario_ = "Doppler tracking with Astronomical Data hidden";
  auto * view = window_->ui->actionAstronomical_data;
  auto * status = window_->findChild<QToolButton *> ("dopplerStatus");
  auto * stop = window_->findChild<QAction *> ("stopDopplerTracking");
  auto const& frequency = window_->m_operatingFrequency;
  auto const& astro = window_->m_astroController;
  auto const settled = [&] {
    auto const state = frequency.snapshot ();
    return state.rx == saved_echo_dial && !state.pendingRx && !state.pendingTx
      && window_->m_rigState.frequency () == state.correctedRx;
  };
  window_->m_networkTxTestUtc = QDateTime::fromString ("2026-11-27T12:30:00Z", Qt::ISODate);
  window_->astroUpdate ();
  if (!require (status && status->menu () && stop && status->menu ()->actions ().contains (view)
                && status->menu ()->actions ().contains (stop) && status->isHidden ()
                && !view->isChecked () && !astro.tracking_selected () && settled (),
                "A saved tracking preference with the window closed must start disarmed.")) return false;
  view->trigger ();
  auto * dock = window_->m_astroDock;
  auto * panel = window_->m_astroWidget.data ();
  auto * tracking = panel ? panel->findChild<QCheckBox *> ("cbDopplerTracking") : nullptr;
  if (!require (dock && tracking && view->isChecked () && !dock->isClosed () && panel->isVisible (),
                "View did not open the Astronomical Data dock.")
      || !require (!tracking->isChecked () && astro.DopplerMethod () == 2,
                   "Opening the panel should retain CFOM without enabling it.")) return false;
  auto const panelClosed = [&] {
    return dock->isClosed () && !view->isChecked () && !panel->isVisible ();
  };
  tracking->click ();
  window_->astroUpdate ();
  bool const noSplit = qEnvironmentVariable ("WSJT_OPERATING_BAND_DOPPLER") == "no-split";
  auto const rx = frequency.desiredRxCorrection ();
  auto const tx = frequency.desiredTxCorrection ();
  if (!noSplit)
    {
      if (!require (rx && tx && status->isVisible () && status->text () == "Doppler",
                    "Missing active CFOM corrections or status.")
          || !waitUntil (settled, "Radio did not apply the receive correction.")) return false;
    }
  dock->closeDockWidget ();
  if (!require (panelClosed (), "Closing the Astro dock must hide the panel and uncheck Astronomical Data.")) return false;
  if (noSplit)
    {
      if (!require (!window_->m_config.split_mode () && settled ()
                    && !frequency.desiredRxCorrection () && !frequency.desiredTxCorrection ()
                    && status->isVisible () && status->text () == "Doppler inactive"
                    && status->accessibleDescription ().contains ("Split Operation")
                    && stop->isEnabled () && astro.tracking_selected (),
                    "Selected Doppler tracking must show as inactive without split.")) return false;
      window_->m_astroController.set_shift_enabled (true);
      window_->m_astroController.set_doppler_method (10);
      if (!require (status->isVisible () && status->text () == "Tx shift inactive"
                    && stop->text () == "Stop Tx shift" && stop->isEnabled (),
                    "Selected Tx shift must show as inactive without split.")) return false;
      stop->trigger ();
      return require (status->isHidden () && !tracking->isChecked () && panelClosed (),
                      "Stop must clear the selection with split disabled.");
    }
  if (!require (status->isVisible ()
                && frequency.desiredRxCorrection () == rx && frequency.desiredTxCorrection () == tx
                && settled (), "Closing the panel disturbed tracking.")) return false;
  window_->m_networkTxTestUtc = window_->m_networkTxTestUtc.addSecs (3600);
  window_->astroUpdate ();
  if (!require (frequency.desiredRxCorrection () && frequency.desiredRxCorrection () != rx
                && frequency.desiredTxCorrection () && frequency.desiredTxCorrection () != tx,
                "Corrections did not advance with the panel closed.")
      || !waitUntil (settled, "Radio did not follow the new correction.")) return false;
  view->trigger ();
  if (!require (view->isChecked () && !dock->isClosed () && panel->isVisible (),
                "View did not reopen the Astronomical Data dock.")
      || !require (tracking->isChecked () && settled (), "Reopening changed tracking.")) return false;
  view->trigger ();
  if (!require (panelClosed (), "View did not close the Astronomical Data dock.")
      || !require (astro.doppler_tracking () && frequency.desiredRxCorrection () && settled (),
                   "Hiding through View disturbed tracking.")) return false;
  stop->trigger ();
  if (!require (!tracking->isChecked () && status->isHidden () && panelClosed ()
                && !frequency.desiredRxCorrection () && !frequency.desiredTxCorrection (),
                "Stop did not clear tracking while hidden.")
      || !waitUntil (settled, "Radio did not return to the nominal dial.")) return false;
  view->trigger ();
  tracking->click ();
  view->trigger ();
  window_->astroUpdate ();
  if (!require (frequency.desiredRxCorrection () && frequency.desiredTxCorrection (),
                "Re-enabling tracking while in Q65 did not restore correction.")
      || !waitUntil (settled, "Re-enabled correction did not reach the rig.")) return false;
  window_->ui->actionFT8->trigger ();
  return require (window_->m_mode == "FT8" && !astro.tracking_selected () && status->isHidden ()
                  && !frequency.desiredRxCorrection () && !frequency.desiredTxCorrection (),
                  "Doppler tracking carried over into FT8.");
}

bool OperatingBandApplicationTestController::echoReady () const
{
  auto const state = window_->m_operatingFrequency.snapshot ();
  return !state.pendingRx && !state.pendingTx && !window_->m_pendingModeRetune.pending ()
    && !window_->m_modeEntries.active () && !window_->m_tune && !window_->m_transmitting
    && !window_->m_rigState.ptt () && !window_->ptt0Timer.isActive ()
    && !window_->ptt1Timer.isActive () && !window_->tuneButtonTimer.isActive ()
    && !window_->m_modulator->isActive ();
}

bool OperatingBandApplicationTestController::tuneAndSettings ()
{
  auto& w = *window_;
  auto * ui = w.ui.data ();
  ui->actionFT8->trigger ();
  QRadioButton * otherSplit = nullptr;
  for (auto * widget : QApplication::allWidgets ())
    if (auto * button = qobject_cast<QRadioButton *> (widget))
      if ((button->objectName () == "split_none_radio_button"
           || button->objectName () == "split_emulate_radio_button") && !button->isChecked ())
        otherSplit = button;

  scenario_ = "Rig settings during Tune";
  if (!require (otherSplit, "Could not find the Split setting.")
      || !waitUntil ([&] {return echoReady ();}, "Radio not ready.")) return false;
  ui->tuneButton->click ();
  w.guiUpdateAt (QDateTime::fromString ("2026-01-01T12:00:00Z", Qt::ISODate));
  if (!waitUntil ([&] {return w.m_rigState.ptt () && w.m_modulator->isActive ();}, "No PTT or audio."))
    return false;
  // Opens the rig again if its settings differ, as OK in Settings does.
  w.m_config.transceiver_online ();
  if (!require (w.m_tune && ui->tuneButton->isChecked () && w.m_rigState.ptt (),
                "Tune ended without a rig change.")) return false;
  otherSplit->setChecked (true);
  w.m_config.transceiver_online ();
  if (!require (!w.m_tune && !ui->tuneButton->isChecked (), "Tune stayed on when the rig was reopened."))
    return false;
  return waitUntil ([&] {return w.m_rigState.online () && echoReady ();},
                    "WSJT-X still showed a transmission after the rig was reopened.");
}

bool OperatingBandApplicationTestController::echoMeasurements ()
{
  scenario_ = "Echo returns and receive-only monitoring";
  auto& w = *window_;
  auto * ui = w.ui.data ();
  auto const start = QDateTime::fromString ("2026-01-01T12:00:00Z", Qt::ISODate);
  w.m_networkTxTestUtc = start;
  ui->actionEcho->trigger ();
  if (!waitUntil ([&] {return echoReady ();}, "Echo not ready.")) return false;
  ui->rbFixedTone->click ();
  ui->sbEchoAvg->setValue (10);
  w.m_hisGrid = "JN68lm";
  w.m_astroController.set_tracking_selected (false);
  auto transmit = [&] (QDateTime const& when) {
    w.guiUpdateAt (when.addSecs (-1));
    w.guiUpdateAt (when);
    if (!waitUntil ([&] {return w.m_rigState.ptt () && w.m_modulator->isActive ();},
                    "Echo did not transmit.")) return false;
    w.guiUpdateAt (when.addSecs (3));
    return waitUntil ([&] {return echoReady () && w.m_monitoring;}, "Echo did not return to receive.");
  };
  auto measure = [&] (bool tone) {
    w.astroUpdate ();
    auto const hz = 1500 + int (w.m_fAudioShift);
    for (int i = 0; i < 36000; ++i)
      dec_data.d2[i] = tone ? static_cast<short> (8000 * std::sin (6.283185307179586 * hz * i / 12000.)) : 0;
    w.beginDecoderInput ();
    for (int i = 1; i <= 9; ++i) w.dataSink (i * 3456);
  };

  ui->autoButton->click ();
  if (!transmit (start)) return false;
  measure (true);
  auto const silentSpectrum = [] {
    return std::all_of (std::begin (echocom_.red), std::end (echocom_.red), [] (float value) {return value == 0;});
  };
  if (!require (echocom_.nsum == 1 && w.m_monitoring && w.m_auto && !silentSpectrum ()
                && std::all_of (std::begin (echocom_.red), std::end (echocom_.red),
                                [] (float value) {return std::isfinite (value);}),
                "First return missing or invalid.")) return false;
  if (!transmit (start.addSecs (6))) return false;
  ui->autoButton->click ();
  if (!require (!w.m_auto && w.m_monitoring, "Monitor stopped before the last return.")) return false;
  auto const before = w.bandActivityDisplay ()->toPlainText ();
  QFile log {w.m_config.writeable_data_dir ().filePath ("all_echo.txt")};
  auto const offset = log.size ();
  measure (true);
  auto const line = w.bandActivityDisplay ()->toPlainText ().mid (before.size ()).trimmed ();
  if (!require (!w.m_monitoring && echocom_.nsum == 2, "Last return lost the running average.")
      || !require (!line.isEmpty () && !line.contains ('\n'), "Expected one final Echo line.")
      || !require (log.open (QIODevice::ReadOnly | QIODevice::Text) && log.seek (offset)
                   && log.readAll ().trimmed ().mid (7) == line.toUtf8 (), "Final Echo log entry disagrees with the display."))
    return false;

  ui->monitorButton->click ();
  if (!waitUntil ([&] {return echoReady () && w.m_monitoring;}, "Monitor did not start.")) return false;
  measure (false);
  if (!require (echocom_.nsum == 1 && silentSpectrum (),
                "Silent monitoring inherited the transmitted spectrum.")) return false;
  measure (false);
  if (!require (echocom_.nsum == 2, "Monitor did not accumulate consecutive measurements.")) return false;

  ui->autoButton->click ();
  measure (false);  // Monitor can deliver a period before the first transmit slot.
  if (!transmit (start.addSecs (18))) return false;
  measure (true);
  ui->autoButton->click ();
  if (!require (echocom_.nsum == 1, "First return inherited audio from before transmission.")
      || !require (!w.m_auto && !w.m_monitoring,
                "Disabling Tx after a completed return left another measurement pending.")) return false;
  auto const completed = w.bandActivityDisplay ()->toPlainText ();
  measure (false);
  return require (echocom_.nsum == 1 && !silentSpectrum () && w.bandActivityDisplay ()->toPlainText () == completed,
                  "Queued audio changed the completed return after Monitor stopped.");
}

bool OperatingBandApplicationTestController::echoTune ()
{
  auto * ui = window_->ui.data ();
  auto * modulator = window_->m_modulator;
  auto const start = QDateTime::fromString ("2026-01-01T12:00:00Z", Qt::ISODate);
  if (!require (ui->rbEchoMessage->isChecked () && ui->leEchoMessage->text () == "K1ABC",
                "The saved Echo message was not restored.")) return false;
  auto ready = [&] {return echoReady ();};
  auto transmit = [&] (QString const& mode, QRadioButton * option, bool tune) {
    scenario_ = mode + (tune ? " Tune" : " TX") + " with Echo " + option->text ();
    if (!waitUntil (ready, "Radio not ready.")
        || !require (window_->m_mode == mode && option->isChecked (),
                     "Mode or Echo waveform selection changed.")) return false;
    TxEvidence::TxRequest request;
    QObject scope;
    connect (window_, &MainWindow::sendMessage, &scope,
             [&] (TxEvidence::TxRequest const& current) {request = current;});
    if (tune) ui->tuneButton->click ();
    else
      {
        ui->autoButton->click ();
        window_->guiUpdateAt (start.addSecs (-1)); // Arm Echo during the receive half of its cycle.
      }
    window_->guiUpdateAt (start);
    if (!waitUntil ([&] {return window_->m_rigState.ptt () && modulator->isActive ();},
                    "No PTT or audio.")) return false;
    if (mode == "JTTY"
        && !require (request.symbols_length == 1 && request.tr_period_s == window_->m_TRperiod,
                     "Tune must hold one tone for the mode period without a JTTY message.")) return false;
    // The scripted sink leaves the first 200 ms available, within Echo's first symbol.
    std::array<qint16, TX_SAMPLE_RATE / 5> pcm {};
    qint64 bytes = 0;
    QMetaObject::invokeMethod (modulator, [&] {
      bytes = modulator->read (reinterpret_cast<char *> (pcm.data ()), sizeof pcm);
    }, Qt::BlockingQueuedConnection);
    window_->on_stopTxButton_clicked ();
    if (!waitUntil (ready, "Radio did not stop.")) return false;
    window_->guiUpdateAt (start.addSecs (3));
    if (!require (request.mode == mode && request.tuning == tune && request.channel == AudioDevice::Mono
                  && bytes == sizeof pcm, "Expected a complete mono audio block.")) return false;
    if (mode == "Echo" && tune
        && !require (request.tone_spacing == 0., "Tune requested a precomputed Echo waveform.")) return false;
    if (!tune && option == ui->rbEchoCW)
      {
        auto const gap = std::search_n (pcm.begin (), pcm.end (), TX_SAMPLE_RATE / 100, 0);
        auto const keyed = [] (qint16 sample) {return sample > 0;};
        return require (std::any_of (pcm.begin (), gap, keyed) && std::any_of (gap, pcm.end (), keyed),
                        "Expected a key-up gap between the first two elements of K.");
      }
    int cycles = pcm.front () > 0;
    for (size_t i = 1; i < pcm.size (); ++i)
      if (pcm[i - 1] <= 0 && pcm[i] > 0) ++cycles;
    // K is symbol 21 at 10 Hz spacing. Each expected tone spans whole cycles in 200 ms.
    int const hz = tune ? (mode == "MSK144" ? 1000 : 1500) : 1710;
    return require (cycles * 5 == hz, QString {"Expected %1 Hz, measured %2 Hz."}.arg (hz).arg (cycles * 5));
  };
  for (auto * option : {ui->rbEchoMessage, ui->rbEchoCW, ui->rbFixedTone})
    {
      ui->actionEcho->trigger ();
      option->click ();
      ui->actionMSK144->trigger ();
      if (!transmit ("MSK144", option, true)) return false;
      if (option == ui->rbFixedTone) continue;
      ui->actionFT8->trigger ();
      if (!transmit ("FT8", option, true)) return false;
      ui->actionJTTY->trigger ();
      if (!transmit ("JTTY", option, true)) return false;
      ui->actionEcho->trigger ();
      if (!transmit ("Echo", option, true) || !transmit ("Echo", option, false)) return false;
    }
  return true;
}

bool OperatingBandApplicationTestController::spectrumGraphs ()
{
  auto * wide = window_->m_wideGraphDock;
  auto * fast = window_->m_fastGraphDock;
  auto * echo = window_->m_echoGraphDock;
  auto * ui = window_->ui.data ();
  auto * manager = window_->m_dockWorkspace->manager ();
  int wideHeight = 0;
  auto check = [&] (QString const& mode, bool floating) {
    scenario_ = mode + (floating ? " floating" : " docked");
    if (!floating && mode == "FT8" && wideHeight
        && !waitUntil ([&] {return wide->height () == wideHeight;}, "Wide Graph lost its splitter height.")) return false;
    return require (window_->m_mode == mode && window_->m_fastGraph->isVisible () == (mode == "MSK144")
                    && window_->m_wideGraph->isVisible () == (mode != "MSK144")
                    && window_->m_echoGraph->isVisible () == (mode == "Echo"),
                    "The visible graphs do not match the mode.")
      && require (wide->isInFloatingContainer () == floating && fast->isInFloatingContainer () == floating
                  && echo->isInFloatingContainer () == floating, "Graph placement changed.");
  };
  if (!check ("FT8", true)) return false;
  for (bool floating : {true, false})
    {
      if (!floating)
        {
          window_->resize (1346, 1200);
          ui->actionFast_Graph->trigger ();
          ui->actionEcho_Graph->trigger ();
          manager->addDockWidget (ads::TopDockWidgetArea, wide);
          manager->addDockWidget (ads::TopDockWidgetArea, fast);
          manager->addDockWidget (ads::BottomDockWidgetArea, echo);
          ui->actionFT8->trigger ();
          if (!check ("FT8", false)) return false;
          auto * area = wide->dockAreaWidget ();
          auto * splitter = qobject_cast<QSplitter *> (area->parentWidget ());
          if (!require (splitter && splitter->indexOf (area) >= 0, "Missing Wide Graph splitter.")) return false;
          auto sizes = splitter->sizes ();
          sizes[splitter->indexOf (area)] = 285;
          splitter->setSizes (sizes);
          wideHeight = wide->height ();
          if (!require (wideHeight > 0, "Wide Graph has no height.")) return false;
        }
      for (auto * action : {ui->actionMSK144, ui->actionFT8, ui->actionEcho, ui->actionFT8,
                            ui->actionMSK144, ui->actionEcho, ui->actionFT8})
        {
          action->trigger ();
          if (!check (action == ui->actionMSK144 ? "MSK144" : action == ui->actionEcho ? "Echo" : "FT8",
                      floating)) return false;
        }
    }
  auto * fastGain = fast->widget ()->findChild<QSlider *> ("gainSlider");
  auto * echoGain = echo->widget ()->findChild<QSlider *> ("gainSlider");
  if (!require (fastGain && echoGain, "Missing graph gain controls.")) return false;
  fastGain->setValue (9);
  echoGain->setValue (6);
  if (!require (window_->flushSettingsForBackup ()
                && window_->m_settings->value ("MainWindow/adsState").toByteArray () == manager->saveState (1)
                && window_->m_settings->value ("FastGraph/PlotGain").toInt () == 9
                && window_->m_settings->value ("EchoGraph/PlotGain").toInt () == 6,
                "Settings backup omitted the graph layout or controls.")) return false;
  ui->actionReset_Window_Layout->trigger ();
  if (!check ("FT8", true)) return false;
  ui->actionEcho->trigger ();
  manager->addDockWidget (ads::BottomDockWidgetArea, echo);
  echo->closeDockWidget ();
  if (!require (!window_->m_echoGraph->isVisible (), "Closing Echo Graph left the plot visible.")) return false;
  ui->actionReset_Window_Layout->trigger ();
  return check ("Echo", true);
}

bool OperatingBandApplicationTestController::run ()
{
  return setFrequency (14074000) && radioIqDial () && callRosterReception ()
    && filtering () && dialFrequencyControls () && queuedDialSteps ()
    && editorRequests () && rendering () && modeEntry () && mskModeExit ()
    && modalObservation () && transitions () && hopping () && reporting ()
    && rigFailureConfigurationsMenu ();
}

bool OperatingBandApplicationTestController::startupRxOffset ()
{
  scenario_ = "saved receive offset at startup";
  auto * ui = window_->ui.data ();
  auto const expected = rx_offset_mode_ == "FST4W" ? fst4w_center : qso_offset;
  auto const actual = window_->m_wideGraph->rxFreq ();
  return require (window_->m_mode == rx_offset_mode_ && !window_->m_monitoring,
                  "Startup did not restore the requested mode with Monitor stopped.")
    && require (ui->RxFreqSpinBox->value () == qso_offset
                && ui->sbFST4W_RxFreq->value () == fst4w_center
                && (rx_offset_mode_ == "FST4W" || ui->TxFreqSpinBox->value () == qso_offset),
                "Startup did not restore the saved audio controls.")
    && require (actual == expected,
                QString {"Wide Graph restored RX at %1 Hz; expected %2 Hz."}.arg (actual).arg (expected))
    && require (ui->sbFST4W_FTol->value () == 5,
                "Startup clamped the saved FST4W tolerance.");
}

bool OperatingBandApplicationTestController::rxOffsetTransitions ()
{
  scenario_ = "receive offsets on FST4W entry and exit";
  auto * ui = window_->ui.data ();
  auto * graph = window_->m_wideGraph.data ();
  ui->actionFST4W->trigger ();
  if (!require (window_->m_mode == "FST4W" && graph->rxFreq () == fst4w_center,
                "Entering FST4W did not select its saved receive center.")) return false;

  auto * plot = graph->findChild<CPlotter *> ("widePlot");
  if (!require (plot, "Cannot find the Wide Graph plot.")) return false;
  auto checkTolerance = [&] {
    auto const before = plot->grab ().toImage ();
    graph->setTol (ui->sbFST4W_FTol->value ());
    return require (plot->grab ().toImage () == before,
                    "The FST4W tolerance markers disagree with its tolerance control.");
  };
  if (!checkTolerance ()) return false;
  graph->setTol (100);
  auto const wideTolerance = plot->grab ().toImage ();
  graph->setTol (5);
  if (!require (plot->grab ().toImage () != wideTolerance,
                "The graph cannot distinguish narrow and wide tolerance markers.")) return false;

  ui->actionFST4->trigger ();
  if (!require (window_->m_mode == "FST4" && ui->sbFtol->value () == 20,
                "Entering FST4 did not select multi-decode tolerance.")) return false;
  ui->actionFST4W->trigger ();
  if (!require (window_->m_mode == "FST4W" && ui->sbFST4W_FTol->value () == 5,
                "Returning to FST4W lost its narrow tolerance.") || !checkTolerance ()) return false;
  window_->writeSettings ();
  window_->m_settings->beginGroup ("Common");
  auto const savedTolerance = window_->m_settings->value ("FST4W_FTol").toInt ();
  window_->m_settings->endGroup ();
  if (!require (savedTolerance == 5, "Saving after mode changes lost the FST4W tolerance.")) return false;

  ui->sbFST4W_RxFreq->setValue (edited_fst4w_center);
  if (!require (graph->rxFreq () == edited_fst4w_center,
                "Editing the FST4W center did not update the graph.")) return false;
  ui->RxFreqSpinBox->setValue (qso_offset + 100);
  if (!require (graph->rxFreq () == edited_fst4w_center,
                "The hidden QSO receive control moved the FST4W center.")) return false;
  ui->RxFreqSpinBox->setValue (qso_offset);

  Q_EMIT plot->setFreq1 (edited_fst4w_center, 1650);
  if (!require (ui->WSPRfreqSpinBox->value () == 1650
                && ui->RxFreqSpinBox->value () == qso_offset
                && ui->sbFST4W_RxFreq->value () == edited_fst4w_center
                && graph->rxFreq () == edited_fst4w_center,
                "FST4W waterfall TX selection changed a receive offset.")) return false;

  window_->monitor (false);
  graph->setRxFreq (qso_offset);
  ui->monitorButton->click ();
  if (!require (window_->m_monitoring && graph->rxFreq () == edited_fst4w_center,
                "Starting Monitor did not reapply the FST4W receive center.")) return false;
  window_->monitor (false);

  ui->actionFT8->trigger ();
  if (!require (window_->m_mode == "FT8"
                && ui->RxFreqSpinBox->value () == qso_offset && graph->rxFreq () == qso_offset,
                "Leaving FST4W did not reapply the unchanged FT8 receive offset.")) return false;
  if (!waitUntil ([&] {return ui->TxFreqSpinBox->value () == qso_offset;},
                  "The FT8 transmit offset did not finish restoring.")) return false;

  scenario_ = "receive and transmit offset copy controls";
  ui->TxFreqSpinBox->setValue (qso_offset + 100);
  ui->pbR2T->click ();
  if (!require (ui->TxFreqSpinBox->value () == qso_offset && graph->rxFreq () == qso_offset,
                "Copying RX to TX did not align the offsets.")) return false;
  ui->TxFreqSpinBox->setValue (qso_offset + 200);
  ui->pbT2R->click ();
  if (!require (ui->RxFreqSpinBox->value () == qso_offset + 200
                && graph->rxFreq () == qso_offset + 200,
                "Copying TX to RX did not update the receive control and graph.")) return false;

  window_->monitor (false);
  graph->setRxFreq (edited_fst4w_center);
  ui->monitorButton->click ();
  return require (window_->m_monitoring && graph->rxFreq () == qso_offset + 200,
                  "Starting Monitor did not reapply the FT8 receive offset.");
}

bool OperatingBandApplicationTestController::waitUntil (
  std::function<bool()> const& ready, QString const& failure)
{
  if (ready ()) return true;
  QEventLoop loop;
  QTimer poll;
  QTimer watchdog;
  poll.setInterval (5);
  watchdog.setSingleShot (true);
  connect (&poll, &QTimer::timeout, &loop, [&] {if (ready ()) loop.quit ();});
  connect (&watchdog, &QTimer::timeout, &loop, [&] {
    // A failed readback can leave the rig error dialog running its own event loop.
    if (window_->m_operatingFrequency.recoveryRequired () && window_->m_rigErrorMessageBox.isVisible ())
      window_->m_rigErrorMessageBox.done (0);
    loop.quit ();
  });
  poll.start ();
  watchdog.start (5000);
  loop.exec ();
  if (!ready ())
    {
      auto const state = window_->m_operatingFrequency.snapshot ();
      std::cerr << "Operating-band timeout: mode=" << window_->m_mode.toStdString ()
                << " rx=" << state.rx << " tx=" << state.tx << " correctedRx=" << state.correctedRx
                << " rig=" << window_->m_rigState.frequency () << " pending=" << state.pendingRx
                << '/' << state.pendingTx << " recovery=" << state.recoveryRequired
                << " monitor=" << window_->m_monitoring << std::endl;
    }
  return require (ready (), failure);
}

bool OperatingBandApplicationTestController::waitForFrequency (
  std::function<bool()> const& ready, QString const& failure)
{
  if (!window_->m_operatingFrequency.snapshot ().pendingRx) return waitUntil (ready, failure);

  // Queue one poll behind the dummy rig's command. Leave retries to the normal timer.
  if (!require (window_->m_config.poll_dummy_rig_for_test (),
                "Could not queue dummy radio readback.")) return false;
  return waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.recoveryRequired
      && state.establishedRxBasis == RigFrequency::Basis::Readback
      && window_->m_rigState.frequency () == state.correctedRx && ready ();
  }, failure);
}

// The dial as the Radio IQ window and the restore after a reopened radio handle it. The dummy radio
// has no IQ stream, so the functions behind the window are called directly.
bool OperatingBandApplicationTestController::radioIqDial ()
{
  scenario_ = "radio IQ dial";
  auto const settled = [this] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.pendingTx && !window_->m_modeEntries.active ();
  };

  // the wheel and a far click: inside the band, and never with Enable Tx left on
  window_->auto_tx_mode (true);
  if (!require (window_->m_auto, "Cannot arm Enable Tx.")) return false;
  if (!require (!window_->iqMoveDial (13900000.) && window_->m_operatingFrequency.rx () == 14074000 && window_->m_auto,
                "A move out of the band in use was not refused.")) return false;
  if (!require (window_->iqMoveDial (14079000.) && !window_->m_auto,
                "A move of the dial left Enable Tx on.")) return false;
  if (!waitForFrequency ([&] {return settled () && window_->m_operatingFrequency.rx () == 14079000;},
                         "The dial did not move inside the band.")) return false;

  if (!setFrequency (13995000)
      || !require (window_->iqMoveDial (14005000.), "The dial could not be moved into a band from outside.")
      || !waitForFrequency (settled, "The move into the band did not finish.")
      || !setFrequency (14079000)) return false;

  // a recovery that gives up keeps the dial and Monitor for the next connection
  QScopedValueRollback<bool> const no_dialog {window_->m_rigErrorDialogActive, true};
  bool const monitoring = window_->m_monitoring;
  {
    QScopedValueRollback<bool> const radio_iq {window_->m_iq_audio, true};
    window_->beginRigRestore (false);
    Q_EMIT window_->m_config.recovery_failed ("test");
  }
  if (!require (window_->m_resumeMonitorAfterRig && window_->m_resumeDial == 14079000
                && window_->m_resumeMonitorWanted == monitoring,
                "A recovery that gave up dropped what the next connection needs.")) return false;

  // a mode chosen while the restore waits brings its own dial, in the band that was in use and
  // not in the one the new connection starts on; also when the connection was lost with a dial
  // request unanswered, which blocks the requests made meanwhile
  if (!require (window_->requestBandChange (14080000, MainWindow::FrequencyRequestOrigin::Automatic)
                && window_->m_operatingFrequency.snapshot ().pendingRx, "Cannot leave a dial request unanswered.")) return false;
  window_->m_operatingFrequency.requireRecovery ();
  window_->m_resumeDial = 7074000;
  window_->m_resumeMonitorRigOnline = true;      // the dummy radio is online; no restore of it
  window_->ui->actionFT4->trigger ();
  if (!require (window_->m_mode == "FT4" && window_->m_operatingFrequency.snapshot ().pendingRx
                && window_->m_resumeDial == 7047500,
                "FT4 did not take its dial in the band to be restored, or the restore would undo it.")) return false;
  if (!waitUntil (settled, "The change to FT4 did not finish.")) return false;

  // Monitor turned on before the radio was back: the restore asks the new connection for its audio
  window_->monitor (true);
  int toggled {0};
  auto const counting = connect (window_->ui->monitorButton, &QAbstractButton::toggled, this, [&toggled] {++toggled;});
  window_->resumeMonitorAfterRigRestart ();
  disconnect (counting);
  if (!require (window_->m_monitoring && toggled == 2,
                "The restore left Monitor on without asking for the audio of the new connection.")) return false;
  // Monitor may have asked for its own last dial first; the restore then tries again after a second
  if (!waitForFrequency (settled, "The dial that Monitor asked for did not settle.")
      || !waitUntil ([&] {return !window_->m_resumeMonitorAfterRig && !window_->m_operatingFrequency.recoveryRequired ();},
                     "A dial request unanswered at the loss blocked the restore.")
      || !waitForFrequency ([&] {return settled () && window_->m_operatingFrequency.rx () == 7047500
                                && window_->m_rigState.frequency () == 7047500;},
                         "The radio did not get the restored dial.")) return false;
  window_->ui->actionFT8->trigger ();
  if (!waitForFrequency (settled, "The return to FT8 did not finish.")) return false;

  // a slot's Q65 result taken up from JT65, with the period unchanged (it is saved a second after
  // it was last set)
  auto const saved_period = window_->m_settings->value ("TRPeriod_Q65", 30);
  window_->ui->actionQ65->trigger ();
  window_->ui->sbTR->setValue (120);
  window_->ui->actionJT65->trigger ();
  if (!waitForFrequency (settled, "The change to JT65 did not finish.")) return false;
  if (!require (window_->ui->sbTR->value () == 120, "JT65 changed the period control.")) return false;
  IqHuntRun::Slot slot;
  slot.mode = IqHuntRun::Mode::Q65;
  slot.submode = 'F';
  slot.period_s = 120;
  window_->m_settings->setValue ("TRPeriod_Q65", 120);
  auto const dial = static_cast<double> (window_->m_operatingFrequency.rx ());
  int audio {0};
  window_->iqHuntSwitchTo (slot, dial + 1500., dial, &audio);
  ++window_->m_iqHuntPlaceSerial;                // the placement on the dial is not under test
  if (!require (window_->m_mode == "Q65" && window_->ui->sbSubmode->value () == 5,
                "A Q65-120F result did not set submode F.")) return false;
  window_->m_settings->setValue ("TRPeriod_Q65", saved_period);
  window_->ui->actionFT8->trigger ();
  if (!waitForFrequency (settled, "Leaving Q65 did not finish.")) return false;
  if (monitoring != window_->m_monitoring) window_->monitor (monitoring);
  return setFrequency (14074000);
}

bool OperatingBandApplicationTestController::setFrequency (Frequency frequency, bool band_selection)
{
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.pendingTx;
  }, "The preceding frequency operation did not finish before the next request.")) return false;
  bool const accepted = band_selection
    ? window_->requestBandChange (frequency, MainWindow::FrequencyRequestOrigin::User)
    : window_->requestNominalFrequencyChange (frequency, MainWindow::FrequencyRequestOrigin::User);
  if (!accepted)
    {
      auto const state = window_->m_operatingFrequency.snapshot ();
      std::cerr << "Operating-band request rejected: target=" << frequency
                << " selection=" << band_selection << " rx=" << state.rx << " tx=" << state.tx
                << " pending=" << state.pendingRx << '/' << state.pendingTx
                << " recovery=" << state.recoveryRequired << std::endl;
    }
  if (!require (accepted, "The frequency request was rejected.")) return false;
  return waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == frequency && !state.pendingRx && !state.pendingTx
      && (!window_->m_monitoring || window_->m_rigState.frequency () == state.correctedRx);
  }, "The accepted frequency did not become established.");
}

bool OperatingBandApplicationTestController::callRosterReception ()
{
  scenario_ = "Call Roster first open after live FT8 receptions";
  constexpr Frequency ft8Dial {14074000};
  constexpr Frequency alternateDial {14075000};
  auto * dxCall = window_->ui->dxCallEntry;
  if (!require (!window_->m_ActiveStationsWidget && window_->m_mode == "FT8"
                && !window_->m_config.quick_call () && dxCall->text ().isEmpty (),
                "The fixture did not start in FT8 with the roster closed and Quick Call off.")) return false;

  auto receive = [this] (QString const& utc, QString const& payload, bool replay = false) {
    QScopedValueRollback<bool> disk {window_->m_diskData, replay};
    QScopedValueRollback<bool> available {window_->m_dataAvailable, true};
    QScopedValueRollback<qint32> half_symbols {window_->m_ihsym,
      window_->m_mode == "FT8" ? window_->m_earlyDecode : window_->m_hsymStop};
    window_->m_freqNominalPeriod = window_->m_operatingFrequency.rx ();
    window_->m_currentBandPeriod = window_->nominalRxBand ();
    dec_data.params.newdat = true;
    dec_data.params.nagain = false;
    earlyDecodeKeys.clear ();
    window_->decode ();
    if (!require (backend_->activeRequest () && window_->activeDecodeOperatingContextMatchesCurrent (),
                  "The decoder did not start a request for the current operating context.")) return false;

    bool received {false};
    auto const processed = connect (window_, &MainWindow::decodedMessageProcessed, this,
      [&](QString const& message) {received |= message == payload;});
    auto const marker = window_->m_mode == "FT8" ? "~" : "+";
    deliverScriptedTestDecode (backend_, QString {"%1 -10  0.3 1500 %2  %3\n"}.arg (utc, marker, payload));
    completeScriptedTestDecode (backend_);
    auto const completed = waitUntil ([&] {
      return received && !backend_->activeRequest () && !window_->decoderBusy ();
    }, "The scripted decode and its completion did not reach the application.");
    disconnect (processed);
    earlyDecodeKeys.clear ();
    return completed;
  };

  if (!receive ("120000", "CQ W1AW FN31") || !receive ("120015", "CQ JA1ABC PM95")) return false;
  window_->ui->actionActiveStations->trigger ();
  auto * stations = window_->m_ActiveStationsWidget.data ();
  if (!require (stations && stations->callRoster (), "Active Stations did not open a Call Roster.")) return false;
  auto * roster = stations->callRoster ()->model ();
  auto const decodeId = [roster] (QString const& call) {
    auto const * entry = roster->entryForCall (call);
    return entry && entry->callable ? entry->decodeId : quint64 {};
  };
  if (!require (decodeId ("W1AW") && decodeId ("JA1ABC"),
                "First open lost stations received while the window was closed.")) return false;
  auto const * w1awEntry = roster->entryForCall ("W1AW");
  auto const * ja1Entry = roster->entryForCall ("JA1ABC");
  auto const expectedPoints = w1awEntry && w1awEntry->distanceKm >= 0
    ? ((w1awEntry->distanceKm / 500) + (w1awEntry->distanceKm > 500 * (w1awEntry->distanceKm / 500) ? 1 : 0) + 1)
    : -1;
  if (!require (w1awEntry && w1awEntry->distanceKm > 0 && w1awEntry->points == expectedPoints,
                "Call Roster ARRL Digi points did not match the 1 + ceil(km / 500) rule.")) return false;
  if (!require (ja1Entry && ja1Entry->state.isEmpty (),
                "Foreign station JA1ABC received a non-empty US state or sentinel.")) return false;

  scenario_ = "Call Roster retention across live decode boundaries and WAV replay";
  if (!receive ("120030", "CQ W9XYZ EN52")
      || !require (decodeId ("W1AW") && decodeId ("JA1ABC") && decodeId ("W9XYZ"),
                   "Starting another FT8 period erased prior roster rows.")) return false;
  auto const oldId = decodeId ("W1AW");
  auto const oldAge = roster->entryForCall ("W1AW")->lastHeardMs;
  if (!receive ("120045", "CQ W1AW FN32", true)
      || !receive ("120100", "CQ K8WNT EN82", true)
      || !require (decodeId ("W1AW") == oldId && roster->entryForCall ("W1AW")->lastHeardMs == oldAge
                   && !roster->entryForCall ("K8WNT"),
                   "A replay refreshed a live row or created a new station.")) return false;

  scenario_ = "Call Roster updates an existing station when decode rules change";
  auto& config = window_->m_config;
  auto const blacklist = QStringLiteral ("Blacklisted");
  auto const wasEnabled = config.builtin_decode_rules ().enabled (blacklist);
  if (!require (config.set_decode_rule_menu_switch (blacklist, false), "Could not disable the blacklist.")
      || !receive ("120115", "CQ JA2BAD PM85")) return false;
  auto const beforeRuleEdit = decodeId ("JA2BAD");
  if (!require (beforeRuleEdit && roster->entryForCall ("JA2BAD")->visibleByDecodeRules,
                "The blacklist fixture was not visible before changing its rule.")
      || !require (config.set_decode_rule_menu_switch (blacklist, true), "Could not enable the blacklist.")) return false;
  auto const * hidden = roster->entryForCall ("JA2BAD");
  if (!require (hidden && !hidden->visibleByDecodeRules && hidden->decodeId == beforeRuleEdit,
                "Applying the blacklist did not hide the already-received decode.")
      || !require (config.set_decode_rule_menu_switch (blacklist, false), "Could not remove the blacklist filter.")
      || !require (decodeId ("JA2BAD") == beforeRuleEdit && roster->entryForCall ("JA2BAD")->visibleByDecodeRules,
                   "Removing the blacklist filter did not restore the existing row.")
      || !require (config.set_decode_rule_menu_switch (blacklist, wasEnabled),
                   "Could not restore the preceding blacklist setting.")) return false;

  scenario_ = "Call Roster honors custom Hide from Band Activity decode rules";
  if (!receive ("120122", "CQ JA2HIDE PM85")) return false;
  auto const * hiddenByCustomRule = roster->entryForCall ("JA2HIDE");
  auto const visibleInProxy = [stations] (QString const& call) {
    auto const * proxy = stations->callRoster ()->proxyModel ();
    for (int r = 0; r < proxy->rowCount (); ++r)
      if (proxy->index (r, CallRosterModel::Call).data (CallRosterModel::CallRole).toString () == call) return true;
    return false;
  };
  if (!require (hiddenByCustomRule && !hiddenByCustomRule->visibleByDecodeRules && !visibleInProxy ("JA2HIDE"),
                "A custom Hide from Band Activity decode rule did not hide the station in Call Roster.")) return false;
  window_->ui->cbBypass->setChecked (true);
  if (!require (decodeId ("JA2HIDE") == hiddenByCustomRule->decodeId
                && roster->entryForCall ("JA2HIDE")->visibleByDecodeRules && visibleInProxy ("JA2HIDE"),
                "Enabling BP did not reveal a station hidden by a custom Decode Rule.")) return false;
  window_->ui->cbBypass->setChecked (false);
  if (!require (!roster->entryForCall ("JA2HIDE")->visibleByDecodeRules && !visibleInProxy ("JA2HIDE"),
                "Disabling BP did not re-hide a station hidden by a custom Decode Rule.")) return false;

  scenario_ = "Call Roster allows calling again after a directed final 73 and refreshes on ignore-list changes";
  if (!receive ("120124", "K1ABC W9XYZ 73")) return false;
  auto const * final73 = roster->entryForCall ("W9XYZ");
  if (!require (final73 && final73->directedToMe && !final73->readyToCall && final73->callable,
                "A directed final 73 was not kept callable in Call Roster.")) return false;
  stations->callRosterCallRequested ("W9XYZ", final73->decodeId, Qt::NoModifier);
  if (!require (dxCall->text () == "W9XYZ" && !window_->m_auto && !window_->m_rigState.ptt (),
                "Calling a station after a directed final 73 did not start a fresh QSO.")) return false;
  dxCall->clear ();
  auto const hideIgnoredKey = QStringLiteral ("HideIgnored");
  auto const wasHideIgnored = config.builtin_decode_rules ().enabled (hideIgnoredKey);
  if (!require (config.set_decode_rule_menu_switch (hideIgnoredKey, true), "Could not enable HideIgnored.")) return false;
  {
    QFile ignoreFile {window_->m_config.writeable_data_dir ().absoluteFilePath ("ignore.list")};
    if (!require (ignoreFile.open (QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate),
                  "Could not write ignore.list fixture.")) return false;
    ignoreFile.write ("JA1ABC,\n");
    ignoreFile.close ();
    window_->read_ignoreList ();
    if (!require (roster->entryForCall ("JA1ABC") && !roster->entryForCall ("JA1ABC")->visibleByDecodeRules,
                  "Updating ignore.list did not refresh retained Call Roster visibility.")) return false;
    ignoreFile.remove ();
    window_->read_ignoreList ();
    if (!require (roster->entryForCall ("JA1ABC") && roster->entryForCall ("JA1ABC")->visibleByDecodeRules,
                  "Clearing ignore.list did not restore retained Call Roster visibility.")) return false;
  }
  if (!require (config.set_decode_rule_menu_switch (hideIgnoredKey, wasHideIgnored),
                "Could not restore HideIgnored setting.")) return false;

  scenario_ = "Call Roster calling in the live operating context";
  {
    QScopedValueRollback<bool> replay {window_->m_diskData, true};
    stations->callRosterCallRequested ("W1AW", oldId, Qt::NoModifier);
    if (!require (dxCall->text ().isEmpty (), "A retained Call request prepared a QSO during replay.")) return false;
  }
  stations->callRosterCallRequested ("W1AW", oldId, Qt::NoModifier);
  if (!require (dxCall->text () == "W1AW" && !window_->m_auto && !window_->m_rigState.ptt (),
                "Call did not prepare the expected DX station with Quick Call off.")) return false;
  dxCall->clear ();
  if (!setFrequency (alternateDial)
      || !require (window_->operatingBand () == "20m" && !decodeId ("W1AW"),
                   "A same-band dial change retained a station from the old dial.")) return false;
  stations->callRosterCallRequested ("W1AW", oldId, Qt::NoModifier);
  if (!require (dxCall->text ().isEmpty () && window_->m_operatingFrequency.rx () == alternateDial,
                "An expired Call request used the old dial's decode.")) return false;

  scenario_ = "Call Roster rejects a decode after changing mode on the same dial";
  if (!receive ("120130", "CQ JA1ABC PM95")) return false;
  auto const oldModeId = decodeId ("JA1ABC");
  if (!require (oldModeId, "The roster did not recover after a valid decode at the new dial.")) return false;
  window_->set_mode ("FT4", ModeEntry::RetunePolicy::Preserve);
  if (!waitUntil ([&] {
    return window_->m_mode == "FT4" && !window_->m_modeEntries.active ()
      && !window_->m_pendingModeRetune.pending ();
  }, "FT4 mode entry did not complete.")
      || !require (window_->m_operatingFrequency.rx () == alternateDial && !decodeId ("JA1ABC"),
                   "Changing mode on the same dial retained the old mode's decode.")) return false;
  stations->callRosterCallRequested ("JA1ABC", oldModeId, Qt::NoModifier);
  if (!require (dxCall->text ().isEmpty (), "A Call request from the old mode changed the DX station.")) return false;
  if (!receive ("120145", "CQ W1AW FN31") || !receive ("120152", "CQ W9XYZ EN52")
      || !require (decodeId ("W1AW") && decodeId ("W9XYZ"),
                   "Starting another FT4 period erased prior roster rows.")) return false;

  window_->setCompanionOpen (window_->m_activeStationsDock, false);
  window_->m_ActiveStationsWidget.reset ();
  scenario_ = "ARRL Digi scores a corrected locator after opening Active Stations";
  {
    QScopedValueRollback<MainWindow::SpecOp> contest {window_->m_specOp, MainWindow::SpecOp::ARRL_DIGI};
    if (!receive ("120200", "CQ W6ABC CM87")) return false;
    auto const * cached = roster->entryForCall ("W6ABC");
    if (!require (cached && cached->points > 2 && window_->m_activeCall.value ("W6ABC").points == cached->points,
                  "The pre-open contest decode did not populate both point displays.")) return false;
    window_->ui->actionActiveStations->trigger ();
    auto * score = window_->m_ActiveStationsWidget->findChild<QLabel *> ("callRosterScore");
    if (!require (score && score->isVisible () && score->text () == "0",
                  "Opening the contest roster did not show the initial score.")) return false;
    if (!receive ("120207", "K1ABC W6ABC -10")) return false;
    auto const now = QDateTime::currentDateTimeUtc ();
    window_->acceptQSO (now, "W6ABC", "FN31", alternateDial, "FT4", "-10", "-10", {}, {}, {},
                        now, {}, "K1ABC", "FN42", {}, {}, {}, {}, {}, {},
                        "<call:5>W6ABC <gridsquare:4>FN31 <band:3>20m <mode:3>FT4");
    if (!require (window_->m_score == 2 && score->text () == "2",
                  "The logged FN31 grid did not replace the cached CM87 distance in the score.")) return false;
    window_->setCompanionOpen (window_->m_activeStationsDock, false);
    window_->m_ActiveStationsWidget.reset ();
  }
  window_->set_mode ("FT8", ModeEntry::RetunePolicy::Preserve);
  return setFrequency (ft8Dial);
}

bool OperatingBandApplicationTestController::filtering ()
{
  scenario_ = "mode and working-list changes";
  auto * frequencies = window_->m_config.frequencies ();
  auto * box = window_->ui->bandComboBox;
  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14074000, true)) return false;
  frequencies->frequency_list ({item (14074000, Modes::FT8), item (14079000, Modes::JT9),
                                item (14076000, Modes::JT65)});
  bool intermediate_retune = false;
  auto const frequency_connection = connect (&window_->m_config, &Configuration::frequency_result,
    this, [&] (RigFrequency::Result const& result) {
      if (result.request.path == RigFrequency::Path::Rx && result.request.target == 14079000)
        intermediate_retune = true;
    });
  window_->ui->actionJT65->trigger ();
  auto const settled = waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14076000 && !state.pendingRx && !state.pendingTx;
  }, "The JT65 mode change did not establish its working frequency.");
  disconnect (frequency_connection);
  if (!settled || !require (!intermediate_retune,
                            "JT65 setup issued an intermediate JT9 retune.")) return false;
  if (!require (window_->m_bandReportingTimer.interval () == int (600.0 * window_->m_TRperiod),
                "Mode-change effects ran before the target TR period was established.")) return false;
  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14074000, true)) return false;
  auto const before = window_->m_operatingFrequency.snapshot ();
  window_->ui->actionQ65->trigger ();
  if (!require (frequencies->best_working_frequency (Frequency {14074000}) == -1
                && box->currentText () == "20m" && window_->m_operatingFrequency.rx () == before.rx
                && window_->m_operatingFrequency.tx () == before.tx,
                "Q65 filtering selected an unrelated operating band or frequency.")) return false;
  window_->ui->actionFT8->trigger ();
  if (!waitUntil ([&] {return !window_->m_operatingFrequency.snapshot ().pendingRx;},
                   "Returning to FT8 did not settle.")) return false;
  if (!require (box->currentText () == "20m", "Returning to FT8 lost 20m.")) return false;

  frequencies->frequency_list ({item (14074000, Modes::FT8), item (2301065000, Modes::Q65)});
  window_->ui->actionQ65->trigger ();
  if (!require (frequencies->rowCount () == 1 && box->currentText () == "20m"
                && window_->m_operatingFrequency.rx () == 14074000,
                "The 13cm fallback row replaced the operating band.")) return false;
  frequencies->frequency_list ({});
  if (!require (box->currentText () == "20m", "An empty working list lost the operating band.")) return false;

  frequencies->frequency_list ({item (14074000, Modes::Q65, IARURegions::R1),
                                item (2301065000, Modes::Q65, IARURegions::R2)});
  frequencies->filter (IARURegions::R1, Modes::Q65, true);
  box->setCurrentIndex (frequencies->best_working_frequency (Frequency {14074000}));
  frequencies->filter (IARURegions::R2, Modes::Q65, true);
  if (!require (frequencies->rowCount () == 1 && box->currentText () == "20m",
                "Region filtering changed the operating-band label.")) return false;

  frequencies->frequency_list ({item (14074000, Modes::Q65), item (2301065000, Modes::Q65)});
  box->setCurrentIndex (frequencies->best_working_frequency (Frequency {14074000}));
  frequencies->setDynamicSortFilter (false);
  auto const expiry = QDateTime::currentDateTimeUtc ().addDays (-1).toString (Qt::ISODate);
  auto const expiry_index = frequencies->index (box->currentIndex (), Frequencies::end_time_column);
  if (!require (frequencies->setData (expiry_index, expiry)
                && frequencies->rowCount () == 2,
                "The expiry prerequisite was not staged before the refresh.")) return false;
  window_->invalidate_frequencies_filter ();
  frequencies->setDynamicSortFilter (true);
  if (!require (frequencies->rowCount () == 1 && box->currentText () == "20m"
                && window_->m_operatingFrequency.rx () == 14074000,
                "The production time-refresh handler changed the operating band.")) return false;

  window_->ui->actionEcho->trigger ();
  if (!require (box->currentText () == "20m" && window_->m_operatingFrequency.rx () == 14074000,
                "Echo mode selected an unrelated band.")) return false;
  if (!require (!window_->m_monitoring,
                "Echo returned with Monitor enabled when no working frequency matched.")) return false;
  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::enter (QString const& text, Frequency expected)
{
  auto * editor = window_->ui->bandComboBox->lineEdit ();
  editor->setFocus ();
  editor->selectAll ();
  for (auto const character : text) key (editor, 0, QString {character});
  key (editor, Qt::Key_Return);
  return waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    auto const band = window_->m_config.bands ()->find (expected);
    return state.rx == expected && !state.pendingRx && !state.pendingTx
      && window_->ui->bandComboBox->currentText () == (band.isEmpty () ? QString {"OOB"} : band);
  }, "Typed frequency entry did not settle at the accepted operating band.");
}

bool OperatingBandApplicationTestController::dialFrequencyControls ()
{
  scenario_ = "dial frequency wheel, click, and focus behavior";
  auto * ui = window_->ui.data ();
  auto * dial = ui->labDialFreq;

  if (!require (dial->focusPolicy () == Qt::WheelFocus
                && (dial->focusPolicy () & Qt::TabFocus) != 0
                && !dial->accessibleName ().isEmpty (),
                "Dial frequency label lost WheelFocus or keyboard/a11y metadata.")) return false;
  if (!require (ui->TxFreqSpinBox->focusPolicy () == Qt::WheelFocus
                && ui->bandComboBox->focusPolicy () == Qt::WheelFocus,
                "Wheel-capable main window controls lost Qt::WheelFocus.")) return false;

  auto expectFrequency = [&] (Frequency expected, QString const& message) {
    return waitForFrequency ([&] {
      return window_->m_operatingFrequency.rx () == expected
        && window_->m_rigState.frequency () == expected
        && !window_->m_operatingFrequency.snapshot ().pendingRx;
    }, message);
  };

  if (!setFrequency (14074000, true)) return false;

  window_->show ();
  window_->activateWindow ();
  QApplication::processEvents ();

  // Wheel tuning over labDialFreq must work even when another control has focus.
  ui->dxCallEntry->setFocus (Qt::TabFocusReason);
  QApplication::processEvents ();
  if (!require (QApplication::focusWidget () == ui->dxCallEntry && !dial->hasFocus (),
                "Precondition failed: dxCallEntry did not hold focus.")) return false;

  sendWheel (dial, {0, 120});
  if (!expectFrequency (14075000, "Vertical wheel-up over labDialFreq did not tune +1 kHz.")) return false;
  sendWheel (dial, {0, -120});
  if (!expectFrequency (14074000, "Vertical wheel-down over labDialFreq did not tune -1 kHz.")) return false;
  sendWheel (dial, {120, 0});
  if (!expectFrequency (14075000, "Horizontal wheel-up over labDialFreq did not tune +1 kHz.")) return false;
  sendWheel (dial, {5, -120});
  if (!expectFrequency (14074000, "Diagonal scroll down over labDialFreq did not follow dominant axis.")) return false;

  sendWheel (dial, {}, Qt::ScrollBegin);
  for (int i = 0; i < 11; ++i) sendWheel (dial, {0, 10}, Qt::ScrollUpdate);
  if (!require (window_->m_operatingFrequency.rx () == 14074000
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "A partial wheel detent changed the dial.")) return false;
  sendWheel (dial, {0, 10}, Qt::ScrollUpdate);
  sendWheel (dial, {0, 120}, Qt::ScrollMomentum);
  sendWheel (dial, {}, Qt::ScrollEnd);
  if (!expectFrequency (14075000, "One detent followed by momentum did not tune exactly 1 kHz.")) return false;
  sendWheel (dial, {0, 60}, Qt::ScrollBegin);
  sendWheel (dial, {}, Qt::ScrollEnd);
  sendWheel (dial, {0, 60}, Qt::ScrollBegin);
  sendWheel (dial, {}, Qt::ScrollEnd);
  if (!require (window_->m_operatingFrequency.rx () == 14075000,
                "Separate partial gestures combined into a dial step.")) return false;
  sendWheel (dial, {0, -240});
  if (!expectFrequency (14073000, "Two wheel detents in one event did not tune 2 kHz.")) return false;
  sendWheel (dial, {0, 120});
  if (!expectFrequency (14074000, "Wheel tuning did not return to the starting dial.")) return false;

  // Direct clicks and rapid double-clicks on labDialFreq step +/-1 kHz per click.
  sendMouse (dial, QEvent::MouseButtonPress, Qt::RightButton);
  if (!require (window_->m_operatingFrequency.snapshot ().pendingRx,
                "First right-click did not leave an outstanding RX request.")) return false;
  sendMouse (dial, QEvent::MouseButtonDblClick, Qt::RightButton);
  if (!expectFrequency (14076000, "Rapid second right-click on labDialFreq did not tune +1 kHz.")) return false;
  sendMouse (dial, QEvent::MouseButtonPress, Qt::LeftButton);
  if (!require (window_->m_operatingFrequency.snapshot ().pendingRx,
                "First left-click did not leave an outstanding RX request.")) return false;
  sendMouse (dial, QEvent::MouseButtonDblClick, Qt::LeftButton);
  if (!expectFrequency (14074000, "Rapid second left-click on labDialFreq did not tune -1 kHz.")) return false;

  if (!setFrequency (1500, true)) return false;
  sendMouse (dial, QEvent::MouseButtonPress, Qt::LeftButton);
  sendMouse (dial, QEvent::MouseButtonDblClick, Qt::LeftButton);
  if (!expectFrequency (500, "Double left-click crossed the dial's lower limit.")) return false;
  QKeyEvent down {QEvent::KeyPress, Qt::Key_F11, Qt::ControlModifier | Qt::ShiftModifier};
  QApplication::sendEvent (window_, &down);
  sendWheel (dial, {0, -120});
  if (!require (window_->m_operatingFrequency.rx () == 500
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "Keyboard or wheel tuning wrapped below zero.")) return false;
  if (!setFrequency (14074000, true)) return false;

  // Keyboard Tab navigation reaches labDialFreq, and events outside the label
  // neither tune the radio nor steal keyboard focus from it.
  dial->setFocus (Qt::TabFocusReason);
  QApplication::processEvents ();
  if (!require (QApplication::focusWidget () == dial && dial->hasFocus (),
                "labDialFreq could not receive keyboard Tab focus.")) return false;
  {
    QKeyEvent tab_forward {QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier};
    QApplication::sendEvent (dial, &tab_forward);
    QApplication::processEvents ();
    auto * next = QApplication::focusWidget ();
    if (!require (next && next != dial, "Tab did not advance focus past labDialFreq.")) return false;
    QKeyEvent tab_back {QEvent::KeyPress, Qt::Key_Backtab, Qt::ShiftModifier};
    QApplication::sendEvent (next, &tab_back);
    QApplication::processEvents ();
    if (!require (QApplication::focusWidget () == dial && dial->hasFocus (),
                  "Shift+Tab did not return keyboard focus to labDialFreq.")) return false;
  }
  sendWheel (window_, {0, 120});
  QApplication::processEvents ();
  if (!require (window_->m_operatingFrequency.rx () == 14074000
                && window_->m_rigState.frequency () == 14074000
                && QApplication::focusWidget () == dial
                && dial->hasFocus (),
                "Wheel event outside labDialFreq tuned the radio or cleared keyboard focus.")) return false;
  sendMouse (window_, QEvent::MouseButtonPress, Qt::LeftButton);
  QApplication::processEvents ();
  if (!require (window_->m_operatingFrequency.rx () == 14074000
                && window_->m_rigState.frequency () == 14074000
                && QApplication::focusWidget () == dial
                && dial->hasFocus (),
                "Click outside labDialFreq tuned the radio or cleared keyboard focus.")) return false;

  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::queuedDialSteps ()
{
  using namespace RigFrequency;
  auto * ui = window_->ui.data ();
  auto& frequency = window_->m_operatingFrequency;
  Request held;
  auto queueStep = [&] {
    if (!setFrequency (14074000, true)) return false;
    if (!require (frequency.requestNominal (14075000, [&] (Request const& request) {
          held = request;
          return true;
        }) && frequency.snapshot ().pendingRx, "Could not hold the first RX request.")) return false;
    sendMouse (ui->labDialFreq, QEvent::MouseButtonPress, Qt::RightButton);
    return require (window_->m_queuedDialStep && window_->m_queuedDialStep->target == 14076000,
                    "The second dial step was not queued.");
  };
  auto complete = [&] {
    Q_EMIT window_->m_config.frequency_result ({held, Outcome::Established, Basis::Readback, held.target});
  };

  scenario_ = "dial step across CAT retry";
  if (!queueStep ()) return false;
  Result deferred {held, Outcome::Deferred, Basis::Retained, 0};
  deferred.retry = true;
  Q_EMIT window_->m_config.frequency_result (deferred);
  sendWheel (ui->labDialFreq, {0, 120});
  if (!require (frequency.rx () == 14075000, "The wheel bypassed the outstanding retry.")) return false;
  complete ();
  if (!waitUntil ([&] {
    return frequency.rx () == 14077000 && !frequency.snapshot ().pendingRx
      && window_->m_rigState.frequency () == 14077000;
  }, "CAT retry lost a queued dial step.")) return false;

  scenario_ = "Monitor stopped with a pending dial step";
  if (!queueStep ()) return false;
  ui->monitorButton->click ();
  if (!require (!window_->m_monitoring, "Monitor did not stop.")) return false;
  complete ();
  if (!require (!window_->m_monitoring && frequency.rx () == 14075000,
                "A queued dial step restarted Monitor or retuned the radio.")) return false;

  scenario_ = "Tune started with a pending dial step";
  if (!queueStep ()) return false;
  {
    QScopedValueRollback<bool> tuning {window_->m_tune, true};
    window_->statusBar ()->clearMessage ();
    complete ();
    if (!require (frequency.rx () == 14075000
                  && !window_->statusBar ()->currentMessage ().contains ("Stop transmitting"),
                  "A delayed dial step retuned or warned while tuning.")) return false;
  }

  scenario_ = "rig Tune started with a pending dial step";
  if (!queueStep ()) return false;
  if (!require (window_->m_config.radio_mode_ready (), "Rig mode was not ready for Tune.")) return false;
  window_->m_pendingRigTune = true;
  window_->startPendingRigTune ();
  bool const rigTuneStarted = window_->rigTuneTimer.isActive ();
  bool const stepCancelled = !window_->m_queuedDialStep;
  window_->cancelRigTune ();
  if (!require (rigTuneStarted, "Rig Tune did not start.")) return false;
  complete ();
  if (!require (stepCancelled && frequency.rx () == 14075000,
                "Rig Tune did not cancel the queued dial step.")) return false;

  scenario_ = "mode change with a pending dial step";
  if (!queueStep ()) return false;
  ui->actionFT4->trigger ();
  if (!require (window_->m_pendingModeRetune.pending (), "FT4 did not wait for RX.")) return false;
  complete ();
  if (!waitUntil ([&] {
    return frequency.rx () == 14080000 && !frequency.snapshot ().pendingRx
      && window_->m_rigState.frequency () == 14080000;
  }, "An older dial step displaced the FT4 working frequency.")) return false;
  ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::editorRequests ()
{
  scenario_ = "dropdown and typed requests";
  auto * frequencies = window_->m_config.frequencies ();
  auto * box = window_->ui->bandComboBox;
  auto const has_out_of_band_colors = [box] {
    auto const palette = box->lineEdit ()->palette ();
    auto const colors = Theme::colors (Theme::State::OutOfBand);
    return palette.color (QPalette::Base) == colors.background
      && palette.color (QPalette::Text) == colors.foreground;
  };
  frequencies->frequency_list ({item (7074000, Modes::FT8), item (14074000, Modes::FT8)});
  auto activate = [&] (int row) {
    box->setCurrentIndex (row);
    return QMetaObject::invokeMethod (box, "activated", Qt::DirectConnection, Q_ARG (int, row));
  };
  auto const row20 = frequencies->best_working_frequency (Frequency {14074000});
  box->setCurrentIndex (row20);
  if (!setFrequency (14081000)) return false;
  if (!require (box->currentIndex () == row20 && activate (row20),
                "Cannot activate the already-selected working row.")) return false;
  if (!waitForFrequency ([&] {
    return window_->m_operatingFrequency.rx () == 14074000
      && !window_->m_operatingFrequency.snapshot ().pendingRx;
  }, "Activating the selected row did not request its frequency.")) return false;

  if (!enter ("7.074", 7074000) || !enter ("20m", 14074000)
      || !enter ("080k", 14080000) || !enter ("23cm", 14080000)) return false;
  if (!require (!has_out_of_band_colors (),
                "An unresolved band submission retained its error style after restoration.")) return false;
  {
    QScopedValueRollback<bool> tuning {window_->m_tune, true};
    if (!require (activate (frequencies->best_working_frequency (Frequency {7074000}))
                  && window_->m_operatingFrequency.rx () == 14080000
                  && box->currentText () == "20m",
                  "Rejected dropdown activation changed operating state or left its candidate label.")) return false;
    if (!enter ("7.074", 14080000)) return false;
  }
  if (!enter ("15.000", 15000000)) return false;
  if (!require (has_out_of_band_colors (),
                "Accepted OOB input lacks its warning style.")) return false;
  frequencies->filter (IARURegions::ALL, Modes::Q65, true);
  if (!require (box->currentText () == "OOB" && has_out_of_band_colors (),
                "Refiltering removed the OOB text or style.")) return false;
  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  window_->monitor (false);
  {
    QScopedValueRollback<bool> tci_audio {window_->m_tci_audio, true};
    QScopedValueRollback<bool> initial_error {window_->m_first_error, true};
    if (!require (window_->operatingBand ().isEmpty (), "Test expected an OOB dial before TCI monitoring.")) return false;
    if (!require (!window_->m_config.transceiver_audio_commanded (),
                  "TCI audio was already on before the monitor start.")) return false;
    window_->monitor (true);
    if (!require (window_->m_first_error, "TCI monitor start at an OOB dial reported a rig failure.")) return false;
    if (!require (window_->m_config.transceiver_audio_commanded (),
                  "TCI monitor start at an OOB dial did not turn audio on.")) return false;
    window_->monitor (false);
    if (!require (window_->m_first_error, "TCI monitor stop at an OOB dial reported a rig failure.")) return false;
    if (!require (!window_->m_config.transceiver_audio_commanded (),
                  "TCI monitor stop at an OOB dial did not turn audio off.")) return false;
    if (!require (window_->operatingBand ().isEmpty ()
                  && window_->requestBandChange (14074000, MainWindow::FrequencyRequestOrigin::User)
                  && window_->m_operatingFrequency.rx () == 14074000 && window_->m_monitoring
                  && window_->m_first_error && !window_->m_operatingFrequency.recoveryRequired (),
                  "Starting TCI monitoring used the previous OOB band instead of the accepted target.")) return false;
  }
  if (!waitForFrequency ([&] {return !window_->m_operatingFrequency.snapshot ().pendingRx;},
                          "The TCI OOB-to-valid request did not settle.")) return false;
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::rendering ()
{
  scenario_ = "rendering has no operational effects";
  window_->ui->actionMSK144->trigger ();
  if (!setFrequency (14074000)) return false;
  window_->ui->actionBand_Buttons->setChecked (true);
  window_->m_msk144basefreq = 50000000;
  window_->m_freqNominalPeriod = 7074000;
  m_displayBand = true;
  no_decodes_to_UDP = false;
  auto const interval = window_->m_bandReportingTimer.interval ();
  auto const active = window_->m_bandReportingTimer.isActive ();
  auto const remembered = window_->m_operatingFrequency.remembered ();
  auto const powers = window_->m_pwrBandTxMemory;
  auto const tune_powers = window_->m_pwrBandTuneMemory;
  auto const monitoring = window_->m_monitoring;
  window_->startWaitRetry (true, 60000, QDateTime::currentDateTimeUtc ());
  if (!require (bool (window_->m_waitReplyAttempt), "Cannot establish the Wait retry sentinel.")) return false;
  window_->m_waitReplyAttempt->band = "40m";

  auto * editor = window_->ui->bandComboBox->lineEdit ();
  editor->setFocus ();
  editor->selectAll ();
  key (editor, 0, "1");
  key (editor, 0, "4");
  key (editor, 0, ".");
  auto const draft = editor->text ();
  for (int i = 0; i != 4; ++i) window_->displayDialFrequency ();
  if (!require (editor->text () == draft && window_->m_msk144basefreq == 50000000
                && window_->m_freqNominalPeriod == 7074000 && m_displayBand && !no_decodes_to_UDP
                && window_->m_bandReportingTimer.interval () == interval
                && window_->m_bandReportingTimer.isActive () == active
                && window_->m_operatingFrequency.remembered () == remembered
                && window_->m_pwrBandTxMemory == powers && window_->m_pwrBandTuneMemory == tune_powers
                && window_->m_monitoring == monitoring && window_->m_waitReplyAttempt
                && window_->stopWRTimer.isActive (),
                "Rendering modified a draft, Wait retry, frequency state, suppression, or band memory.")) return false;
  window_->cancelWaitRetry (true);
  window_->updateBandEditor (true);
  window_->ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::modeEntry ()
{
  scenario_ = "mode-entry frequency commitment";
  auto * frequencies = window_->m_config.frequencies ();
  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14074000, true)) return false;
  scenario_ = "JTTY shared audio offsets on mode entry";
  auto const saved_tx = window_->m_settings->value ("TxFreq_old", 1500);
  auto const saved_rx = window_->m_settings->value ("RxFreq_old", 1500);
  {
    // Seeding controls must not enqueue delayed writes over the saved entry values.
    QSignalBlocker const tx {window_->ui->TxFreqSpinBox};
    QSignalBlocker const tx_copy {window_->ui->TxFreqSpinBox_2};
    QSignalBlocker const rx {window_->ui->RxFreqSpinBox};
    QSignalBlocker const rx_copy {window_->ui->RxFreqSpinBox_2};
    window_->ui->TxFreqSpinBox->setValue (900);
    window_->ui->TxFreqSpinBox_2->setValue (900);
    window_->ui->RxFreqSpinBox->setValue (1100);
    window_->ui->RxFreqSpinBox_2->setValue (1100);
  }
  window_->m_settings->setValue ("TxFreq_old", 1200);
  window_->m_settings->setValue ("RxFreq_old", 1700);
  window_->ui->actionJTTY->trigger ();
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return window_->m_mode == "JTTY" && !window_->m_modeEntries.active ()
      && !state.pendingRx && !state.pendingTx
      && window_->ui->TxFreqSpinBox->value () == 1200
      && window_->ui->TxFreqSpinBox_2->value () == 1200
      && window_->ui->RxFreqSpinBox->value () == 1700
      && window_->ui->RxFreqSpinBox_2->value () == 1700;
  }, "JTTY entry did not restore the shared audio controls through its refresh callback.")) return false;
  window_->ui->TxFreqSpinBox->setValue (1300);
  window_->ui->RxFreqSpinBox->setValue (1800);
  auto const jtty_frequency = window_->m_operatingFrequency.rx ();
  window_->set_mode ("JTTY", ModeEntry::RetunePolicy::Preserve);
  if (!require (window_->m_mode == "JTTY" && window_->m_operatingFrequency.rx () == jtty_frequency
                && window_->ui->TxFreqSpinBox->value () == 1300
                && window_->ui->TxFreqSpinBox_2->value () == 1300
                && window_->ui->RxFreqSpinBox->value () == 1800
                && window_->ui->RxFreqSpinBox_2->value () == 1800,
                "Same-mode JTTY reconfiguration replaced the current shared audio offsets.")) return false;
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.pendingTx && !window_->m_modeEntries.active ();
  }, "JTTY reconfiguration did not settle before leaving the mode.")) return false;
  window_->m_settings->setValue ("TxFreq_old", saved_tx);
  window_->m_settings->setValue ("RxFreq_old", saved_rx);
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14074000, true)) return false;
  scenario_ = "mode-entry frequency commitment";
  window_->monitor (false);
  window_->m_operatingFrequency = OperatingFrequency {144174000};
  window_->ui->actionEcho->trigger ();
  if (!require (window_->m_pendingModeRetune.pending () && !window_->m_monitoring,
                "Echo entry did not retain its request while the RX frequency was unavailable.")) return false;
  Q_EMIT window_->m_config.frequency_observation (
    {window_->m_config.frequency_generation (), 0, RigFrequency::Path::Rx,
     0, RigFrequency::Basis::Readback, {}});
  if (!require (window_->m_pendingModeRetune.pending () && !window_->m_operatingFrequency.rx (),
                "An unavailable RX observation consumed the pending mode-entry request.")) return false;
  Q_EMIT window_->m_config.frequency_observation (
    {window_->m_config.frequency_generation (), 0, RigFrequency::Path::Rx,
     144174000, RigFrequency::Basis::Readback, {}});
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 144120000 && !state.pendingRx && !state.pendingTx
      && !window_->m_pendingModeRetune.pending ();
  }, "Usable RX evidence did not resume the pending Echo working-frequency request.")) return false;
  if (!require (!window_->m_monitoring, "Readiness resumed Echo with Monitor enabled.")) return false;
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (144174000, true)) return false;
  window_->ui->actionEcho->trigger ();
  if (!require (!window_->m_monitoring && !window_->ui->monitorButton->isChecked (),
                "Same-band Echo entry returned with Monitor enabled.")) return false;
  if (!require (!DockWorkspace::isHidden (window_->m_wideGraphDock) && DockWorkspace::isHidden (window_->m_fastGraphDock)
                && !DockWorkspace::isHidden (window_->m_echoGraphDock),
                "Echo entry did not show its wide and supplemental spectrum graphs.")) return false;
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 144120000 && !state.pendingRx && !state.pendingTx;
  }, "Echo did not establish its final working frequency.")) return false;
  if (!require (!window_->m_monitoring && window_->ui->bandComboBox->currentText () == "2m",
                "Completing Echo's retune restarted Monitor or lost the band.")) return false;
  window_->monitor (true);
  if (!require (window_->m_monitoring, "Cannot start Echo monitoring before an external band change.")) return false;
  Q_EMIT window_->m_config.frequency_observation (
    {window_->m_config.frequency_generation (), 0, RigFrequency::Path::Rx,
     50200000, RigFrequency::Basis::Readback, {}});
  if (!require (!window_->m_monitoring && window_->processedOperatingBand () == "6m",
                "An external Echo band change did not stop Monitor.")) return false;

  window_->ui->actionFT8->trigger ();
  if (!require (!DockWorkspace::isHidden (window_->m_wideGraphDock) && DockWorkspace::isHidden (window_->m_fastGraphDock)
                && DockWorkspace::isHidden (window_->m_echoGraphDock),
                "Leaving Echo did not restore the wide graph and hide the supplemental graph.")) return false;
  if (!require (window_->m_config.enable_VHF_features (), "Submode restore needs the VHF features.")) return false;
  auto const saved_jt9_submode = window_->m_settings->value ("SubMode", 0);
  auto const saved_jt65_submode = window_->m_settings->value ("SubMode_JT65", 0);
  window_->m_settings->setValue ("SubMode", 1);
  window_->m_settings->setValue ("SubMode_JT65", 0);
  for (auto const& mode : {QStringLiteral ("FreqCal"), QStringLiteral ("JT65")})
    {
      // Start from submode A so that restoring the saved submode emits valueChanged.
      window_->ui->actionFT8->trigger ();
      window_->ui->sbSubmode->setValue (0);
      (mode == "FreqCal" ? window_->ui->actionFreqCal : window_->ui->actionJT65)->trigger ();
      if (!waitUntil ([&] {return !window_->m_modeEntries.active ();},
                      "A mode entry with a saved JT9 submode did not finish.")) return false;
      if (!require (mode == window_->m_mode,
                    "Entering " + mode + " with saved JT9 submode B ended in another mode.")) return false;
      if (mode == "FreqCal" && !require (1 == window_->ui->sbSubmode->value (),
                                         "FreqCal entry did not restore the saved JT9 submode.")) return false;
    }
  window_->m_settings->setValue ("SubMode", saved_jt9_submode);
  window_->m_settings->setValue ("SubMode_JT65", saved_jt65_submode);
  window_->ui->actionFT8->trigger ();
  window_->ui->sbSubmode->setValue (0);

  frequencies->frequency_list ({item (10000000, Modes::FreqCal), item (15000000, Modes::FreqCal)});
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  window_->ui->RxFreqSpinBox->setValue (1500);
  window_->ui->actionFreqCal->trigger ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not start at the first reference despite being near the later reference.")) return false;
  if (!require (window_->ui->RxFreqSpinBox->value () == 1500
                && window_->m_frequency_list_fcal_iter != frequencies->end ()
                && window_->m_frequency_list_fcal_iter->frequency_ == 10000000,
                "FreqCal's iterator or audio control disagrees with its initial reference.")) return false;
  window_->freqCalStep ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14998500 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not step from its initial reference to the second reference.")) return false;
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  window_->ui->RxFreqSpinBox->setValue (1700);
  window_->ui->actionFreqCal->trigger ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal's initial reference depended on the prior audio control value.")) return false;
  if (!require (window_->ui->RxFreqSpinBox->value () == 1500,
                "Normal FreqCal entry retained the prior mode's audio offset.")) return false;
  window_->ui->RxFreqSpinBox->setValue (1700);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998300 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not establish the changed audio reference.")) return false;
  window_->set_mode ("FreqCal", ModeEntry::RetunePolicy::Preserve);
  if (!require (window_->ui->RxFreqSpinBox->value () == 1700
                && window_->m_operatingFrequency.rx () == 9998300,
                "Preserving FreqCal changed its dial/audio reference pair.")) return false;
  window_->freqCalStep ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14998300 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not advance to the reference that will be removed.")) return false;
  frequencies->frequency_list ({item (10000000, Modes::FreqCal)});
  window_->set_mode ("FreqCal", ModeEntry::RetunePolicy::Preserve);
  if (!require (window_->ui->RxFreqSpinBox->value () == 1700
                && window_->m_operatingFrequency.rx () == 14998300
                && window_->m_frequency_list_fcal_iter == frequencies->end (),
                "Preserving FreqCal retained a removed reference or changed its dial/audio pair.")) return false;
  window_->ui->RxFreqSpinBox->setValue (1800);
  if (!require (window_->m_operatingFrequency.rx () == 14998300
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "Editing FreqCal audio retuned through a removed reference.")) return false;
  window_->freqCalStep ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998200 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not safely resume at the remaining reference after the list shrank.")) return false;

  frequencies->frequency_list ({item (10000000, Modes::FreqCal), item (15000000, Modes::FreqCal)});
  auto const monitoring_before_reference = window_->m_monitoring;
  window_->ui->RxFreqSpinBox->setValue (1000);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not settle after the audio change before choosing a reference.")) return false;
  int reference_row = -1;
  for (int row = 0; row < frequencies->rowCount () && reference_row < 0; ++row)
    {
      Frequency frequency;
      if (window_->workingFrequencyAt (row, frequency) && frequency == 15000000) reference_row = row;
    }
  if (!require (reference_row >= 0, "The FreqCal fixture lost its 15 MHz reference row.")) return false;
  window_->on_bandComboBox_activated (reference_row);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14999000 && !state.pendingRx && !state.pendingTx;
  }, "Choosing a FreqCal reference did not put it at the Rx audio frequency.")) return false;
  if (!require (window_->m_frequency_list_fcal_iter != frequencies->end ()
                && window_->m_frequency_list_fcal_iter->frequency_ == 15000000,
                "Choosing a FreqCal reference left the calibration position elsewhere.")) return false;
  window_->freqCalStep ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9999000 && !state.pendingRx && !state.pendingTx;
  }, "The calibration cycle did not continue from the chosen FreqCal reference.")) return false;
  window_->on_bandComboBox_activated (reference_row);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14999000 && !state.pendingRx && !state.pendingTx;
  }, "Choosing the FreqCal reference again did not put it at the Rx audio frequency.")) return false;
  window_->ui->RxFreqSpinBox->setValue (1200);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14998800 && !state.pendingRx && !state.pendingTx;
  }, "A FreqCal audio change after choosing a reference did not keep that reference.")) return false;
  window_->ui->RxFreqSpinBox->setValue (1000);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14999000 && !state.pendingRx && !state.pendingTx
      && window_->m_rigState.frequency () == state.correctedRx;
  }, "FreqCal did not return to the 1000 Hz audio reference.")) return false;
  if (!setFrequency (window_->m_operatingFrequency.rx () + 1000, true)) return false;
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 15000000 && !state.pendingRx && !state.pendingTx;
  }, "A 1 kHz FreqCal dial step onto a reference frequency was not a plain step.")) return false;
  window_->monitor (false);
  window_->ui->monitorButton->click ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return window_->m_monitoring && state.rx == 15000000 && !state.pendingRx && !state.pendingTx;
  }, "Restarting Monitor pulled a FreqCal dial set to a reference frequency back to reference - Rx.")) return false;
  if (!monitoring_before_reference) window_->monitor (false);

  auto const empty_list_frequency = window_->m_operatingFrequency.rx ();
  frequencies->frequency_list ({});
  window_->ui->actionFreqCal->trigger ();
  if (!require (window_->m_frequency_list_fcal_iter == frequencies->end ()
                && window_->m_operatingFrequency.rx () == empty_list_frequency
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "FreqCal entry fabricated a target for an empty reference list.")) return false;
  window_->freqCalStep ();
  window_->ui->RxFreqSpinBox->setValue (1600);
  if (!require (window_->m_frequency_list_fcal_iter == frequencies->end ()
                && window_->m_operatingFrequency.rx () == empty_list_frequency
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "An empty FreqCal reference list allowed an invalid step or audio retune.")) return false;

  // The "None" radio reports no ranges, so nothing is out of range until a test sets them.
  frequencies->frequency_list ({item (100000, Modes::FreqCal), item (10000000, Modes::FreqCal),
                                item (15000000, Modes::FreqCal)});
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  if (!require (!window_->m_config.rig_ranges_pending ()
                && !window_->m_config.rig_cannot_tune (98500)
                && !window_->m_config.rig_cannot_tune (9998500),
                "The None radio reported ranges, or its ranges were still pending.")) return false;
  // Lower edge 150 kHz, so a 100 kHz reference is out of range.
  window_->m_config.set_rig_tuning_ranges_for_test ({{150000, 1500000000}});
  if (!require (window_->m_config.rig_cannot_tune (98500)
                && !window_->m_config.rig_cannot_tune (9998500)
                && window_->m_config.rig_cannot_tune (1600000000),
                "The set ranges did not reach the FreqCal checks.")) return false;
  window_->ui->actionFreqCal->trigger ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal entry did not skip the reference the radio cannot tune.")) return false;
  if (!require (window_->m_frequency_list_fcal_iter != frequencies->end ()
                && window_->m_frequency_list_fcal_iter->frequency_ == 10000000
                && window_->statusBar ()->currentMessage ().contains ("10.000 MHz"),
                "FreqCal did not name the first reference the radio can tune.")) return false;
  window_->freqCalStep ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 14998500 && !state.pendingRx && !state.pendingTx
      && window_->m_frequency_list_fcal_iter != frequencies->end ()
      && window_->m_frequency_list_fcal_iter->frequency_ == 15000000;
  }, "FreqCal did not step to the second tunable reference.")) return false;
  window_->freqCalStep ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx
      && window_->m_frequency_list_fcal_iter != frequencies->end ()
      && window_->m_frequency_list_fcal_iter->frequency_ == 10000000;
  }, "The FreqCal cycle did not wrap past the reference the radio cannot tune.")) return false;

  frequencies->frequency_list ({item (100000, Modes::FreqCal), item (120000, Modes::FreqCal)});
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  window_->statusBar ()->clearMessage ();
  window_->ui->actionFreqCal->trigger ();
  if (!require (window_->m_frequency_list_fcal_iter == frequencies->end ()
                && window_->m_operatingFrequency.rx () == 14998500
                && !window_->m_operatingFrequency.snapshot ().pendingRx
                && window_->statusBar ()->currentMessage ().startsWith ("No FreqCal reference"),
                "FreqCal entry requested a frequency when the radio can tune no reference.")) return false;
  window_->statusBar ()->clearMessage ();
  window_->freqCalStep ();
  if (!require (window_->m_frequency_list_fcal_iter == frequencies->end ()
                && window_->m_operatingFrequency.rx () == 14998500
                && !window_->m_operatingFrequency.snapshot ().pendingRx
                && window_->statusBar ()->currentMessage ().startsWith ("No FreqCal reference"),
                "The FreqCal cycle requested a reference the radio cannot tune.")) return false;

  // 151.6 kHz - 1500 Hz is in range; with Rx 1700 Hz the dial would fall below 150 kHz.
  frequencies->frequency_list ({item (151600, Modes::FreqCal), item (10000000, Modes::FreqCal)});
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  window_->ui->actionFreqCal->trigger ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 150100 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal did not start at a reference just inside the radio's range.")) return false;
  window_->ui->RxFreqSpinBox->setValue (1700);
  if (!require (window_->m_operatingFrequency.rx () == 150100
                && !window_->m_operatingFrequency.snapshot ().pendingRx
                && window_->ui->RxFreqSpinBox->value () == 1500
                && window_->ui->RxFreqSpinBox_2->value () == 1500,
                "An Rx change that leaves the radio's range retuned or left Rx out of step.")) return false;

  // The "Ignore range" box (FreqCal only) lets FreqCal use references below the range.
  frequencies->frequency_list ({item (100000, Modes::FreqCal), item (10000000, Modes::FreqCal)});
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  if (!require (window_->ui->freqcal_range_check_box->isHidden (),
                "The Ignore range box is visible outside FreqCal.")) return false;
  window_->ui->actionFreqCal->trigger ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx;
  }, "FreqCal entry did not skip the reference below the range before Ignore range is ticked.")) return false;
  if (!require (!window_->ui->freqcal_range_check_box->isHidden ()
                && !window_->ui->freqcal_range_check_box->isChecked ()
                && !window_->m_config.rig_range_override (),
                "The Ignore range box is not shown unchecked in FreqCal.")) return false;
  window_->statusBar ()->clearMessage ();
  window_->ui->freqcal_range_check_box->setChecked (true);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 98500 && !state.pendingRx && !state.pendingTx;
  }, "Ticking Ignore range did not restart FreqCal at the first reference.")) return false;
  if (!require (window_->m_config.rig_range_override ()
                && window_->m_frequency_list_fcal_iter != frequencies->end ()
                && window_->m_frequency_list_fcal_iter->frequency_ == 100000
                && !window_->statusBar ()->currentMessage ().contains ("radio's range"),
                "Ignore range did not select the first reference quietly.")) return false;
  window_->ui->freqcal_range_check_box->setChecked (false);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx
      && window_->m_frequency_list_fcal_iter != frequencies->end ()
      && window_->m_frequency_list_fcal_iter->frequency_ == 10000000;
  }, "Unticking Ignore range did not return FreqCal to the first reference in range.")) return false;
  if (!require (!window_->m_config.rig_range_override (),
                "Clearing Ignore range did not turn the override off.")) return false;

  // A saved "Ignore range" is shown checked on FreqCal entry and honoured there.
  window_->m_config.set_rig_range_override (true);
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14998500)) return false;
  window_->ui->actionFreqCal->trigger ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 98500 && !state.pendingRx && !state.pendingTx;
  }, "A saved Ignore range was not honoured on FreqCal entry.")) return false;
  if (!require (window_->ui->freqcal_range_check_box->isChecked (),
                "A saved Ignore range was not shown checked in FreqCal.")) return false;
  window_->ui->freqcal_range_check_box->setChecked (false);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 9998500 && !state.pendingRx && !state.pendingTx;
  }, "Clearing the saved Ignore range did not return FreqCal to a reference in range.")) return false;

  // Unknown ranges (no ranges reported) never make a reference unreachable.
  window_->m_config.set_rig_tuning_ranges_for_test ({});
  if (!require (!window_->m_config.rig_cannot_tune (98500) && !window_->m_config.rig_cannot_tune (1600000000),
                "A rig without ranges had a reference treated as out of range.")) return false;

  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14091000, true)) return false;
  window_->on_houndButton_clicked (true);
  if (!require (window_->m_specOp == MainWindow::SpecOp::HOUND
                && window_->m_operatingFrequency.rx () == 14091000
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "Entering Hound replaced the nonstandard operating frequency.")) return false;
  if (!require (window_->ui->houndButton->accessibleDescription ().contains ("Return to ordinary FT8 without changing the dial"),
                "Entering Hound did not update its shortcut description.")) return false;
  window_->on_houndButton_clicked (false);
  if (!require (window_->m_operatingFrequency.rx () == 14091000
                && window_->ui->houndButton->accessibleDescription ().contains ("Enter FT8 Hound"),
                "Leaving Hound retuned or kept its shortcut description.")) return false;

  window_->m_config.setSpecial_Q65_Pileup ();
  window_->ui->actionQ65->trigger ();
  if (!setFrequency (50290000, true)) return false;
  if (!require (window_->ui->q65Button->accessibleDescription ().contains ("Leave Q65 Pileup. The dial may retune"),
                "Entering Q65 Pileup did not update its shortcut description.")) return false;
  window_->ui->q65Button->click ();
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == 50275000 && !state.pendingRx && !state.pendingTx;
  }, "Leaving Q65 Pileup did not return to the working frequency.")) return false;
  if (!require (window_->m_specOp == MainWindow::SpecOp::NONE
                && window_->ui->q65Button->accessibleDescription ().contains ("Q65 is active."),
                "Leaving Q65 Pileup kept its shortcut description.")) return false;
  window_->ui->actionFT8->trigger ();
  if (!setFrequency (14074000, true)) return false;
  if (!require (window_->m_config.enable_VHF_features () && !window_->ui->cbFast9->isChecked (),
                "The remote JT9 fixture requires VHF features and initially disabled fast mode.")) return false;
  window_->ui->lower_panel_widget->hide ();
  window_->remote_configure ("JT9", 50, "E", true, 15, 1200, {}, {}, false);
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.pendingTx && !window_->m_modeEntries.active ();
  }, "Remote JT9 configuration did not finish its mode-entry request.")) return false;
  window_->ui->lower_panel_widget->show ();
  if (!require (window_->m_mode == "JT9" && window_->m_bFast9
                && window_->ui->cbFast9->isChecked () && window_->ui->sbSubmode->value () == 4
                && window_->m_TRperiod == 15 && window_->ui->RxFreqSpinBox->value () == 1200,
                "Fast JT9 setup overwrote the remote configuration's submode, period, or RX audio frequency.")) return false;
  if (!require (DockWorkspace::isHidden (window_->m_wideGraphDock) && !DockWorkspace::isHidden (window_->m_fastGraphDock),
                "Fast JT9 did not select the fast spectrum graph.")) return false;
  auto const saved_jt9_fast = window_->m_settings->value ("JT9_Fast", false);
  window_->m_settings->setValue ("JT9_Fast", true);
  auto * wideGraphWindow = window_->m_wideGraph->window ();
  wideGraphWindow->setWindowState (Qt::WindowMinimized);
  window_->ui->actionFreqCal->trigger ();
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return !state.pendingRx && !state.pendingTx && !window_->m_modeEntries.active ();
  }, "FreqCal entry from fast JT9 did not finish.")) return false;
  if (!require (window_->m_mode == "FreqCal" && !window_->m_bFast9 && !window_->m_bFastMode
                && !DockWorkspace::isHidden (window_->m_wideGraphDock) && DockWorkspace::isHidden (window_->m_fastGraphDock)
                && !wideGraphWindow->isMinimized ()
                && !window_->ui->sbTR->isHidden () && window_->ui->TxFreqSpinBox->isHidden ()
                && window_->m_settings->value ("JT9_Fast").toBool (),
                "FreqCal inherited fast JT9 processing, presentation, or controls.")) return false;
  window_->m_settings->setValue ("JT9_Fast", saved_jt9_fast);
  window_->ui->actionFT8->trigger ();
  if (!require (!window_->m_bFast9 && !window_->m_bFastMode
                && !DockWorkspace::isHidden (window_->m_wideGraphDock) && DockWorkspace::isHidden (window_->m_fastGraphDock),
                "Leaving fast JT9 did not restore non-fast state and the wide graph.")) return false;
  if (!setFrequency (14074000, true)) return false;
  bool gui_tick = false;
  auto const tick = connect (&window_->m_guiTimer, &QTimer::timeout, this, [&] {gui_tick = true;});
  window_->m_guiTimer.start (100);
  window_->ui->actionQ65->trigger ();
  auto * averaging = window_->ui->actionInclude_averaging;
  bool const savedAveraging = averaging->isChecked ();
  averaging->setChecked (true);
  averaging->setVisible (false);
  bool const averagingWhileHidden = window_->averagingEnabled ();
  averaging->setVisible (true);
  averaging->setChecked (savedAveraging);
  auto const ticked = waitUntil ([&] {return gui_tick;}, "The normal GUI scheduler did not run.");
  window_->m_guiTimer.stop ();
  disconnect (tick);
  if (!ticked || !require (window_->ui->bandComboBox->currentText () == "20m"
                           && window_->nominalRxBand () == "20m",
                           "A normal GUI update changed the authoritative operating band.")) return false;
  window_->ui->actionFT8->trigger ();
  if (!require (averagingWhileHidden && !window_->supportsAveraging (),
                "Averaging eligibility did not follow Q65 and FT8 mode entry.")) return false;
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::mskModeExit ()
{
  auto * frequencies = window_->m_config.frequencies ();
  frequencies->frequency_list ({item (50280000, Modes::MSK144), item (144360000, Modes::MSK144),
                                item (50313000, Modes::FT8), item (50318000, Modes::FT4),
                                item (50275000, Modes::Q65), item (50276000, Modes::JT65),
                                item (50278000, Modes::JT9)});
  struct Destination
  {
    QString mode;
    QAction * action;
    Frequency frequency;
    double period;
  };
  std::array<Destination, 4> const destinations {{
    {"FT8", window_->ui->actionFT8, 50313000, 15},
    {"FT4", window_->ui->actionFT4, 50318000, 7.5},
    {"Q65", window_->ui->actionQ65, 50275000, 120},
    {"JT65", window_->ui->actionJT65, 50276000, 60}
  }};
  QScopedValueRollback<int> remembered_period {m_msk144_tr6, 5};
  Frequency held_frequency {50280100};
  for (auto const& destination : destinations)
    for (bool pending : {false, true})
      {
        scenario_ = QString {"MSK144 to %1 with %2 radio work"}.arg (
          destination.mode, pending ? "pending" : "settled");
        // The fixture selects 2 m next, so skip the working frequency on the previous band.
        window_->set_mode ("MSK144", ModeEntry::RetunePolicy::Preserve);
        if (!setFrequency (144360000, true)) return false;
        window_->ui->sbTR->setValue (30);
        m_msk144_tr6 = 5;
        HeldTimerExpiry restore {window_->m_bandMskTimer};
        if (!setFrequency (50280000, true)) return false;
        if (destination.mode == "FT8" && !pending
            && !waitUntil ([&] {return restore.intercepted ();},
                           "The held MSK144 restore did not reach its timer delivery checkpoint.")) return false;
        if (!require (window_->m_mode == "MSK144" && window_->m_msk144basefreq == 50280000
                      && window_->m_TRperiod == 30 && restore.hold (),
                      "The MSK144 exit fixture did not arm its band-period restore callback.")) return false;

        QVector<RigFrequency::Request> held;
        if (pending)
          {
            auto const capture = [&held] (RigFrequency::Request const& request) {
              held.append (request);
              return true;
            };
            if (!require (window_->m_operatingFrequency.requestNominal (held_frequency, capture)
                          && window_->m_operatingFrequency.requestTx (held_frequency + 100, capture)
                          && held.size () == 2
                          && window_->m_operatingFrequency.snapshot ().pendingRx
                          && window_->m_operatingFrequency.snapshot ().pendingTx,
                          "The exit fixture did not accept and hold both radio paths.")) return false;
            held_frequency += 1000;
          }
        bool target_requested = false;
        bool intermediate_jt9 = false;
        QObject requests;
        connect (&window_->m_config, &Configuration::frequency_result, &requests,
                 [&] (RigFrequency::Result const& result) {
          if (result.request.path != RigFrequency::Path::Rx) return;
          if (result.request.target == destination.frequency) target_requested = true;
          if (result.request.target == 50278000) intermediate_jt9 = true;
        });
        if (destination.mode == "Q65")
          window_->m_settings->setValue ("TRPeriod_Q65", int (destination.period));
        destination.action->trigger ();
        if (!require (window_->m_mode == destination.mode
                      && window_->m_TRperiod == destination.period
                      && !window_->m_modeEntries.active (),
                      "Leaving MSK144 did not finish the destination mode setup.")) return false;
        if (pending)
          {
            auto const still_held = [&] {
              auto const state = window_->m_operatingFrequency.snapshot ();
              return window_->m_pendingModeRetune.pending () && !target_requested
                && state.pendingRx && state.pendingTx
                && RigFrequency::same_operation (window_->m_operatingFrequency.outstandingRxRequest (), held.at (0));
            };
            if (!require (still_held (),
                          "Mode entry did not wait for the pending radio paths.")) return false;
            for (auto const& request : held)
              Q_EMIT window_->m_config.frequency_result (
                {request, RigFrequency::Outcome::Pending, RigFrequency::Basis::Retained, 0});
            if (!require (still_held (),
                          "Request acceptance was mistaken for radio readiness.")) return false;
            Q_EMIT window_->m_config.frequency_result (
              {held.at (0), RigFrequency::Outcome::Established,
               RigFrequency::Basis::Readback, held.at (0).target});
            if (!require (window_->m_pendingModeRetune.pending () && !target_requested
                          && window_->m_operatingFrequency.rx () == held.at (0).target
                          && !window_->m_operatingFrequency.snapshot ().pendingRx
                          && window_->m_operatingFrequency.snapshot ().pendingTx,
                          "RX readiness incorrectly released a mode retune while TX was pending.")) return false;
            Q_EMIT window_->m_config.frequency_result (
              {held.at (1), RigFrequency::Outcome::Established,
               RigFrequency::Basis::Readback, held.at (1).target});
          }
        if (!waitUntil ([&] {
          auto const state = window_->m_operatingFrequency.snapshot ();
          return state.rx == destination.frequency && !state.pendingRx && !state.pendingTx
            && !window_->m_pendingModeRetune.pending ()
            && window_->m_rigState.frequency () == state.correctedRx;
        }, "Leaving MSK144 did not establish the destination working frequency.")) return false;
        if (!require (target_requested && !intermediate_jt9
                      && window_->m_operatingFrequency.snapshot ().establishedRxBasis == RigFrequency::Basis::Readback
                      && window_->m_msk144basefreq == 0
                      && window_->ui->bandComboBox->currentText () == "6m"
                      && window_->m_bandReportingTimer.interval () == int (600 * destination.period)
                      && window_->m_bandApTimer.interval () == int (1500 * destination.period),
                      "Leaving MSK144 committed an intermediate frequency or stale mode effects.")) return false;
        auto const frequency = window_->m_operatingFrequency.rx ();
        auto const period_control = window_->ui->sbTR->value ();
        if (!require (QMetaObject::invokeMethod (&window_->m_bandMskTimer, "timeout", Qt::DirectConnection)
                      && window_->m_TRperiod == destination.period
                      && window_->ui->sbTR->value () == period_control
                      && window_->m_operatingFrequency.rx () == frequency,
                      "A late MSK144 restore callback changed the destination mode.")) return false;

        bool gui_tick = false;
        QObject checkpoint;
        connect (&window_->m_guiTimer, &QTimer::timeout, &checkpoint, [&] {gui_tick = true;});
        window_->m_guiTimer.start (100);
        auto const ticked = waitUntil ([&] {return gui_tick;}, "The exit checkpoint did not run the normal GUI update.");
        window_->m_guiTimer.stop ();
        if (!ticked || !require (window_->m_mode == destination.mode
                                && window_->m_TRperiod == destination.period
                                && window_->m_operatingFrequency.rx () == frequency
                                && window_->ui->bandComboBox->currentText () == "6m",
                                "The destination mode changed after the normal GUI update.")) return false;
      }
  frequencies->frequency_list (Frequencies::default_items ());
  window_->ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::modalObservation ()
{
  scenario_ = "radio observations and queued mode entry during a modal dialog";
  if (!setFrequency (14074000, true)) return false;
  window_->ui->TxFreqSpinBox->setValue (1600);
  if (!waitUntil ([&] {return !window_->m_operatingFrequency.snapshot ().pendingTx;},
                   "The initial TX audio adjustment did not settle.")) return false;
  bool entered = false;
  bool observed = false;
  bool queued = false;
  bool timed_out = false;
  QTimer watchdog;
  watchdog.setSingleShot (true);
  connect (&watchdog, &QTimer::timeout, this, [&] {
    timed_out = true;
    window_->m_rigErrorMessageBox.done (0);
  });
  auto const setup = connect (window_->ui->TxFreqSpinBox, QOverload<int>::of (&QSpinBox::valueChanged),
    this, [&] (int value) {
      if (entered || value != 1500 || window_->m_mode != "Echo") return;
      entered = true;
      QTimer::singleShot (0, &watchdog, [&] {
        auto const in_operation = window_->m_modeEntries.active ();
        Q_EMIT window_->m_config.frequency_observation (
          {window_->m_config.frequency_generation (), 0, RigFrequency::Path::Rx,
           7076000, RigFrequency::Basis::Readback, {}});
        observed = window_->m_rigErrorMessageBox.isVisible () && in_operation
          && window_->m_operatingFrequency.rx () == 7076000
          && window_->processedOperatingBand () == "40m"
          && window_->ui->bandComboBox->currentText () == "40m";
        window_->ui->actionFT4->trigger ();
        queued = window_->m_modeEntries.active () && window_->m_mode == "Echo";
        window_->m_rigErrorMessageBox.done (0);
      });
      window_->rigFailure ("Operating-band integration test: injected radio fault during mode setup.");
    });
  {
    QScopedValueRollback<bool> error {window_->m_first_error, false};
    watchdog.start (5000);
    window_->ui->actionEcho->trigger ();
    watchdog.stop ();
  }
  disconnect (setup);
  if (!require (entered && observed && queued && !timed_out,
                "The modal loop deferred radio effects or executed a nested mode request prematurely.")) return false;
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return window_->m_mode == "FT4" && state.rx == 7047500 && !state.pendingRx && !state.pendingTx;
  }, "The queued mode request did not complete after the modal operation finished.")) return false;
  window_->ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::transitions ()
{
  scenario_ = "accepted and observed operating transitions";
  if (!setFrequency (7074000, true)) return false;
  if (!require (window_->operatingBand () == "40m" && window_->processedOperatingBand () == "40m"
                && window_->m_bandReportingTimer.isActive () && !m_displayBand && no_decodes_to_UDP,
                "A cross-band request did not apply its operational effects.")) return false;
  if (!require (window_->m_config.pwrBandTxMemory () && window_->m_config.pwrBandTuneMemory ()
                && window_->ui->outAttenuation->value () == 93
                && window_->m_pwrBandTxMemory.value ("20m").toInt () == 17,
                "The transition did not restore the target band's attenuation memory.")) return false;
  {
    auto const savedTuneMemory = window_->m_pwrBandTuneMemory;
    window_->m_pwrBandTuneMemory["40m"] = 250;
    window_->ui->tuneButton->setChecked (true);
    window_->on_tuneButton_clicked (true);
    if (!require (window_->m_tune && window_->ui->outAttenuation->value () == 250,
                  "Starting Tune did not switch to the band's Tune attenuation.")) return false;
    window_->ui->outAttenuation->setValue (210);
    window_->on_stopTxButton_clicked ();
    if (!require (!window_->m_tune && window_->tuneButtonTimer.isActive (),
                  "Halting Tune did not enter the tuneButtonTimer cooldown.")) return false;
    // Rapid re-enable during the Tune shutdown cooldown must be rejected.
    window_->ui->tuneButton->setChecked (true);
    window_->on_tuneButton_clicked (true);
    if (!require (!window_->m_tune && !window_->ui->tuneButton->isChecked (),
                  "Tune re-enabled during the Halt cooldown.")) return false;
    if (!waitUntil ([&] {
      return !window_->m_tune && !window_->tuneButtonTimer.isActive ()
        && !window_->ptt0Timer.isActive ();
    }, "Halted Tune shutdown did not complete.")) return false;
    if (!require (window_->ui->outAttenuation->value () == 93
                  && window_->m_pwrBandTuneMemory.value ("40m").toInt () == 210,
                  "Halting Tune did not restore TX attenuation and save Tune attenuation.")) return false;
    // Also verify normal Tune-off restores TX attenuation once when tuneButtonTimer expires.
    window_->ui->tuneButton->setChecked (true);
    window_->on_tuneButton_clicked (true);
    if (!require (window_->m_tune && window_->ui->outAttenuation->value () == 210,
                  "Re-entering Tune did not recall the updated Tune attenuation.")) return false;
    window_->ui->outAttenuation->setValue (180);
    window_->ui->tuneButton->setChecked (false);
    window_->on_tuneButton_clicked (false);
    if (!require (window_->tuneButtonTimer.isActive (),
                  "Normal Tune-off did not start tuneButtonTimer.")) return false;
    if (!waitUntil ([&] {
      return !window_->m_tune && !window_->tuneButtonTimer.isActive ()
        && !window_->ptt0Timer.isActive ();
    }, "Normal Tune-off did not complete.")) return false;
    if (!require (window_->ui->outAttenuation->value () == 93
                  && window_->m_pwrBandTuneMemory.value ("40m").toInt () == 180,
                  "Normal Tune-off did not restore TX attenuation and remember Tune attenuation.")) return false;
    // Footswitch Tune must bypass Tune power memory and leave both TX and Tune attenuation intact.
    window_->m_footswitchTune = true;
    window_->ui->tuneButton->setChecked (true);
    window_->on_tuneButton_clicked (true);
    if (!require (window_->m_tune && window_->m_footswitchPowerBypass
                  && window_->ui->outAttenuation->value () == 93,
                  "Footswitch Tune altered TX attenuation.")) return false;
    window_->on_stopTxButton_clicked ();
    if (!waitUntil ([&] {
      return !window_->m_tune && !window_->tuneButtonTimer.isActive ()
        && !window_->ptt0Timer.isActive ();
    }, "Halted footswitch Tune shutdown did not complete.")) return false;
    if (!require (!window_->m_tune && !window_->m_footswitchPowerBypass
                  && window_->ui->outAttenuation->value () == 93
                  && window_->m_pwrBandTuneMemory.value ("40m").toInt () == 180,
                  "Halting footswitch Tune corrupted TX or Tune attenuation memory.")) return false;
    window_->m_pwrBandTuneMemory = savedTuneMemory;
  }
  window_->monitor (false);
  if (!setFrequency (14074000)) return false;
  if (!require (!window_->m_monitoring && window_->processedOperatingBand () == "20m",
                "An offline request depended on a later rig report to update its band.")) return false;

  Q_EMIT window_->m_config.transceiver_update (window_->m_rigState);
  if (!require (window_->m_rigState.online () && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "External evidence lacks a ready online rig context.")) return false;
  Q_EMIT window_->m_config.frequency_observation (
    {window_->m_config.frequency_generation (), 0, RigFrequency::Path::Rx,
     7076000, RigFrequency::Basis::Readback, {}});
  if (!require (window_->m_operatingFrequency.rx () == 7076000
                && window_->processedOperatingBand () == "40m",
                "External frequency evidence did not apply a band transition.")) return false;

  window_->monitor (true);
  if (!setFrequency (14349900, true)) return false;
  window_->m_operatingFrequency.setDesiredCorrection (200, 0);
  if (!require (window_->reapplyCurrentRigFrequencyCorrection (), "Cannot request the correction crossing.")) return false;
  if (!waitUntil ([&] {
    return window_->m_operatingFrequency.correctedRx () == 14350100
      && !window_->m_operatingFrequency.snapshot ().pendingRx;
  }, "The correction crossing did not become established.")) return false;
  if (!require (window_->m_operatingFrequency.rx () == 14349900 && window_->operatingBand ().isEmpty ()
                && window_->ui->bandComboBox->currentText () == "OOB",
                "An established correction crossing did not update the effective band.")) return false;
  window_->m_operatingFrequency.setDesiredCorrection (0, 0);
  if (!require (window_->reapplyCurrentRigFrequencyCorrection (), "Cannot restore the RX correction.")) return false;
  if (!waitUntil ([&] {
    return window_->m_operatingFrequency.correctedRx () == 14349900
      && !window_->m_operatingFrequency.snapshot ().pendingRx;
  }, "The RX correction did not settle.")) return false;

  auto transmitting = window_->m_rigState;
  transmitting.ptt (true);
  transmitting.split (true);
  transmitting.tx_frequency (7074000);
  Q_EMIT window_->m_config.transceiver_update (transmitting);
  Q_EMIT window_->m_config.frequency_observation (
    {window_->m_config.frequency_generation (), 0, RigFrequency::Path::Tx,
     7074000, RigFrequency::Basis::Readback, {}});
  if (!require (window_->displayedDialFrequency () == 7074000 && window_->operatingBand () == "40m"
                && window_->m_operatingFrequency.rx () == 14349900,
                "Split TX did not use the established TX band independently of nominal RX.")) return false;
  transmitting.ptt (false);
  Q_EMIT window_->m_config.transceiver_update (transmitting);
  if (!require (window_->operatingBand () == "20m" && window_->processedOperatingBand () == "20m",
                "PTT release did not restore the RX operating band.")) return false;

  window_->ui->actionMSK144->trigger ();
  if (!setFrequency (144360000, true)) return false;
  {
    QScopedValueRollback<int> remembered_period {m_msk144_tr6, 5};
    window_->ui->sbTR->setValue (30);
    m_msk144_tr6 = 5;
    window_->m_bandMskTimer.stop ();
    bool expired = false;
    QObject expiry;
    connect (&window_->m_bandMskTimer, &QTimer::timeout, &expiry, [&] {expired = true;});
    if (!setFrequency (50260000, true)) return false;
    if (!waitUntil ([&] {
      return expired && window_->ui->sbTR->value () == 5 && window_->m_TRperiod == 5;
    }, "The registered MSK144 band-period callback did not restore its captured period.")) return false;
  }
  auto const base = window_->m_msk144basefreq;
  auto const line = QString {"120000 -10  0.3 2300 &  CQ W1AW FN31"};
  window_->handleDecodeSelection (line, Qt::ControlModifier | Qt::AltModifier,
    DecodedMessageReaction::SelectionOrigin::ManualRightPane, "W1AW");
  if (!waitUntil ([&] {
    return window_->m_operatingFrequency.rx () == base + 800
      && !window_->m_operatingFrequency.snapshot ().pendingRx;
  }, "The MSK144 Ctrl-selection did not establish its temporary QSY.")) return false;
  if (!require (window_->m_msk144basefreq == base,
                "A temporary MSK144 QSY overwrote the return frequency.")) return false;
  m_band_changed = false;
  window_->on_txrb6_toggled (true);
  if (!waitUntil ([&] {
    return window_->m_operatingFrequency.rx () == base
      && !window_->m_operatingFrequency.snapshot ().pendingRx;
  }, "MSK144 did not return to its saved base frequency.")) return false;
  window_->handleDecodeSelection (line, Qt::ControlModifier | Qt::AltModifier,
    DecodedMessageReaction::SelectionOrigin::ManualRightPane, "W1AW");
  if (!waitUntil ([&] {
    return window_->m_operatingFrequency.rx () == base + 800
      && !window_->m_operatingFrequency.snapshot ().pendingRx;
  }, "Cannot establish a second temporary MSK144 QSY.")) return false;
  {
    QScopedValueRollback<int> remembered_period {m_msk144_tr2, 15};
    HeldTimerExpiry restore {window_->m_bandMskTimer};
    if (!setFrequency (144360000, true)) return false;
    if (!require (window_->m_msk144basefreq == 144360000 && restore.hold (),
                  "An explicit MSK144 band selection retained the obsolete temporary-QSY base.")) return false;
    window_->ui->sbTR->setValue (30);
    if (!require (QMetaObject::invokeMethod (&window_->m_bandMskTimer, "timeout", Qt::DirectConnection)
                  && window_->ui->sbTR->value () == 30 && window_->m_TRperiod == 30,
                  "A stale MSK144 band-period callback overwrote the user's period change.")) return false;
  }
  m_band_changed = false;
  window_->on_txrb6_toggled (true);
  if (!require (window_->m_operatingFrequency.rx () == 144360000
                && !window_->m_operatingFrequency.snapshot ().pendingRx,
                "MSK144 Tx6 returned to a base superseded by an explicit band selection.")) return false;
  window_->ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::reporting ()
{
  scenario_ = "reporting timer dispatch";
  if (!setFrequency (7074000)) return false;
  if (!require (window_->m_bandReportingTimer.isActive () && !m_displayBand && no_decodes_to_UDP,
                "An accepted retune did not arm reporting suppression.")) return false;
  if (!require (QMetaObject::invokeMethod (&window_->m_bandReportingTimer, "timeout", Qt::DirectConnection),
                "Cannot dispatch the registered reporting timeout.")) return false;
  return require (m_displayBand && !no_decodes_to_UDP && window_->m_freqNominalPeriod == 7074000
                  && window_->m_currentBandPeriod == "40m" && !window_->m_bandReportingTimer.isActive (),
                  "The registered reporting callback did not publish its RX frequency and band.");
}

bool OperatingBandApplicationTestController::rigFailureConfigurationsMenu ()
{
  scenario_ = "rig failure configurations menu and background reopen guards";
  QObject cleanup;
  connect (&cleanup, &QObject::destroyed, this, [this] {
    if (window_->ui->menuConfig->isVisible ()) window_->ui->menuConfig->hide ();
    if (window_->ui->actionAstronomical_data->isChecked ())
      window_->ui->actionAstronomical_data->setChecked (false);
    window_->m_deferredRigFailure.reset ();
    window_->m_configurationsMenuPending = false;
    window_->m_configurationsMenuOpen = false;
    window_->m_first_error = true;
  });

  if (!require (window_->m_monitoring && window_->m_config.is_transceiver_online (),
                "The rig-failure menu scenario requires monitoring with an online dummy radio."))
    return false;

  int resumes = 0;
  connect (window_, &MainWindow::resumeAudioInputStream, &cleanup, [&resumes] {++resumes;});
  auto const loseInput = [this] {
    QMetaObject::invokeMethod (window_->m_soundInput, &AudioInputSource::deviceUnavailable, Qt::QueuedConnection);
    return waitUntil ([this] {return !window_->m_monitoring;}, "Input loss did not stop Monitor.");
  };
  if (!loseInput ()) return false;
  window_->monitor (true);
  if (!require (!window_->m_monitoring && resumes == 0, "An automatic resume retried the failed input.")) return false;
  window_->ui->monitorButton->click ();
  if (!require (window_->m_monitoring && resumes == 1, "The Monitor button did not retry the failed input.")) return false;

  if (!loseInput ()) return false;
  auto const& frequency = window_->m_operatingFrequency;
  constexpr Frequency newDial = 14074000;
  if (!setFrequency (newDial, true)
      || !waitUntil ([&] {return window_->m_rigState.frequency () == newDial;},
                     "The dummy radio did not retune while the input was down.")) return false;
  if (!require (!window_->m_monitoring && frequency.remembered () != newDial,
                "The reconnect test needs a new dial and a different last monitored frequency.")) return false;

  // Open Astronomical Data, take the transceiver offline, and verify 1 Hz astro
  // updates and correction reapplication do not reopen a closed transceiver.
  window_->ui->actionAstronomical_data->setChecked (true);
  if (!require (window_->m_astroWidget != nullptr,
                "Astronomical Data did not open for the rig-failure test.")) return false;
  {
    QScopedValueRollback<bool> const radio_iq {window_->m_iq_audio, true};
    window_->m_rigState.ptt (true);            // closed while transmitting
    window_->m_config.transceiver_offline ();
  }
  if (!waitUntil ([&] {return !window_->m_config.is_transceiver_online ();},
                  "The dummy transceiver did not go offline.")) return false;
  window_->astroUpdate ();
  window_->reapplyCurrentRigFrequencyCorrection ();
  QCoreApplication::processEvents ();
  if (!require (!window_->m_config.is_transceiver_online (),
                "astroUpdate() or reapplyCurrentRigFrequencyCorrection() reopened an offline transceiver."))
    return false;
  if (!require (window_->nominalFrequencyChangeAllowed (MainWindow::FrequencyRequestOrigin::Automatic),
                "The PTT of a closed connection blocks a change of the dial.")) return false;

  // Verify re-entrancy protection while m_rigErrorMessageBox.exec() is open,
  // and verify clicking Configurations... resets m_first_error and queues popup().
  bool reentrant_checked {false};
  bool reentrant_ok {false};
  QTimer drive_first_dialog;
  drive_first_dialog.setInterval (10);
  connect (&drive_first_dialog, &QTimer::timeout, this, [&] {
    if (!window_->m_rigErrorMessageBox.isVisible ()) return;
    drive_first_dialog.stop ();
    reentrant_checked = true;
    auto const original_detail = window_->m_rigErrorMessageBox.detailedText ();
    window_->rigFailure ("Re-entrant failure during modal", true);
    reentrant_ok = !window_->m_first_error
      && window_->m_rigErrorMessageBox.detailedText () == original_detail;
    window_->m_configurations_button->click ();
  });

  window_->m_first_error = false;
  drive_first_dialog.start ();
  window_->rigFailure ("Initial rig failure", false);
  drive_first_dialog.stop ();

  if (!require (reentrant_checked && reentrant_ok,
                "A re-entrant rigFailure() corrupted m_first_error or overwrote the open error dialog."))
    return false;
  if (!require (window_->m_first_error && window_->m_configurationsMenuPending,
                "Clicking Configurations... did not reset m_first_error and queue the popup."))
    return false;

  // A failure arriving before the queued popup opens must be deferred rather than
  // blocking the queued popup or opening m_rigErrorMessageBox immediately.
  window_->rigFailure ("Failure while popup queued", true);
  if (!require (!window_->m_rigErrorMessageBox.isVisible ()
                && window_->m_deferredRigFailure.has_value ()
                && window_->m_deferredRigFailure->show_reason,
                "A rigFailure() while the Configurations popup was queued was not deferred."))
    return false;

  if (!waitUntil ([&] {return window_->ui->menuConfig->isVisible ();},
                  "The queued Configurations popup did not open.")) return false;
  if (!require (window_->m_configurationsMenuOpen && !window_->m_configurationsMenuPending
                && !window_->m_rigErrorMessageBox.isVisible (),
                "Configurations menu state was inconsistent after opening."))
    return false;

  // Neither astroUpdate() nor another rigFailure() may dismiss the open menu.
  window_->astroUpdate ();
  auto const report_time = QStringLiteral ("2020-01-02T03:04:05.678Z");
  auto const reported_at = QDateTime::fromString (report_time, Qt::ISODateWithMs);
  window_->rigFailure ("Failure while menu open", false, reported_at);
  QCoreApplication::processEvents ();
  if (!require (window_->ui->menuConfig->isVisible ()
                && !window_->m_rigErrorMessageBox.isVisible ()
                && !window_->m_config.is_transceiver_online ()
                && window_->m_deferredRigFailure.has_value ()
                && window_->m_deferredRigFailure->reason == "Failure while menu open"
                && window_->m_deferredRigFailure->show_reason
                && window_->m_deferredRigFailure->reported_at == reported_at,
                "The open Configurations menu was dismissed or lost deferred failure details."))
    return false;

  // Dismissing the menu without switching configurations delivers the deferred failure.
  bool deferred_dialog_seen {false};
  bool deferred_dialog_matched {false};
  QTimer drive_deferred_dialog;
  drive_deferred_dialog.setInterval (10);
  connect (&drive_deferred_dialog, &QTimer::timeout, this, [&] {
    if (!window_->m_rigErrorMessageBox.isVisible ()) return;
    drive_deferred_dialog.stop ();
    deferred_dialog_seen = true;
    deferred_dialog_matched = window_->m_rigErrorMessageBox.informativeText ()
        .contains ("Failure while menu open")
      && window_->m_rigErrorMessageBox.detailedText ().contains ("Failure while menu open")
      && window_->m_rigErrorMessageBox.detailedText ().endsWith (
        QStringLiteral ("Timestamp: ") + report_time);
    if (auto * retry = window_->m_rigErrorMessageBox.button (MessageBox::Retry))
      retry->click ();
  });

  window_->m_first_error = false;
  drive_deferred_dialog.start ();
  window_->ui->menuConfig->hide ();
  if (!waitUntil ([&] {
    return deferred_dialog_seen && !window_->m_rigErrorMessageBox.isVisible ();
  }, "Dismissing the Configurations menu did not deliver the deferred rig failure dialog."))
    return false;
  drive_deferred_dialog.stop ();
  if (!require (deferred_dialog_matched && !window_->m_deferredRigFailure.has_value (),
                "The deferred rig failure dialog did not preserve its reason or timestamp, or did not clear state."))
    return false;
  if (!waitUntil ([&] {return window_->m_rigState.online ();},
                  "Retrying from the deferred rig failure dialog did not bring the dummy radio online."))
    return false;

  if (!waitUntil ([this] {return window_->m_monitoring;},
                  "Reopening the dummy radio did not retry the failed input.")) return false;
  if (!require (resumes == 2 && frequency.rx () == newDial && frequency.remembered () == newDial,
                "CAT reconnect should retry the input once and remember the current dial.")) return false;
  window_->ui->monitorButton->click ();
  if (!require (!window_->m_monitoring, "Monitor did not stop after reconnect.")) return false;
  window_->ui->monitorButton->click ();
  if (!waitUntil ([&] {return !frequency.snapshot ().pendingRx;},
                  "The Monitor frequency request did not finish.")) return false;
  if (!require (window_->m_monitoring && frequency.rx () == newDial && window_->m_rigState.frequency () == newDial,
                "Cycling Monitor after reconnect restored the previous dial.")) return false;

  // Verify frequency_failure surfaces its guidance, includes diagnostic details
  // in Show Details only, defaults and focuses Retry while recovery is required,
  // and resets default/focus back to Ok on a subsequent ordinary rig failure.
  {
    auto const headline = QStringLiteral (
      "Frequency application could not be established.");
    auto const retry_prompt = QStringLiteral ("Retry rig control to restore the requested frequency");
    auto const detail_line = QStringLiteral (
      "Path: RX | Target: 14.074000 MHz | Last readback: 14.073500 MHz | Resolution: 1 Hz | Outcome: backend=Failed, adapter=Failed");
    bool freq_dialog_seen {false};
    bool freq_dialog_ok {false};
    QTimer drive_freq_dialog;
    drive_freq_dialog.setInterval (10);
    connect (&drive_freq_dialog, &QTimer::timeout, this, [&] {
      if (!window_->m_rigErrorMessageBox.isVisible ()) return;
      drive_freq_dialog.stop ();
      freq_dialog_seen = true;
      auto * retry = window_->m_rigErrorMessageBox.button (MessageBox::Retry);
      auto const info = window_->m_rigErrorMessageBox.informativeText ();
      auto const detail = window_->m_rigErrorMessageBox.detailedText ();
      freq_dialog_ok = retry != nullptr
        && info.contains (headline)
        && info.contains (retry_prompt)
        && !info.contains (detail_line)
        && !info.contains ("Do you want to reconfigure")
        && detail.contains (headline)
        && detail.contains (detail_line)
        && window_->m_rigErrorMessageBox.defaultButton () == retry
        && window_->m_rigErrorMessageBox.focusWidget () == retry;
      if (retry) retry->click ();
      else window_->m_rigErrorMessageBox.done (0);
    });

    drive_freq_dialog.start ();
    Q_EMIT window_->m_config.frequency_failure (headline + '\n' + detail_line);
    drive_freq_dialog.stop ();

    if (!require (freq_dialog_seen && freq_dialog_ok,
                  "frequency_failure dialog did not surface reason/details or default and focus Retry."))
      return false;
    if (!waitUntil ([&] {
      return !window_->m_operatingFrequency.recoveryRequired () && window_->m_rigState.online ();
    }, "Clicking Retry on frequency_failure did not clear recovery and bring the dummy radio online."))
      return false;

    bool ordinary_dialog_seen {false};
    bool ordinary_dialog_ok {false};
    QTimer drive_ordinary_dialog;
    drive_ordinary_dialog.setInterval (10);
    connect (&drive_ordinary_dialog, &QTimer::timeout, this, [&] {
      if (!window_->m_rigErrorMessageBox.isVisible ()) return;
      drive_ordinary_dialog.stop ();
      ordinary_dialog_seen = true;
      auto * ok = window_->m_rigErrorMessageBox.button (MessageBox::Ok);
      auto const info = window_->m_rigErrorMessageBox.informativeText ();
      ordinary_dialog_ok = ok != nullptr
        && !info.contains (headline)
        && !info.contains (retry_prompt)
        && info.contains ("Do you want to reconfigure")
        && window_->m_rigErrorMessageBox.defaultButton () == ok
        && window_->m_rigErrorMessageBox.focusWidget () == ok;
      window_->m_rigErrorMessageBox.done (0);
    });

    window_->m_first_error = false;
    drive_ordinary_dialog.start ();
    window_->rigFailure ("Ordinary rig failure", false);
    drive_ordinary_dialog.stop ();

    if (!require (ordinary_dialog_seen && ordinary_dialog_ok,
                  "Reused rig failure dialog did not reset default/focus back to Ok or clear prior summary."))
      return false;
    if (!waitUntil ([&] {return !window_->m_rigErrorMessageBox.isVisible ();},
                    "Ordinary rig failure dialog did not close."))
      return false;

    // Every failure source must offer Retry while frequency recovery is pending.
    auto const check_pending_recovery = [&] (auto const& emit_failure, QString const& expected_summary) {
      bool dialog_ok {false};
      QTimer drive_dialog;
      drive_dialog.setInterval (10);
      connect (&drive_dialog, &QTimer::timeout, this, [&] {
        if (!window_->m_rigErrorMessageBox.isVisible ()) return;
        drive_dialog.stop ();
        auto * retry = window_->m_rigErrorMessageBox.button (MessageBox::Retry);
        auto const info = window_->m_rigErrorMessageBox.informativeText ();
        dialog_ok = retry != nullptr
          && info.startsWith (expected_summary + retry_prompt)
          && !info.contains ("Do you want to reconfigure")
          && window_->m_rigErrorMessageBox.defaultButton () == retry
          && window_->m_rigErrorMessageBox.focusWidget () == retry;
        if (retry) retry->click ();
        else window_->m_rigErrorMessageBox.done (0);
      });
      window_->m_operatingFrequency.requireRecovery ();
      drive_dialog.start ();
      emit_failure ();
      drive_dialog.stop ();
      return require (dialog_ok, "A rig failure during frequency recovery did not prompt for and default to Retry.")
        && waitUntil ([&] {
          return !window_->m_operatingFrequency.recoveryRequired () && window_->m_rigState.online ();
        }, "Retry did not complete the pending frequency recovery.");
    };
    if (!check_pending_recovery ([&] {
      Q_EMIT window_->m_config.transceiver_failure ("CAT connection lost");
    }, QString {})) return false;
    if (!check_pending_recovery ([&] {
      Q_EMIT window_->m_config.recovery_failed ("Authentication failed");
    }, QStringLiteral ("Authentication failed\n"))) return false;
  }

  // Closing the window (as when Switch To restarts with another configuration)
  // must discard any deferred failure without flashing a dialog.
  window_->m_config.transceiver_offline ();
  if (!waitUntil ([&] {return !window_->m_config.is_transceiver_online ();},
                  "Cannot take the dummy transceiver offline for the closing-menu check."))
    return false;
  window_->ui->menuConfig->popup (window_->mapToGlobal (QPoint {10, 10}));
  if (!waitUntil ([&] {return window_->ui->menuConfig->isVisible ();},
                  "Cannot open the Configurations menu for the closing-menu check."))
    return false;
  window_->m_first_error = false;
  window_->rigFailure ("Failure before switch", true);
  {
    QScopedValueRollback<bool> closing {window_->m_closing, true};
    window_->ui->menuConfig->hide ();
    QCoreApplication::processEvents ();
    if (!waitUntil ([&] {return !window_->m_deferredRigFailure.has_value ();},
                    "A deferred rig failure was not discarded while closing."))
      return false;
    if (!require (!window_->m_rigErrorMessageBox.isVisible (),
                  "A deferred rig failure opened a dialog while closing."))
      return false;
  }

  window_->ui->actionAstronomical_data->setChecked (false);
  window_->rigOpen ();
  return waitUntil ([&] {
    return window_->m_config.is_transceiver_online () && window_->m_rigState.online ();
  }, "The dummy radio did not come back online after the rig-failure menu scenario.");
}

bool OperatingBandApplicationTestController::wsprRecording ()
{
  scenario_ = "WSPR recording ownership";
  auto& w = *window_;
  w.m_guiTimer.stop ();
  w.ui->actionFT4->trigger ();
  w.on_actionSave_decoded_triggered ();
  auto const dir = w.m_config.save_directory ();
  w.m_fnameWE = dir.filePath ("261105_184500");
  QFile previous {w.m_fnameWE + ".wav"};
  if (!require (w.m_mode == "FT4" && previous.open (QIODevice::WriteOnly | QIODevice::NewOnly),
                "Cannot prepare the previous FT4 recording.")) return false;
  previous.close ();
  w.m_bDecoded = true;
  w.ui->actionWSPR->trigger ();
  w.on_actionNone_triggered ();
  w.killWaveFile ();
  if (!require (w.m_mode == "WSPR" && previous.exists (),
                "WSPR cleanup removed a retained FT4 recording.")) return false;

  // Keep a replay queued while the next live period reaches Save All.
  auto const now = QDateTime::fromString ("2026-11-05T18:47:54Z", Qt::ISODate);
  w.m_diskData = true;
  w.m_path = previous.fileName ();
  w.decodeWspr (now);
  w.p1Timer.stop ();
  auto const command = w.m_cmndP1;
  if (!require (w.decoderBusy () && !command.isEmpty () && command.last () == w.m_path,
                "The replay did not acquire the decoder.")) return false;
  w.m_diskData = false;
  w.on_actionSave_all_triggered ();
  w.m_dialFreqRxWSPR = 14095600;
  int frames = 120 * 12000;
  wspr_downsample_silence_ (&frames);
  w.decodeWspr (now);
  w.m_saveWAVSynchronizer.waitForFinished ();
  auto const base = dir.filePath ("261105_1846");
  if (!require (w.m_cmndP1 == command && !w.m_wsprRecording && w.decoderBusy ()
                && Radio::WavFile::load (base + ".wav", frames).frames == frames
                && QFileInfo {base + ".c2"}.size () > 0,
                "Save All lost the live period or replaced the replay.")) return false;
  w.endDecode (MainWindow::DecodeOwner::Wsprd, MainWindow::DecodeEndState::Aborted);

  w.ui->actionFT4->trigger ();
  w.on_actionSave_decoded_triggered ();
  w.m_fnameWE = dir.filePath ("261105_184500");
  w.m_bDecoded = true;
  w.ui->actionWSPR->trigger ();
  w.on_actionNone_triggered ();
  w.ui->actionFT4->trigger ();
  w.killWaveFile ();
  if (!require (w.m_mode == "FT4" && previous.exists (),
                "Returning to FT4 removed the previous recording.")) return false;

  w.on_actionSave_decoded_triggered ();
  w.m_fnameWE = dir.filePath ("261105_184515");
  QFile pending {w.m_fnameWE + ".wav"};
  if (!require (pending.open (QIODevice::WriteOnly | QIODevice::NewOnly),
                "Cannot prepare the undecoded FT4 recording.")) return false;
  pending.close ();
  w.m_bDecoded = false;
  w.killFileTimer.start (60000);
  w.ui->actionWSPR->trigger ();
  if (!require (w.killFileTimer.isActive (), "WSPR cancelled pending FT4 cleanup.")) return false;
  w.killFileTimer.start (0);
  return waitUntil ([&] {return !pending.exists ();}, "Pending FT4 cleanup did not remove the WAV.");
}

bool OperatingBandApplicationTestController::hopping ()
{
  scenario_ = "multi-mode and beacon band hopping";
  for (auto * checkbox : {window_->ui->cb160m, window_->ui->cb80m, window_->ui->cb60m,
       window_->ui->cb40m, window_->ui->cb30m, window_->ui->cb20m, window_->ui->cb17m,
       window_->ui->cb15m, window_->ui->cb12m, window_->ui->cb10m, window_->ui->cb6m,
       window_->ui->cb4m, window_->ui->cb2m, window_->ui->cb70cm, window_->ui->cb80mFT4,
       window_->ui->cb40mFT4, window_->ui->cb30mFT4, window_->ui->cb20mFT4,
       window_->ui->cb17mFT4, window_->ui->cb15mFT4, window_->ui->cb12mFT4,
       window_->ui->cb10mFT4, window_->ui->cb2mMSK, window_->ui->cbQRG1,
       window_->ui->cbQRG2, window_->ui->cbQRG3, window_->ui->cbQRG4,
       window_->ui->cbQRG5, window_->ui->cbQRG6, window_->ui->cbQRG7, window_->ui->cbQRG8})
    checkbox->setChecked (false);
  window_->ui->cb40mFT4->setChecked (true);
  window_->ui->pbBandHopping->setChecked (true);
  window_->bandHopping (true);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return window_->m_mode == "FT4" && state.rx == 7047500 && !state.pendingRx && !state.pendingTx;
  }, "The FT8-to-FT4 hop did not establish its target mode and frequency.")) return false;
  if (!require (window_->processedOperatingBand () == "40m" && window_->ui->bandComboBox->currentText () == "40m"
                && window_->m_bandReportingTimer.interval () == int (600.0 * window_->m_TRperiod),
                "The multi-mode hop completed its band effects before target-mode setup.")) return false;
  window_->ui->pbBandHopping->setChecked (false);

  window_->ui->actionEcho->trigger ();
  if (!require (!window_->m_monitoring,
                "Echo returned with Monitor enabled before the custom-frequency hop.")) return false;
  window_->ui->cb40mFT4->setChecked (false);
  window_->ui->cbQRG1->setChecked (true);
  window_->ui->sbQRG1->setValue (14123);
  window_->ui->pbBandHopping->setChecked (true);
  window_->bandHopping (true);
  if (!waitForFrequency ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return window_->m_mode == "FT8" && state.rx == 14123000 && !state.pendingRx && !state.pendingTx;
  }, "The custom-frequency hop did not leave Echo at its requested frequency.")) return false;
  if (!require (window_->m_monitoring
                && window_->m_bandReportingTimer.interval () == int (600.0 * window_->m_TRperiod),
                "The custom-frequency hop applied Echo monitoring or period behavior after mode setup.")) return false;
  window_->ui->pbBandHopping->setChecked (false);

  window_->ui->actionWSPR->trigger ();
  if (!waitUntil ([&] {return !window_->m_operatingFrequency.snapshot ().pendingRx;},
                   "Entering WSPR left a frequency request pending.")) return false;
  auto const row = window_->m_config.frequencies ()->best_working_frequency (Frequency {7074000});
  Frequency target {0};
  if (!require (window_->workingFrequencyAt (row, target), "The beacon-hop fixture lacks a 40m row.")) return false;
  QTemporaryDir helper_directory;
  if (!require (helper_directory.isValid (), "Cannot isolate the beacon hardware hook.")) return false;
#ifdef Q_OS_WIN
  QFile helper {helper_directory.filePath ("user_hardware.bat")};
  QByteArray const script {"@exit /b 0\r\n"};
#else
  QFile helper {helper_directory.filePath ("user_hardware")};
  QByteArray const script {"#!/bin/sh\nexit 0\n"};
#endif
  if (!require (helper.open (QIODevice::WriteOnly) && helper.write (script) == script.size (),
                "Cannot prepare the isolated beacon hardware hook.")) return false;
  helper.close ();
  if (!require (helper.setPermissions (QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner),
                "Cannot make the isolated beacon hook executable.")) return false;
  auto const previous_environment = window_->p3.processEnvironment ();
  auto environment = QProcessEnvironment::systemEnvironment ();
#ifdef Q_OS_WIN
  environment.insert ("PATH", helper_directory.path () + ";" + environment.value ("SystemRoot") + "/System32");
#else
  environment.insert ("PATH", helper_directory.path () + ":/usr/bin:/bin");
#endif
  window_->p3.setProcessEnvironment (environment);
  BeaconTx::HoppingProposal proposal;
  proposal.frequenciesIndex = row;
  proposal.periodName = "test";
  if (!require (window_->applyBeaconBandChange (proposal), "The beacon hop was rejected.")) return false;
  if (!waitUntil ([&] {
    auto const state = window_->m_operatingFrequency.snapshot ();
    return state.rx == target && !state.pendingRx && !state.pendingTx
      && window_->p3.state () == QProcess::NotRunning;
  }, "The beacon hop or isolated hardware hook did not complete.")) return false;
  window_->p3.setProcessEnvironment (previous_environment);
  if (!require (window_->processedOperatingBand () == "40m" && window_->ui->bandComboBox->currentText () == "40m"
                && window_->p3.exitStatus () == QProcess::NormalExit && window_->p3.exitCode () == 0,
                "The beacon hop lost its operating-band state or hardware-hook isolation.")) return false;
  window_->ui->actionFT8->trigger ();
  return setFrequency (14074000, true);
}

bool OperatingBandApplicationTestController::require (bool condition, QString const& message)
{
  if (!condition) finish (false, scenario_ + ": " + message);
  return condition;
}

void OperatingBandApplicationTestController::finish (bool success, QString const& message)
{
  if (finished_) return;
  finished_ = true;
  succeeded_ = success;
  timeout_.stop ();
  retry_.stop ();
  window_->m_guiTimer.stop ();
  window_->cancelWaitRetry (true);
  window_->cancelWaitRetry (false);
  window_->auto_tx_mode (false);
  std::cerr << "WSJT-X operating-band integration: " << message.toStdString () << std::endl;
  QCoreApplication::exit (success ? EXIT_SUCCESS : EXIT_FAILURE);
}
