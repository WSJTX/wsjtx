// SPDX-License-Identifier: GPL-3.0-or-later
#include "WaitFeaturesApplicationTestController.hpp"
#include "GuiTestTrace.hpp"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>

#include <QAction>
#include <QApplication>
#include "Audio/AudioDeviceInfo.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QEventLoop>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QScopedValueRollback>
#include <QPushButton>
#include <QSettings>
#include <QScopeGuard>
#include <QToolButton>

#include "BestSPApplicationTestController.hpp"
#include "DecodeRuleSettings.hpp"
#include "DecoderBackend.hpp"
#include "DecodedMessageReaction.hpp"
#include "Modulator/Modulator.hpp"
#include "Network/MessageClient.hpp"
#include "OperatingFrequency.hpp"
#include "QsoCompletion.hpp"
#include "commons.h"
#include "models/Bands.hpp"
#include "ui_mainwindow.h"
#include "widgets/Theme.hpp"
#include "widgets/mainwindow.h"

extern dec_data_t& dec_data;
extern int g_iptt;
extern bool m_txing;
extern bool pounce;
extern bool wait_and_call;
extern bool no_wait_and_call;
extern QSet<QString> earlyDecodeKeys;
extern bool programStart;
extern bool m_muted;
extern bool play_CQ;
extern bool play_MyCall;

QString WaitFeaturesApplicationTestController::prepareSettings (QSettings * settings)
{
  auto const error = BestSPApplicationTestController::prepareSettings (settings);
  if (!error.isEmpty ()) return error;
  settings->setValue ("Configuration/WaitFeaturesEnabled", true);
  settings->setValue ("Configuration/AutoLog", false);
  settings->setValue ("Configuration/PromptToLog", false);
  settings->setValue ("Tune/Mode", "FT8");
  GuiTestTrace::phase ("seed.sync");
  settings->sync ();
  if (settings->status () != QSettings::NoError || QFileInfo::exists (settings->fileName () + ".lock"))
    return "Cannot synchronize the isolated settings.";
  GuiTestTrace::phase ("seed.synced");
  return {};
}

WaitFeaturesApplicationTestController::WaitFeaturesApplicationTestController (
  MainWindow * window, DecoderBackend * backend, QObject * parent)
  : QObject {parent}, window_ {window}, backend_ {backend}
{
  retry_.setSingleShot (true);
  retry_.setInterval (20);
  connect (&retry_, &QTimer::timeout, this, [this] {prepare ();});
  timeout_.setSingleShot (true);
  timeout_.setInterval (10000);
  connect (&timeout_, &QTimer::timeout, this, [this] {
    finish (false, "Timed out preparing the isolated Wait-feature fixtures.");
  });
}

void WaitFeaturesApplicationTestController::begin ()
{
  GuiTestTrace::phase ("controller.begin");
  window_->m_guiTimer.stop ();
  timeout_.start ();
  prepare ();
}

void WaitFeaturesApplicationTestController::prepare ()
{
  if (finished_) return;
  if (programStart || !backend_->ready () || window_->m_logBook.countries ()->lookup ("W1AW")
      .identity (AD1CCty::EntityView::DXCC).name.isEmpty ())
    {
      retry_.start ();
      return;
    }
  if (!require (window_->m_config.is_dummy_rig (), "Test requires the dummy radio.")
      || !require (window_->m_config.transceiver_online (), "Cannot open the dummy radio.")) return;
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
  if (state.rx != 14074000 || window_->m_rigState.frequency () != 14074000)
    {
      if (!require (window_->requestBandChange (
                      14074000, MainWindow::FrequencyRequestOrigin::User),
                    "Cannot initialize the dummy radio frequency.")) return;
      retry_.start ();
      return;
    }
  timeout_.stop ();
  if (run ()) finish (true, "All Wait-feature application scenarios passed.");
}

bool WaitFeaturesApplicationTestController::startReception (
  QString const& mode, QString const& scenario)
{
  scenario_ = scenario;
  if (backend_->activeRequest ()) completeScriptedTestDecode (backend_);
  window_->setBestSPArmed (false);
  window_->cancelWaitRetry (true);
  window_->cancelWaitRetry (false);
  window_->auto_tx_mode (false);
  window_->m_guiTimer.stop ();
  if (!require (!window_->m_tune && !window_->tuneButtonTimer.isActive (),
                "The preceding scenario left Tune shutdown unfinished.")) return false;
  if (mode == "MSK144") window_->on_actionMSK144_triggered ();
  else if (mode == "Q65") window_->on_actionQ65_triggered ();
  else window_->on_actionFT8_triggered ();
  window_->m_guiTimer.stop ();
  if (!waitUntil ([this] {
        auto const state = window_->m_operatingFrequency.snapshot ();
        return !state.pendingRx && !state.pendingTx && !window_->m_pendingModeRetune.pending ()
          && !window_->m_modeEntries.active ();
      }, "Mode entry did not settle before preparing the scripted reception.")) return false;
  window_->m_freqNominalPeriod = window_->m_operatingFrequency.rx ();
  window_->m_currentBandPeriod = window_->nominalRxBand ();
  window_->m_dateTimeSeqStart = QDateTime {QDate {2026, 11, 8}, QTime {12, 0}, Qt::UTC};
  window_->m_diskData = false;
  window_->m_tune = false;
  window_->m_transmitting = false;
  window_->m_tx_when_ready = false;
  window_->m_sentFirst73 = false;
  window_->m_bCallingCQ = false;
  window_->m_bAutoReply = false;
  window_->ptt1Timer.stop ();
  window_->ptt0Timer.stop ();
  window_->logQSOTimer.stop ();
  window_->m_autoRespondPeriodState = {};
  window_->cancelAutomaticCQSelection ();
  window_->m_autoRespondSelectionLatch.clear ();
  pounce = false;
  wait_and_call = false;
  no_wait_and_call = false;
  g_iptt = 0;
  m_txing = false;
  earlyDecodeKeys.clear ();
  window_->m_config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
  window_->m_config.set_decode_rule_menu_switch ("ShowHiddenCallers", false);
  window_->m_hiddenCallers.clear ();
  window_->m_recentHiddenDecodes.clear ();
  window_->updateFilterStatusButton ();
  window_->ui->DX_Call_Button->setChecked (false);
  window_->ui->tuneButton->setChecked (false);
  window_->ui->cbBypass->setChecked (false);
  window_->ui->cbAutoSeq->setChecked (true);
  window_->ui->respondComboBox->setCurrentIndex (
    window_->ui->respondComboBox->findData (static_cast<int> (AutoRespondPolicy::None)));
  window_->ui->dxCallEntry->setText ("W1AW");
  window_->ui->dxGridEntry->setText ("FN31");
  window_->ui->RxFreqSpinBox->setValue (1500);
  window_->ui->TxFreqSpinBox->setValue (1500);
  window_->genStdMsgs ("-10");
  window_->setTxMsg (2);
  window_->m_QSOProgress = QsoProgress::Report;
  if (mode == "Q65")
    {
      window_->ui->sbTR->setValue (30);
      window_->m_TRperiod = 30;
    }
  window_->check_button_color ();
  return require (window_->m_config.Wait_features_enabled (), "Wait features are not enabled.")
    && require (enableTxIs (false), "The waiting Enable Tx control is not yellow.")
    && (mode == "MSK144" || publishReception ());
}

bool WaitFeaturesApplicationTestController::publishReception ()
{
  dec_data.params = {};
  dec_data.params.nmode = window_->m_mode == "Q65" ? 66 : 8;
  dec_data.params.ntrperiod = int (window_->m_TRperiod);
  dec_data.params.newdat = true;
  return require (window_->publishDecodeRequest (true) == MainWindow::DecodePublishResult::Published,
                  "The scripted reception was not published.")
    && require (window_->activeDecodeOperatingContextMatchesCurrent (),
                "The scripted reception has an obsolete operating context.");
}

bool WaitFeaturesApplicationTestController::nextReception ()
{
  completeScriptedTestDecode (backend_);
  window_->m_dateTimeSeqStart = window_->m_dateTimeSeqStart.addSecs (int (2 * window_->m_TRperiod));
  earlyDecodeKeys.clear ();
  return publishReception ();
}

void WaitFeaturesApplicationTestController::record (
  QString const& payload, int frequency, QString const& suffix)
{
  auto const marker = window_->m_mode == "Q65" ? ":" : "~";
  auto const line = QString {"%1 -10  0.3 %2 %3  %4%5\n"}
    .arg (window_->m_dateTimeSeqStart.toString ("hhmmss"))
    .arg (frequency, 4).arg (marker).arg (payload.leftJustified (37, ' ')).arg (suffix);
  deliverScriptedTestDecode (backend_, line);
}

bool WaitFeaturesApplicationTestController::enableTxIs (bool enabled) const
{
  auto const * button = window_->ui->autoButton;
  auto const colors = Theme::colors (enabled ? Theme::State::Transmit : Theme::State::Warning);
  auto const palette = button->palette ();
  return window_->m_auto == enabled && button->isChecked () == enabled
    && palette.color (QPalette::Button) == colors.background
    && palette.color (QPalette::ButtonText) == colors.foreground;
}

