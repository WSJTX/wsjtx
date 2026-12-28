// SPDX-License-Identifier: GPL-3.0-or-later
#include "BestSPApplicationTestController.hpp"
#include "GuiTestTrace.hpp"

#include <cstdlib>
#include <algorithm>
#include <functional>
#include <iostream>
#include <limits>
#include <utility>

#include <QAction>
#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include "ApplicationPaths.hpp"
#include "tests/integration/GuiTestWorkspace.hpp"
#include <QStatusBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>
#include <QTimerEvent>
#include <QToolButton>
#include <QTranslator>
#include <QTreeWidget>
#include <QVector>

#include "Audio/AudioInputSource.hpp"
#include "Audio/AudioOutputSink.hpp"
#include "DecodeClassification.hpp"
#include "DecodeRuleSettings.hpp"
#include "DecoderBackend.hpp"
#include "MultiSettings.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "commons.h"
#include "models/Bands.hpp"
#include "ui_mainwindow.h"
#include "widgets/mainwindow.h"

extern dec_data_t& dec_data;
extern int g_iptt;
extern bool m_txing;
extern bool m_muted;
extern bool pounce;
extern bool wait_and_call;
extern bool no_wait_and_call;
extern bool programStart;

namespace
{
  auto const unified_rules_key = QStringLiteral ("Configuration/UnifiedDecodeRules");
  auto const damaged_rules = QStringLiteral ("unreadable decode rules");

  class ScriptedDecoderBackend final : public DecoderBackend
  {
  public:
    bool schedulesDecodes () const override {return false;}
    void start (LaunchSettings const&) override
    {
      running_ = true;
      Q_EMIT processStarted ();
      Q_EMIT launched ();
      Q_EMIT becameReady ();
    }
    void restart () override
    {
      Q_EMIT restartInitiated ();
      abandonDecode ();
      Q_EMIT launched ();
      Q_EMIT becameReady ();
    }
    void prepareForClose () override {abandonDecode ();}
    void shutdownAtClose () override {running_ = false;}
    bool ready () const override {return running_;}
    bool running () const override {return running_;}
    bool restartInProgress () const override {return false;}
    void beginInput () override {retained_.fromCurrentInput = false;}
    void acceptAudio (short const *, int) override {}
    void applySettings (decoder_params_t const&) override {}
    bool submit (Audio audio) override
    {
      if (!running_ || active_ || (audio == Audio::Retained && !retained_.available)) return false;
      submitted_ = audio == Audio::Retained ? retained_
        : RetainedAudio {true, dec_data.params.nmode, dec_data.params.ntrperiod, true};
      active_ = ++next_;
      return true;
    }
    std::unique_ptr<CapturedDecode> capture () override {return {};}
    bool submit (CapturedDecode const&) override {return false;}
    void abandonDecode () override {active_ = 0; pending_.clear (); retained_ = {};}
    void discardRetainedAudio () override {retained_ = {};}
    RetainedAudio retainedAudio () const override {return retained_;}
    qint64 activeRequest () const override {return active_;}
    bool hasPendingOutput () const override {return !pending_.isEmpty ();}
    void deliverOutput (OutputHandler const& handler) override
    {
      while (!pending_.isEmpty ())
        {
          auto output = pending_.takeFirst ();
          if (output.current && output.kind == Output::Kind::CycleFinished)
            {
              active_ = 0;
              retained_ = submitted_;
            }
          handler (output);
        }
    }
    bool activeProgress (qint32& progress) const override {progress = 0; return active_;}
    QString failureDetail (QString const& reason) override {return reason;}
    QByteArray diagnosticsTail () override {return {};}
    QString diagnostics () const override {return QStringLiteral ("scripted Best S+P backend");}

    void record (QString const& payload, int snr = -10, int frequency = 1900,
                 QString const& time = "120000")
    {
      recordLine (QString {"%1 %2  0.3 %3 +  "}.arg (time).arg (snr, 3).arg (frequency, 4)
                  + payload + '\n');
    }
    void recordLine (QString const& line)
    {
      Output output;
      output.kind = Output::Kind::Record;
      output.current = true;
      output.request = active_;
      output.text = line.toUtf8 ();
      deliver (output);
    }
    void complete (bool stale = false)
    {
      Output output;
      output.kind = Output::Kind::CycleFinished;
      output.current = !stale;
      output.request = stale ? active_ - 1 : active_;
      output.counts.decoded = 1;
      deliver (output);
    }

  private:
    void deliver (Output const& output)
    {
      pending_.append (output);
      Q_EMIT outputAvailable ();
    }
    bool running_ {false};
    qint64 active_ {0};
    qint64 next_ {0};
    RetainedAudio submitted_;
    RetainedAudio retained_;
    QVector<Output> pending_;
  };

  class SilentAudioInput final : public AudioInputSource
  {
  public:
    void start (AudioDeviceInfo const&, int, AudioDevice *, unsigned,
                AudioDevice::Channel) override {}
    void suspend () override {}
    void resume () override {}
    void stop () override {}
    void reset (bool) override {}
  };

  class SilentAudioOutput final : public AudioOutputSink
  {
  public:
    void setFormat (AudioDeviceInfo const&, unsigned, int) override {}
    void restart (QIODevice *, TxEvidence::TxPlaybackContext, qint64) override {}
    void suspend () override {}
    void resume () override {}
    void reset () override {}
    void stop () override {}
    void setAttenuation (qreal) override {}
    void resetAttenuation () override {}
    int bufferSize () const override {return 0;}
  };
}

std::unique_ptr<DecoderBackend> makeBestSPTestBackend ()
{
  return std::make_unique<ScriptedDecoderBackend> ();
}

std::unique_ptr<AudioInputSource> makeBestSPTestAudioInput ()
{
  return std::make_unique<SilentAudioInput> ();
}

std::unique_ptr<AudioOutputSink> makeBestSPTestAudioOutput ()
{
  return std::make_unique<SilentAudioOutput> ();
}

void deliverScriptedTestDecode (DecoderBackend * backend, QString const& line)
{
  static_cast<ScriptedDecoderBackend *> (backend)->recordLine (line);
}

void completeScriptedTestDecode (DecoderBackend * backend)
{
  static_cast<ScriptedDecoderBackend *> (backend)->complete ();
}

QString BestSPApplicationTestController::prepareSettings (QSettings * settings)
{
  settings->clear ();
  auto const restart_source = qEnvironmentVariable ("WSJT_TEST_DECODE_RULES_V2_RESTART");
  if (!restart_source.isEmpty ())
    {
      QSettings source {restart_source, QSettings::IniFormat};
      source.sync ();
      if (source.status () != QSettings::NoError || source.allKeys ().isEmpty ())
        return "Cannot read the saved restart profile.";
      for (auto const& key : source.allKeys ()) settings->setValue (key, source.value (key));
      for (auto const& key : {"Configuration/SaveDir", "Configuration/AzElDir",
                              "Configuration/AdifLogFile", "MRUdir"}) settings->remove (key);
    }
  else
    {
      settings->setValue ("Configuration/MyCall", "K1ABC");
      settings->setValue ("Configuration/MyGrid", "FN42");
      settings->setValue ("Configuration/Rig", TransceiverFactory::basic_transceiver_name_);
      settings->setValue ("Configuration/HighlightOrange", true);
      settings->setValue ("Configuration/HighlightOrangeCallsigns", "K8WNT,");
      settings->setValue ("Configuration/alert_Enabled", true);
      settings->setValue ("Configuration/alert_Wanted", true);
      settings->setValue ("Configuration/Blacklisted", true);
      settings->setValue ("Configuration/Blacklist1", "JA2BAD");
      settings->setValue ("Configuration/Territory1", "Canada");
      settings->setValue ("Common/HideTerritory1", true);
      settings->setValue ("Configuration/BestSPNewDXCC", true);
      settings->setValue ("Configuration/BestSPNewCallOnBand", true);
      auto highlights = DecodeHighlightingModel::default_items ();
      std::reverse (highlights.begin (), highlights.end ());
      for (auto& highlight : highlights) highlight.enabled_ = false;
      settings->setValue ("Configuration/DecodeHighlighting", QVariant::fromValue (highlights));
      settings->setValue ("Configuration/DXCCEntity", false);
      settings->setValue ("Configuration/UDPServer", "");
      settings->setValue ("Configuration/PSKReporter", false);
      settings->setValue ("Tune/Mode", "FT4");
      settings->setValue ("Tune/Monitor", false);
      settings->setValue ("Common/Splash_v1.7", false);
      if (qEnvironmentVariableIsSet ("WSJT_TEST_DECODE_RULES_RECOVERY"))
        {
          settings->setValue (unified_rules_key, damaged_rules);
          settings->setValue ("Common/HideEU", true);
        }
    }
  GuiTestTrace::phase ("seed.sync");
  settings->sync ();
  if (settings->status () != QSettings::NoError || QFileInfo::exists (settings->fileName () + ".lock"))
    return "Cannot synchronize the isolated settings.";
  GuiTestTrace::phase ("seed.synced");
  QDir const data {ApplicationPaths::data ()};
  if (!QDir {}.mkpath (data.path ())) return "Cannot create isolated Best S+P data directory.";
  QFile countries {data.filePath ("cty.dat")};
  if (!countries.open (QIODevice::WriteOnly | QIODevice::Text)) return countries.errorString ();
  QByteArray const contents {
    "United States:05:08:NA:38:97:5:K\nK,W,N;\n"
    "Japan:25:45:AS:36:-138:-9:JA\nJA;\n"
    "Canada:05:09:NA:45:76:5:VE\nVE;\n"};
  if (countries.write (contents) != contents.size ()) return countries.errorString ();
  QFile lotw {data.filePath ("lotw-user-activity.csv")};
  if (!lotw.open (QIODevice::WriteOnly | QIODevice::Text)) return lotw.errorString ();
  auto const lotw_line = QStringLiteral ("JA1ABC,%1,00:00:00\n").arg (QDate::currentDate ().toString (Qt::ISODate)).toUtf8 ();
  if (lotw.write (lotw_line) != lotw_line.size ()) return lotw.errorString ();
  return {};
}

BestSPApplicationTestController::BestSPApplicationTestController (
  MainWindow * window, DecoderBackend * backend, QObject * parent)
  : QObject {parent}, window_ {window}, backend_ {backend}
{
  retry_.setSingleShot (true);
  retry_.setInterval (20);
  connect (&retry_, &QTimer::timeout, this, [this] {prepare ();});
  timeout_.setSingleShot (true);
  timeout_.setInterval (10000);
  connect (&timeout_, &QTimer::timeout, this, [this] {
    finish (false, "Timed out preparing the isolated logbook and dummy radio.");
  });
}

void BestSPApplicationTestController::begin ()
{
  GuiTestTrace::phase ("controller.begin");
  window_->m_guiTimer.stop ();
  timeout_.start ();
  prepare ();
}

void BestSPApplicationTestController::prepare ()
{
  if (finished_) return;
  if (programStart || !backend_->ready () || window_->m_logBook.countries ()->lookup ("JA1ABC")
      .identity (AD1CCty::EntityView::DXCC).name.isEmpty ())
    {
      retry_.start ();
      return;
    }
  if (!require (window_->m_config.is_dummy_rig (), "Test requires the dummy radio.")) return;
  if (!require (window_->m_config.transceiver_online (), "Cannot open the dummy radio.")) return;
  if (!window_->m_rigState.online ())
    {
      retry_.start ();
      return;
    }
  auto const state = window_->m_operatingFrequency.snapshot ();
  if (state.pendingRx || state.pendingTx || window_->m_pendingModeRetune.pending ()
      || window_->m_modeEntries.active ())
    {
      retry_.start ();
      return;
    }
  if (window_->m_mode != "FT4")
    {
      window_->on_actionFT4_triggered ();
      window_->m_guiTimer.stop ();
      retry_.start ();
      return;
    }
  if (state.rx != 14080000 || window_->m_rigState.frequency () != 14080000)
    {
      if (!require (window_->requestBandChange (
                      14080000, MainWindow::FrequencyRequestOrigin::User),
                    "Cannot initialize the dummy radio frequency.")) return;
      retry_.start ();
      return;
    }
  timeout_.stop ();
  window_->m_guiTimer.stop ();
  if (!require (window_->m_logBook.add ("W1AAA", "FN31", "20m", "FT4",
                 "<call:5>W1AAA <gridsquare:4>FN31 <band:3>20m <mode:3>FT4"),
                "Cannot initialize isolated worked-before history.")) return;
  if (run ()) finish (true, "All Best S+P application scenarios passed.");
}