bool WaitFeaturesApplicationTestController::modeControlEligibility ()
{
  using Activity = MainWindow::SpecOp;
  auto * ui = window_->ui.data ();
  window_->m_guiTimer.stop ();
  auto checkRemoteDx = [&] (bool acceptsDx, bool generates) {
    ui->dxCallEntry->clear ();
    ui->dxGridEntry->clear ();
    bool generated = false;
    auto const connection = connect (ui->genStdMsgsPushButton, &QPushButton::clicked,
                                     this, [&] {generated = true;});
    constexpr auto unchanged = std::numeric_limits<quint32>::max ();
    window_->remote_configure ({}, unchanged, {}, false, unchanged, unchanged, "W1AW", "FN31", true);
    disconnect (connection);
    return require (ui->dxCallEntry->text () == (acceptsDx ? "W1AW" : "")
                    && ui->dxGridEntry->text () == (acceptsDx ? "FN31" : "")
                    && generated == generates,
                    "Unexpected remote DX fields or standard message generation.");
  };
  struct Case
  {
    QString mode;
    bool eligible;
  };
  Case const cases[] {
    {"FT8", true}, {"FT4", true}, {"WSPR", false}, {"FST4", true}, {"FST4W", false},
    {"JT4", true}, {"JT9", true}, {"JT65", true}, {"Echo", false}, {"MSK144", true},
    {"JTTY", false}, {"CW", false}, {"Q65", true}, {"FreqCal", false}, {"FT8", true}
  };
  for (auto const& test : cases)
    {
      scenario_ = test.mode + " operating controls";
      window_->set_mode (test.mode, ModeEntry::RetunePolicy::Preserve);
      if (!require (window_->m_mode == test.mode, "Mode entry was rejected.")
          || !require (ui->cbAutoSeq->isEnabled () == test.eligible,
                       "Auto Seq availability disagrees with the mode.")
          || !require (ui->actionHide_AP_info->isVisible () == (test.mode == "FT8"),
                       "Hide AP information is available in the wrong mode.")) return false;
      if (test.mode == "CW" || test.mode == "JTTY" || test.mode == "Echo")
        {
          if (!checkRemoteDx (true, false)) return false;
        }
      else if (test.mode == "WSPR" || test.mode == "FST4W" || test.mode == "FreqCal")
        {
          if (!checkRemoteDx (false, false)) return false;
        }
      ui->cbAutoSeq->setChecked (false);
      if (!require (!window_->respondActive (), "Respond remained active without Auto Seq.")) return false;
      ui->cbAutoSeq->setChecked (true);
      bool const restoresRespond = test.eligible && test.mode != "JT4";
      if (!require (ui->respondComboBox->isVisible () == restoresRespond,
                    "Restoring Auto Seq left the wrong response selector state.")) return false;
      for (auto const activity : {Activity::NONE, Activity::NA_VHF, Activity::EU_VHF,
                                  Activity::FIELD_DAY, Activity::RTTY, Activity::WW_DIGI,
                                  Activity::ARRL_DIGI, Activity::Q65_PILEUP})
        {
          QScopedValueRollback<Activity> contest {window_->m_specOp, activity};
          if (!require (window_->autoSequenceActive () == test.eligible
                        && window_->respondActive () == restoresRespond,
                        QString {"Unexpected sequencing state for activity %1."}.arg (int (activity)))) return false;
        }
    }
  bool const savedCqOnly = ui->cbCQonly->isChecked ();
  ui->cbCQonly->setChecked (true);
  ui->actionSWL_Mode->trigger ();
  if (!require (!window_->cqOnlyActive (), "SWL view retained CQ-only filtering.")
      || !checkRemoteDx (false, false)) return false;
  ui->actionSWL_Mode->trigger ();
  if (!require (window_->cqOnlyActive (), "Leaving SWL lost the CQ-only selection.")
      || !checkRemoteDx (true, true)) return false;
  ui->cbCQonly->setChecked (savedCqOnly);
  auto& config = window_->m_config;
  bool const originalSuperFox = config.superFox ();
  for (bool const superFox : {false, true})
    {
      if (config.superFox () != superFox) config.toggle_SF ();
      for (auto const activity : {Activity::FOX, Activity::HOUND})
        {
          if (activity == Activity::FOX)
            {
              config.setSpecial_Fox ();
              window_->m_specOp = config.special_op_id ();
              window_->set_mode ("FT8", ModeEntry::RetunePolicy::Preserve);
            }
          else window_->configureHound (true, ModeEntry::RetunePolicy::Preserve);
          if (!require (window_->m_specOp == activity && config.superFox () == superFox
                        && !ui->cbAutoSeq->isEnabled () && !ui->actionHide_AP_info->isVisible ()
                        && ui->cbAutoSeq->isChecked () && !window_->autoSequenceActive ()
                        && !window_->respondActive (), "Unexpected Fox/Hound sequencing state.")) return false;
          if (activity == Activity::FOX)
            {
              window_->set_mode ("FT4", ModeEntry::RetunePolicy::Preserve);
              if (!require (window_->m_mode == "FT4" && window_->m_specOp == Activity::FOX
                            && ui->cbAutoSeq->isEnabled () && window_->autoSequenceActive (),
                            "FT4 lost Auto Seq with Fox configured.")) return false;
              window_->set_mode ("FT8", ModeEntry::RetunePolicy::Preserve);
              if (!require (!window_->autoSequenceActive (), "Returning to Fox enabled Auto Seq.")) return false;
            }
          window_->on_ft8Button_clicked ();
          if (!require (window_->m_specOp == Activity::NONE && ui->cbAutoSeq->isEnabled ()
                        && ui->actionHide_AP_info->isVisible () && window_->respondActive (),
                        "The FT8 button did not restore ordinary FT8 operation.")) return false;
        }
    }
  if (config.superFox () != originalSuperFox) config.toggle_SF ();
  for (QString const mode : {"JT4", "JT65", "JT9"})
    {
      scenario_ = mode + " Pounce with inherited Auto Seq off";
      window_->set_mode (mode == "JT9" ? "JTTY" : "CW", ModeEntry::RetunePolicy::Preserve);
      window_->set_mode (mode, ModeEntry::RetunePolicy::Preserve);
      ui->respondComboBox->setCurrentIndex (ui->respondComboBox->findData (int (AutoRespondPolicy::First)));
      if (!require (window_->m_mode == mode && !ui->cbAutoSeq->isChecked ()
                    && ui->respondComboBox->isVisible (), "Unexpected JT mode entry state.")) return false;
      if (!require (!window_->m_auto && !pounce && window_->respondActive (),
                    "JT mode was not ready to arm Pounce.")) return false;
      window_->activateWindow ();
      ui->autoButton->setFocus ();
      if (!waitUntil ([ui] { return ui->autoButton->hasFocus (); }, "Enable Tx did not receive focus.")) return false;
      QMouseEvent press {QEvent::MouseButtonPress, QPointF {}, QPointF {window_->mapToGlobal (QPoint {})},
                         Qt::RightButton, Qt::RightButton, Qt::NoModifier};
      QApplication::sendEvent (window_, &press);
      if (!require (pounce && window_->competingCQSelection () == MainWindow::CompetingCQSelection::WaitAndPounce,
                    "Right-click did not arm Pounce.")) return false;
      QString const marker = mode == "JT65" ? "#" : mode == "JT9" ? "@" : "$";
      DecodedText cq {"1200 -10  0.3 1900 " + marker + "  CQ JA1ABC PM95"};
      window_->updateRespondTarget (cq, pounce, QDateTime::currentDateTimeUtc (), false, false);
      if (!require (window_->m_auto && window_->m_hisCall == "JA1ABC" && ui->dxGridEntry->text () == "PM95",
                    "Pounce did not select the CQ after leaving live entry.")) return false;
      window_->on_stopButton_clicked ();
      if (mode == "JT4" && !require (ui->dxCallEntry->text ().isEmpty () && ui->dxGridEntry->text ().isEmpty (),
                                     "Stop retained the JT4 Pounce target.")) return false;
      window_->auto_tx_mode (false);
    }
  return true;
}

bool WaitFeaturesApplicationTestController::run ()
{
  if (!modeControlEligibility ()) return false;
  if (!startReception ("FT8", "Recent decodes retain initial filters and Rx Frequency alerts")) return false;
  {
    auto * ui = window_->ui.data ();
    auto const previous_cq = ui->cbCQonly->isChecked ();
    auto const previous_reduce = ui->actionReduce_false_decodes->isChecked ();
    QScopedValueRollback<bool> multithread {window_->m_multithreadFT8, false};
    ui->cbCQonly->setChecked (false);
    ui->actionReduce_false_decodes->setChecked (true);
    auto draft = window_->m_config.builtin_decode_rules ();
    auto * pane = window_->bandActivityDisplay ();
    pane->clear ();
    deliverScriptedTestDecode (backend_, "120000 -24  0.3 1500 ~  BADWORD OTHER TEXT\n");
    if (!require (!pane->toPlainText ().contains ("BADWORD"), "Reduce false decodes did not filter the weak payload.")) return false;
    ui->actionReduce_false_decodes->setChecked (false);
    deliverScriptedTestDecode (backend_, "120000 -24  0.3 1700 ~  BADWORD OTHER TEXT\n");
    auto const samples = window_->decodeRuleSamples ();
    if (!require (samples.size () >= 2 && pane->toPlainText ().contains ("BADWORD"),
                  "The unfiltered control did not reach Band Activity.")) return false;
    auto const blocked = window_->previewBuiltinDecodeRules (draft, samples.at (1));
    auto const visible = window_->previewBuiltinDecodeRules (draft, samples.first ());
    if (!require (blocked.hides_band_activity && blocked.filters_automatic_selection && !visible.hides_band_activity,
                  "Preview lost the per-decode FT8 filter result after the option changed.")) return false;
    draft.options["FiltersForWaitAndPounceOnly"] = true;
    auto const selection = window_->previewBuiltinDecodeRules (draft, samples.at (1));
    if (!require (!selection.hides_band_activity && selection.filters_automatic_selection,
                  "Selection-only preview did not preserve the initial filter.")) return false;

    ui->cbCQonly->setChecked (true);
    draft.options["alert_MyCall"] = true;
    draft.options["FiltersForWaitAndPounceOnly"] = false;
    auto const my_call = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::MyCall);
    for (bool const suppress_rx : {false, true})
      {
        QScopedValueRollback<bool> pouncing {pounce, suppress_rx};
        window_->rxFrequencyDisplay ()->clear ();
        auto const sender = suppress_rx ? QStringLiteral ("DL2ABC") : QStringLiteral ("DL1ABC");
        record ("K1ABC " + sender + " -10");
        auto const recent = window_->decodeRuleSamples ().first ();
        auto const preview = window_->previewBuiltinDecodeRules (draft, recent);
        if (!require (recent.context.legacy_sender_ == sender && preview.other_band_activity_suppression
                      && !pane->toPlainText ().contains (sender)
                      && window_->rxFrequencyDisplay ()->toPlainText ().contains (sender) == !suppress_rx
                      && preview.queued_alerts.count (my_call) == (suppress_rx ? 0 : 1),
                      "My Call preview disagreed with the live Rx Frequency route under CQ-only.")) return false;
      }
    ui->cbCQonly->setChecked (previous_cq);
    ui->actionReduce_false_decodes->setChecked (previous_reduce);
  }

  if (!startReception ("FT8", "manual Enable Tx off resumes on a directed reply")) return false;
  window_->ui->autoButton->click ();
  if (!require (enableTxIs (true), "Enable Tx did not turn red when enabled.")) return false;
  window_->ui->autoButton->click ();
  if (!require (enableTxIs (false), "Disabling Enable Tx did not leave the yellow waiting state.")) return false;
  record ("K1ABC W1AW R-10");
  if (!require (enableTxIs (true) && window_->m_ntx == 4 && window_->stopWRTimer.isActive (),
                "The directed reply did not restore Auto-Tx and select its response.")) return false;

  if (!startReception ("FT8", "frequency ending in 73 does not suppress a report")) return false;
  record ("K1ABC W1AW -10", 1473);
  if (!require (enableTxIs (true) && window_->m_ntx == 3,
                "A report at 1473 Hz failed to enable its reply.")) return false;

  if (!startReception ("FT8", "RR73 resumes with a final 73")) return false;
  window_->m_QSOProgress = QsoProgress::Rogers;
  record ("K1ABC W1AW RR73");
  if (!require (enableTxIs (true) && window_->m_ntx == 5,
                "RR73 did not re-enable the final 73 response.")) return false;

  if (!startReception ("FT8", "a final 73 leaves transmission disabled")) return false;
  window_->m_QSOProgress = QsoProgress::Signoff;
  record ("K1ABC W1AW 73");
  if (!require (enableTxIs (false) && !window_->stopWRTimer.isActive ()
                && !window_->m_waitReplyAttempt,
                "A final 73 restarted transmission or armed a retry deadline.")) return false;

  if (!startReception ("FT8", "Hidden station blocks Wait and Reply")) return false;
  window_->m_config.mutate_hidden_stations ([] (auto& list) {
    list = {DecodeRules::HiddenStationEntry {QStringLiteral ("W1AW"), false, true}};
  });
  window_->ui->cbBypass->setChecked (true);
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (false) && !window_->stopWRTimer.isActive ()
                && !window_->m_waitReplyAttempt,
                "A hidden station enabled transmission or started a retry deadline.")) return false;
  auto const samples = window_->decodeRuleSamples ();
  if (!require (!samples.isEmpty () && samples.first ().context.legacy_sender_ == "W1AW", "Expected the hidden reply in preview samples.")) return false;
  auto const preview = window_->previewBuiltinDecodeRules (window_->m_config.builtin_decode_rules (), samples.first ());
  if (!require (preview.filters_automatic_selection && !preview.hides_band_activity,
                "The preview did not distinguish Wait's hidden-station veto from BP visual reveal.")) return false;
  window_->m_config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
  window_->ui->cbBypass->setChecked (false);
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true), "Removing the hidden station did not restore the reply.")) return false;

  if (!startReception ("FT8", "Paused hidden station does not block Wait and Reply")) return false;
  window_->m_config.mutate_hidden_stations ([] (auto& list) {
    list = {DecodeRules::HiddenStationEntry {QStringLiteral ("W1AW"), false, false}};
  });
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true) && window_->stopWRTimer.isActive (),
                "A paused hidden-station entry blocked the directed reply.")) return false;

  if (!startReception ("FT8", "A migrated skip-only entry keeps the directed reply visible")) return false;
  if (!require (window_->m_config.mutate_hidden_stations ([] (auto& list) {
    list = {DecodeRules::HiddenStationEntry {QStringLiteral ("W1AW"), false, true, true}};
  }), "Could not save a skip-only entry.")) return false;
  window_->bandActivityDisplay ()->clear ();
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (false) && !window_->stopWRTimer.isActive ()
                && window_->bandActivityDisplay ()->toPlainText ().contains ("K1ABC W1AW -10"),
                "A skip-only entry hid the directed reply or let it arm transmission.")) return false;
  if (!require (window_->m_config.mutate_hidden_stations ([] (auto& list) { list.clear (); }),
                "Could not remove the skip-only entry.")) return false;
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true), "Removing the skip-only entry did not restore Wait and Reply.")) return false;

  if (!startReception ("FT8", "WAV input cannot arm Wait and Reply")) return false;
  completeScriptedTestDecode (backend_);
  window_->m_diskData = true;
  if (!publishReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (false) && !window_->stopWRTimer.isActive ()
                && !window_->m_waitReplyAttempt,
                "A recorded decode armed transmission or its deadline.")) return false;
  window_->m_diskData = false;
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true) && window_->stopWRTimer.isActive (),
                "Returning to live reception did not restore Wait and Reply.")) return false;

  auto const setQuickCall = [this] (bool enabled) {
    return setOption ("quick_call_check_box", enabled);
  };
  for (bool const quickCall : {false, true})
    {
      scenario_ = "Quick Call does not duplicate a Wait activation";
      if (!setQuickCall (quickCall) || !startReception ("FT8", scenario_)) return false;
      auto const generation = window_->m_waitRetryGeneration;
      record ("K1ABC W1AW -10");
      if (!require (enableTxIs (true) && window_->stopWRTimer.isActive ()
                    && window_->m_waitReplyAttempt && window_->m_waitRetryGeneration == generation + 1,
                    "A directed reply failed to create exactly one retry deadline.")) return false;
    }

  if (!startReception ("Q65", "averaged Q65 reply reaches Wait processing")) return false;
  record ("K1ABC W1AW R-10", 1500, " q23");
  if (!require (enableTxIs (true) && window_->m_ntx == 4 && window_->stopWRTimer.isActive (),
                "An averaged Q65 report did not enable the response.")) return false;

  if (!startReception ("FT8", "Tune rejects a reply without consuming a retry")) return false;
  window_->ui->tuneButton->click ();
  if (!require (window_->m_tune, "The Tune fixture did not activate.")) return false;
  record ("K1ABC W1AW -10");
  if (!require (!window_->m_auto && !window_->stopWRTimer.isActive ()
                && !window_->m_waitReplyAttempt,
                "A rejected reply armed Auto-Tx or its deadline while tuning.")) return false;
  window_->stop_tuning ();
  if (!waitUntil ([this] {return !window_->m_tune && !window_->tuneButtonTimer.isActive ();},
                  "Tune shutdown did not complete before testing reply recovery.")) return false;
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true) && window_->stopWRTimer.isActive (),
                "A valid reply after Tune failed to start a fresh retry.")) return false;

  if (!startReception ("FT8", "pending rig Tune rejects automatic enabling")) return false;
  window_->rigTuneTimer.start (6000);
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (false) && window_->rigTuneTimer.isActive ()
                && !window_->stopWRTimer.isActive () && !window_->m_waitReplyAttempt,
                "Rejected Auto-Tx canceled rig Tune or started a reply deadline.")) return false;
  window_->rigTuneTimer.stop ();
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true) && window_->stopWRTimer.isActive (),
                "A valid reply after rig Tune failed to start a fresh retry.")) return false;

  if (!startReception ("FT8", "Wait and Call response cancels its deadline")) return false;
  window_->ui->DX_Call_Button->click ();
  if (!require (wait_and_call, "The Wait and Call control did not arm.")) return false;
  record ("CQ W1AW FN31");
  if (!require (enableTxIs (true) && window_->stopWCTimer.isActive () && window_->m_waitCallAttempt,
                "Wait and Call did not start its transmission and deadline.")) return false;
  record ("K1ABC W1AW -10");
  if (!require (window_->stopWCTimer.isActive () && window_->m_waitCallAttempt,
                "A same-period decode prematurely acknowledged Wait and Call.")) return false;
  auto const acknowledgedGeneration = window_->m_waitCallAttempt->generation;
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (!window_->stopWCTimer.isActive () && !window_->m_waitCallAttempt,
                "A later directed answer left the Wait and Call deadline armed.")) return false;
  window_->dispatchWaitRetryTimeout (false, acknowledgedGeneration);
  if (!require (enableTxIs (true), "The canceled Wait and Call deadline stopped the resumed QSO.")) return false;

  if (!startReception ("FT8", "unanswered Wait and Call reaches its deadline")) return false;
  window_->ui->DX_Call_Button->click ();
  record ("CQ W1AW FN31");
  if (!require (enableTxIs (true) && window_->m_waitCallAttempt,
                "The unanswered Wait and Call fixture did not start.")) return false;
  window_->stopWCTimer.setInterval (1);
  if (!waitUntil ([this] {
        return enableTxIs (false) && !window_->stopWCTimer.isActive ()
          && !window_->m_waitCallAttempt && !window_->ui->DX_Call_Button->isChecked ();
      }, "The unanswered Wait and Call attempt did not stop at its deadline.")) return false;

  if (!startReception ("FT8", "DX Call off and on starts a fresh calling attempt")) return false;
  window_->ui->DX_Call_Button->click ();
  record ("CQ W1AW FN31");
  if (!require (bool (window_->m_waitCallAttempt), "The initial calling attempt did not start.")) return false;
  auto const callGeneration = window_->m_waitCallAttempt->generation;
  window_->ui->DX_Call_Button->click ();
  if (!require (!window_->stopWCTimer.isActive () && !window_->m_waitCallAttempt
                && !wait_and_call && !no_wait_and_call,
                "Turning off DX Call retained the old calling attempt.")) return false;
  window_->ui->autoButton->click ();
  window_->ui->DX_Call_Button->click ();
  if (!nextReception ()) return false;
  record ("CQ W1AW FN31");
  if (!require (enableTxIs (true) && window_->m_waitCallAttempt
                && window_->m_waitCallAttempt->generation != callGeneration,
                "Rearming DX Call did not create a new calling attempt.")) return false;
  auto const replacementCall = window_->m_waitCallAttempt->generation;
  window_->dispatchWaitRetryTimeout (false, callGeneration);
  if (!require (enableTxIs (true) && window_->stopWCTimer.isActive (),
                "The previous calling deadline stopped the rearmed attempt.")) return false;
  window_->dispatchWaitRetryTimeout (false, replacementCall);
  if (!require (enableTxIs (false) && !window_->stopWCTimer.isActive ()
                && !window_->m_waitCallAttempt,
                "The replacement calling deadline did not complete its own attempt.")) return false;

  if (!startReception ("FT8", "Halt Tx cancels the old retry before rearming")) return false;
  record ("K1ABC W1AW -10");
  if (!require (bool (window_->m_waitReplyAttempt), "The initial reply did not create retry state.")) return false;
  auto const generation = window_->m_waitReplyAttempt->generation;
  window_->on_stopTxButton_clicked ();
  if (!require (!window_->stopWRTimer.isActive () && !window_->m_waitReplyAttempt,
                "Halt Tx retained the prior reply deadline.")) return false;
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true) && window_->m_waitReplyAttempt
                && window_->m_waitReplyAttempt->generation != generation,
                "The reply after Halt Tx did not create a fresh attempt.")) return false;
  window_->dispatchWaitRetryTimeout (true, generation);
  if (!require (enableTxIs (true) && window_->stopWRTimer.isActive (),
                "An old retry deadline affected the newly armed attempt.")) return false;
  window_->stopWRTimer.setInterval (1);
  if (!waitUntil ([this] {
        return enableTxIs (false) && !window_->stopWRTimer.isActive () && !window_->m_waitReplyAttempt;
      }, "The replacement reply deadline did not complete through its timer callback.")) return false;
  return qrmYieldScenarios () && callingBudgetScenarios () && correctionScenarios ();
}