bool BestSPApplicationTestController::waitUntil (
  std::function<bool()> const& ready, QString const& failure)
{
  if (ready ()) return true;
  QEventLoop loop;
  QTimer poll;
  QTimer watchdog;
  poll.setInterval (5);
  watchdog.setSingleShot (true);
  connect (&poll, &QTimer::timeout, &loop, [&] {if (ready ()) loop.quit ();});
  connect (&watchdog, &QTimer::timeout, &loop, &QEventLoop::quit);
  poll.start ();
  watchdog.start (5000);
  loop.exec ();
  return require (ready (), failure);
}

bool BestSPApplicationTestController::startRequest (quint64 frequency, QString const& scenario)
{
  scenario_ = scenario;
  window_->setBestSPArmed (false);
  if (!waitUntil ([this] {
        auto const state = window_->m_operatingFrequency.snapshot ();
        return !state.pendingRx && !state.pendingTx && !window_->m_pendingModeRetune.pending ()
          && !window_->m_modeEntries.active ();
      }, "Radio activity did not settle before preparing the scripted request.")) return false;
  window_->m_operatingFrequency = OperatingFrequency {frequency};
  window_->m_operatingFrequency.requestNominal (frequency, {}, false);
  window_->m_freqNominalPeriod = frequency;
  window_->m_currentBandPeriod = window_->nominalRxBand ();
  window_->m_dateTimeSeqStart = QDateTime::currentDateTimeUtc ();
  window_->m_diskData = false;
  window_->m_QSOProgress = QsoProgress::Calling;
  window_->m_auto = false;
  window_->m_tune = false;
  window_->m_transmitting = false;
  window_->m_tx_when_ready = false;
  window_->ptt1Timer.stop ();
  window_->ptt0Timer.stop ();
  window_->m_autoRespondPeriodState = {};
  window_->cancelAutomaticCQSelection ();
  window_->m_autoRespondScores.reset ();
  window_->m_autoRespondSelectionLatch.clear ();
  window_->m_bCallingCQ = false;
  window_->m_bAutoReply = false;
  pounce = false;
  wait_and_call = false;
  no_wait_and_call = false;
  g_iptt = 0;
  m_txing = false;
  window_->ui->autoButton->setChecked (false);
  window_->ui->dxCallEntry->clear ();
  window_->m_hisCall.clear ();
  window_->m_hisGrid.clear ();
  window_->ui->dxGridEntry->clear ();
  window_->ui->actionHideAS->setChecked (false);
  window_->ui->actionIgnoreB4->setChecked (false);
  window_->m_config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
  window_->m_config.set_decode_rule_menu_switch ("ShowHiddenCallers", false);
  window_->ui->respondComboBox->setCurrentIndex (
    window_->ui->respondComboBox->findData (static_cast<int> (AutoRespondPolicy::None)));
  window_->ui->cbBypass->setChecked (false);
  dec_data.params = {};
  dec_data.params.nmode = 5;
  dec_data.params.ntrperiod = 7;
  dec_data.params.newdat = true;
  if (!require (window_->publishDecodeRequest (true) == MainWindow::DecodePublishResult::Published,
                "Request did not pass through MainWindow publication.")) return false;
  window_->ui->pbBestSP->click ();
  if (!require (window_->activeDecodeOperatingContextMatchesCurrent (),
                "Published context does not match the fixture operating state.")) return false;
  return require (window_->m_bestSP.armed () && window_->ui->pbBestSP->isChecked (),
                  "Best S+P did not arm through its button.");
}

bool BestSPApplicationTestController::record (QString const& payload)
{
  static_cast<ScriptedDecoderBackend *> (backend_)->record (payload);
  if (!require (window_->m_bestSP.armed (), "CQ processing canceled the arming intent.")) return false;
  return require (window_->ui->dxCallEntry->text ().isEmpty ()
                  && window_->m_QSOProgress == QsoProgress::Calling,
                  "A decode selected a station before completion.");
}

bool BestSPApplicationTestController::complete (QString const& expectedCall)
{
  if (!require (window_->activeDecodeOperatingContextMatchesCurrent ()
                && !window_->ptt1Timer.isActive () && !window_->m_transmitting && !m_txing
                && !g_iptt && !window_->m_tx_when_ready,
                QString {"Completion preconditions changed in the fixture: request frequency=%1, current frequency=%2."}
                  .arg (window_->m_activeJt9Decode.context.periodFrequency)
                  .arg (window_->m_operatingFrequency.rx ()))) return false;
  static_cast<ScriptedDecoderBackend *> (backend_)->complete ();
  if (!require (!backend_->activeRequest () && !window_->decoderBusy (),
                "Completion did not consume backend and GUI request ownership.")) return false;
  if (!require (window_->ui->dxCallEntry->text () == expectedCall,
                QString {"Expected selected call '%1', got '%2'; mode=%3 band=%4 armed=%5 feedback=%6."}
                  .arg (expectedCall, window_->ui->dxCallEntry->text (), window_->m_mode,
                        window_->nominalRxBand ()).arg (window_->m_bestSP.armed ())
                  .arg (window_->ui->pbBestSP->accessibleDescription ()))) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;
  return true;
}

bool BestSPApplicationTestController::run ()
{
  if (qEnvironmentVariableIsSet ("WSJT_TEST_DECODE_RULES_RECOVERY")) return decodeRuleRecovery ();
  if (qEnvironmentVariableIsSet ("WSJT_TEST_DECODE_RULES_V2_RESTART")) return verifyRestartedV2Profile ();
  auto * scripted = static_cast<ScriptedDecoderBackend *> (backend_);
  if (!require (window_->m_config.unified_decode_rules_available (),
                "The legacy profile did not migrate to Decode Rules.")) return false;
  if (!previewRuleExamples () || !workedTodaySelections ()) return false;
  for (auto const& candidate : {QStringLiteral ("JA2BAD"), QStringLiteral ("VE3ABC")})
    {
      auto const payload = QStringLiteral ("CQ %1 FN31").arg (candidate);
      for (bool bypass : {false, true})
        {
          if (!startRequest (14080000, QString {"Migrated %1 with BP %2"}.arg (candidate, bypass ? "on" : "off")))
            return false;
          window_->ui->cbBypass->setChecked (bypass);
          auto* pane = window_->bandActivityDisplay ();
          pane->clear ();
          if (!record (payload)) return false;
          if (!require (pane->toPlainText ().contains (payload) == bypass,
                        "Band Activity did not apply the migrated filter and bypass.")) return false;
          auto const samples = window_->decodeRuleSamples ();
          if (!require (!samples.isEmpty () && samples.first ().context.legacy_sender_ == candidate,
                        "The editor did not capture the filtered decode.")) return false;
          auto const preview = window_->previewBuiltinDecodeRules (window_->m_config.builtin_decode_rules (), samples.first ());
          if (!require (preview.hides_band_activity == !bypass && preview.filters_automatic_selection == !bypass,
                        "Preview disagrees with migrated filter and bypass.")) return false;
          if (!record ("CQ W1AW FN31") || !complete (bypass ? candidate : QStringLiteral ("W1AW"))) return false;
        }
    }

  {
    if (!startRequest (14080000, "Keep callers visible with explicit display exclusions")) return false;
    auto& config = window_->m_config;
    auto * pane = window_->bandActivityDisplay ();
    auto * cq_only = window_->ui->cbCQonly;
    auto const cq_only_before = cq_only->isChecked ();
    auto restore = qScopeGuard ([&] {
      cq_only->setChecked (cq_only_before);
      config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
      config.set_decode_rule_menu_switch ("ShowHiddenCallers", false);
      config.set_decode_rule_menu_switch ("KeepCallersVisible", false);
      config.set_decode_rule_menu_switch ("Whitelisted", false);
      config.set_decode_rule_menu_switch ("FiltersForWaitAndPounceOnly", false);
    });
    if (!require (config.set_decode_rule_menu_switch ("KeepCallersVisible", true),
                  "Could not enable caller visibility.")) return false;
    cq_only->setChecked (true);
    auto check_caller = [&] (QString const& payload, bool visible, bool expect_keep_caller = true) {
      pane->clear ();
      if (!record (payload)) return false;
      auto const samples = window_->decodeRuleSamples ();
      if (!require (!samples.isEmpty (), "No sample was captured for the caller.")) return false;
      auto const preview = window_->previewBuiltinDecodeRules (config.builtin_decode_rules (), samples.first ());
      auto const sender_and_exchange = payload.section (QLatin1Char (' '), 1);
      return require (pane->toPlainText ().contains (sender_and_exchange) == visible
                        && preview.keeps_caller_visible == (visible && expect_keep_caller)
                        && preview.hides_band_activity != visible
                        && preview.filters_automatic_selection,
                      QString {"Live or preview caller visibility disagreed for %1."}.arg (payload));
    };
    pane->clear ();
    scripted->record ("K2ABC W1AW -10", -10, 1900, "120015");
    if (!require (config.insert_blank () && pane->toPlainText ().isEmpty (),
                  "A CQ-only hidden row left an orphan period separator.")) return false;
    scripted->record ("K1ABC VE3ABC -09", -10, 1900, "120015");
    if (!require (pane->toPlainText ().contains ("------") && pane->toPlainText ().contains ("VE3ABC -09"),
                  "The first restored caller did not receive a period separator.")) return false;
    scripted->record ("K1ABC VE3ABC -08", -10, 1900, "120015");
    if (!require (pane->document ()->blockCount () == 3,
                  "A second caller in the same period received a duplicate separator.")) return false;

    if (!check_caller ("K1ABC VE3ABC -10", true)
        || !check_caller ("K1ABC JA2BAD -10", false)
        || !check_caller ("<...> VE3ABC R-10", false)) return false;

    // Hidden stations stay hidden even when calling us unless ShowHiddenCallers is enabled.
    config.mutate_hidden_stations ([] (auto& list) {
      list = {DecodeRules::HiddenStationEntry {QStringLiteral ("VE3ABC"), false, true}};
    });
    if (!check_caller ("K1ABC VE3ABC R-10", false)) return false;
    if (!require (config.set_decode_rule_menu_switch ("ShowHiddenCallers", true),
                  "Could not enable ShowHiddenCallers.")) return false;
    if (!check_caller ("K1ABC VE3ABC R-09", true, true)) return false;
    if (!require (config.set_decode_rule_menu_switch ("ShowHiddenCallers", false),
                  "Could not disable ShowHiddenCallers.")) return false;

    config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
    if (!require (config.set_decode_rule_menu_switch ("Whitelisted", true),
                  "Could not enable the whitelist.")) return false;
    if (!check_caller ("K1ABC VE3ABC -11", false)) return false;
    if (!require (config.set_decode_rule_menu_switch ("FiltersForWaitAndPounceOnly", true),
                  "Could not restrict filters to automatic selection.")) return false;
    if (!check_caller ("K1ABC VE3ABC -12", true)
        || !check_caller ("K1ABC JA2BAD -13", true)
        || !complete ({})) return false;
  }
  {
    scenario_ = "Preview preserves a rover's recent grid at reception";
    DecodeOperatingContext reception;
    reception.mode = "FT8";
    reception.band = "20m";
    reception.myGrid = "FN31";
    reception.trPeriod = 15;
    reception.sequenceStart = QDateTime::currentDateTimeUtc ().addSecs (-30);
    auto observe = [&] (QString const& payload) {
      reception.captureReceivedSamples (12000);
      window_->rememberDecodeRuleSample (DecodedText {QString {"120000 -10  0.2 1000 ~  "} + payload}, reception);
      reception.sequenceStart = reception.sequenceStart.addSecs (5);
    };
    observe ("CQ W9XYZ FN42");
    observe ("K1ABC W9XYZ -10");
    observe ("CQ W9XYZ EM12");
    auto const samples = window_->decodeRuleSamples ();
    if (!require (samples.size () >= 3 && samples.at (1).context.legacy_sender_ == "W9XYZ",
                  "The rover's first follow-up sample is missing.")) return false;
    auto const& old_sender = samples.at (1).context.calls_.last ();
    auto const& new_sender = samples.first ().context.calls_.first ();
    if (!require (old_sender.is_target_ && old_sender.grid_.isEmpty () && old_sender.recent_grid_ == "FN42"
                    && old_sender.recent_grid_provenance_.source_ == DecodeRules::FactSource::RecentDecode
                    && old_sender.recent_grid_provenance_.observed_at_.isValid ()
                    && new_sender.grid_ == "EM12",
                  "A later rover report changed an earlier preview sample.")) return false;
  }

  if (!startRequest (14080000, "late DXCC priority")
      || !record ("CQ W1AW FN31") || !record ("CQ JA1ABC PM95")
      || !complete ("JA1ABC")) return false;

  if (!startRequest (14080000, "first observed tie")
      || !record ("CQ W1AW FN31") || !record ("CQ W9XYZ EN50")
      || !complete ("W1AW")) return false;

  if (!startRequest (14080000, "current filter fallback")
      || !record ("CQ JA1ABC PM95") || !record ("CQ W1AW FN31")) return false;
  window_->ui->actionHideAS->setChecked (true);
  if (!complete ("W1AW")) return false;

  if (!startRequest (14080000, "authoritative completion identity")
      || !record ("CQ JA1ABC PM95")) return false;
  scripted->complete (true);
  if (!require (window_->decoderBusy () && window_->ui->dxCallEntry->text ().isEmpty (),
                "A stale completion selected or consumed the active request.")
      || !complete ("JA1ABC")) return false;

  if (!startRequest (1000000, "unknown band has no callsign-on-band eligibility")) return false;
  auto const knownEntity = classifyDecode (DecodedText {"120000 -10  0.3 1900 +  CQ W1AW FN31"},
                                          "FT4", window_->nominalRxBand (), window_->m_logBook);
  if (!require (knownEntity.worked && knownEntity.worked->entity && !knownEntity.workedOnBand,
                "Fixture must have worked entity facts and absent band facts.")
      || !record ("CQ W1AW FN31") || !complete ({})) return false;

  if (!startRequest (1000000, "invalid sender cannot become a DXCC opportunity")
      || !record ("CQ NOTACALL FN31") || !complete ({})) return false;

  if (!startRequest (1000000, "unknown band retains new DXCC eligibility")) return false;
  window_->ui->actionIgnoreB4->setChecked (true);
  auto const newEntity = classifyDecode (DecodedText {"120000 -10  0.3 1900 +  CQ JA1ABC PM95"},
                                        "FT4", window_->nominalRxBand (), window_->m_logBook);
  if (!require (newEntity.worked && !newEntity.worked->entity && !newEntity.workedOnBand,
                 "Fixture must have new entity facts and absent band facts.")
      || !record ("CQ JA1ABC PM95") || !complete ("JA1ABC")) return false;
  return armingEligibility () && audioFrequencyChanges () && feedbackLifecycle ()
    && competingCQSelections () && contextAndReplyPaths () && translatedSelections ()
    && settingsCQSelection () && pounceSelections () && hiddenDecodeAlert ()
    && customRowAndOverlayAcceptanceTest ();
}

bool BestSPApplicationTestController::workedTodaySelections ()
{
  scenario_ = "Worked Today selection and display";
  auto& config = window_->m_config;
  QFile log {config.writeable_data_dir ().absoluteFilePath ("wsjtx.log")};
  if (!require (log.open (QIODevice::WriteOnly | QIODevice::NewOnly),
                "Could not create the isolated text log.")) return false;
  auto restore = qScopeGuard ([&] {
    log.remove ();
    window_->read_txLog ();
    window_->ui->cbBypass->setChecked (false);
    config.set_decode_rule_menu_switch ("IgnoreToday", false);
    config.set_decode_rule_menu_switch ("HideToday", false);
    config.set_decode_rule_menu_switch ("HighlightToday", false);
  });
  // Keep the live decode worked even if the test straddles UTC midnight.
  auto const today = QDateTime::currentDateTimeUtc ().date ();
  for (auto const& date : {today, today.addDays (1)})
    {
      auto const line = QStringLiteral ("%1,12:00:00,%1,12:01:00,JA1ABC,PM95,7.074000,FT8,-10,-12,,,,,,,\n")
        .arg (date.toString (Qt::ISODate)).toUtf8 ();
      if (!require (log.write (line) == line.size (), "Could not seed the isolated text log.")) return false;
    }
  log.close ();
  window_->read_txLog ();

  DecodeClassification facts;
  facts.sender = "JA1ABC";
  auto draft = config.builtin_decode_rules ();
  draft.options.insert ("IgnoreToday", true);
  auto const after_last_contact = today.addDays (2);
  if (!require (!window_->selectionExclusions (facts, after_last_contact, &draft).workedRecently,
                "Today's exclusion included yesterday without the option.")) return false;
  draft.options.insert ("TwoDays", true);
  if (!require (window_->selectionExclusions (facts, after_last_contact, &draft).workedRecently,
                "The draft did not extend the exclusion to yesterday.")) return false;

  if (!require (config.set_decode_rule_menu_switch ("HighlightToday", true),
                "Could not enable Worked Today highlighting.")) return false;
  for (bool ignore : {false, true})
    {
      if (!require (config.set_decode_rule_menu_switch ("IgnoreToday", ignore)
                    && config.set_decode_rule_menu_switch ("HideToday", !ignore),
                    "Could not configure Worked Today filters.")) return false;
      for (bool bypass : {false, true})
        {
          if (!startRequest (14080000, QString {"%1 Today with BP %2"}
                             .arg (ignore ? "Ignore" : "Hide", bypass ? "on" : "off"))) return false;
          window_->ui->cbBypass->setChecked (bypass);
          auto * pane = window_->bandActivityDisplay ();
          pane->clear ();
          if (!record ("CQ JA1ABC PM95")) return false;
          auto const samples = window_->decodeRuleSamples ();
          if (!require (!samples.isEmpty () && samples.first ().context.legacy_sender_ == "JA1ABC",
                        "The logged caller was missing from the preview samples.")) return false;
          auto const& rules = config.builtin_decode_rules ();
          auto const preview = window_->previewBuiltinDecodeRules (rules, samples.first ());
          bool const hidden = !ignore && !bypass;
          bool const excluded = true;
          if (!require (pane->toPlainText ().contains ("CQ JA1ABC PM95") == !hidden
                        && preview.hides_band_activity == hidden
                        && preview.filters_automatic_selection == excluded,
                        "Worked Today visibility or selection disagreed with preview.")) return false;
          auto const highlights = window_->workedStatusHighlights (samples.first ().context);
          if (!require (highlights.contains (qMakePair (QStringLiteral ("JA1ABC"), Theme::Text::Ignored)),
                        "Worked Today did not highlight the received sender.")) return false;
          auto example = samples.first ();
          example.example.emplace ();
          auto const synthetic = window_->previewBuiltinDecodeRules (rules, example);
          if (!require (!synthetic.hides_band_activity && !synthetic.filters_automatic_selection,
                        "The operator's text log affected a synthetic example.")) return false;
          if (!record ("CQ W1AW FN31") || !complete (excluded ? "W1AW" : "JA1ABC")) return false;
        }
    }
  return true;
}

bool BestSPApplicationTestController::decodeRuleRecovery ()
{
  scenario_ = "Legacy Filters menu persists edits during decode-rule recovery";
  auto * europe = window_->ui->actionHideEU;
  auto * asia = window_->ui->actionHideAS;
  if (!require (!window_->m_config.unified_decode_rules_available () && europe->isVisible () && europe->isChecked ()
                && asia->isVisible () && !asia->isChecked (), "Expected the saved legacy Filters menu in recovery mode.")) return false;
  europe->trigger ();
  asia->trigger ();
  QSettings saved {window_->m_settings->fileName (), QSettings::IniFormat};
  auto const reopened = DecodeRules::load_decode_rule_profile (saved);
  if (!require (saved.status () == QSettings::NoError && saved.value (unified_rules_key) == damaged_rules
                && reopened.status == DecodeRules::RuleSettingsStatus::Invalid
                && !reopened.builtins.enabled ("HideEU") && reopened.builtins.enabled ("HideAS"),
                "The quick toggles must preserve the unreadable document and save the legacy values.")) return false;

  bool rebuilt {false};
  QTimer::singleShot (0, this, [&] {
    auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
    auto close = qScopeGuard ([dialog] {if (dialog) dialog->reject ();});
    auto * button = dialog ? dialog->findChild<QPushButton *> ("decode_rules_recover_button") : nullptr;
    if (!require (button && button->isVisible (), "The Decode Rules page must offer a rebuild.")) return;
    auto answer = [this] (QMessageBox::StandardButton choice) {
      QTimer::singleShot (0, this, [choice] {
        if (auto * prompt = qobject_cast<QMessageBox *> (QApplication::activeModalWidget ()))
          if (auto * button = prompt->button (choice)) button->click ();
      });
    };
    answer (QMessageBox::No);
    button->click ();
    if (!require (!window_->m_config.unified_decode_rules_available () && button->isVisible (),
                  "Declining recovery must keep the rebuild available.")) return;
    answer (QMessageBox::Yes);
    button->click ();
    auto * editor = dialog->findChild<QWidget *> ("decode_rules_editor_host");
    rebuilt = require (editor && editor->isVisible () && !button->isVisible (),
                       "Rebuilding must reopen the editor in the same dialog.");
  });
  auto * shortcut = window_->ui->menuFilters->findChild<QAction *> ("actionEditDecodeRules");
  if (!require (shortcut, "Could not find the Decode Rules shortcut.")) return false;
  shortcut->trigger ();

  saved.sync ();
  auto const recovered = DecodeRules::load_decode_rule_profile (saved);
  saved.beginGroup ("Configuration/DecodeRulesRecoveryBackups");
  auto const backups = saved.childKeys ();
  return rebuilt && require (window_->m_config.unified_decode_rules_available ()
                             && recovered.status == DecodeRules::RuleSettingsStatus::Valid
                             && !europe->isChecked () && asia->isChecked ()
                             && !recovered.builtins.enabled ("HideEU") && recovered.builtins.enabled ("HideAS")
                             && backups.size () == 1 && saved.value (backups.first ()) == damaged_rules,
                             "Recovery must retain the legacy filter edits and back up the unreadable document.");
}