bool WaitFeaturesApplicationTestController::qrmYieldScenarios ()
{
  auto const armed = [this] {
    return wait_and_call && window_->ui->DX_Call_Button->isChecked ()
      && window_->ui->DX_Call_Button->property ("wsjtxState").toString () == "transmit";
  };
  auto const startManualCall = [this] {
    window_->setTxMsg (1);
    window_->m_QSOProgress = QsoProgress::Replying;
    window_->ui->autoButton->click ();
    window_->ui->DX_Call_Button->click ();
  };
  auto const yielded = [&] {
    return armed () && enableTxIs (false) && !window_->stopWCTimer.isActive ()
      && !window_->m_waitCallAttempt && !no_wait_and_call;
  };
  auto const pttReleased = [this] {
    return !window_->ptt0Timer.isActive () && !window_->m_rigState.ptt ();
  };
  auto const startDelayCleared = [this] {
    return !window_->m_tx_when_ready && !window_->ptt1Timer.isActive () && !g_iptt;
  };

  if (!startReception ("FT8", "QRM yield during an operator-initiated call")) return false;
  startManualCall ();
  window_->m_tx_when_ready = true;
  window_->ptt1Timer.start (30000);
  record ("K9XYZ W1AW -10", 1499);
  if (!require (yielded () && startDelayCleared (),
                "The yield did not cancel the pending start and keep DX Call armed.")) return false;
  if (!waitUntil (pttReleased, "The pending start did not finish PTT cleanup.")) return false;

  if (!nextReception ()) return false;
  record ("CQ W1AW FN31");
  if (!require (enableTxIs (true) && window_->m_waitCallAttempt,
                "The initial automatic call was not scheduled.")) return false;
  auto priorGeneration = window_->m_waitCallAttempt->generation;
  window_->m_tx_when_ready = true;
  window_->ptt1Timer.start (30000);
  if (!nextReception ()) return false;
  record ("K9XYZ W1AW -10", 1499);
  if (!require (yielded () && startDelayCleared (),
                "The yield did not cancel the pending automatic call.")) return false;
  if (!waitUntil (pttReleased, "The automatic call did not finish PTT cleanup.")) return false;

  int audioStarts = 0;
  int audioStops = 0;
  QObject audioObserver;
  connect (window_->m_modulator, &Modulator::txSourceCommitted, &audioObserver, [&] {++audioStarts;});
  connect (window_, &MainWindow::endTransmitMessage, &audioObserver, [&] {++audioStops;});
  int const expectedTimeouts[] {93000, 63000, 33000};
  for (int const milliseconds : expectedTimeouts) {
    if (!nextReception ()) return false;
    record ("K9XYZ W1AW RR73");
    if (!require (enableTxIs (true) && armed () && window_->m_waitCallAttempt
                  && window_->stopWCTimer.interval () == milliseconds,
                  "The opening did not start a call with its remaining retry time.")) return false;
    window_->dispatchWaitRetryTimeout (false, priorGeneration);
    if (!require (enableTxIs (true) && window_->stopWCTimer.isActive (),
                  "A yielded attempt's deadline stopped the replacement call.")) return false;
    priorGeneration = window_->m_waitCallAttempt->generation;

    // Dispatch audio through the normal PTT-delay callback with the GUI clock stopped.
    int const started = audioStarts + 1;
    window_->beginTxEvidenceSession ();
    window_->ptt1Timer.start (0);
    if (!waitUntil ([&] {return audioStarts == started;},
                    "The modulator did not start audio after the PTT delay.")) return false;
    window_->m_transmitting = true;
    g_iptt = 1;
    if (!nextReception ()) return false;
    record ("K9XYZ W1AW -10", 1499);
    if (!require (audioStops == started && startDelayCleared () && !window_->m_transmitting,
                  "The QRM yield did not abort active transmit audio.")) return false;
    if (!waitUntil (pttReleased, "The active transmission did not finish PTT cleanup.")) return false;
    if (started < 3 && !require (yielded (), "The yield discarded unused automatic calls.")) return false;
  }
  if (!require (enableTxIs (false) && !armed () && !window_->ui->DX_Call_Button->isChecked ()
                && !window_->stopWCTimer.isActive (), "The third call did not exhaust the arming.")) return false;
  if (!nextReception ()) return false;
  record ("CQ W1AW FN31");
  if (!require (enableTxIs (false) && audioStarts == 3,
                "An opening restarted calling after the budget was exhausted.")) return false;

  if (!startReception ("FT8", "an off-frequency reply preserves the current call")) return false;
  startManualCall ();
  window_->ui->cbHoldTxFreq->setChecked (true);
  window_->ui->TxFreqSpinBox->setValue (1750);
  record ("K9XYZ W1AW -10");
  if (!require (enableTxIs (true) && armed (), "An off-frequency reply stopped transmission.")) return false;
  window_->ui->cbHoldTxFreq->setChecked (false);
  window_->ui->txFirstCheckBox->setChecked (true);
  if (!nextReception ()) return false;
  record ("CQ W1AW FN31", 2100);
  if (!require (armed () && enableTxIs (true) && window_->m_waitCallAttempt
                && window_->stopWCTimer.interval () == 93000 && !window_->m_txFirst
                && window_->ui->RxFreqSpinBox->value () == 2100
                && window_->ui->TxFreqSpinBox->value () == 2100,
                "The opening failed to align the manual call and start its full retry allowance.")) return false;
  window_->ui->autoButton->click ();
  if (!require (enableTxIs (false) && !armed (), "Manual Enable Tx off left DX Call armed.")) return false;

  if (!startReception ("FT8", "a directed reply after yielding resumes the QSO")) return false;
  startManualCall ();
  record ("K9XYZ W1AW -10");
  if (!require (yielded (), "The call did not yield before the directed reply.")) return false;
  if (!nextReception ()) return false;
  record ("K1ABC W1AW -10");
  if (!require (enableTxIs (true) && !armed () && window_->stopWRTimer.isActive ()
                && !window_->stopWCTimer.isActive (), "The directed reply did not take over the QSO.")) return false;

  for (auto * button : {window_->ui->stopTxButton, window_->ui->stopButton}) {
    if (!startReception ("FT8", button->text () + " cancels an idle QRM yield")) return false;
    startManualCall ();
    record ("K9XYZ W1AW -10");
    if (!require (yielded (), "The call did not yield before the operator stopped it.")) return false;
    button->click ();
    if (!nextReception ()) return false;
    record ("CQ W1AW FN31");
    if (!require (enableTxIs (false) && !armed () && !window_->stopWCTimer.isActive (),
                  "A later opening restarted Wait and Call after an operator stop.")) return false;
  }

  if (!startReception ("FT8", "band selection preserves an armed Wait and Call")) return false;
  window_->ui->DX_Call_Button->click ();
  record ("CQ W1AW FN31");
  if (!require (window_->m_auto && window_->m_waitCallAttempt,
                "The old-band retry did not start.")) return false;
  auto const oldBandAttempt = window_->m_waitCallAttempt->generation;
  if (!waitUntil ([this] {
        auto const state = window_->m_operatingFrequency.snapshot ();
        return !state.pendingRx && !state.pendingTx;
      }, "Frequency requests from the opening did not settle.")) return false;
  window_->guiUpdateAt (window_->m_dateTimeSeqStart.addSecs (16));
  if (!waitUntil ([this] {return window_->m_waitCallTransmissionsRemaining == 2;},
                  "The first old-band call did not reach audio dispatch.")) return false;
  window_->guiUpdateAt (window_->m_dateTimeSeqStart.addSecs (30));
  if (!waitUntil (pttReleased, "The old-band call did not release PTT.")) return false;
  for (Radio::Frequency frequency : {7074000, 14074000}) {
    if (!require (window_->requestBandChange (frequency, MainWindow::FrequencyRequestOrigin::User),
                  "The FT8 band selection was rejected.")) return false;
    if (!waitUntil ([&] {
          auto const state = window_->m_operatingFrequency.snapshot ();
          return state.rx == frequency && !state.pendingRx && !state.pendingTx;
        }, "The FT8 band selection did not settle.")) return false;
    if (!require (yielded () && window_->m_hisCall == "W1AW",
                  "A band selection lost the arming or continued the old-band retry.")) return false;
  }
  if (!nextReception ()) return false;
  record ("CQ W1AW FN31");
  window_->dispatchWaitRetryTimeout (false, oldBandAttempt);
  if (!require (window_->m_auto && window_->m_waitCallAttempt && window_->stopWCTimer.interval () == 63000,
                "The preserved arming failed to start a fresh retry after changing bands.")) return false;

  if (!startReception ("FT8", "a mode change cancels an automatic call")) return false;
  window_->ui->DX_Call_Button->click ();
  record ("CQ W1AW FN31");
  if (!require (enableTxIs (true) && armed () && window_->stopWCTimer.isActive (),
                "Wait and Call did not start before the mode change.")) return false;
  window_->on_actionFT4_triggered ();
  return require (window_->m_mode == "FT4" && !window_->m_auto && !armed ()
                  && !window_->stopWCTimer.isActive (),
                  "The mode change carried over the automatic call.");
}