bool BestSPApplicationTestController::previewRuleExamples ()
{
  scenario_ = "Filters menu opens the editor with deterministic sample results";
  auto * shortcut = window_->ui->menuFilters->findChild<QAction *> ("actionEditDecodeRules");
  if (!require (shortcut, "Could not find the Decode Rules shortcut.")) return false;
  window_->ui->cbBypass->setChecked (false);
  auto * hide_worked = window_->ui->actionHideB4;
  if (!require (hide_worked->isVisible () && !hide_worked->isChecked (),
                "Hide Worked Before must remain available in the Filters menu.")) return false;
  hide_worked->trigger ();
  QSettings saved {window_->m_settings->fileName (), QSettings::IniFormat};
  if (!require (DecodeRules::load_decode_rule_profile (saved).builtins.enabled ("HideB4")
                && !saved.value ("Common/HideB4", false).toBool (),
                "The quick toggle must update the unified profile and leave the legacy setting alone.")) return false;
  bool verified {false};
  QTimer::singleShot (0, this, [&] {
    auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
    auto close = qScopeGuard ([dialog] {if (dialog) dialog->reject ();});
    if (!require (dialog && dialog->objectName () == "simple_decode_settings_dialog",
                  "The shortcut must open the simple Filters, Colors & Alerts dialog.")) return;
    auto * worked_b4 = dialog->findChild<QComboBox *> ("simple_worked_b4_combo");
    auto * tree = dialog->findChild<QTreeWidget *> ("simple_highlights_tree");
    auto * adv_btn = dialog->findChild<QPushButton *> ("simple_advanced_rules_button");
    if (!require (worked_b4 && tree && adv_btn, "Expected simple page controls and Advanced Rules button.")) return;
    if (!require (worked_b4->currentIndex () == 2, "The editor must reflect the quick HideB4 toggle.")) return;

    // Stage 1: Verify preview reflects Hide Worked Before before changing anything.
    bool stage1_ok {false};
    QTimer::singleShot (0, dialog, [&] {
      auto * adv = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close_adv = qScopeGuard ([adv] {if (adv) adv->reject ();});
      if (!adv || adv->objectName () != "decode_rules_dialog") return;
      auto * samples = adv->findChild<QComboBox *> ("decode_rule_sample");
      auto * preview = adv->findChild<QTextBrowser *> ("decode_rule_preview");
      if (!samples || !preview) return;
      auto select_sample = [samples] (QString const& payload) {
        auto const row = samples->findText (payload, Qt::MatchContains);
        if (row < 0) return false;
        samples->setCurrentIndex (row);
        return true;
      };
      stage1_ok = select_sample ("CQ DL1ABC JO31") && preview->toPlainText ().contains ("Hidden in Band Activity")
        && select_sample ("CQ K1ABC FN42") && preview->toPlainText ().contains ("history is unavailable");
    });
    adv_btn->click ();
    if (!require (stage1_ok, "Advanced Rules preview did not explain Hide Worked Before and unknown history.")) return;

    // Stage 2: Turn off HideB4 and enable CQ color + sound independently on the simple page, then verify preview.
    worked_b4->setCurrentIndex (0);
    QTreeWidgetItem * cq_item {nullptr};
    for (int i = 0; i < tree->topLevelItemCount (); ++i)
      {
        if (tree->topLevelItem (i)->data (0, Qt::UserRole).toInt ()
            == static_cast<int> (DecodeHighlightingModel::Highlight::CQ))
          {
            cq_item = tree->topLevelItem (i);
            break;
          }
      }
    if (!require (cq_item, "Could not find CQ row on simple page.")) return;
    cq_item->setCheckState (1, Qt::Checked);
    cq_item->setCheckState (2, Qt::Checked);

    bool stage2_ok {false};
    QTimer::singleShot (0, dialog, [&] {
      auto * adv = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close_adv = qScopeGuard ([adv] {if (adv) adv->reject ();});
      if (!adv || adv->objectName () != "decode_rules_dialog") return;
      auto * samples = adv->findChild<QComboBox *> ("decode_rule_sample");
      auto * preview = adv->findChild<QTextBrowser *> ("decode_rule_preview");
      if (!samples || !preview) return;
      auto const row = samples->findText ("CQ W1AW FN31", Qt::MatchContains);
      if (row < 0) return;
      samples->setCurrentIndex (row);
      auto const decode = preview->document ()->find (QStringLiteral ("CQ W1AW FN31"));
      stage2_ok = !decode.isNull () && decode.charFormat ().background ().style () != Qt::NoBrush
        && preview->document ()->firstBlock ().text ().contains ("Queued alerts");
    });
    adv_btn->click ();
    verified = require (stage2_ok,
                        "The preview must paint the CQ color and show the queued alert in its outcome.");
  });
  shortcut->trigger ();
  if (!verified || !require (hide_worked->isChecked () && window_->m_config.builtin_decode_rules ().enabled ("HideB4"),
                              "Canceling the editor must keep the quick toggle.")) return false;
  hide_worked->trigger ();
  return require (!window_->m_config.builtin_decode_rules ().enabled ("HideB4"),
                  "Turning off the quick toggle must update the active rules.");
}

bool BestSPApplicationTestController::hiddenDecodeAlert ()
{
  QScopedValueRollback<bool> mute {m_muted, false};
  auto * pane = window_->bandActivityDisplay ();
  DecodedText const decode {"120000 -10  0.3 1900 +  K1ABC K8WNT -10"};
  auto display = [&] (bool cqOnly) {
    return pane->displayDecodedText (decode, "K1ABC", "FT4", false, window_->m_logBook,
                                     "20m", false, cqOnly, false, 0.0, false, -99, {}, m_muted);
  };
  if (!require (display (false), "Could not seed the prior decode row.")) return false;
  auto const prior = pane->toHtml ();
  auto const displayed = display (true);
  if (!require (!displayed, "CQ-only presented a directed decode.")) return false;

  bool wanted {false}, dxCall {false};
  window_->applyHighlighting (decode, displayed ? pane : nullptr, true, wanted, dxCall);
  if (!require (wanted && !dxCall && pane->toHtml () == prior,
                "A hidden wanted decode must request an alert and leave the prior row unchanged.")) return false;

  auto context = window_->decodeRuleContext (decode);
  context.playback_ = true;
  DecodeRules::EditorSample const playback {{}, context, decode.string (), SpecialOperatingActivity::NONE, false, "K1ABC"};
  auto const preview = window_->previewBuiltinDecodeRules (window_->m_config.builtin_decode_rules (), playback);
  if (!require (preview.immediate_alert == "Wanted" && preview.suppresses_custom_alert,
                "Playback retains legacy Wanted eligibility and suppresses custom alerts.")) return false;

  auto alertOnly = window_->m_config.builtin_decode_rules ();
  alertOnly.options.insert (QStringLiteral ("HighlightOrange"), false);
  alertOnly.options.insert (QStringLiteral ("WantedOrange"), true);
  auto const decoupled = window_->previewBuiltinDecodeRules (alertOnly, playback);
  return require (decoupled.immediate_alert == "Wanted" && decoupled.spans.isEmpty (),
                  "A Wanted alert without highlighting must alert without painting highlight spans.");
}

bool BestSPApplicationTestController::customRowAndOverlayAcceptanceTest ()
{
  scenario_ = "Custom whole-row highlight coexists with LoTW foreground and Orange callsign overlay";
  auto * shortcut = window_->ui->menuFilters->findChild<QAction *> ("actionEditDecodeRules");
  if (!require (shortcut, "Could not find the Decode Rules shortcut.")) return false;
  window_->ui->cbBypass->setChecked (false);

  // Enable Show DXCC, grid and worked-before status so New DXCC and LoTW highlighting run.
  {
    bool visited {false};
    QTimer::singleShot (0, this, [&] {
      auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      if (!dialog) return;
      auto * dxcc = dialog->findChild<QCheckBox *> ("DXCC_check_box");
      if (!dxcc) {dialog->reject (); return;}
      dxcc->setChecked (true);
      for (auto const name : {"sound_input_combo_box", "sound_output_combo_box"})
        {
          auto * devices = dialog->findChild<QComboBox *> (name);
          if (devices && devices->currentIndex () < 0)
            devices->addItem ("Silent test device", QVariant::fromValue (AudioDeviceInfo {}));
        }
      visited = true;
      dialog->accept ();
    });
    window_->on_actionSettings_triggered ();
    if (!require (visited && window_->m_config.DXCC (), "Could not enable DXCC/LoTW highlighting in Settings.")) return false;
  }

  // Wait briefly if LoTW CSV load is finishing on startup.
  if (!waitUntil ([this] {return window_->m_config.lotw_users ().user ("JA1ABC");},
                  "Fixture LoTW user JA1ABC was not loaded.")) return false;

  // Step 1: Enable New DXCC, LoTW user, and Highlight Orange for JA1ABC in the upgraded profile.
  {
    bool applied {false};
    QTimer::singleShot (0, this, [&] {
      auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close = qScopeGuard ([dialog] {if (dialog && dialog->isVisible ()) dialog->reject ();});
      if (!dialog) return;
      auto * tree = dialog->findChild<QTreeWidget *> ("simple_highlights_tree");
      auto * edit_orange = dialog->findChild<QPushButton *> ("simple_edit_wanted_orange_button");
      auto * orange_hl = dialog->findChild<QCheckBox *> ("simple_wanted_orange_color_check");
      if (!tree || !edit_orange || !orange_hl) return;
      auto enable_highlight = [&] (DecodeHighlightingModel::Highlight type) {
        for (int i = 0; i < tree->topLevelItemCount (); ++i)
          {
            auto * item = tree->topLevelItem (i);
            if (item->data (0, Qt::UserRole).toInt () == static_cast<int> (type))
              {
                item->setCheckState (1, Qt::Checked);
                return true;
              }
          }
        return false;
      };
      if (!enable_highlight (DecodeHighlightingModel::Highlight::DXCC)
          || !enable_highlight (DecodeHighlightingModel::Highlight::LotW))
        return;
      bool edited_orange {false};
      QTimer::singleShot (0, dialog, [&] {
        auto * sub = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        auto close_sub = qScopeGuard ([sub] {if (sub && sub->isVisible ()) sub->reject ();});
        if (!sub) return;
        auto * calls = sub->findChild<QPlainTextEdit *> ("wanted_dialog_calls_edit");
        if (!calls) return;
        calls->setPlainText ("K8WNT, JA1ABC");
        edited_orange = true;
        sub->accept ();
      });
      edit_orange->click ();
      if (!edited_orange) return;
      orange_hl->setChecked (true);
      applied = true;
      dialog->accept ();
    });
    shortcut->trigger ();
    if (!require (applied, "Could not configure New DXCC, LoTW, and Highlight Orange.")) return false;
  }

  auto const& hl_items = window_->m_config.decode_highlighting ().items ();
  auto const dxcc_item = std::find_if (hl_items.cbegin (), hl_items.cend (), [] (auto const& item) {
    return item.type_ == DecodeHighlightingModel::Highlight::DXCC;
  });
  auto const lotw_item = std::find_if (hl_items.cbegin (), hl_items.cend (), [] (auto const& item) {
    return item.type_ == DecodeHighlightingModel::Highlight::LotW;
  });
  if (!require (dxcc_item != hl_items.cend () && lotw_item != hl_items.cend (), "Missing built-in DXCC/LoTW colors.")) return false;
  auto const dxcc_bg = Theme::renderText (DecodeHighlightingModel::presentation (*dxcc_item)).background;
  auto const lotw_fg = Theme::renderText (DecodeHighlightingModel::presentation (*lotw_item)).foreground;
  auto const orange_bg = Theme::textColors (Theme::Text::Match).background;
  QColor const custom_row_bg {"#ffd76b"};

  auto verify_band_activity_row = [&] (QColor const& expected_row_bg, QString const& stage) {
    window_->bandActivityDisplay ()->erase ();
    if (!startRequest (14080000, stage) || !record ("CQ JA1ABC PM95")) return false;
    window_->setBestSPArmed (false);
    static_cast<ScriptedDecoderBackend *> (backend_)->complete ();
    if (!waitUntil ([this] {return !window_->decoderBusy ();}, "Decoder did not finish.")) return false;
    auto const block = window_->bandActivityDisplay ()->document ()->lastBlock ();
    auto format_at = [&block] (int offset) {
      QTextCursor cursor {block};
      cursor.setPosition (block.position () + offset + 1);
      return cursor.charFormat ();
    };
    auto const cq_pos = block.text ().indexOf ("CQ");
    auto const call_pos = block.text ().indexOf ("JA1ABC");
    return require (cq_pos >= 0 && call_pos >= 0
                    && block.blockFormat ().background ().color () == expected_row_bg
                    && format_at (cq_pos).foreground ().color () == lotw_fg
                    && format_at (call_pos).background ().color () == orange_bg,
                    QString {"Band Activity colors disagreed at stage '%1'."}.arg (stage));
  };

  if (!verify_band_activity_row (dxcc_bg, "baseline New DXCC + LoTW + Orange")) return false;

  // Step 2: Open editor, verify preview matches baseline, add custom whole-row background + alert, verify preview agrees.
  {
    bool verified {false};
    QTimer::singleShot (0, this, [&] {
      auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close = qScopeGuard ([dialog] {if (dialog && dialog->isVisible ()) dialog->reject ();});
      if (!dialog) return;
      auto * adv_btn = dialog->findChild<QPushButton *> ("simple_advanced_rules_button");
      if (!adv_btn) return;
      QTimer::singleShot (0, dialog, [&] {
        auto * adv = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        auto close_adv = qScopeGuard ([adv] {if (adv && adv->isVisible ()) adv->reject ();});
        if (!adv) return;
        auto * samples = adv->findChild<QComboBox *> ("decode_rule_sample");
        auto * preview = adv->findChild<QTextBrowser *> ("decode_rule_preview");
        auto * add_rule = adv->findChild<QToolButton *> ("decode_rule_new");
        auto * add_action = adv->findChild<QPushButton *> ("decode_rule_add_action");
        auto * name = adv->findChild<QLineEdit *> ("decode_rule_name");
        if (!samples || !preview || !add_rule || !add_rule->menu () || add_rule->menu ()->actions ().isEmpty ()
            || !add_action || !name) return;

        auto const sample_idx = samples->findText ("CQ JA1ABC PM95", Qt::MatchContains);
        if (sample_idx < 0) return;
        samples->setCurrentIndex (sample_idx);
        auto const baseline_text = preview->toPlainText ();
        if (!baseline_text.contains ("Japan")
            || !baseline_text.contains ("Row background from New DXCC.")
            || !baseline_text.contains ("Row text color from LoTW User.")
            || !baseline_text.contains ("Callsign/token highlight from Highlight Orange."))
          return;

        add_rule->menu ()->actions ().first ()->trigger ();
        name->setText ("Custom JA row");
        auto * value = adv->findChild<QLineEdit *> ("decode_rule_value_1");
        auto * scope = adv->findChild<QComboBox *> ("decode_rule_highlight_scope_1");
        if (!value || !scope) return;
        value->setText ("JA1ABC");
        // While scope is still Sender callsign, the opaque custom sender background covers Orange cleanly.
        auto const sender_cover_text = preview->toPlainText ();
        if (!sender_cover_text.contains ("Sender background from Custom JA row.")
            || sender_cover_text.contains ("Callsign/token highlight from Highlight Orange."))
          return;

        scope->setCurrentIndex (scope->findData ("row"));
        add_action->click ();

        auto const custom_text = preview->toPlainText ();
        auto const cq_cursor = preview->document ()->find ("CQ ");
        auto const call_cursor = preview->document ()->find ("JA1ABC");
        if (cq_cursor.isNull () || call_cursor.isNull ()) return;
        if (!custom_text.contains ("Japan")
            || !custom_text.contains ("Row background from Custom JA row.")
            || !custom_text.contains ("Row text color from LoTW User.")
            || !custom_text.contains ("Callsign/token highlight from Highlight Orange.")
            || cq_cursor.charFormat ().background ().color () != custom_row_bg
            || cq_cursor.charFormat ().foreground ().color () != lotw_fg
            || call_cursor.charFormat ().background ().color () != orange_bg)
          return;
        verified = true;
        adv->accept ();
      });
      adv_btn->click ();
      if (verified) dialog->accept ();
    });
    shortcut->trigger ();
    if (!require (verified, "Preview did not compose custom row background with LoTW foreground and Orange callsign.")) return false;
  }

  if (!verify_band_activity_row (custom_row_bg, "custom row background + LoTW + Orange")) return false;

  // Verify TU; display line retention and shared Band Activity formatter (KL7 in mainland grid -> U.S.A.) in preview.
  {
    auto const tu_display = DecodedText {"120000 -10  0.3 1900 +  TU; K1ABC JA1ABC PM95"};
    auto const tu_logic = DecodedText {"120000 -10  0.3 1900 +  K1ABC JA1ABC PM95"};
    DecodeOperatingContext op;
    op.band = "20m";
    op.mode = "FT4";
    op.myCall = "K1ABC";
    op.sequenceStart = QDateTime::currentDateTimeUtc ();
    window_->rememberDecodeRuleSample (tu_logic, op, false, &tu_display);
    auto const tu_sample = window_->decodeRuleSamples ().first ();
    auto const tu_preview = window_->previewBuiltinDecodeRules (window_->m_config.builtin_decode_rules (), tu_sample);
    if (!require (tu_preview.display_line.contains ("TU; K1ABC JA1ABC PM95"),
                  "Preview did not retain the visible TU; acknowledgement.")) return false;

    auto const kl7_decode = DecodedText {"120015 -08  0.2 1400 ~  CQ KL7YY DM78"};
    DecodeOperatingContext kl7_op = op;
    kl7_op.mode = "FT8";
    window_->rememberDecodeRuleSample (kl7_decode, kl7_op);
    auto const kl7_sample = window_->decodeRuleSamples ().first ();
    auto const kl7_preview = window_->previewBuiltinDecodeRules (window_->m_config.builtin_decode_rules (), kl7_sample);
    if (!require (kl7_preview.display_line.contains ("U.S.A.") && !kl7_preview.display_line.contains ("Alaska")
                  && kl7_preview.display_line.contains (QChar::Nbsp),
                  "Preview did not use the shared Band Activity formatter for KL7YY in DM78.")) return false;
  }

  // Step 3: Verify v2 persistence on disk in both the same process and a fresh app launch.
  window_->writeSettings ();
  {
    QSettings saved {window_->m_settings->fileName (), QSettings::IniFormat};
    saved.sync ();
    auto const reloaded = DecodeRules::load_decode_rule_profile (saved);
    if (!require (reloaded.status == DecodeRules::RuleSettingsStatus::Valid && reloaded.custom.policy,
                  "Saved v2 custom row rule did not reload cleanly.")) return false;
    auto const samples = window_->decodeRuleSamples ();
    auto const ja_sample = std::find_if (samples.cbegin (), samples.cend (), [] (auto const& item) {
      return item.decoded_line.contains ("CQ JA1ABC PM95");
    });
    if (!require (ja_sample != samples.cend (), "Missing JA1ABC sample for v2 reload verification.")) return false;
    auto const effects = DecodeRules::editor_rule_effects (
      DecodeRules::evaluate_editor_rules (*reloaded.custom.policy, ja_sample->context, false));
    if (!require (effects.row_background == custom_row_bg && !effects.row_foreground.isValid (),
                  "Reloaded v2 rule did not preserve whole-row background with unset foreground.")) return false;

    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment ();
    env.insert ("QT_QPA_PLATFORM", "offscreen");
    if (!require (GuiTest::prepare (env, QDir {env.value ("WSJT_TEST_ROOT")}, "restart"),
                  "Cannot prepare the restart profile.")) return false;
    env.insert ("WSJT_TEST_DECODE_RULES_V2_RESTART", window_->m_settings->fileName ());
    child.setProcessEnvironment (env);
    child.start (QCoreApplication::applicationFilePath (),
                 {"--best-sp-test", "--rig-name", "CTEST-BEST-SP-V2-RESTART"});
    if (!require (child.waitForFinished (20000) && child.exitStatus () == QProcess::NormalExit && child.exitCode () == 0,
                  QString {"Fresh app launch with saved v2 profile failed: %1"}.arg (QString::fromUtf8 (child.readAllStandardError ()))))
      return false;
  }

  // Step 4: One-click Clear on the custom row background (while Play alert remains) allows immediate Apply and restores New DXCC.
  {
    bool cleared {false};
    QTimer::singleShot (0, this, [&] {
      auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close = qScopeGuard ([dialog] {if (dialog && dialog->isVisible ()) dialog->reject ();});
      if (!dialog) return;
      auto * adv_btn = dialog->findChild<QPushButton *> ("simple_advanced_rules_button");
      if (!adv_btn) return;
      QTimer::singleShot (0, dialog, [&] {
        auto * adv = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
        auto close_adv = qScopeGuard ([adv] {if (adv && adv->isVisible ()) adv->reject ();});
        if (!adv) return;
        auto * list = adv->findChild<QListWidget *> ("decode_rule_list");
        auto * samples = adv->findChild<QComboBox *> ("decode_rule_sample");
        auto * preview = adv->findChild<QTextBrowser *> ("decode_rule_preview");
        auto * ok = adv->findChild<QPushButton *> ("decode_rule_ok");
        if (!list || !samples || !preview || !ok) return;
        auto const rows = list->findItems ("Custom JA row ·", Qt::MatchStartsWith);
        if (rows.size () != 1) return;
        list->setCurrentItem (rows.first ());
        samples->setCurrentIndex (samples->findText ("CQ JA1ABC PM95", Qt::MatchContains));

        auto * clear_bg = adv->findChild<QPushButton *> ("decode_rule_color_clear_1");
        if (!clear_bg || !clear_bg->isEnabled ()) return;
        clear_bg->click ();
        if (!ok->isEnabled ()
            || !preview->toPlainText ().contains ("Row background from New DXCC.")
            || !preview->toPlainText ().contains ("Row text color from LoTW User.")
            || !preview->toPlainText ().contains ("Callsign/token highlight from Highlight Orange."))
          return;
        cleared = true;
        adv->accept ();
      });
      adv_btn->click ();
      if (cleared) dialog->accept ();
    });
    shortcut->trigger ();
    if (!require (cleared, "One-click Clear did not allow immediate Apply and restore New DXCC in preview.")) return false;
  }

  if (!verify_band_activity_row (dxcc_bg, "restored New DXCC after clearing custom row background")) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;
  return true;
}

bool BestSPApplicationTestController::verifyRestartedV2Profile ()
{
  scenario_ = "Fresh launch loads saved v2 whole-row highlight profile";
  if (!require (window_->m_config.unified_decode_rules_available () && window_->m_config.DXCC ()
                && window_->m_config.decode_rule_policy (),
                "Fresh launch did not load the saved v2 decode rules profile.")) return false;
  if (!waitUntil ([this] {return window_->m_config.lotw_users ().user ("JA1ABC");},
                  "Fresh launch did not load LoTW user JA1ABC.")) return false;

  auto const& hl_items = window_->m_config.decode_highlighting ().items ();
  auto const lotw_item = std::find_if (hl_items.cbegin (), hl_items.cend (), [] (auto const& item) {
    return item.type_ == DecodeHighlightingModel::Highlight::LotW;
  });
  if (!require (lotw_item != hl_items.cend (), "Missing LoTW highlight in restarted profile.")) return false;
  auto const lotw_fg = Theme::renderText (DecodeHighlightingModel::presentation (*lotw_item)).foreground;
  auto const orange_bg = Theme::textColors (Theme::Text::Match).background;
  QColor const custom_row_bg {"#ffd76b"};

  window_->ui->cbBypass->setChecked (false);
  window_->bandActivityDisplay ()->erase ();
  if (!startRequest (14080000, scenario_) || !record ("CQ JA1ABC PM95")) return false;
  window_->setBestSPArmed (false);
  static_cast<ScriptedDecoderBackend *> (backend_)->complete ();
  if (!waitUntil ([this] {return !window_->decoderBusy ();}, "Restarted decoder did not finish.")) return false;

  auto const block = window_->bandActivityDisplay ()->document ()->lastBlock ();
  auto format_at = [&block] (int offset) {
    QTextCursor cursor {block};
    cursor.setPosition (block.position () + offset + 1);
    return cursor.charFormat ();
  };
  auto const cq_pos = block.text ().indexOf ("CQ");
  auto const call_pos = block.text ().indexOf ("JA1ABC");
  if (!require (cq_pos >= 0 && call_pos >= 0
                && block.blockFormat ().background ().color () == custom_row_bg
                && format_at (cq_pos).foreground ().color () == lotw_fg
                && format_at (call_pos).background ().color () == orange_bg,
                "Fresh launch Band Activity did not render saved v2 custom row + LoTW + Orange.")) return false;

  auto * shortcut = window_->ui->menuFilters->findChild<QAction *> ("actionEditDecodeRules");
  if (!require (shortcut, "Missing Decode Rules shortcut on fresh launch.")) return false;
  bool preview_ok {false};
  QTimer::singleShot (0, this, [&] {
    auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
    auto close = qScopeGuard ([dialog] {if (dialog && dialog->isVisible ()) dialog->reject ();});
    if (!dialog) return;
    auto * adv_btn = dialog->findChild<QPushButton *> ("simple_advanced_rules_button");
    if (!adv_btn) return;
    QTimer::singleShot (0, dialog, [&] {
      auto * adv = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      auto close_adv = qScopeGuard ([adv] {if (adv && adv->isVisible ()) adv->reject ();});
      if (!adv) return;
      auto * samples = adv->findChild<QComboBox *> ("decode_rule_sample");
      auto * preview = adv->findChild<QTextBrowser *> ("decode_rule_preview");
      if (!samples || !preview) return;
      auto const idx = samples->findText ("CQ JA1ABC PM95", Qt::MatchContains);
      if (idx < 0) return;
      samples->setCurrentIndex (idx);
      auto const text = preview->toPlainText ();
      auto const preview_row = preview->document ()->findBlockByNumber (1).text ();
      auto const cq_cursor = preview->document ()->find ("CQ ");
      auto const call_cursor = preview->document ()->find ("JA1ABC");
      preview_ok = !cq_cursor.isNull () && !call_cursor.isNull ()
        && preview_row == block.text ()
        && text.contains ("Japan")
        && text.contains ("Row background from Custom JA row.")
        && text.contains ("Row text color from LoTW User.")
        && text.contains ("Callsign/token highlight from Highlight Orange.")
        && cq_cursor.charFormat ().background ().color () == custom_row_bg
        && cq_cursor.charFormat ().foreground ().color () == lotw_fg
        && call_cursor.charFormat ().background ().color () == orange_bg;
    });
    adv_btn->click ();
  });
  shortcut->trigger ();
  return require (preview_ok, "Fresh launch preview did not agree with saved v2 Band Activity row.");
}