bool WaitFeaturesApplicationTestController::callingBudgetScenarios ()
{
  enum class Reply {None, DeReport, Tx3Button, Tx3Selector};
  for (auto const reply : {Reply::None, Reply::DeReport, Reply::Tx3Button, Reply::Tx3Selector}) {
    if (!startReception ("FT8", "transmit opportunity after three automatic calls")) return false;
    window_->ui->DX_Call_Button->click ();
    record ("CQ W1AW FN31");
    if (!require (window_->m_waitCallAttempt && !window_->m_txFirst,
                  "The opening did not schedule a call in the second slot.")) return false;
    auto const generation = window_->m_waitCallAttempt->generation;
    int audioStarts = 0;
    QObject scope;
    connect (window_->m_modulator, &Modulator::txSourceCommitted, &scope, [&] {++audioStarts;});
    auto const endSlot = [this] {
      window_->guiUpdateAt (window_->m_dateTimeSeqStart.addSecs (30));
      return waitUntil ([this] {
        return !window_->m_transmitting && !g_iptt && !window_->ptt0Timer.isActive ()
          && !window_->m_rigState.ptt ();
      }, "The transmission did not finish and release PTT.");
    };
    for (int call = 1; call <= 3; ++call) {
      window_->guiUpdateAt (window_->m_dateTimeSeqStart.addSecs (16));
      if (!waitUntil ([&] {return audioStarts == call;},
                      "An authorized call did not reach the modulator.")) return false;
      if (!endSlot () || !nextReception ()) return false;
    }
    if (!require (window_->m_waitCallTransmissionsRemaining == 0 && window_->stopWCTimer.isActive (),
                  "Three calls failed to exhaust the active retry.")) return false;
    if (reply == Reply::DeReport) record ("DE W1AW -10");
    else if (reply == Reply::Tx3Button) window_->ui->txb3->click ();
    else if (reply == Reply::Tx3Selector) window_->ui->txrb3->click ();
    if (reply != Reply::None) {
      if (!require (enableTxIs (true) && window_->m_ntx == 3 && !window_->m_waitCallAttempt
                    && !window_->stopWCTimer.isActive (),
                    "Selecting Tx3 left the initial calling deadline armed.")) return false;
      window_->dispatchWaitRetryTimeout (false, generation);
    }
    window_->guiUpdateAt (window_->m_dateTimeSeqStart.addSecs (16));
    if (reply == Reply::None) {
      if (!require (enableTxIs (false) && !g_iptt && !window_->m_tx_when_ready
                    && !window_->ptt1Timer.isActive () && !window_->m_waitCallAttempt,
                    "An unanswered fourth call was scheduled.")) return false;
    } else {
      if (!waitUntil ([&] {return audioStarts == 4;}, "The selected Tx3 failed to start.")) return false;
      if (!require (window_->m_currentMessage.trimmed () == window_->ui->tx3->text ().trimmed (),
                    "The continuing QSO transmitted a different message from Tx3.")) return false;
      if (!endSlot ()) return false;
    }
  }
  return true;
}

bool WaitFeaturesApplicationTestController::waitUntil (
  std::function<bool()> const& ready, QString const& failure)
{
  if (ready ()) return true;
  QEventLoop loop;
  QTimer poll;
  QTimer guard;
  poll.setInterval (5);
  guard.setSingleShot (true);
  connect (&poll, &QTimer::timeout, &loop, [&] {if (ready ()) loop.quit ();});
  connect (&guard, &QTimer::timeout, &loop, &QEventLoop::quit);
  poll.start ();
  guard.start (5000);
  loop.exec ();
  return require (ready (), failure);
}

bool WaitFeaturesApplicationTestController::setOption (
  QString const& name, bool enabled, std::function<bool()> const& afterAccept)
{
    bool visited {false};
    bool optionApplied {false};
    bool afterAcceptApplied {true};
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
      auto * option = dialog->findChild<QCheckBox *> (name);
      if (!option) {dialog->reject (); return;}
      visited = true;
      option->setChecked (enabled);
      optionApplied = option->isChecked () == enabled;
      for (auto const name : {"sound_input_combo_box", "sound_output_combo_box"})
        {
          auto * devices = dialog->findChild<QComboBox *> (name);
          if (devices && devices->currentIndex () < 0)
            devices->addItem ("Silent test device", QVariant::fromValue (AudioDeviceInfo {}));
        }
      dialog->accept ();
      if (afterAccept) afterAcceptApplied = afterAccept ();
    });
    guard.start (3000);
    window_->on_actionSettings_triggered ();
    guard.stop ();
    window_->m_guiTimer.stop ();
    if (name == "quick_call_check_box") optionApplied = window_->m_config.quick_call () == enabled;
    if (name == "enable_Wait_features_check_box") optionApplied = window_->m_config.Wait_features_enabled () == enabled;
    if (name == "cbAutoLog") optionApplied = window_->m_config.autoLog () == enabled;
    return require (visited && !timedOut && optionApplied && afterAcceptApplied,
                    "The isolated setting was not applied: " + name);
}

bool WaitFeaturesApplicationTestController::correctionScenarios ()
{
  auto selectPolicy = [this] (AutoRespondPolicy policy) {
    window_->ui->respondComboBox->setVisible (true);
    window_->ui->respondComboBox->setCurrentIndex (
      window_->ui->respondComboBox->findData (static_cast<int> (policy)));
  };
  for (auto const policy : {AutoRespondPolicy::First, AutoRespondPolicy::MaxDistance,
                           AutoRespondPolicy::MaxSignal, AutoRespondPolicy::MinSignal}) {
    if (!startReception ("FT8", "Hidden station excludes a Pounce candidate without consuming its score")) return false;
    selectPolicy (policy);
    pounce = true;
    window_->m_autoRespondScores.reset ();
    window_->m_config.mutate_hidden_stations ([] (auto& list) {
      list = {DecodeRules::HiddenStationEntry {QStringLiteral ("JA1ABC"), false, true}};
    });
    window_->ui->cbBypass->setChecked (true);
    auto const call = window_->ui->dxCallEntry->text ();
    auto const grid = window_->ui->dxGridEntry->text ();
    auto const frequency = window_->ui->RxFreqSpinBox->value ();
    auto const tx1 = window_->ui->tx1->text ();
    auto const tx3 = window_->ui->tx3->text ();
    record ("CQ JA1ABC PM95", 1900);
    if (!require (!window_->m_auto && window_->ui->dxCallEntry->text () == call
                  && window_->ui->dxGridEntry->text () == grid && window_->ui->RxFreqSpinBox->value () == frequency
                  && window_->ui->tx1->text () == tx1 && window_->ui->tx3->text () == tx3
                  && !window_->m_autoRespondSelectionLatch.isSelected ()
                  && !window_->m_waitCallAttempt && !window_->stopWCTimer.isActive (),
                  "A hidden Pounce candidate changed the contact or consumed its selection.")) return false;
    auto const samples = window_->decodeRuleSamples ();
    if (!require (!samples.isEmpty () && samples.first ().context.legacy_sender_ == "JA1ABC",
                  "The hidden Pounce candidate did not reach the live decoder.")) return false;
    auto const preview = window_->previewBuiltinDecodeRules (window_->m_config.builtin_decode_rules (), samples.first ());
    if (!require (preview.filters_automatic_selection && !preview.hides_band_activity,
                  "The preview did not distinguish a Pounce exclusion from a BP-revealed hidden row.")) return false;
    record ("CQ JA2ABC PM95", 1900);
    if (!require (window_->m_auto && window_->m_hisCall == "JA2ABC" && window_->m_waitCallAttempt,
                  "An eligible caller with the same score was blocked after the excluded decode.")) return false;
  }

  for (bool const averaged : {false, true}) {
    if (averaged && !setOption ("enable_VHF_features_check_box", true)) return false;
    if (!startReception (averaged ? "Q65" : "FT8", averaged ? "Exclude averaged Q65 CQ replies" : "Exclude FT8 CQ replies")) return false;
    if (averaged) window_->ui->actionInclude_averaging->setChecked (true);
    window_->clearDX ();
    if (averaged && !require (window_->averagingEnabled (), "Q65 averaging is unavailable.")) return false;
    selectPolicy (AutoRespondPolicy::First);
    window_->auto_tx_mode (true);
    window_->m_bCallingCQ = true;
    auto const period = window_->m_activeJt9Decode.context.sequenceStart;
    if (!require (window_->m_autoRespondPeriodState.observePeriod (period, true, true, AutoRespondPolicy::First),
                  "The receive period did not arm for automatic replies.")) return false;
    window_->m_config.mutate_hidden_stations ([] (auto& list) {
      list = {DecodeRules::HiddenStationEntry {QStringLiteral ("JA1ABC"), false, true}};
    });
    window_->rxFrequencyDisplay ()->clear ();
    window_->m_hiddenCallers.clear ();
    window_->m_recentHiddenDecodes.clear ();
    window_->updateFilterStatusButton ();
    auto const suffix = averaged ? QStringLiteral (" q23") : QString {};
    record ("K1ABC JA1ABC -10", 1500, suffix);
    auto const samples = window_->decodeRuleSamples ();
    if (!require (!samples.isEmpty () && samples.first ().context.legacy_sender_ == "JA1ABC"
                  && samples.first ().averaged == averaged, "The excluded CQ reply did not take the intended decode route.")) return false;
    if (!require (!window_->rxFrequencyDisplay ()->toPlainText ().contains ("JA1ABC")
                  && window_->m_hiddenCallers.size () == 1
                  && window_->m_hiddenCallers.first ().callsign == QLatin1String ("JA1ABC")
                  && window_->m_recentHiddenDecodes.size () == 1
                  && window_->m_recentHiddenDecodes.first ().sender == QLatin1String ("JA1ABC")
                  && window_->m_recentHiddenDecodes.first ().fromHiddenStation
                  && window_->m_filterStatusButton
                  && window_->m_filterStatusButton->text ().contains (QLatin1String ("1 hidden caller")),
                  "A hidden caller (single-period or averaged) was not suppressed and recorded in status notices.")) return false;
    if (averaged)
      {
        record ("CQ JA1ABC PM95", 1500, suffix);
        if (!require (!window_->rxFrequencyDisplay ()->toPlainText ().contains ("JA1ABC")
                      && window_->m_hiddenCallers.size () == 1
                      && window_->m_recentHiddenDecodes.size () == 2
                      && window_->m_recentHiddenDecodes.first ().sender == QLatin1String ("JA1ABC"),
                      "An averaged non-caller decode from a hidden station was not recorded in recent hidden decodes.")) return false;
      }
    if (!require (window_->m_autoRespondPeriodState.canClaimFirst (period)
                  && !window_->m_bAutoReply && window_->m_hisCall != "JA1ABC",
                  "An excluded CQ reply consumed the receive period's First claim.")) return false;
    record ("K1ABC JA2ABC -10", 1500, suffix);
    if (!require (window_->m_hisCall == "JA2ABC",
                  QString {"An eligible CQ reply failed after an excluded caller (DX %1, calling %2, reply %3, first available %4)."}
                    .arg (window_->m_hisCall).arg (window_->m_bCallingCQ).arg (window_->m_bAutoReply)
                    .arg (window_->m_autoRespondPeriodState.canClaimFirst (period)))) return false;
  }

  if (!setOption ("enable_VHF_features_check_box", false)
      || !startReception ("FT8", "Hidden station preserves an established exchange")) return false;
  window_->auto_tx_mode (true);
  window_->m_config.mutate_hidden_stations ([] (auto& list) {
    list = {DecodeRules::HiddenStationEntry {QStringLiteral ("W1AW"), false, true}};
  });
  window_->bandActivityDisplay ()->clear ();
  record ("K1ABC W1AW R-10");
  if (!require (window_->m_auto && window_->m_ntx == 4
                && window_->bandActivityDisplay ()->toPlainText ().contains ("W1AW R-10"),
                "Hiding an active QSO partner hid the exchange or prevented AutoSeq from advancing.")) return false;

  {
    if (!startReception ("FT8", "FT8 hiding and alert muting honor Hidden stations and Skip worked filters")) return false;
    auto& config = window_->m_config;
    auto const had_cq = config.builtin_decode_rules ().enabled ("alert_CQ");
    auto const had_my_call = config.builtin_decode_rules ().enabled ("alert_MyCall");
    auto const had_ignore_today = config.builtin_decode_rules ().enabled ("IgnoreToday");
    auto const had_ignore_b4 = config.builtin_decode_rules ().enabled ("IgnoreB4");
    auto const tx_log_path = QDir {config.writeable_data_dir ()}.filePath ("wsjtx.log");
    auto restore = qScopeGuard ([&] {
      config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
      window_->m_hiddenCallers.clear ();
      window_->m_recentHiddenDecodes.clear ();
      window_->updateFilterStatusButton ();
      config.set_decode_rule_menu_switch ("ShowHiddenCallers", false);
      config.set_decode_rule_menu_switch ("alert_CQ", had_cq);
      config.set_decode_rule_menu_switch ("alert_MyCall", had_my_call);
      config.set_decode_rule_menu_switch ("IgnoreToday", had_ignore_today);
      config.set_decode_rule_menu_switch ("IgnoreB4", had_ignore_b4);
      QFile::remove (tx_log_path);
      window_->read_txLog ();
      play_CQ = false;
      play_MyCall = false;
    });
    if (!require (config.set_decode_rule_menu_switch ("alert_CQ", true)
                  && config.set_decode_rule_menu_switch ("alert_MyCall", true),
                  "Could not enable CQ and My Call alerts for FT8 muting test.")) return false;
    auto const check_ft8_mute = [&] (QString const& payload, bool expected_muted,
                                     bool expect_cq, bool expect_my_call, bool expect_wanted,
                                     bool expect_visible, QString const& label) {
      play_CQ = false;
      play_MyCall = false;
      m_muted = false;
      window_->bandActivityDisplay ()->clear ();
      window_->rxFrequencyDisplay ()->clear ();
      record (payload);
      auto const samples = window_->decodeRuleSamples ();
      if (!require (!samples.isEmpty (), label + ": missing decode sample.")) return false;
      auto const preview = window_->previewBuiltinDecodeRules (config.builtin_decode_rules (), samples.first ());
      auto const cq_name = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::CQ);
      auto const my_name = DecodeHighlightingModel::highlight_name (DecodeHighlightingModel::Highlight::MyCall);
      auto const visible_left = window_->bandActivityDisplay ()->toPlainText ().contains (payload);
      return require (m_muted == expected_muted
                      && visible_left == expect_visible
                      && play_CQ == expect_cq
                      && play_MyCall == expect_my_call
                      && preview.hides_band_activity != expect_visible
                      && preview.queued_alerts.contains (cq_name) == expect_cq
                      && preview.queued_alerts.contains (my_name) == expect_my_call
                      && (preview.immediate_alert == "Wanted") == expect_wanted,
                      label + QString {" (muted=%1 vis=%2 cq=%3 my=%4 preview_hide=%5 preview_q=%6 preview_imm=%7)"}
                        .arg (m_muted).arg (visible_left).arg (play_CQ).arg (play_MyCall)
                        .arg (preview.hides_band_activity)
                        .arg (preview.queued_alerts.join (',')).arg (preview.immediate_alert));
    };

    // Exact hidden station suppresses display and all alerts including MyCall, while ALL.TXT/UDP stay unfiltered.
    config.mutate_hidden_stations ([] (auto& list) {
      list = {DecodeRules::HiddenStationEntry {QStringLiteral ("K8WNT"), false, true}};
    });
    if (!check_ft8_mute ("CQ K8WNT FN42", true, false, false, false, false, "FT8 Hidden station hides & mutes CQ")) return false;
    if (!check_ft8_mute ("K1ABC K8WNT -10", true, false, false, false, false, "FT8 Hidden station hides & mutes MyCall")) return false;
    if (!require (!window_->rxFrequencyDisplay ()->toPlainText ().contains ("K8WNT"),
                  "Hidden station appeared in Rx Frequency pane.")) return false;
    if (!require (window_->m_filterStatusButton && !window_->m_filterStatusButton->isHidden ()
                  && window_->m_filterStatusButton->text ().contains ("Filters On")
                  && window_->m_filterStatusButton->text ().contains ("1 hidden caller")
                  && !window_->m_hiddenCallers.isEmpty ()
                  && !window_->m_recentHiddenDecodes.isEmpty (),
                  QString {"Filter status button mismatch (hidden=%1 text='%2' callers=%3 recent=%4)."}
                    .arg (window_->m_filterStatusButton ? window_->m_filterStatusButton->isHidden () : true)
                    .arg (window_->m_filterStatusButton ? window_->m_filterStatusButton->text () : QString {})
                    .arg (window_->m_hiddenCallers.size ())
                    .arg (window_->m_recentHiddenDecodes.size ()))) return false;
    if (!check_ft8_mute ("CQ PJ2/K8WNT FN42", false, true, false, false, true, "Exact hidden station does not hide portable")) return false;

    // Portable-inclusive hidden station matches stroke on either side.
    config.mutate_hidden_stations ([] (auto& list) {
      list = {DecodeRules::HiddenStationEntry {QStringLiteral ("K8WNT"), true, true}};
    });
    if (!check_ft8_mute ("CQ PJ2/K8WNT FN42", true, false, false, false, false, "Portable-inclusive hides prefix stroke")) return false;
    if (!check_ft8_mute ("CQ K8WNT/PJ2 FN42", true, false, false, false, false, "Portable-inclusive hides suffix stroke")) return false;

    // BP reveals hidden stations visually while keeping ALL alerts (including MyCall) muted.
    window_->ui->cbBypass->setChecked (true);
    if (!check_ft8_mute ("CQ K8WNT FN42", true, false, false, false, true, "FT8 BP shows hidden CQ visually but stays muted")) return false;
    if (!check_ft8_mute ("K1ABC K8WNT -10", true, false, false, false, true, "FT8 BP shows hidden caller visually but mutes MyCall")) return false;

    // BP + CQ-only keeps ordinary non-CQ reports from hidden stations out of Band Activity,
    // while still revealing hidden CQs and honoring explicit KeepCallersVisible (muted).
    {
      auto const had_keep_callers = config.builtin_decode_rules ().enabled ("KeepCallersVisible");
      auto restore_cq_only = qScopeGuard ([&] {
        window_->ui->cbCQonly->setChecked (false);
        config.set_decode_rule_menu_switch ("KeepCallersVisible", had_keep_callers);
      });
      window_->ui->cbCQonly->setChecked (true);

      auto const record_visible = [&] (QString const& payload) {
        play_CQ = false;
        play_MyCall = false;
        m_muted = false;
        window_->bandActivityDisplay ()->clear ();
        window_->rxFrequencyDisplay ()->clear ();
        record (payload);
        return window_->bandActivityDisplay ()->toPlainText ().contains (payload);
      };

      if (!require (!record_visible ("K9XYZ W1AW -10"),
                    "BP + CQ-only showed an unhidden non-CQ report in Band Activity.")) return false;
      if (!require (!record_visible ("K9XYZ K8WNT -10") && m_muted && !play_CQ && !play_MyCall,
                    "BP + CQ-only leaked a hidden station's non-CQ report into Band Activity.")) return false;
      if (!require (record_visible ("CQ K8WNT FN42") && m_muted && !play_CQ,
                    "BP + CQ-only did not reveal a hidden station's CQ (muted).")) return false;
      if (!require (config.set_decode_rule_menu_switch ("KeepCallersVisible", true),
                    "Could not enable KeepCallersVisible.")) return false;
      if (!require (!record_visible ("K9XYZ K8WNT -10") && m_muted && !play_CQ && !play_MyCall,
                    "BP + CQ-only + KeepCallersVisible leaked a non-caller report from a hidden station.")) return false;
      if (!require (record_visible ("K1ABC K8WNT -10") && m_muted && !play_MyCall,
                    "BP + CQ-only did not preserve Keep callers visible for a hidden caller (muted).")) return false;
    }
    window_->ui->cbBypass->setChecked (false);

    // ShowHiddenCallers reveals hidden callers visually while keeping MyCall muted.
    if (!require (config.set_decode_rule_menu_switch ("ShowHiddenCallers", true), "Could not enable ShowHiddenCallers.")) return false;
    if (!check_ft8_mute ("K1ABC K8WNT -10", true, false, false, false, true, "ShowHiddenCallers shows caller visually but mutes MyCall")) return false;
    if (!check_ft8_mute ("CQ K8WNT FN42", true, false, false, false, false, "ShowHiddenCallers keeps non-caller CQ hidden")) return false;
    {
      auto const had_keep_callers = config.builtin_decode_rules ().enabled ("KeepCallersVisible");
      auto restore_cq_only = qScopeGuard ([&] {
        window_->ui->cbCQonly->setChecked (false);
        config.set_decode_rule_menu_switch ("KeepCallersVisible", had_keep_callers);
      });
      if (!require (config.set_decode_rule_menu_switch ("KeepCallersVisible", false),
                    "Could not turn off KeepCallersVisible for ShowHiddenCallers check.")) return false;
      window_->ui->cbCQonly->setChecked (true);
      play_MyCall = false;
      m_muted = false;
      window_->bandActivityDisplay ()->clear ();
      record ("K1ABC K8WNT -10");
      if (!require (window_->bandActivityDisplay ()->toPlainText ().contains ("K1ABC K8WNT -10")
                    && m_muted && !play_MyCall,
                    "ShowHiddenCallers did not independently reveal the hidden CQ-only caller (muted).")) return false;
    }
    if (!require (config.set_decode_rule_menu_switch ("ShowHiddenCallers", false), "Could not disable ShowHiddenCallers.")) return false;

    // Inline Undo removes only the station it hid without reverting unrelated edits made meanwhile.
    auto record_caller = [&] (QString const& call) {
      window_->recordHiddenDecode (DecodedText {QStringLiteral ("073000 -10  0.3 1500 ~  K1ABC %1 -10").arg (call)},
                                   QStringLiteral ("20m"), QStringLiteral ("FT8"),
                                   QStringLiteral ("Hidden station"), true, true);
    };
    record_caller (QStringLiteral ("PJ2/K8WNT"));
    record_caller (QStringLiteral ("K8WNT/PJ2"));
    window_->hideStation (QStringLiteral ("K9XYZ"), false);
    record_caller (QStringLiteral ("K9XYZ"));
    {
      if (!require (config.set_decode_rule_menu_switch ("HideB4", true),
                    "Could not enable HideB4 for save-failure warning check.")) return false;
      auto const profile_key = QStringLiteral ("Configuration/UnifiedDecodeRules");
      auto const stored = window_->m_settings->value (profile_key);
      auto const notices_before = window_->m_hiddenCallers.size ();
      if (!require (stored.isValid (), "The isolated decode-rule profile is missing.")) return false;
      auto restore_profile = qScopeGuard ([&] {
        window_->m_settings->setValue (profile_key, stored);
        window_->m_settings->sync ();
        config.set_decode_rule_menu_switch ("HideB4", false);
      });
      window_->m_settings->setValue (profile_key, QVariantMap {{QStringLiteral ("version"), 999}});
      window_->m_settings->sync ();
      auto expect_save_warning = [&] (QString const& expected_text, auto&& trigger) {
        QObject lifetime;
        bool saw_warning {false};
        QTimer::singleShot (0, &lifetime, [&] {
          if (auto * box = qobject_cast<QMessageBox *> (QApplication::activeModalWidget ()))
            {
              saw_warning = box->text ().contains (expected_text);
              box->accept ();
            }
        });
        trigger ();
        return saw_warning;
      };
      if (!require (expect_save_warning (QStringLiteral ("Could not save Hidden Stations"),
                                         [&] { window_->unhideStation (QStringLiteral ("PJ2/K8WNT")); }),
                    "A rejected Unhide operation did not warn the operator.")) return false;
      if (!require (window_->isStationHidden (QStringLiteral ("PJ2/K8WNT"))
                    && window_->m_hiddenCallers.size () == notices_before,
                    "A rejected Unhide operation changed the hidden station or its caller notices.")) return false;
      if (!require (expect_save_warning (QStringLiteral ("Could not save Hidden Stations"),
                                         [&] { window_->hideStation (QStringLiteral ("W6BAD"), false); })
                    && !window_->isStationHidden (QStringLiteral ("W6BAD")),
                    "A rejected Hide operation did not warn or unexpectedly mutated state.")) return false;
      auto const snap = window_->buildFilterStatusSnapshot (false);
      auto const hide_b4_it = std::find_if (snap.activeFilters.begin (), snap.activeFilters.end (),
        [] (auto const& f) { return f.id == QLatin1String ("HideB4"); });
      if (!require (hide_b4_it != snap.activeFilters.end () && static_cast<bool> (hide_b4_it->onAction)
                    && expect_save_warning (QStringLiteral ("Could not save filter setting"),
                                            [&] { hide_b4_it->onAction (); })
                    && window_->ui->actionHideB4->isChecked (),
                    "A rejected Filter Status popup Off action did not warn or unexpectedly cleared the filter.")) return false;
    }
    window_->unhideStation (QStringLiteral ("PJ2/K8WNT"));
    if (!require (window_->m_hiddenCallers.size () == 1
                  && window_->m_hiddenCallers.first ().callsign == QLatin1String ("K9XYZ"),
                  "Unhide did not clear both portable variants while keeping the other caller.")) return false;
    auto * undo_btn = window_->bandActivityDisplay ()->findChild<QToolButton *> ("hideConfirmationUndoButton");
    auto * confirm_label = window_->bandActivityDisplay ()->findChild<QLabel *> ("hideConfirmationLabel");
    if (!require (undo_btn && !undo_btn->isHidden ()
                  && confirm_label && confirm_label->text ().contains (QLatin1String ("portable")),
                  "Unhide of a portable-covered station did not show a portable-scope confirmation with Undo.")) return false;
    undo_btn->click ();
    if (!require (window_->isStationHidden (QStringLiteral ("PJ2/K8WNT"))
                  && window_->isStationHidden (QStringLiteral ("K9XYZ")),
                  "Unhide Undo did not restore the removed portable hide rule.")) return false;
    window_->unhideStation (QStringLiteral ("PJ2/K8WNT"));
    window_->unhideStation (QStringLiteral ("K9XYZ"));

    window_->hideStation (QStringLiteral ("K9XYZ"), false);
    if (!require (config.mutate_hidden_stations ([] (auto& list) {
      list.append ({QStringLiteral ("W6KEEP"), false, true});
    }), "Could not apply an unrelated edit after Hide.")) return false;
    undo_btn->click ();
    if (!require (!window_->isStationHidden (QStringLiteral ("K9XYZ"))
                  && window_->isStationHidden (QStringLiteral ("W6KEEP")),
                  "Undo reverted an unrelated hidden-station edit.")) return false;
    window_->unhideStation (QStringLiteral ("W6KEEP"));

    window_->hideStation (QStringLiteral ("K9XYZ"), false);
    if (!require (config.mutate_hidden_stations ([] (auto& list) {
      for (auto& entry : list)
        if (entry.callsign_ == QLatin1String ("K9XYZ")) entry.include_portable_ = true;
    }), "Could not update the entry after Hide.")) return false;
    undo_btn->click ();
    if (!require (window_->isStationHidden (QStringLiteral ("K9XYZ/P")),
                  "An older Undo overwrote a newer portable hide edit.")) return false;
    window_->unhideStation (QStringLiteral ("K9XYZ"));

    // Blacklist and Whitelist rejections appear in recent hidden decodes and preserve coincident hidden-caller notices.
    {
      auto const set_keyword_list = [&] (QString const& button_name, QString const& entries_text, bool enable) {
        QObject lifetime;
        bool ok {false};
        QTimer::singleShot (0, &lifetime, [&] {
          auto * direct = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
          if (!direct) return;
          auto close = qScopeGuard ([direct] { if (direct->isVisible ()) direct->reject (); });
          auto * edit_btn = direct->findChild<QPushButton *> (button_name);
          if (!edit_btn) return;
          QTimer::singleShot (0, direct, [&] {
            auto * sub = qobject_cast<QDialog *> (QApplication::activeModalWidget ());
            if (!sub || sub == direct) return;
            auto close_sub = qScopeGuard ([sub] { if (sub->isVisible ()) sub->reject (); });
            auto * en = sub->findChild<QCheckBox *> ("keyword_dialog_enable_check");
            auto * edit = sub->findChild<QPlainTextEdit *> ("keyword_dialog_entries_edit");
            if (!en || !edit) return;
            edit->setPlainText (entries_text);
            en->setChecked (enable);
            ok = true;
            sub->accept ();
          });
          edit_btn->click ();
          direct->accept ();
        });
        config.edit_decode_rules (window_);
        return ok;
      };
      auto restore_lists = qScopeGuard ([&] {
        config.set_decode_rule_menu_switch ("Blacklisted", false);
        config.set_decode_rule_menu_switch ("Whitelisted", false);
        config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
      });
      if (!require (set_keyword_list (QStringLiteral ("simple_edit_blacklist_button"), QStringLiteral ("K8WNT"), true),
                    "Could not configure Blacklist via decode rules dialog.")) return false;
      config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
      window_->m_recentHiddenDecodes.clear ();
      window_->m_hiddenCallers.clear ();
      record ("CQ K8WNT FN42");
      if (!require (!window_->m_recentHiddenDecodes.isEmpty ()
                    && window_->m_recentHiddenDecodes.first ().reason == QStringLiteral ("Blacklist matched"),
                    "Blacklist rejection was not recorded in recent hidden decodes.")) return false;

      // Coincident hidden station + Blacklist preserves the hidden-caller notice.
      config.mutate_hidden_stations ([] (auto& list) {
        list = {DecodeRules::HiddenStationEntry {QStringLiteral ("K8WNT"), false, true}};
      });
      window_->m_recentHiddenDecodes.clear ();
      window_->m_hiddenCallers.clear ();
      record ("K1ABC K8WNT -10");
      if (!require (!window_->m_recentHiddenDecodes.isEmpty ()
                    && !window_->m_hiddenCallers.isEmpty ()
                    && window_->m_hiddenCallers.first ().callsign == QStringLiteral ("K8WNT"),
                    "Coincident Blacklist rejection dropped the hidden-caller notification.")) return false;

      // Whitelist rejection is recorded in recent hidden decodes.
      config.set_decode_rule_menu_switch ("Blacklisted", false);
      config.mutate_hidden_stations ([] (auto& list) { list.clear (); });
      if (!require (set_keyword_list (QStringLiteral ("simple_edit_whitelist_button"), QStringLiteral ("ONLYTHIS"), true),
                    "Could not configure Whitelist via decode rules dialog.")) return false;
      window_->m_recentHiddenDecodes.clear ();
      record ("CQ K9XYZ FN42");
      if (!require (!window_->m_recentHiddenDecodes.isEmpty ()
                    && window_->m_recentHiddenDecodes.first ().reason == QStringLiteral ("Not in Whitelist"),
                    "Whitelist rejection was not recorded in recent hidden decodes.")) return false;
    }

    // Fast JT9 fast_decode_done enforces hidden-station hiding, alert muting, and caller recording.
    {
      auto const saved_mode = window_->m_mode;
      config.mutate_hidden_stations ([] (auto& list) {
        list = {DecodeRules::HiddenStationEntry {QStringLiteral ("K8WNT"), false, true}};
      });
      window_->m_mode = QStringLiteral ("JT9");
      window_->m_fastDecodePending = false;
      window_->m_bFastDone = false;
      window_->bandActivityDisplay ()->clear ();
      window_->m_hiddenCallers.clear ();
      window_->m_recentHiddenDecodes.clear ();
      play_MyCall = false;
      m_muted = false;
      QByteArray const fast_line = "120000 -10  0.3 1500 @  K1ABC K8WNT -10";
      std::memset (window_->m_msg[0], ' ', sizeof (window_->m_msg[0]));
      std::memcpy (window_->m_msg[0], fast_line.constData (),
                   std::min<size_t> (static_cast<size_t> (fast_line.size ()), sizeof (window_->m_msg[0])));
      window_->m_msg[1][0] = 0;
      window_->fast_decode_done ();
      window_->m_mode = saved_mode;
      if (!require (!window_->bandActivityDisplay ()->toPlainText ().contains ("K8WNT")
                    && !play_MyCall
                    && !window_->m_hiddenCallers.isEmpty ()
                    && window_->m_hiddenCallers.first ().callsign == QStringLiteral ("K8WNT"),
                    "Fast JT9 fast_decode_done did not hide/mute a hidden station or record its caller notice.")) return false;
    }

    config.mutate_hidden_stations ([] (auto& list) { list.clear (); });

    // IgnoreToday mutes FT8 even with BP on (while keeping MyCall audible).
    {
      QFile log_file {tx_log_path};
      if (!require (log_file.open (QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate),
                    "Could not seed wsjtx.log for FT8 IgnoreToday test.")) return false;
      auto const today = QDateTime::currentDateTimeUtc ().date ().toString ("yyyy-MM-dd");
      log_file.write ((today + ",00:00:01,K8WNT,FN42,\n").toUtf8 ());
    }
    window_->read_txLog ();
    window_->ui->cbBypass->setChecked (true);
    if (!require (config.set_decode_rule_menu_switch ("IgnoreToday", true), "Could not enable IgnoreToday.")) return false;
    if (!check_ft8_mute ("CQ K8WNT FN42", true, false, false, false, true, "FT8 IgnoreToday with BP")) return false;
    if (!check_ft8_mute ("K1ABC K8WNT -10", true, false, true, false, true, "FT8 IgnoreToday keeps MyCall audible")) return false;
    if (!require (config.set_decode_rule_menu_switch ("IgnoreToday", false), "Could not disable IgnoreToday.")) return false;
    QFile::remove (tx_log_path);
    window_->read_txLog ();

    // IgnoreB4 mutes FT8 only when selecting (pounce or Enable Tx) and BP is off.
    if (!require (window_->m_logBook.add ("K8WNT", "FN42", "20m", "FT8",
                                          "<call:5>K8WNT <gridsquare:4>FN42 <band:3>20m <mode:3>FT8"),
                  "Could not seed worked-before history for FT8 IgnoreB4 test.")) return false;
    if (!require (config.set_decode_rule_menu_switch ("IgnoreB4", true), "Could not enable IgnoreB4.")) return false;
    window_->ui->cbBypass->setChecked (false);
    pounce = false;
    if (!check_ft8_mute ("CQ K8WNT FN42", false, true, false, true, true, "FT8 IgnoreB4 idle")) return false;
    pounce = true;
    if (!check_ft8_mute ("CQ K8WNT FN42", true, false, false, false, true, "FT8 IgnoreB4 pounce")) return false;
    window_->ui->cbBypass->setChecked (true);
    if (!check_ft8_mute ("CQ K8WNT FN42", false, true, false, true, true, "FT8 IgnoreB4 bypassed")) return false;
    pounce = false;
    window_->ui->cbBypass->setChecked (false);
  }

  auto candidate = [this] (QString const& payload) {
    DecodedText decoded {"120000 -10  0.3 1900 ~  " + payload};
    window_->updateRespondTarget (decoded, pounce,
                                 window_->m_dateTimeSeqStart, false, false);
  };
  for (auto const policy : {AutoRespondPolicy::First, AutoRespondPolicy::MaxDistance,
                           AutoRespondPolicy::MaxSignal, AutoRespondPolicy::MinSignal}) {
    if (!startReception ("FT8", "rejected Pounce candidate leaves selection available")) return false;
    selectPolicy (policy);
    pounce = true;
    window_->m_autoRespondScores.reset ();
    auto const call = window_->ui->dxCallEntry->text ();
    auto const tx1 = window_->ui->tx1->text ();
    auto const tx3 = window_->ui->tx3->text ();
    window_->rigTuneTimer.start (30000);
    candidate ("CQ JA1ABC PM95");
    if (!require (!window_->m_auto && window_->ui->dxCallEntry->text () == call
                  && window_->ui->tx1->text () == tx1 && window_->ui->tx3->text () == tx3
                  && !window_->m_autoRespondSelectionLatch.isSelected ()
                  && !window_->m_waitCallAttempt && !window_->stopWCTimer.isActive (),
                  "Rejected Pounce activation changed the contact or consumed its selection.")) return false;
    window_->rigTuneTimer.stop ();
    candidate ("CQ JA1ABC PM95");
    if (!require (window_->m_auto && window_->m_hisCall == "JA1ABC"
                  && window_->m_waitCallAttempt && window_->stopWCTimer.isActive (),
                  "The same candidate remained blocked after rig Tune ended.")) return false;
  }

  if (!startReception ("FT8", "a rejected current-period First candidate remains eligible")) return false;
  selectPolicy (AutoRespondPolicy::First);
  window_->m_QSOProgress = QsoProgress::Calling;
  window_->m_bCallingCQ = true;
  window_->setTxMsg (6);
  window_->auto_tx_mode (true);
  window_->m_autoRespondPeriodState.observePeriod (window_->m_dateTimeSeqStart, true, true,
                                                  AutoRespondPolicy::First);
  window_->rigTuneTimer.start (30000);
  candidate ("K1ABC JA1ABC PM95");
  if (!require (window_->m_autoRespondPeriodState.canClaimFirst (window_->m_dateTimeSeqStart)
                && window_->m_hisCall == "W1AW",
                "Rejected activation consumed the receive period's First claim.")) return false;
  window_->rigTuneTimer.stop ();
  candidate ("K1ABC JA1ABC PM95");
  if (!require (window_->m_hisCall == "JA1ABC",
                "A later valid First candidate did not select the caller.")) return false;

  for (bool const pounceAttempt : {false, true}) {
    for (bool const deferredFirst : {false, true}) {
      auto const name = QString {"%1 keeps its retry with %2 refresh first"}
        .arg (pounceAttempt ? "Pounce" : "Wait and Call")
        .arg (deferredFirst ? "deferred" : "ordinary");
      if (!startReception ("FT8", name)) return false;
      if (pounceAttempt) {
        selectPolicy (AutoRespondPolicy::First);
        pounce = true;
        candidate ("CQ JA1ABC PM95");
      } else {
        window_->ui->DX_Call_Button->click ();
        record ("CQ W1AW FN31");
      }
      if (!require (window_->m_auto && window_->m_waitCallAttempt,
                    "The unanswered attempt did not start.")) return false;
      auto const attempt = *window_->m_waitCallAttempt;
      auto const owner = window_->m_waitCallTimeoutOwner;
      auto const interval = window_->stopWCTimer.interval ();
      auto const remaining = window_->stopWCTimer.remainingTime ();
      auto const refresh = [this] {
        bool completed {false};
        QObject scope;
        QTimer::singleShot (0, &scope, [&] {
          window_->refreshWaitFeatureControls ();
          completed = true;
        });
        return waitUntil ([&] {return completed;}, "The deferred Wait refresh did not run.");
      };
      if (!setOption ("enable_Wait_features_check_box", false, [&] {
        if (!require (!window_->m_config.Wait_features_enabled (),
                      "The refresh ran before the new Wait setting was accepted.")) return false;
        return !deferredFirst || refresh ();
      })) return false;
      if (!deferredFirst && !refresh ()) return false;
      if (!require (window_->m_auto, "Disabling Wait stopped the active transmission.")
          || !require (window_->stopWCTimer.isActive (), "Disabling Wait stopped the retry timer.")
          || !require (bool (window_->m_waitCallAttempt), "Disabling Wait removed the retry attempt.")) return false;
      auto const& retained = *window_->m_waitCallAttempt;
      if (!require (retained.generation == attempt.generation, "The refresh replaced the retry generation.")
          || !require (window_->m_waitCallTimeoutOwner == owner, "The refresh changed the timeout owner.")
          || !require (retained.call == attempt.call && retained.mode == attempt.mode
                        && retained.band == attempt.band && retained.period == attempt.period
                        && retained.receivedPeriod == attempt.receivedPeriod,
                        "The refresh changed the retry context.")
          || !require (window_->stopWCTimer.interval () == interval
                        && window_->stopWCTimer.remainingTime () <= remaining,
                        "The refresh restarted the retry deadline.")
          || !require (!window_->ui->DX_Call_Button->isChecked () && !wait_and_call && !pounce,
                        "Disabling Wait left new automatic selections armed.")) return false;
      window_->stopWCTimer.setInterval (1);
      if (!waitUntil ([this] {return !window_->m_auto && !window_->m_waitCallAttempt;},
                      "The preserved retry deadline failed after Wait was disabled.")) return false;
      if (!setOption ("enable_Wait_features_check_box", true)) return false;
    }
  }

  for (bool const quickCall : {false, true}) {
    if (!setOption ("quick_call_check_box", quickCall)
        || !startReception ("FT8", "SuperHound Wait selection is independent of Quick Call")) return false;
    if (!window_->m_config.superFox ()) window_->m_config.toggle_SF ();
    window_->m_config.setSpecial_Hound ();
    window_->m_specOp = MainWindow::SpecOp::HOUND;
    window_->m_bDoubleClicked = false;
    window_->ui->DX_Call_Button->click ();
    if (!require (wait_and_call && window_->m_hisCall == "W1AW",
                  "SuperHound Wait and Call did not arm the typed Fox.")) return false;
    if (!quickCall) {
      window_->tx_watchdog (true);
      if (!require (!wait_and_call && !window_->ui->DX_Call_Button->isChecked ()
                    && window_->ui->dxCallEntry->text () == "W1AW" && window_->m_hisCall == "W1AW",
                    "The watchdog erased the typed Fox when disarming SuperHound.")) return false;
      window_->tx_watchdog (false);
      window_->on_genStdMsgsPushButton_clicked ();
      if (!require (!window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local)
                    && !window_->m_auto, "Disarming Wait authorized the typed Fox.")) return false;
      window_->ui->DX_Call_Button->click ();
    }
    if (!require (!window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local)
                  && !window_->m_auto && !window_->ui->autoButton->isChecked (),
                  "A typed Fox alone authorized SuperHound transmission.")) return false;
    DecodedText fox {"120000 -10  0.3 1500 ~  CQ W1AW/P FN31"};
    window_->rigTuneTimer.start (30000);
    window_->processWaitReplyCall (fox, DecodedMessageReaction::WaitDecodeSource::SlowDecoder);
    if (!require (!window_->m_auto && window_->m_hisCall == "W1AW"
                  && !window_->m_waitCallAttempt,
                  "Rejected SuperHound activation changed or cleared the selected Fox.")) return false;
    window_->rigTuneTimer.stop ();
    window_->processWaitReplyCall (fox, DecodedMessageReaction::WaitDecodeSource::SlowDecoder);
    if (!require (window_->m_auto && window_->ui->autoButton->isChecked ()
                  && window_->m_hisCall == "W1AW/P"
                  && window_->ui->tx1->text ().contains ("W1AW/P")
                  && window_->ui->tx3->text ().contains ("W1AW/P")
                  && window_->m_waitCallAttempt,
                  "An eligible SuperHound selection failed or its generated exchange was cleared.")) return false;
    window_->ui->autoButton->click ();
    if (!require (window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local),
                  "A decoded Fox could not be called again.")) return false;
    window_->ui->autoButton->click ();
    window_->ui->DX_Call_Button->click ();
    window_->ui->dxCallEntry->setText ("W1AW");
    window_->tx_watchdog (true);
    window_->tx_watchdog (false);
    if (!require (!window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local),
                  "Editing the Fox retained a previous decoded selection.")) return false;
    window_->doubleClickOnCall2 ("120000 -10  0.3 1500 ~  CQ W1AW FN31", "W1AW", Qt::NoModifier, "W1AW");
    if (!require (window_->m_auto == quickCall && window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local),
                  "Selecting the already typed Fox did not authorize a call.")) return false;
    window_->m_config.setSpecial_None ();
    window_->m_specOp = MainWindow::SpecOp::NONE;
  }

  if (!startReception ("FT8", "rejected enabling still finalizes a queued contest hint")) return false;
  using Effect = DecodedMessageReaction::QsoReactionEffect;
  DecodedMessageReaction::QsoReactionPlan hintPlan;
  Effect hint;
  hint.kind = Effect::Kind::QueueContestHint;
  hint.contestHint = DecodedMessageReaction::ContestHint::FieldDay;
  hintPlan.effects.append (hint);
  Effect enable;
  enable.kind = Effect::Kind::SetAutoEnabled;
  enable.boolValue = true;
  hintPlan.effects.append (enable);
  Effect cleanup;
  cleanup.kind = Effect::Kind::SetDoubleClicked;
  cleanup.boolValue = false;
  hintPlan.effects.append (cleanup);
  window_->m_contestModeHintShown = false;
  window_->m_bDoubleClicked = true;
  window_->m_tune = true;
  window_->ui->tuneButton->setChecked (true);
  int hints = 0;
  bool hintTimedOut = false;
  QTimer closeHint;
  QTimer hintWatchdog;
  hintWatchdog.setSingleShot (true);
  connect (&hintWatchdog, &QTimer::timeout, &closeHint, [&] {
    hintTimedOut = true;
    if (auto * dialog = qobject_cast<QDialog *> (QApplication::activeModalWidget ())) dialog->reject ();
  });
  connect (&closeHint, &QTimer::timeout, window_, [&] {
    if (auto * box = qobject_cast<QMessageBox *> (QApplication::activeModalWidget ())) {
      ++hints;
      box->accept ();
    }
  });
  closeHint.start (1);
  hintWatchdog.start (5000);
  DecodedText direct {"120000 -10  0.3 1500 ~  K1ABC W1AW -10"};
  window_->applyQsoReactionPlan (hintPlan, direct);
  auto const hintFinished = waitUntil ([&] {
    return hintTimedOut || (hints == 1 && !QApplication::activeModalWidget ());
  }, "The queued contest hint did not finish.");
  closeHint.stop ();
  hintWatchdog.stop ();
  if (!hintFinished || !require (!hintTimedOut && !window_->m_auto && !window_->m_bDoubleClicked
                && window_->m_contestModeHintShown && hints == 1,
                "Rejected enabling discarded finalization or consumed an undisplayed hint.")) return false;
  window_->m_tune = false;
  window_->ui->tuneButton->setChecked (false);
  return legacyMessageScenarios () && tuneShutdownScenarios () && msk144Scenarios ();
}