bool BestSPApplicationTestController::audioFrequencyChanges ()
{
  auto const key = [this] (int code) {
    QKeyEvent event {QEvent::KeyPress, code, Qt::ShiftModifier};
    QApplication::sendEvent (window_, &event);
  };
  std::pair<QString, std::function<void ()>> const adjustments[] {
    {"Tx spin box", [this] {window_->ui->TxFreqSpinBox->setValue (1800);}},
    {"Rx spin box", [this] {window_->ui->RxFreqSpinBox->setValue (1600);}},
    {"Shift+F11", [&] {key (Qt::Key_F11);}},
    {"Shift+F12", [&] {key (Qt::Key_F12);}},
    {"waterfall and remote audio retuning", [this] {window_->setFreq4 (1600, 1800);}},
    {"Rx to Tx copy", [this] {window_->ui->pbR2T->click ();}},
    {"Tx to Rx copy", [this] {window_->ui->pbT2R->click ();}}
  };
  for (auto const& adjustment : adjustments)
    {
      window_->ui->RxFreqSpinBox->setValue (1500);
      window_->ui->TxFreqSpinBox->setValue (1700);
      window_->ui->cbHoldTxFreq->setChecked (true);
      if (!startRequest (14080000, adjustment.first + " preserves pending selection")
          || !record ("CQ W1AW FN31")) return false;
      auto const feedback = window_->ui->pbBestSP->accessibleDescription ();
      adjustment.second ();
      int const txFrequency = window_->ui->TxFreqSpinBox->value ();
      auto * accessible = QAccessible::queryAccessibleInterface (window_->ui->pbBestSP);
      if (!require (window_->ui->RxFreqSpinBox->value () != 1500 || txFrequency != 1700,
                    "The audio-frequency adjustment did not change a frequency.")
          || !require (window_->m_bestSP.armed () && window_->ui->pbBestSP->isChecked ()
                       && accessible && accessible->state ().checked
                       && window_->ui->pbBestSP->accessibleDescription () == feedback,
                       "Audio retuning canceled arming or replaced its accessible feedback.")
          || !record ("CQ JA1ABC PM95") || !complete ("JA1ABC")
          || !require (window_->ui->TxFreqSpinBox->value () == txFrequency,
                       "Selection did not preserve the adjusted Hold Tx frequency.")) return false;
    }
  window_->ui->cbHoldTxFreq->setChecked (false);
  return true;
}

bool BestSPApplicationTestController::attemptArming (bool shortcut, QString const& expectedFeedback)
{
  if (shortcut)
    {
      QKeyEvent key {QEvent::KeyPress, Qt::Key_B, Qt::AltModifier};
      QApplication::sendEvent (window_, &key);
    }
  else window_->ui->pbBestSP->click ();
  return feedbackMatches (false, expectedFeedback);
}

bool BestSPApplicationTestController::feedbackMatches (
  bool armed, QString const& expected, bool checkStatusMessage)
{
  auto * button = window_->ui->pbBestSP;
  auto * accessible = QAccessible::queryAccessibleInterface (button);
  return require (window_->m_bestSP.armed () == armed && button->isChecked () == armed
                  && accessible && accessible->state ().checkable
                  && accessible->state ().checked == armed,
                  "Controller, button, and accessible checked states diverged.")
    && require (button->accessibleDescription () == expected && button->statusTip () == expected
                && accessible->text (QAccessible::Description) == expected,
                "The persistent feedback or accessible description was replaced.")
    && (!checkStatusMessage
        || require (window_->statusBar ()->currentMessage () == expected,
                    QString {"Expected status message '%1', got '%2'."}
                      .arg (expected, window_->statusBar ()->currentMessage ())));
}

bool BestSPApplicationTestController::competingCQSelections ()
{
  auto * scripted = static_cast<ScriptedDecoderBackend *> (backend_);
  auto const selectPolicy = [this] (AutoRespondPolicy policy) {
    window_->ui->respondComboBox->setCurrentIndex (
      window_->ui->respondComboBox->findData (static_cast<int> (policy)));
  };
  auto const activate = [this, &selectPolicy] (bool waitCall, bool autoSeq = true) {
    window_->ui->cbAutoSeq->setChecked (true);
    if (waitCall)
      {
        window_->ui->dxCallEntry->setText ("W1AW");
        window_->ui->DX_Call_Button->setChecked (false);
        window_->ui->DX_Call_Button->click ();
        return require (wait_and_call && !no_wait_and_call,
                        "The Wait and Call control did not activate its intent.");
      }
    selectPolicy (AutoRespondPolicy::First);
    window_->ui->cbAutoSeq->setChecked (autoSeq);
    window_->activateWindow ();
    window_->ui->autoButton->setFocus ();
    QApplication::processEvents (QEventLoop::ExcludeUserInputEvents);
    if (!require (window_->ui->autoButton->hasFocus (),
                  "The Pounce activation control did not receive focus.")) return false;
    QMouseEvent event {QEvent::MouseButtonPress, QPointF {},
                       QPointF {window_->mapToGlobal (QPoint {})}, Qt::RightButton,
                       Qt::RightButton, Qt::NoModifier};
    QApplication::sendEvent (window_, &event);
    return require (pounce, "Right-click did not activate Wait and Pounce.");
  };
  auto const waitCallRejected = QCoreApplication::translate (
    "MainWindow", "Turn off Wait & Call before arming Best S+P.");
  auto const pounceRejected = QCoreApplication::translate (
    "MainWindow", "Turn off Wait & Pounce before arming Best S+P.");
  auto const waitCallCanceled = QCoreApplication::translate (
    "MainWindow", "Best S+P canceled: Wait & Call is active.");
  auto const pounceCanceled = QCoreApplication::translate (
    "MainWindow", "Best S+P canceled: Wait & Pounce is active.");

  for (bool const waitCall : {true, false})
    {
      for (bool const shortcut : {false, true})
        {
          if (!startRequest (14080000, QString {"active %1 rejects %2 arming"}
                             .arg (waitCall ? "Wait and Call" : "Wait and Pounce",
                                   shortcut ? "Alt+B" : "button"))) return false;
          window_->setBestSPArmed (false);
          if (!activate (waitCall)
              || !attemptArming (shortcut, waitCall ? waitCallRejected : pounceRejected)) return false;
          scripted->record ("CQ W1AW FN31");
          if (!complete ("W1AW")) return false;
        }
      if (!startRequest (14080000, QString {"activating %1 cancels pending Best S+P"}
                         .arg (waitCall ? "Wait and Call" : "Wait and Pounce"))
          || !record ("CQ JA1ABC PM95") || !activate (waitCall)
          || !feedbackMatches (false, waitCall ? waitCallCanceled : pounceCanceled)) return false;
      scripted->record ("CQ W1AW FN31");
      if (!complete ("W1AW")) return false;
    }

  if (!startRequest (14080000, "a DX call alone does not prevent Best S+P arming")) return false;
  window_->setBestSPArmed (false);
  window_->ui->dxCallEntry->setText ("W1AW");
  window_->ui->pbBestSP->click ();
  if (!require (window_->m_bestSP.armed (), "A DX call alone was treated as competing automation.")) return false;
  scripted->record ("K1ABC W1AW -10");
  if (!require (window_->m_auto && window_->m_QSOProgress != QsoProgress::Calling,
                "Directed Wait and Reply was suppressed after arming with a DX call.")
      || !complete ("W1AW")) return false;

  if (!startRequest (14080000, "inhibited Wait and Call does not compete")) return false;
  window_->setBestSPArmed (false);
  if (!activate (true)) return false;
  no_wait_and_call = true;
  window_->ui->pbBestSP->click ();
  if (!require (window_->m_bestSP.armed (), "Inhibited Wait and Call prevented arming.")
      || !complete ("W1AW")) return false;

  enum class Pause {Policy, AutoSeq, Swl, ArmWhileOff};
  struct Scenario {Pause pause; QString description;};
  Scenario const scenarios[] {
    {Pause::Policy, "response policy reactivates dormant Pounce"},
    {Pause::AutoSeq, "Auto Seq reactivates dormant Pounce"},
    {Pause::Swl, "leaving SWL view reactivates dormant Pounce"},
    {Pause::ArmWhileOff, "Pounce armed with Auto Seq off activates when restored"}
  };
  for (auto const& [pause, description] : scenarios)
    {
      if (!startRequest (14080000, description)) return false;
      window_->setBestSPArmed (false);
      if (!activate (false, pause != Pause::ArmWhileOff)) return false;
      if (pause == Pause::Policy) selectPolicy (AutoRespondPolicy::None);
      else if (pause == Pause::AutoSeq) window_->ui->cbAutoSeq->setChecked (false);
      else if (pause == Pause::Swl) window_->ui->actionSWL_Mode->trigger ();
      auto const * button = window_->ui->autoButton;
      if (pause == Pause::ArmWhileOff
          && !require (button->toolTip ().contains ("armed but paused")
                       && button->accessibleDescription () == button->toolTip (),
                       "Dormant Pounce was reported as active.")) return false;
      QKeyEvent key {QEvent::KeyPress, Qt::Key_B, Qt::AltModifier};
      QApplication::sendEvent (window_, &key);
      if (!require (pounce && window_->m_bestSP.armed (), "Dormant Pounce prevented arming.")
          || !record ("CQ JA1ABC PM95")) return false;
      if (pause == Pause::Policy) selectPolicy (AutoRespondPolicy::First);
      else if (pause == Pause::Swl) window_->ui->actionSWL_Mode->trigger ();
      else window_->ui->cbAutoSeq->setChecked (true);
      if (!feedbackMatches (false, pounceCanceled)) return false;
      scripted->record ("CQ W1AW FN31");
      if (!complete ("W1AW")) return false;
    }

  if (!startRequest (14080000, "Pounce still competes while the lower panel is hidden")) return false;
  window_->setBestSPArmed (false);
  if (!activate (false)) return false;
  window_->ui->lower_panel_widget->hide ();
  if (!attemptArming (true, pounceRejected)) return false;
  scripted->record ("CQ W1AW FN31");
  if (!complete ("W1AW")) return false;
  window_->ui->lower_panel_widget->show ();

  if (!startRequest (14080000, "no eligible winner retains arming across receptions")) return false;
  auto const armedFeedback = window_->ui->pbBestSP->accessibleDescription ();
  for (int reception = 0; reception != 3; ++reception)
    {
      if (!record ("CQ W1AAA FN31") || !complete ({})
          || !feedbackMatches (true, armedFeedback)) return false;
      window_->m_dateTimeSeqStart = window_->m_dateTimeSeqStart.addMSecs (7500);
      if (!require (window_->publishDecodeRequest (true) == MainWindow::DecodePublishResult::Published,
                    "The next reception could not publish its request.")) return false;
    }
  return record ("CQ JA1ABC PM95") && complete ("JA1ABC");
}

bool BestSPApplicationTestController::settingsCQSelection ()
{
  auto const editWaitFeatures = [this] (bool enabled, bool accept) {
    bool visited {false};
    bool timedOut {false};
    QTimer guard;
    guard.setSingleShot (true);
    connect (&guard, &QTimer::timeout, window_, [&] {
      timedOut = true;
      if (auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ())) dialog->reject ();
    });
    QTimer::singleShot (0, &guard, [&] {
      auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
      if (!dialog) return;
      auto * option = dialog->findChild<QCheckBox *> ("enable_Wait_features_check_box");
      if (!option) {dialog->reject (); return;}
      visited = true;
      option->setChecked (enabled);
      // Null device fixtures keep Settings validation independent of installed audio hardware.
      for (auto const name : {"sound_input_combo_box", "sound_output_combo_box"})
        {
          auto * devices = dialog->findChild<QComboBox *> (name);
          if (devices && devices->currentIndex () < 0)
            devices->addItem ("Silent test device", QVariant::fromValue (AudioDeviceInfo {}));
        }
      if (accept) dialog->accept ();
      else dialog->reject ();
    });
    guard.start (3000);
    window_->on_actionSettings_triggered ();
    guard.stop ();
    window_->m_guiTimer.stop ();
    return require (visited && !timedOut, "The isolated Wait-features Settings edit did not finish.");
  };
  auto const armPounce = [this] {
    window_->activateWindow ();
    window_->ui->autoButton->setFocus ();
    QApplication::processEvents (QEventLoop::ExcludeUserInputEvents);
    if (!require (window_->ui->autoButton->hasFocus (),
                  "The Pounce activation control did not receive focus.")) return false;
    QMouseEvent event {QEvent::MouseButtonPress, QPointF {},
                       QPointF {window_->mapToGlobal (QPoint {})}, Qt::RightButton,
                       Qt::RightButton, Qt::NoModifier};
    QApplication::sendEvent (window_, &event);
    return require (pounce, "Right-click did not arm Pounce.");
  };
  if (!startRequest (14080000, "Settings preserve Best S+P until Pounce is explicitly rearmed")) return false;
  window_->setBestSPArmed (false);
  window_->ui->cbAutoSeq->setChecked (true);
  window_->ui->respondComboBox->setCurrentIndex (
    window_->ui->respondComboBox->findData (static_cast<int> (AutoRespondPolicy::First)));
  if (!armPounce () || !editWaitFeatures (false, true)
      || !require (!window_->m_config.Wait_features_enabled () && !pounce,
                   "Disabling Wait left Pounce armed.")) return false;
  window_->ui->pbBestSP->click ();
  if (!require (window_->m_bestSP.armed (), "Disabled Wait features prevented Best S+P arming.")) return false;
  auto const feedback = window_->ui->pbBestSP->accessibleDescription ();
  if (!editWaitFeatures (true, false)
      || !require (!window_->m_config.Wait_features_enabled () && !pounce,
                   "Settings Cancel changed Wait features or Pounce intent.")
      || !feedbackMatches (true, feedback, false)
      || !editWaitFeatures (true, true)
      || !require (window_->m_config.Wait_features_enabled () && !pounce,
                   "Enabling Wait resurrected previously disarmed Pounce intent.")
      || !feedbackMatches (true, feedback, false)
      || !armPounce ()
      || !feedbackMatches (false, QCoreApplication::translate (
           "MainWindow", "Best S+P canceled: Wait & Pounce is active."))) return false;
  return complete ({});
}