bool WaitFeaturesApplicationTestController::legacyMessageScenarios ()
{
  if (!setOption ("cbAutoLog", true)
      || !startReception ("FT8", "repeated RR73 recovers a logged contact without logging it again")) return false;
  window_->m_QSOProgress = QsoProgress::Calling;
  auto const logged = window_->currentQsoCompletion ();
  logged->logState = QsoCompletion::LogState::Accepted;
  window_->m_currentMessage = "W1AW K1ABC 73";
  window_->m_currentMessageType = 0;
  window_->m_lastMessageSent = window_->m_currentMessage;
  window_->m_lastMessageType = 0;
  record ("K1ABC W1AW RR73");
  if (!require (window_->m_auto && window_->m_ntx == 5,
                "The retained logged contact did not select its recovery 73.")) return false;
  auto const cycle = qint64 (2 * window_->m_TRperiod * 1000);
  auto const phase = QDateTime::currentMSecsSinceEpoch () % cycle;
  window_->m_txFirst = phase >= cycle / 2;
  window_->ui->txFirstCheckBox->setChecked (window_->m_txFirst);
  window_->m_restart = true;
  window_->guiUpdate ();
  window_->m_guiTimer.stop ();
  if (!require (!window_->m_restart && !window_->m_generated_message_error
                && window_->m_currentMessage.trimmed () == "W1AW K1ABC 73"
                && window_->m_qsoCompletion == logged && logged->logState == QsoCompletion::LogState::Accepted
                && !window_->logQSOTimer.isActive () && window_->m_pendingLogQsos.empty ()
                && !window_->m_openLogQso,
                "Generating the recovery 73 queued a duplicate automatic log.")) return false;
  if (!setOption ("cbAutoLog", false)) return false;

  if (!setOption ("quick_call_check_box", true)) return false;
  for (bool const padded : {false, true}) {
    if (!startReception ("FT8", "UDP RR73 acceptance is independent of payload padding")) return false;
    window_->ui->cbHoldTxFreq->setChecked (false);
    window_->m_QSOProgress = QsoProgress::Rogers;
    auto const payload = QString {"K1ABC W1AW RR73"} + (padded ? " " : "");
    window_->replyToCQ (QTime {12, 0}, -10, 0.3f, 1500, "~", payload, false, 0);
    if (!require (enableTxIs (true) && window_->m_ntx == 5,
                  "UDP RR73 failed to select and enable the final response consistently.")) return false;
    if (!startReception ("FT8", "UDP final 73 does not rearm transmission")) return false;
    window_->ui->cbHoldTxFreq->setChecked (false);
    window_->m_QSOProgress = QsoProgress::Signoff;
    window_->replyToCQ (QTime {12, 0}, -10, 0.3f, 1500, "~",
                        QString {"K1ABC W1AW 73"} + (padded ? " " : ""), false, 0);
    if (!require (enableTxIs (false), "UDP final 73 restarted transmission.")) return false;
  }

  if (!setOption ("udpWindowRestore", true)
      || !startReception ("FT8", "UDP Free Text requires an available action")) return false;
  window_->ui->tabWidget->setCurrentIndex (0);
  window_->ui->txb5->setEnabled (false);
  window_->showMinimized ();
  if (!require (window_->isMinimized (), "Cannot minimize the UDP test window.")) return false;
  window_->m_messageClient->free_text ({}, true);
  if (!require (window_->isMinimized (), "A disabled Tx5 restored the window.")) return false;
  window_->m_messageClient->free_text ("UDP", false);
  if (!require (!window_->isMinimized () && window_->ui->tx5->currentText () == "UDP",
                "An accepted text edit did not restore the window.")) return false;
  window_->ui->txb5->setEnabled (true);
  if (!setOption ("udpWindowRestore", false)) return false;

  for (int const frequency : {1473, 1474}) {
    if (!startReception ("FT8", "legacy Hound RRR sequencing is independent of audio frequency")) return false;
    if (window_->m_config.superFox ()) window_->m_config.toggle_SF ();
    window_->m_config.setSpecial_Hound ();
    window_->m_specOp = MainWindow::SpecOp::HOUND;
    window_->genStdMsgs ("-10");
    window_->setTxMsg (3);
    window_->m_QSOProgress = QsoProgress::RogerReport;
    if (!require (!window_->ui->tx3->text ().isEmpty (), "The Hound response fixture has no Tx3.")) return false;
    if (!window_->setAutoTxEnabled (true, MainWindow::TxControlOrigin::Local)) return false;
    if (!nextReception ()) return false;
    record ("K1ABC W1AW RRR", frequency);
    if (!require (window_->m_auto && window_->m_ntx == 5,
                  "The legacy Hound fallback failed to select the same RRR response at both frequencies.")) return false;
    window_->m_config.setSpecial_None ();
    window_->m_specOp = MainWindow::SpecOp::NONE;
  }
  return true;
}

bool WaitFeaturesApplicationTestController::tuneShutdownScenarios ()
{
  enum class Start {Manual, Reply, Pounce};
  for (auto const start : {Start::Manual, Start::Reply, Start::Pounce}) {
    for (bool const explicitStop : {false, true}) {
      auto const name = QString {"%1 waits for %2 Tune shutdown"}
        .arg (start == Start::Manual ? "Manual Enable Tx" : start == Start::Reply ? "Wait and Reply" : "Pounce")
        .arg (explicitStop ? "explicit" : "button");
      if (!startReception ("FT8", name)) return false;
      if (start == Start::Pounce) {
        window_->ui->respondComboBox->setVisible (true);
        window_->ui->respondComboBox->setCurrentIndex (
          window_->ui->respondComboBox->findData (static_cast<int> (AutoRespondPolicy::First)));
      }
      window_->ui->tuneButton->click ();
      if (!require (window_->m_tune && window_->ui->tuneButton->isChecked (),
                    "The Tune fixture did not start.")) return false;
      auto const call = window_->ui->dxCallEntry->text ();
      auto const messages = [this] {
        return QStringList {window_->ui->tx1->text (), window_->ui->tx2->text (),
          window_->ui->tx3->text (), window_->ui->tx4->text (),
          window_->ui->tx5->currentText (), window_->ui->tx6->text ()};
      };
      auto const prepared = messages ();
      auto const request = [this, start] {
        if (start == Start::Manual) window_->ui->autoButton->click ();
        else if (start == Start::Reply) record ("K1ABC W1AW -10");
        else {
          pounce = true;
          DecodedText cq {"120000 -10  0.3 1900 ~  CQ JA1ABC PM95"};
          window_->updateRespondTarget (cq, pounce,
                                       window_->m_dateTimeSeqStart, false, false);
        }
      };
      auto const rejected = [&] {
        request ();
        return require (!window_->m_auto && !window_->ui->autoButton->isChecked (),
                        "Tune admitted a Tx start before shutdown completed.")
          && require (window_->ui->dxCallEntry->text () == call && messages () == prepared,
                      "Rejected enabling changed the selected contact or prepared messages.")
          && require (!window_->m_autoRespondSelectionLatch.isSelected ()
                      && window_->m_autoRespondScores.wouldImproveDistance (0)
                      && window_->m_autoRespondScores.wouldImproveMaximumDb (-10)
                      && window_->m_autoRespondScores.wouldImproveMinimumDb (-10),
                      "Rejected enabling consumed selection eligibility or a ranking score.")
          && require (!window_->m_waitReplyAttempt && !window_->m_waitCallAttempt
                      && !window_->stopWRTimer.isActive () && !window_->stopWCTimer.isActive (),
                      "Rejected enabling created a retry deadline.");
      };
      if (!rejected ()) return false;
      if (explicitStop) window_->stop_tuning ();
      else window_->ui->tuneButton->click ();
      if (!require (!window_->ui->tuneButton->isChecked () && window_->tuneButtonTimer.isActive ()
                    && window_->m_tune == !explicitStop,
                    "The Tune shutdown fixture does not represent the requested pending state.")) return false;
      if (start == Start::Reply && !nextReception ()) return false;
      if (!rejected ()) return false;
      if (!waitUntil ([this] {return !window_->m_tune && !window_->tuneButtonTimer.isActive ();},
                      "The real Tune shutdown did not complete.")) return false;
      if (start == Start::Reply && !nextReception ()) return false;
      request ();
      if (!require (enableTxIs (true), "The same request failed after Tune shutdown completed.")) return false;
      if (!waitUntil ([this] {
            return !window_->ptt0Timer.isActive () && !window_->m_rigState.ptt ();
          }, "Tune cleanup did not release PTT after accepting the new transmission.")) return false;
      if (!require (enableTxIs (true), "Old Tune cleanup stopped the accepted transmission.")) return false;
    }
  }
  return true;
}