bool BestSPApplicationTestController::pounceSelections ()
{
  auto * scripted = static_cast<ScriptedDecoderBackend *> (backend_);
  auto const arm = [this] {
    window_->activateWindow ();
    window_->ui->autoButton->setFocus ();
    QApplication::processEvents (QEventLoop::ExcludeUserInputEvents);
    if (!require (window_->ui->autoButton->hasFocus (),
                  "The Pounce activation control did not receive focus.")) return false;
    QMouseEvent event {QEvent::MouseButtonPress, QPointF {},
                       QPointF {window_->mapToGlobal (QPoint {})}, Qt::RightButton,
                       Qt::RightButton, Qt::NoModifier};
    QApplication::sendEvent (window_, &event);
    return require (pounce, "Right-click did not arm Pounce.");
  };
  auto const begin = [this, &arm] (AutoRespondPolicy policy, QString const& scenario) {
    if (!startRequest (14080000, scenario)) return false;
    window_->setBestSPArmed (false);
    window_->ui->cbAutoSeq->setChecked (true);
    window_->ui->respondComboBox->setVisible (true);
    window_->ui->respondComboBox->setCurrentIndex (
      window_->ui->respondComboBox->findData (static_cast<int> (policy)));
    window_->ui->txFirstCheckBox->setEnabled (true);
    return arm ();
  };
  auto const messages = [this] {
    return QStringList {window_->ui->tx1->text (), window_->ui->tx2->text (),
      window_->ui->tx3->text (), window_->ui->tx4->text (),
      window_->ui->tx5->currentText (), window_->ui->tx6->text ()};
  };
  auto const candidate = [scripted] (AutoRespondPolicy policy) {
    scripted->record ("CQ JA1ABC PM95", policy == AutoRespondPolicy::MinSignal ? -25 : -2, 2400);
  };
  for (auto const policy : {AutoRespondPolicy::MaxDistance, AutoRespondPolicy::MaxSignal,
                            AutoRespondPolicy::MinSignal})
    for (int origin = 0; origin != 3; ++origin)
      {
        if (!begin (policy, QString {"Pounce policy %1 preserves manual target from origin %2"}
                    .arg (static_cast<int> (policy)).arg (origin))) return false;
        scripted->record ("CQ W1AW FN31");
        if (!require (pounce && window_->m_auto && window_->ui->dxCallEntry->text () == "W1AW"
                      && window_->m_pounceSelectionTimer.isActive (),
                      "The initial automatic candidate did not open its selection window.")) return false;
        QString const manual {"120007 -10  0.3 1250 +  CQ W9XYZ EN50"};
        if (origin == 0) window_->doubleClickOnCall2 (manual, {}, Qt::NoModifier, {});
        else if (origin == 1) window_->doubleClickOnCall (manual, {}, Qt::NoModifier, {});
        else window_->replyToCQ (QTime {12, 0, 7}, -10, 0.3f, 1250, "+", "CQ W9XYZ EN50", false, 0);
        auto const selectedMessages = messages ();
        bool const txFirst = window_->ui->txFirstCheckBox->isChecked ();
        if (!require (!pounce && !window_->m_pounceSelectionTimer.isActive ()
                      && !window_->stopWCTimer.isActive () && window_->m_auto
                      && window_->ui->dxCallEntry->text () == "W9XYZ",
                      "An accepted manual selection did not retain Auto Tx and cancel Pounce.")) return false;
        candidate (policy);
        if (!require (window_->ui->dxCallEntry->text () == "W9XYZ"
                      && messages () == selectedMessages && window_->ui->RxFreqSpinBox->value () == 1250
                      && window_->ui->txFirstCheckBox->isChecked () == txFirst && window_->m_auto,
                      "A better automatic candidate replaced the manual call, messages, frequency, or period.")) return false;
        auto const progress = window_->m_QSOProgress;
        scripted->record ("K1ABC W9XYZ -05", -5, 1250, "120007");
        if (!require (window_->ui->dxCallEntry->text () == "W9XYZ" && window_->m_auto
                      && window_->m_QSOProgress != progress,
                      "A directed reply did not advance the manually selected QSO.")
            || !complete ("W9XYZ")) return false;
      }

  for (auto const policy : {AutoRespondPolicy::First, AutoRespondPolicy::MaxDistance,
                            AutoRespondPolicy::MaxSignal, AutoRespondPolicy::MinSignal})
    {
      if (!begin (policy, QString {"Pounce policy %1 retains automatic ranking and non-selection actions"}
                  .arg (static_cast<int> (policy)))) return false;
      scripted->record ("CQ W1AW FN31");
      // A distinct interval exposes unintended restarts without measuring elapsed time.
      window_->m_pounceSelectionTimer.start (60000);
      auto const selectionTimerId = window_->m_pounceSelectionTimer.timerId ();
      auto const selectionInterval = window_->m_pounceSelectionTimer.interval ();
      window_->doubleClickOnCall2 ("malformed", {}, Qt::NoModifier, {});
      window_->doubleClickOnCall2 ("120000  Tx      1259 +  CQ K1ABC FN42", {}, Qt::NoModifier, {});
      window_->setFreq4 (1600, 1800);
      if (!require (pounce && window_->m_pounceSelectionTimer.isActive (),
                    "A rejected selection or audio-frequency change canceled Pounce.")) return false;
      candidate (policy);
      auto const expected = policy == AutoRespondPolicy::First ? "W1AW" : "JA1ABC";
      if (!require (pounce && window_->ui->dxCallEntry->text () == expected
                    && window_->m_pounceSelectionTimer.timerId () == selectionTimerId
                    && window_->m_pounceSelectionTimer.interval () == selectionInterval,
                    "Automatic ranking failed or changed the original selection window.")) return false;
      // Deliver expiry synchronously without depending on platform timer scheduling.
      QTimerEvent selectionTimeout {selectionTimerId};
      QApplication::sendEvent (&window_->m_pounceSelectionTimer, &selectionTimeout);
      if (!require (!window_->m_pounceSelectionTimer.isActive () && !pounce
                    && window_->stopWCTimer.isActive (),
                    "The selection window did not expire independently of the Wait and Call timeout.")) return false;
      window_->ui->txb6->click ();
      if (!require (!window_->stopWCTimer.isActive () && window_->m_auto,
                    "An explicit Tx6 action did not stop the Pounce timeout while retaining Auto Tx.")
          || !complete (expected)) return false;
    }

  if (!begin (AutoRespondPolicy::MaxSignal, "typing cancels Pounce while programmatic updates preserve it")) return false;
  window_->ui->dxCallEntry->setText ("W1AW");
  if (!require (pounce, "A programmatic target update canceled Pounce.")) return false;
  window_->ui->dxCallEntry->setFocus ();
  window_->ui->dxCallEntry->selectAll ();
  QKeyEvent edit {QEvent::KeyPress, Qt::Key_W, Qt::NoModifier, "W"};
  QApplication::sendEvent (window_->ui->dxCallEntry, &edit);
  if (!require (!pounce && window_->ui->dxCallEntry->text () == "W",
                "A real DX Call edit did not cancel Pounce.")) return false;
  window_->auto_tx_mode (true);
  candidate (AutoRespondPolicy::MaxSignal);
  if (!require (!pounce && window_->ui->dxCallEntry->text () == "W",
                "Ordinary Enable Tx resurrected canceled Pounce.") || !complete ("W")) return false;

  for (auto const policy : {AutoRespondPolicy::First, AutoRespondPolicy::MaxSignal})
    {
      if (!begin (policy, QString {"Pounce policy %1 rearms without stale scores, latch, or timeout"}
                  .arg (static_cast<int> (policy)))) return false;
      candidate (policy);
      if (!require (window_->m_pounceSelectionTimer.isActive (),
                    "The automatic candidate did not open its selection window.")) return false;
      auto const canceledTimerId = window_->m_pounceSelectionTimer.timerId ();
      window_->ui->txb2->click ();
      if (!require (!pounce && !window_->m_autoRespondSelectionLatch.isSelected ()
                    && !window_->m_pounceSelectionTimer.isActive (),
                    "An explicit transmit-message control did not cancel automatic selection.")) return false;
      window_->auto_tx_mode (false);
      if (!arm ()) return false;
      QTimerEvent canceledTimeout {canceledTimerId};
      QApplication::sendEvent (&window_->m_pounceSelectionTimer, &canceledTimeout);
      if (!require (pounce, "A canceled selection timeout cleared the new Pounce intent.")) return false;
      scripted->record ("CQ W1AW FN31", -15);
      if (!require (window_->ui->dxCallEntry->text () == "W1AW",
                    "Fresh Pounce arming retained an earlier First latch or better score.")) return false;
      auto& replacement = window_->m_pounceSelectionTimer;
      if (!require (replacement.isActive (), "The replacement selection window did not start.")) return false;
      auto const replacementId = replacement.timerId ();
      auto const replacementInterval = replacement.interval ();
      auto const selected = window_->m_autoRespondSelectionLatch.isSelected ();
      // Simultaneously active timers have distinct IDs even when canceled IDs are reused.
      QTimer stale;
      stale.start (std::numeric_limits<int>::max ());
      auto const staleId = stale.timerId ();
      stale.stop ();
      QTimerEvent staleTimeout {staleId};
      QApplication::sendEvent (&replacement, &staleTimeout);
      if (!require (pounce && replacement.isActive () && replacement.timerId () == replacementId
                    && replacement.interval () == replacementInterval
                    && window_->ui->dxCallEntry->text () == "W1AW"
                    && window_->m_autoRespondSelectionLatch.isSelected () == selected,
                    "A stale timeout changed the replacement selection window.")) return false;
      QTimerEvent replacementTimeout {replacementId};
      QApplication::sendEvent (&replacement, &replacementTimeout);
      if (!require (!pounce && !replacement.isActive (), "The replacement selection window did not expire.")
          || !complete ("W1AW")) return false;
    }
  return true;
}

bool BestSPApplicationTestController::armingEligibility ()
{
  auto const qsoFeedback = QCoreApplication::translate (
    "MainWindow", "Best S+P is available before starting a QSO.");
  auto const txFeedback = QCoreApplication::translate (
    "MainWindow", "Best S+P is available in FT4 while receiving.");
  window_->m_auto = false;
  window_->ui->autoButton->setChecked (false);
  for (auto const progress : {QsoProgress::Replying, QsoProgress::Report, QsoProgress::RogerReport,
                              QsoProgress::Rogers, QsoProgress::Signoff})
    for (bool const shortcut : {false, true})
      {
        scenario_ = QString {"QSO progress %1 rejects %2 arming"}
          .arg (static_cast<int> (progress)).arg (shortcut ? "Alt+B" : "button");
        window_->setBestSPArmed (false);
        window_->m_QSOProgress = progress;
        if (!attemptArming (shortcut, qsoFeedback)) return false;
        std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;
      }
  window_->m_QSOProgress = QsoProgress::Calling;
  for (auto const condition : {"transmitting", "full-duplex TX", "PTT requested",
                               "awaiting PTT", "PTT delay timer"})
    for (bool const shortcut : {false, true})
      {
        scenario_ = QString {"%1 rejects %2 arming"}.arg (condition, shortcut ? "Alt+B" : "button");
        window_->setBestSPArmed (false);
        window_->m_transmitting = QString {condition} == "transmitting";
        m_txing = QString {condition} == "full-duplex TX";
        g_iptt = QString {condition} == "PTT requested";
        window_->m_tx_when_ready = QString {condition} == "awaiting PTT";
        if (QString {condition} == "PTT delay timer") window_->ptt1Timer.start (60000);
        bool const rejected = attemptArming (shortcut, txFeedback);
        window_->m_transmitting = false;
        m_txing = false;
        g_iptt = 0;
        window_->m_tx_when_ready = false;
        window_->ptt1Timer.stop ();
        if (!rejected) return false;
        std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;
      }
  return true;
}