bool WaitFeaturesApplicationTestController::msk144Scenarios ()
{
  if (!startReception ("MSK144", "MSK144 directed answer disarms an unfired Wait and Call")) return false;
  window_->ui->DX_Call_Button->click ();
  if (!require (wait_and_call && !window_->m_waitCallAttempt,
                "MSK144 Wait and Call did not arm without an attempt.")) return false;
  DecodedText direct {"120000 -10  0.3 1500 &  K1ABC W1AW -10"};
  window_->processWaitReplyCall (direct, DecodedMessageReaction::WaitDecodeSource::Msk144FastDecoder);
  if (!require (window_->m_auto && !wait_and_call && !window_->ui->DX_Call_Button->isChecked (),
                "The spontaneous MSK144 answer left Wait and Call armed.")) return false;
  DecodedText cq {"120000 -10  0.3 1500 &  CQ W1AW FN31"};
  window_->processWaitReplyCall (cq, DecodedMessageReaction::WaitDecodeSource::Msk144FastDecoder);
  if (!require (!window_->m_waitCallAttempt,
                "A subsequent MSK144 CQ started a new calling attempt.")) return false;

  if (!startReception ("MSK144", "same-period MSK144 answer retires a retained calling deadline")) return false;
  window_->ui->DX_Call_Button->click ();
  window_->processWaitReplyCall (cq, DecodedMessageReaction::WaitDecodeSource::Msk144FastDecoder);
  if (!require (window_->m_auto && window_->m_waitCallAttempt,
                "The MSK144 calling attempt did not start.")) return false;
  auto const attempt = *window_->m_waitCallAttempt;
  auto const owner = window_->m_waitCallTimeoutOwner;
  auto const callingPeriod = attempt.receivedPeriod;
  if (!setOption ("enable_Wait_features_check_box", false)) return false;
  if (!require (window_->m_auto && window_->stopWCTimer.isActive () && window_->m_waitCallAttempt,
                "Settings retired the MSK144 attempt before its answer arrived.")) return false;
  auto const& retained = *window_->m_waitCallAttempt;
  if (!require (retained.generation == attempt.generation && window_->m_waitCallTimeoutOwner == owner
                && retained.call == window_->m_hisCall && retained.mode == window_->m_mode
                && retained.band == window_->nominalRxBand () && retained.period == window_->m_TRperiod
                && retained.period == window_->ui->sbTR->value ()
                && retained.receivedPeriod == callingPeriod,
                "Settings changed the MSK144 attempt or its mode/period preconditions.")) return false;
  window_->m_dateTimeSeqStart = callingPeriod;
  window_->processWaitReplyCall (direct, DecodedMessageReaction::WaitDecodeSource::Msk144FastDecoder);
  if (!require (window_->m_auto && !window_->m_waitCallAttempt && !window_->stopWCTimer.isActive (),
                "A same-period answer left the retained calling deadline armed.")) return false;
  if (!setOption ("enable_Wait_features_check_box", true)) return false;

  return true;
}

bool WaitFeaturesApplicationTestController::require (bool condition, QString const& message)
{
  if (!condition) finish (false, scenario_ + ": " + message);
  return condition;
}

void WaitFeaturesApplicationTestController::finish (bool success, QString const& message)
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
  std::cerr << "WSJT-X Wait features integration: " << message.toStdString () << std::endl;
  QCoreApplication::exit (success ? EXIT_SUCCESS : EXIT_FAILURE);
}