bool BestSPApplicationTestController::feedbackLifecycle ()
{
  auto const shortcut = [this] {
    QKeyEvent key {QEvent::KeyPress, Qt::Key_B, Qt::AltModifier};
    QApplication::sendEvent (window_, &key);
  };
  auto const armedFeedback = QCoreApplication::translate (
    "MainWindow", "Best S+P armed. Waiting for decode completion.");
  auto const canceledFeedback = QCoreApplication::translate ("MainWindow", "Best S+P canceled.");
  auto const timedOutFeedback = QCoreApplication::translate ("MainWindow", "Best S+P timed out.");
  auto const selectedFeedback = QCoreApplication::translate ("MainWindow", "Best S+P selected %1: %2.")
    .arg ("JA1ABC", QCoreApplication::translate ("MainWindow", "new DXCC entity"));

  if (!startRequest (14080000, "completed selection synchronizes accessible state")
      || !record ("CQ JA1ABC PM95") || !complete ("JA1ABC")
      || !feedbackMatches (false, selectedFeedback)) return false;
  scenario_ = "redundant disarm preserves selection reason";
  window_->setBestSPArmed (false);
  if (!feedbackMatches (false, selectedFeedback)) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;

  scenario_ = "common TX-start preserves selection reason";
  window_->m_tune = true;
  window_->guiUpdate ();
  bool const txRequested = g_iptt || window_->m_tx_when_ready || window_->ptt1Timer.isActive ();
  bool const feedbackRetained = feedbackMatches (false, selectedFeedback);
  window_->requestTxStop (TxEvidence::TxStopReason::UserHalt);
  m_txing = false;
  auto const txStopped = [this] {
    return !window_->m_tune && !window_->tuneButtonTimer.isActive ()
      && !window_->ptt0Timer.isActive () && !window_->m_rigState.ptt ()
      && !window_->m_rigState.tune ();
  };
  if (!txStopped ()) {
    QEventLoop stopped;
    auto const completed = [&] {if (txStopped ()) stopped.quit ();};
    connect (&window_->tuneButtonTimer, &QTimer::timeout, &stopped, completed);
    connect (&window_->ptt0Timer, &QTimer::timeout, &stopped, completed);
    connect (&window_->m_config, &Configuration::transceiver_update, &stopped, completed);
    QTimer::singleShot (2000, &stopped, &QEventLoop::quit);
    stopped.exec ();
  }
  if (!require (txStopped (), "The synthetic Tune shutdown did not release the dummy radio PTT.")) return false;
  if (!require (txRequested, "The common TX-start request path was not exercised.")
      || !feedbackRetained) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;

  scenario_ = "new arming and true cancellation replace terminal feedback";
  window_->m_QSOProgress = QsoProgress::Calling;
  shortcut ();
  if (!feedbackMatches (true, armedFeedback)) return false;
  shortcut ();
  if (!feedbackMatches (false, canceledFeedback)) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;

  scenario_ = "GUI timeout synchronizes consumed controller intent";
  shortcut ();
  if (!feedbackMatches (true, armedFeedback)) return false;
  window_->m_bestSP.arm (QDateTime::currentDateTimeUtc ().addSecs (-121));
  window_->m_sec0 = -1;
  window_->guiUpdate ();
  if (!feedbackMatches (false, timedOutFeedback)) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;
  return true;
}

bool BestSPApplicationTestController::contextAndReplyPaths ()
{
  auto * scripted = static_cast<ScriptedDecoderBackend *> (backend_);
  if (!startRequest (14080000, "obsolete operating context cannot select")
      || !record ("CQ JA1ABC PM95")) return false;
  window_->m_operatingFrequency.requestNominal (7074000, {}, false);
  scripted->complete ();
  if (!require (!window_->decoderBusy () && !window_->m_bestSP.armed ()
                && !window_->ui->pbBestSP->isChecked () && window_->ui->dxCallEntry->text ().isEmpty (),
                "Completion selected a station from an obsolete operating context.")) return false;
  std::cerr << "WSJT-X Best S+P integration: " << scenario_.toStdString () << " passed" << std::endl;

  if (!startRequest (1000000, "unknown-band hidden call stays ineligible")) return false;
  window_->m_config.mutate_hidden_stations ([] (auto& list) {
    list = {DecodeRules::HiddenStationEntry {QStringLiteral ("JA1ABC"), false, true}};
  });
  if (!record ("CQ JA1ABC PM95") || !complete ({})) return false;
  window_->m_config.mutate_hidden_stations ([] (auto& list) { list.clear (); });

  if (!startRequest (14080000, "rearming retains all in-flight observations")
      || !record ("CQ W1AW FN31")) return false;
  window_->ui->pbBestSP->click ();
  scripted->record ("CQ JA1ABC PM95");
  if (!require (!window_->m_bestSP.armed () && window_->ui->dxCallEntry->text ().isEmpty (),
                "A canceled request selected a station.")) return false;
  window_->ui->pbBestSP->click ();
  if (!require (window_->m_bestSP.armed (), "The active decode could not be rearmed.")
      || !complete ("JA1ABC")) return false;

  if (!startRequest (14080000, "directed Wait and Reply survives Best S+P arming")) return false;
  window_->ui->dxCallEntry->setText ("W1AW");
  if (!require (window_->m_bestSP.armed () && window_->m_config.Wait_features_enabled (),
                "The Wait and Reply fixture is not armed.")) return false;
  scripted->record ("K1ABC W1AW -10");
  if (!require (window_->m_auto && window_->m_QSOProgress != QsoProgress::Calling,
                "A directed Wait and Reply message was suppressed.")
      || !complete ("W1AW")) return false;

  for (auto const policy : {AutoRespondPolicy::First, AutoRespondPolicy::MaxDistance})
    {
      if (!startRequest (14080000, policy == AutoRespondPolicy::First
                         ? "direct reply reaches CQ First while Best S+P is armed"
                         : "direct reply reaches CQ Max Distance while Best S+P is armed")) return false;
      window_->ui->cbAutoSeq->setChecked (true);
      window_->ui->respondComboBox->setCurrentIndex (
        window_->ui->respondComboBox->findData (static_cast<int> (policy)));
      window_->genStdMsgs ("-10");
      window_->setTxMsg (6);
      window_->m_bCallingCQ = true;
      window_->ui->autoButton->click ();
      if (!require (window_->pendingCqAutoRespondIntent (), "No pending CQ in the normal layout.")) return false;
      window_->ui->actionSWL_Mode->trigger ();
      if (!require (!window_->pendingCqAutoRespondIntent (), "SWL view allowed a new CQ response.")) return false;
      window_->ui->actionSWL_Mode->trigger ();
      if (policy == AutoRespondPolicy::First)
        {
          window_->showMinimized ();
          if (!require (window_->isMinimized (), "Cannot minimize the CQ test window.")) return false;
        }
      else
        {
          window_->ui->lower_panel_widget->hide ();
          if (!require (!window_->ui->respondComboBox->isVisible (), "The response control is still visible.")) return false;
        }
      if (!require (window_->pendingCqAutoRespondIntent () && window_->m_bestSP.armed (),
                    "The window layout suppressed pending CQ or canceled Best S+P.")) return false;
      window_->m_autoRespondPeriodState.observePeriod (
        window_->m_dateTimeSeqStart, true, window_->pendingCqAutoRespondIntent (), policy);
      if (!require (window_->m_bestSP.armed ()
                    && window_->m_autoRespondPeriodState.accepts (window_->m_dateTimeSeqStart),
                    "The pending-CQ responder fixture was not armed for this reception.")) return false;
      scripted->record ("K1ABC W1AW FN31");
      if (!require (window_->ui->dxCallEntry->text () == "W1AW"
                    && window_->m_auto && window_->m_QSOProgress != QsoProgress::Calling,
                    "A directed reply was suppressed instead of reaching the CQ responder.")
          || !complete ("W1AW")) return false;
      window_->ui->lower_panel_widget->show ();
      window_->showNormal ();
    }

  if (!startRequest (14080000, "configuration rename preserves retained reception")) return false;
  auto& reception = window_->m_activeJt9Decode.context;
  reception.sequenceStart = QDateTime::currentDateTimeUtc ().addSecs (-15);
  reception.captureReceivedSamples (5 * RX_SAMPLE_RATE);
  auto const captured = reception;
  window_->setBestSPArmed (false);
  scripted->record ("CQ W1AW FN31");
  scripted->complete ();
  if (!require (!backend_->activeRequest () && !window_->decoderBusy (),
                "The reception did not finish before the configuration rename.")) return false;
  auto const session = window_->m_ruleSession;
  if (!require (backend_->retainedAudio ().available,
                "The completed reception has no retained audio.")) return false;

  window_->m_multi_settings->configurationNameChanged ("Default");
  if (!require (window_->m_ruleSession == session,
                "Renaming the configuration replaced the live receiver session.")) return false;
  if (!require (window_->publishDecodeRequest (false) == MainWindow::DecodePublishResult::Published,
                "Retained audio could not be decoded after a configuration rename.")) return false;
  auto const& retained = window_->m_activeJt9Decode.context;
  if (!require (!retained.diskData && retained.mode == captured.mode
                && retained.band == captured.band && retained.periodFrequency == captured.periodFrequency
                && retained.sequenceStart == captured.sequenceStart && retained.receptionEnd == captured.receptionEnd,
                "Renaming the configuration lost retained reception provenance.")) return false;
  scripted->complete ();
  if (!require (!window_->decoderBusy (), "The retained redecode did not complete.")) return false;
  return true;
}

bool BestSPApplicationTestController::translatedSelections ()
{
  class DuplicateLabels final : public QTranslator
  {
    QString translate (char const *, char const * source, char const *, int) const override
    {
      return QString {source}.startsWith ("New ") ? QStringLiteral ("Duplicate translated label") : QString {};
    }
  } duplicateLabels;
  QCoreApplication::installTranslator (&duplicateLabels);
  bool const duplicateSelection = require (
    DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::DXCC)
      == DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::CallBand)
    && DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::DXCC) != "New DXCC",
    "The synthetic translator did not produce duplicate opportunity labels.")
    && startRequest (14080000, "duplicate translated labels preserve operational ranking")
    && record ("CQ W1AW FN31") && record ("CQ JA1ABC PM95") && complete ("JA1ABC");
  QCoreApplication::removeTranslator (&duplicateLabels);
  if (!duplicateSelection) return false;

  QTranslator japanese;
  if (!require (japanese.load (":/Translations/wsjtx_ja.qm"),
                "The actual Japanese application catalog could not be loaded.")) return false;
  QCoreApplication::installTranslator (&japanese);
  bool const japaneseSelection = require (
    DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::DXCC) != "New DXCC",
    "The actual Japanese catalog did not translate the opportunity label.")
    && startRequest (14080000, "Japanese catalog preserves operational ranking")
    && record ("CQ W1AW FN31") && record ("CQ JA1ABC PM95") && complete ("JA1ABC");
  QCoreApplication::removeTranslator (&japanese);
  return japaneseSelection;
}

bool BestSPApplicationTestController::require (bool condition, QString const& message)
{
  if (!condition) finish (false, scenario_ + ": " + message);
  return condition;
}

void BestSPApplicationTestController::finish (bool success, QString const& message)
{
  if (finished_) return;
  finished_ = true;
  succeeded_ = success;
  timeout_.stop ();
  retry_.stop ();
  window_->m_guiTimer.stop ();
  std::cerr << "WSJT-X Best S+P integration: " << message.toStdString () << std::endl;
  QCoreApplication::exit (success ? EXIT_SUCCESS : EXIT_FAILURE);
}
