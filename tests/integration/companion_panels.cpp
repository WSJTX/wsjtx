// SPDX-License-Identifier: GPL-3.0-or-later
#include "widgets/mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QSettings>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QTableView>
#include <QTemporaryDir>
#include <QToolButton>

#include "DockAreaWidget.h"
#include "DockManager.h"
#include "DockSplitter.h"
#include "DockWidget.h"
#include "DockWidgetTab.h"
#include "FloatingDockContainer.h"
#include "DecodedMessageReaction.hpp"
#include "MultiSettings.hpp"
#include "SettingsBackup.hpp"
#include "models/CallRosterModel.hpp"
#include "tests/ContextMenuTestSupport.hpp"
#include "widgets/CabrilloLogWindow.hpp"
#include "widgets/DockWorkspace.hpp"
#include "widgets/FoxLogWindow.hpp"
#include "widgets/SunNoiseDialog.hpp"
#include "widgets/activeStations.h"
#include "widgets/CentralLayout.hpp"
#include "widgets/astro.h"
#include "ui_mainwindow.h"

QString MainWindow::checkCompanionPanelsTest ()
{
  auto * leftTitle = ui->lh_decodes_widget->findChild<QLabel *> ("lh_decodes_title_label");
  auto * rightTitle = ui->rh_decodes_widget->findChild<QLabel *> ("rh_decodes_title_label");
  if (!leftTitle || !rightTitle) return "Missing decode titles.";
  auto * left = bandActivityDisplay ();
  auto * right = rxFrequencyDisplay ();
  auto * leftDocument = left->document ();
  auto * rightDocument = right->document ();
  auto const source = DecodedMessageReaction::WaitDecodeSource::SlowDecoder;
  auto * manager = m_dockWorkspace->manager ();

  if (m_multi_settings->configuration_name () == "Restored")
    {
      auto * eme = m_heardByDock->dockAreaWidget ();
      auto * logs = m_activeStationsDock->dockAreaWidget ();
      if (!eme || !logs || eme == logs || eme->currentDockWidget () != m_heardByDock
          || logs->currentDockWidget () != m_activeStationsDock
          || m_astroDock->dockAreaWidget () != eme || !m_astroController.doppler_tracking ()
          || m_foxLogDock->dockAreaWidget () != logs || m_contestLogDock->dockAreaWidget () != logs
          || !m_astroWidget || !m_foxLogWindow || !m_contestLogWindow || m_sunNoiseDialog)
        return "Switching configurations lost the selected tabs, tracking or background panels.";
      if (!m_operatingFrequency.rx () || m_astroController.nominal_rx () != m_operatingFrequency.rx ()
          || m_astroController.nominal_tx () != m_operatingFrequency.tx ())
        return "Restored Astro did not receive the startup dial frequencies.";
      ui->actionSun_noise_predictor->trigger ();
      if (eme->currentDockWidget () != m_sunNoiseDock || !m_sunNoiseDialog->result ().sun_valid)
        return "Sun Noise did not reopen in the saved stack with its flux settings.";

      m_heardByDock->closeDockWidget ();
      if (ui->actionHeard_by->isChecked () || !ui->actionActiveStations->isChecked ()
          || !ui->actionLiveCQView->isChecked ()) return "Closing one tab changed another View action.";
      ui->actionLiveCQView->trigger ();
      ui->actionReset_Window_Layout->trigger ();
      auto * buttons = m_sunNoiseDock->widget ()->findChild<QDialogButtonBox *> ();
      if (!buttons || !buttons->isVisible ()) return "Reset did not restore the floating Sun Noise controls.";
      if (!m_astroDock->isFloating () || !m_sunNoiseDock->isFloating ()
          || !m_foxLogDock->isFloating () || !m_contestLogDock->isFloating ()
          || !ui->actionAstronomical_data->isChecked () || !m_astroController.doppler_tracking ())
        return "Reset lost an open companion or interrupted tracking.";
      if (!DockWorkspace::floatingKeepAboveMainWindow (m_astroDock)
          || m_astroDock->floatingDockContainer ()->parentWidget () != manager)
        return "Reset or configuration switch lost Astro's Keep above Main Window state.";
      if (auto * keepAbove = m_astroWidget->findChild<QCheckBox *> ("cbKeepAboveMainWindow");
          !keepAbove || !keepAbove->isVisible () || !keepAbove->isChecked ())
        return "Floating Astro did not restore its checked Keep above Main Window box.";
      m_dockWorkspace->setFloatingKeepAboveMainWindow (m_astroDock, false);
      if (!m_activeStationsDock->isFloating () || !m_heardByDock->isClosed () || !m_liveCQViewDock->isClosed ()
          || ui->actionHeard_by->isChecked () || ui->actionLiveCQView->isChecked ())
        return "Reset changed which companion panels are open.";
      ui->actionLiveCQView->trigger ();
      if (!m_liveCQViewDock->isFloating () || !ui->actionLiveCQView->isChecked ())
        return "A closed tab did not reopen as a floating window after reset.";

      auto const layout = [] { QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest); };
      QStringList failures;
      resize (1200, 760);
      layout ();
      auto const normal = size ();
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != normal) failures << "First Menus trim changed the standalone size.";
      resize (1100, 710);
      auto const trimmed = size ();
      ui->cbMenus->setChecked (true);
      layout ();
      if (size () != normal) failures << "Menus did not restore the normal size.";

      auto * splitter = ui->centralWidget->findChild<QSplitter *> ("decodes_splitter", Qt::FindDirectChildrenOnly);
      if (!splitter) return "Missing the central decode splitter.";
      auto * deck = ui->lower_panel_widget;
      auto const splitterHeight = splitter->height ();
      ui->actionSWL_Mode->trigger ();
      layout ();
      if (!deck->isHidden () || splitter->height () <= splitterHeight)
        return "SWL did not release the operating controls' space.";
      resize (1000, 600);
      auto const swl = size ();
      ui->actionSWL_Mode->trigger ();
      layout ();
      if (!deck->isVisible ()) return "Leaving SWL did not restore the operating controls.";
      if (size () != normal) failures << "Leaving SWL did not restore the normal size.";
      writeSettings ();
      auto const savedTrim = m_settings->value ("MainWindow/geometryNoControls").toByteArray ();
      auto const savedSwl = m_settings->value ("MainWindow/SWLModeGeometry").toByteArray ();
      readViewSettings ();

      manager->addDockWidget (ads::BottomDockWidgetArea, m_wideGraphDock);
      auto * area = manager->addDockWidget (ads::RightDockWidgetArea, m_activeStationsDock);
      manager->addDockWidgetTabToArea (m_liveCQViewDock, area);
      for (auto * mode : {ui->actionEcho, ui->actionWSPR, ui->actionFST4W, ui->actionFreqCal,
                          ui->actionCW, ui->actionJTTY, ui->actionMSK144, ui->actionQ65,
                          ui->actionJT65, ui->actionJT9, ui->actionJT4, ui->actionFST4,
                          ui->actionFT4, ui->actionFT8})
        {
          mode->trigger ();
          if (!mode->isChecked () || mode->objectName () != "action" + m_mode)
            return "Could not enter " + mode->text ();
          bool const twoPanes = mode != ui->actionEcho && mode != ui->actionWSPR
            && mode != ui->actionFST4W && mode != ui->actionFreqCal;
          layout ();
          resize (qMax (1346, minimumSizeHint ().width ()),
                  mode == ui->actionCW || mode == ui->actionJTTY ? 900 : 757);
          layout ();
          layout ();
          auto const workspace = size ();
          auto const decodeHeight = bandActivityDisplay ()->viewport ()->height ();
          auto const checkView = [&] (QString const& step, bool menus) {
            layout ();
            bool const titles = menus && twoPanes;
            if (leftTitle->isVisible () != titles
                || rightTitle->isVisible () != titles
                || rightTitle->isHidden () == titles)
              failures << mode->text () + " has incorrect decode titles " + step;
            if (size () != workspace)
              failures << QString ("%1 changed from %2x%3 to %4x%5 %6")
                .arg (mode->text ()).arg (workspace.width ()).arg (workspace.height ())
                .arg (width ()).arg (height ()).arg (step);
          };
          checkView ("on entry", true);
          if (mode == ui->actionFT8 || mode == ui->actionJTTY || mode == ui->actionCW)
            {
              right->setFocus ();
              if (!focusNextChild () || focusWidget () != ui->logQSOButton
                  || !focusNextChild () || focusWidget () != ui->stopButton)
                return "Decode options interrupted the operating controls' tab order in " + m_mode;
            }
          if (bandActivityDisplay () != left || rxFrequencyDisplay () != right
              || left->document () != leftDocument || right->document () != rightDocument)
            return "Changing mode replaced a decode display or its document.";
          if (mode == ui->actionFT8 || mode == ui->actionWSPR)
            {
              left->setFocus ();
              if (twoPanes && (!focusNextChild () || focusWidget () != right))
                return "Tab skipped Rx Frequency.";
              auto * firstControl = twoPanes ? ui->logQSOButton : ui->stopButton;
              if (!focusNextChild () || focusWidget () != firstControl
                  || !focusPreviousChild () || focusWidget () != (twoPanes ? right : left))
                return "Tab traversal between decodes and operating controls failed in " + m_mode;
              if (twoPanes)
                {
                  if (!focusPreviousChild () || focusWidget () != left)
                    return "Backtab skipped Band Activity.";
                  right->setEnabled (false);
                  bool const skipped = focusNextChild () && focusWidget () == ui->logQSOButton;
                  right->setEnabled (true);
                  if (!skipped) return "Tab did not skip the disabled Rx Frequency display.";
                }
            }
          ui->cbMenus->setChecked (false);
          checkView ("without Menus", false);
          if (mode == ui->actionFT8 && bandActivityDisplay ()->viewport ()->height () <= decodeHeight)
            failures << "Hiding Menus did not increase Band Activity height.";
          ui->cbMenus->setChecked (true);
          checkView ("after restoring Menus", true);
          ui->actionSWL_Mode->trigger ();
          checkView ("in SWL", true);
          ui->actionSWL_Mode->trigger ();
          checkView ("after leaving SWL", true);
        }
      ui->cbMenus->setChecked (false);
      ui->actionSWL_Mode->trigger ();
      ui->actionFT4->trigger ();
      layout ();
      if (!leftTitle->isVisible () || !rightTitle->isVisible ())
        failures << "Changing mode in SWL with Menus off hid the decode titles.";
      ui->actionSWL_Mode->trigger ();
      ui->actionFT8->trigger ();
      ui->cbMenus->setChecked (true);
      layout ();
      auto * leftLive = left->findChild<QToolButton *> ("returnToLiveActivityButton");
      auto * rightLive = right->findChild<QToolButton *> ("returnToLiveActivityButton");
      for (auto * display : {left, right})
        {
          for (int i = 0; i < 100; ++i) display->insertText (QString::number (i));
          display->verticalScrollBar ()->triggerAction (QAbstractSlider::SliderPageStepSub);
        }
      left->setFocus ();
      for (QWidget * expected : {static_cast<QWidget *> (leftLive), static_cast<QWidget *> (right),
                                 static_cast<QWidget *> (rightLive), static_cast<QWidget *> (ui->logQSOButton)})
        {
          if (!expected || !expected->isVisible () || !focusNextChild () || focusWidget () != expected)
            return "Tab did not traverse parked decode panes into the operating controls.";
        }
      for (QWidget * expected : {static_cast<QWidget *> (rightLive), static_cast<QWidget *> (right),
                                 static_cast<QWidget *> (leftLive), static_cast<QWidget *> (left)})
        {
          if (!focusPreviousChild () || focusWidget () != expected)
            return "Backtab did not traverse parked decode panes back to Band Activity.";
        }
      struct ParkedPane { DisplayText * display; QToolButton * live; };
      for (auto const& pane : {ParkedPane {right, rightLive}, ParkedPane {left, leftLive}})
        {
          pane.live->setFocus ();
          QKeyEvent press {QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, " "};
          QKeyEvent release {QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier, " "};
          QApplication::sendEvent (pane.live, &press);
          QApplication::sendEvent (pane.live, &release);
          if (!pane.live->isHidden () || focusWidget () != pane.display)
            return "Activating Return to Live did not return keyboard focus to its decode display.";
        }
      m_QSOText = "K1ABC";
      left->erase ();
      if (m_QSOText.isEmpty ()) return "Erasing Band Activity cleared the QSO text.";
      right->erase ();
      if (!m_QSOText.isEmpty ()) return "Erasing Rx Frequency retained the QSO text.";

      if (!m_config.quick_call () || !m_config.Wait_features_enabled () || m_mode != "FT8")
        return "Expected FT8 with Quick Call and Wait features enabled.";
      ui->txFirstCheckBox->setChecked (true);
      bool enabledTx = false;
      QObject selectionChecks;
      connect (ui->autoButton, &QPushButton::toggled, &selectionChecks, [&] (bool on) { enabledTx |= on; });
      for (auto * pane : {left, right})
        {
          DecodedText const decode {pane == left ? "120000 -10  0.3  815 ~  CQ K1ABC FN42"
                                                : "120015 -12  0.1 1420 ~  W9XYZ G3BBB IO91"};
          bool const expectedTxFirst = pane == right;
          if (!pane->displayDecodedText (decode, m_config.my_callsign (), m_mode, false, m_logBook))
            return "Could not display a station for selection.";
          auto const& call = decode.fields ().sender;
          auto const point = pane->cursorRect (pane->document ()->find (call)).center ();
          auto const select = DisplayText::tr ("Select %1 (no Tx)").arg (call);
          if (pane == right)
            {
              QScopedValueRollback<bool> pending {m_tx_when_ready, true};
              if (!ContextMenuTest::open (*pane, point, select).contains (select)
                  || ui->dxCallEntry->text () != "K1ABC" || ui->RxFreqSpinBox->value () != 815
                  || m_txFirst || ui->txFirstCheckBox->isChecked ())
                return "Selection retargeted a pending transmission.";
            }
          ContextMenuTest::open (*pane, point, select);
          if (ui->dxCallEntry->text () != call || ui->dxGridEntry->text () != decode.fields ().grid
              || ui->RxFreqSpinBox->value () != decode.frequencyOffset ()
              || m_txFirst != expectedTxFirst || ui->txFirstCheckBox->isChecked () != expectedTxFirst
              || m_ntx != (ui->tx1->isEnabled () ? 1 : 2)
              || !ui->tx1->text ().startsWith (call + " ") || !ui->tx2->text ().endsWith (decode.report ()))
            return "Selecting " + call + " did not set the DX fields, Tx period, Rx frequency and standard messages.";
          DecodedText const reply {"120030 -08  0.1 1420 ~  W1AAA " + call + " -03"};
          if (DecodedMessageReaction::planWaitReplyCall (reply, qsoReactionSnapshot (), source).disposition
              != WaitReaction::Reacted)
            return "The reply would not normally trigger Wait & Reply.";
          if (processWaitReplyCall (reply, source) != WaitReaction::NoReaction
              || enabledTx || m_auto || ui->autoButton->isChecked () || m_tx_when_ready
              || ptt1Timer.isActive () || TxAgainTimer.isActive () || iqTxKeyed ())
            return "Selecting " + call + " enabled or started Tx with Quick Call on.";
        }
      ui->cbMenus->setChecked (false);
      layout ();
      auto const docked = size ();
      writeSettings ();
      if (m_settings->value ("MainWindow/DXcallWithoutTx").toString () != "G3BBB")
        return "Saving the DX call lost its no-Tx selection.";
      // Double-clicking an own-Tx row or Alt+double-clicking with Quick Call on must keep no-Tx intact.
      doubleClickOnCall2 ("120020  Tx     1420 ~  G3BBB W1AAA -10", {}, Qt::NoModifier, {});
      if (waitDecodeEligible (source, m_mode, m_specOp))
        return "Double-clicking an own-Tx row cleared the no-Tx guard.";
      doubleClickOnCall2 ("120015 -12  0.1 1420 ~  W9XYZ G3BBB IO91", {}, Qt::AltModifier, {});
      if (enabledTx || waitDecodeEligible (source, m_mode, m_specOp))
        return "Alt+double-clicking with Quick Call enabled cleared the no-Tx guard.";
      // Preserving a 6-character grid when re-selecting a 4-character decode for the same station.
      ui->dxGridEntry->setText ("IO91AB");
      selectStationWithoutTx ("G3BBB", "IO91", m_mode, 1420, -12, 43215U);
      if (ui->dxGridEntry->text () != "IO91AB")
        return QString {"Selecting a 4-character decode overwrote a matching 6-character grid (call=%1 hisCall=%2 grid=%3)."}
          .arg (ui->dxCallEntry->text (), m_hisCall, ui->dxGridEntry->text ());
      {
        // Locking Tx even/1st must refuse same-period selections without changing the checkbox.
        auto const restoreTxFirst = qScopeGuard ([this] { updateTxFirstEnabledState (); });
        QScopedValueRollback<bool> userEnabled {m_tx_first_user_enabled, false};
        updateTxFirstEnabledState ();
        selectStationWithoutTx ("K1ABC", "FN42", m_mode, 815, -10, 43200U);
        if (ui->dxCallEntry->text () != "G3BBB" || ui->RxFreqSpinBox->value () != 1420
            || !m_txFirst || !ui->txFirstCheckBox->isChecked ())
          return "Selecting a same-period station overrode a locked Tx even/1st period.";
        selectStationWithoutTx ("K1ABC", "FN42", m_mode, 815, -10, 43215U);
        if (ui->dxCallEntry->text () != "K1ABC" || !m_txFirst || !ui->txFirstCheckBox->isChecked ())
          return "Selecting an opposite-period station failed while Tx even/1st was locked.";
        selectStationWithoutTx ("G3BBB", "IO91", m_mode, 1420, -12, 43215U);
      }
      {
        // Double-clicking the same callsign without enabling Tx must still release the no-Tx guard.
        QScopedValueRollback<bool> tuning {m_tune, true};
        doubleClickOnCall2 ("120015 -12  0.1 1420 ~  W9XYZ G3BBB IO91", {}, Qt::NoModifier, {});
      }
      if (ui->dxCallEntry->text () != "G3BBB" || !waitDecodeEligible (source, m_mode, m_specOp))
        return "Double-clicking the same station did not restore Wait & Reply.";
      selectStationWithoutTx ("G3BBB", "IO91", m_mode, 1420, -12, 43215U);
      if (waitDecodeEligible (source, m_mode, m_specOp))
        return "Re-selecting the station without Tx left Wait & Reply enabled.";
      // Explicit selection through Q65/QMAP/LiveCQ helper must also release the no-Tx guard.
      applyQ65StationSelection ({"G3BBB", "IO91", "-12", {}, false});
      if (!waitDecodeEligible (source, m_mode, m_specOp))
        return "Explicit station selection did not restore Wait & Reply.";
      selectStationWithoutTx ("G3BBB", "IO91", m_mode, 1420, -12, 43215U);
      {
        // SuperHound with Wait & Call armed must refuse non-Fox slots and promote a decoded Fox.
        QScopedValueRollback<SpecialOperatingActivity> specOp {m_specOp, SpecOp::HOUND};
        QScopedValueRollback<SuperHoundFoxSelection> foxSel {m_superHoundFoxSelection, SuperHoundFoxSelection::AwaitingDecode};
        selectStationWithoutTx ("K1ABC", "FN42", m_mode, 815, -10, 43215U);
        if (ui->dxCallEntry->text () != "G3BBB" || m_superHoundFoxSelection != SuperHoundFoxSelection::AwaitingDecode)
          return "Hound no-Tx selection accepted a non-Fox :15 decode.";
        selectStationWithoutTx ("G3BBB", "IO91", m_mode, 1420, -12, 43200U);
        if (m_superHoundFoxSelection != SuperHoundFoxSelection::Decoded
            || m_txFirst || ui->txFirstCheckBox->isChecked ())
          return "Selecting a SuperHound Fox without Tx left SuperHound awaiting decode or kept Tx even/1st checked.";
      }
      {
        // CALL3.TXT lookup still populates the grid when the decode omits one.
        auto const call3Path = m_config.writeable_data_dir ().absoluteFilePath ("CALL3.TXT");
        bool const existed = QFileInfo::exists (call3Path);
        QFile call3 {call3Path};
        if (!existed && call3.open (QIODevice::WriteOnly | QIODevice::Text))
          {
            call3.write ("K9CCC,EM12AB,\n");
            call3.close ();
            auto const cleanup = qScopeGuard ([&] { QFile::remove (call3Path); });
            selectStationWithoutTx ("K9CCC", {}, m_mode, 1100, -11, 43215U);
            if (ui->dxGridEntry->text () != "EM12AB")
              return "Selecting a station without a grid skipped CALL3.TXT lookup.";
          }
      }
      {
        // Call Roster no-Tx selection (Alt) must also set Tx even/1st opposite to the station.
        ui->txFirstCheckBox->setChecked (true);
        CallRosterEntry rosterEntry;
        rosterEntry.call = "N0DDD";
        rosterEntry.grid = "DN70";
        rosterEntry.latestDecodeLine = "120000 -07  0.2 1250 ~  CQ N0DDD DN70";
        rosterEntry.reception = currentCallRosterReception ();
        rosterEntry.decodeId = 99;
        rosterEntry.snr = -7;
        rosterEntry.audioFreq = 1250;
        rosterEntry.callable = true;
        rosterEntry.lastHeardMs = QDateTime::currentMSecsSinceEpoch ();
        m_callRosterModel->upsertDecode (rosterEntry, rosterEntry.lastHeardMs);
        callFromRoster (rosterEntry.call, rosterEntry.decodeId, Qt::AltModifier);
        if (ui->dxCallEntry->text () != "N0DDD" || ui->RxFreqSpinBox->value () != 1250
            || m_txFirst || ui->txFirstCheckBox->isChecked ()
            || enabledTx || waitDecodeEligible (source, m_mode, m_specOp))
          return "Call Roster no-Tx selection did not set DX fields and opposite Tx period without enabling Tx.";
      }
      ui->dxCallEntry->setText ("K2XYZ");
      if (!waitDecodeEligible (source, m_mode, m_specOp))
        return "Changing DX Call did not restore Wait & Reply.";
      if (m_settings->value ("MainWindow/geometryNoControls").toByteArray () != savedTrim
          || m_settings->value ("MainWindow/SWLModeGeometry").toByteArray () != savedSwl)
        failures << "Docked layout changes overwrote the standalone geometries.";
      resize (width () + 100, height () + 100);
      readViewSettings ();
      layout ();
      if (size () != docked || ui->cbMenus->isChecked ())
        failures << "Reloading the trimmed workspace lost its size or Menus setting.";
      ui->actionReset_Window_Layout->trigger ();
      ui->cbMenus->setChecked (true);
      layout ();
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != trimmed) failures << "Menus did not restore the standalone trim size.";
      manager->addDockWidget (ads::RightDockWidgetArea, m_activeStationsDock);
      layout ();
      resize (width () + 80, height () + 80);
      auto const dockedTrim = size ();
      ui->actionReset_Window_Layout->trigger ();
      ui->cbMenus->setChecked (true);
      layout ();
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != dockedTrim) failures << "Resizing a docked window with Menus off was not saved for that view.";
      ui->cbMenus->setChecked (true);
      layout ();
      ui->actionSWL_Mode->trigger ();
      layout ();
      if (size () != swl) failures << "SWL did not restore its standalone size.";
      ui->actionSWL_Mode->trigger ();
      layout ();

      for (bool listening : {false, true})
        {
          auto const toggle = [&] {
            if (listening) ui->actionSWL_Mode->trigger ();
            else ui->cbMenus->toggle ();
            layout ();
          };
          QString const view = listening ? "SWL" : "Menus off";
          resize (1240, 780);
          manager->addDockWidget (ads::RightDockWidgetArea, m_activeStationsDock);
          layout ();
          if (manager->openedDockAreas ().size () != 2) return "Expected one dock beside the controls.";
          auto const original = size ();
          toggle ();
          if (listening) m_activeStationsDock->closeDockWidget ();
          else m_activeStationsDock->setFloating ();
          layout ();
          if (manager->openedDockAreas ().size () != 1 || !m_liveCQViewDock->isFloating ())
            return "Floating or closed panels counted as open main window docks.";
          resize (1120, 720);
          auto const resized = size ();
          writeSettings ();
          if (!m_settings->value ("MainWindow/CarriedGeometry").toByteArray ().isEmpty ())
            failures << view + " did not save the standalone resize for its view.";
          toggle ();
          if (size () != original) failures << view + " lost normal size after undocking.";
          readViewSettings ();
          layout ();
          if (size () != resized) failures << view + " lost the standalone resize on reload.";
          toggle ();
          if (size () != original) failures << view + " lost normal size on reload.";
        }

      m_settings->setValue ("MainWindow/ShowMenus", false);
      m_settings->setValue ("MainWindow/SWLView", false);
      m_settings->remove ("MainWindow/CarriedGeometry");
      m_settings->remove ("MainWindow/geometryNoControls");
      auto const fallback = size ();
      m_settings->setValue ("MainWindow/geometry", saveGeometry ());
      resize (width () + 100, height () + 100);
      readViewSettings ();
      layout ();
      if (size () != fallback) failures << "Missing Menus-off geometry ignored the saved normal size.";
      resize (width () + 50, height () + 50);
      auto const custom = size ();
      ui->cbMenus->setChecked (true);
      layout ();
      if (size () != fallback) failures << "Resizing the fallback view replaced the normal size.";
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != custom) failures << "Menus did not retain the new standalone size.";
      ui->cbMenus->setChecked (true);
      layout ();

      resize (1300, 860);
      layout ();
      auto const undockedNormal = size ();
      ui->cbMenus->setChecked (false);
      layout ();
      resize (1100, 710);
      auto const undockedTrim = size ();
      manager->addDockWidget (ads::RightDockWidgetArea, m_activeStationsDock);
      ui->cbMenus->setChecked (true);
      layout ();
      m_activeStationsDock->setFloating ();
      layout ();
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != undockedTrim) failures << "Docking with Menus off lost its size.";
      ui->cbMenus->setChecked (true);
      layout ();
      if (size () != undockedNormal) failures << "Docking with Menus off replaced the normal size.";

      manager->addDockWidget (ads::BottomDockWidgetArea, m_wideGraphDock);
      layout ();
      resize (1300, 900);
      layout ();
      auto const waterfallNormal = size ();
      ui->cbMenus->setChecked (false);
      ui->actionMSK144->trigger ();
      layout ();
      if (hasDockedPanels ()) return "MSK144 left the waterfall docked.";
      resize (1100, 710);
      auto const mskTrim = size ();
      ui->actionFT8->trigger ();
      ui->cbMenus->setChecked (true);
      layout ();
      ui->actionMSK144->trigger ();
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != mskTrim) failures << "Mode changes with a docked waterfall lost the Menus-off size.";
      ui->cbMenus->setChecked (true);
      layout ();
      if (size () != waterfallNormal) failures << "Mode changes with a docked waterfall replaced the normal size.";
      ui->actionFT8->trigger ();
      layout ();

      ui->cbMenus->setChecked (false);
      layout ();
      resize (1500, 950);
      m_wideGraphDock->setFloating ();
      layout ();
      auto const undocked = size ();
      writeSettings ();
      resize (1200, 760);
      readViewSettings ();
      layout ();
      if (size () != undocked) failures << "Reloading after undocking lost the size on screen.";
      ui->cbMenus->setChecked (true);
      layout ();

      auto * options = ui->decode_options_widget;
      auto * paneLayout = ui->centralWidget->layout ();
      if (!options->isAncestorOf (ui->cbLowerCase) || !options->isAncestorOf (ui->jttyQsoFieldsWidget))
        return "The decode options row must own both Lower case and the JTTY contest fields.";
      auto const policy = deck->sizePolicy ();
      if (policy.horizontalPolicy () != QSizePolicy::Preferred || policy.verticalPolicy () != QSizePolicy::Maximum)
        return "The operating controls must leave extra height for decodes.";
      if (manager->centralWidget ()->widget () != ui->centralWidget
          || splitter->orientation () != Qt::Horizontal || splitter->count () != 2
          || splitter->widget (0) != ui->lh_decodes_widget || splitter->widget (1) != ui->rh_decodes_widget
          || splitter->x () != deck->x () || splitter->width () != deck->width ()
          || deck->y () != splitter->geometry ().bottom () + 1 + paneLayout->spacing ())
        return "The two decode panes must span the operating controls with one gap in FT8.";

      splitter->setSizes ({700, 450});
      auto const sizes = splitter->sizes ();
      if (sizes.first () <= sizes.last () || !flushSettingsForBackup ()
          || m_settings->value ("Common/SplitterState").toByteArray () != splitter->saveState ())
        return "The backup lost the custom decode split.";
      splitter->setSizes ({450, 700});
      m_settings->beginGroup ("Common");
      m_centralLayout->restoreSplitter (*m_settings);
      m_settings->endGroup ();
      if (splitter->sizes () != sizes) return "Restoring the decode split lost the pane widths.";

      on_actionWSPR_triggered ();
      QCoreApplication::sendPostedEvents (splitter, QEvent::LayoutRequest);
      if (!ui->rh_decodes_widget->isHidden () || ui->lh_decodes_widget->width () != splitter->width ())
        return "WSPR did not give Band Activity the full width.";
      for (auto * style : {ui->pbJttyRun, ui->pbJttySearchPounce})
        {
          on_actionJTTY_triggered ();
          style->click ();
          paneLayout->activate ();
          if (!style->isChecked () || !ui->jttyQsoFieldsWidget->isVisible () || !ui->cbLowerCase->isVisible ()
              || options->y () <= splitter->geometry ().bottom () || options->geometry ().bottom () >= deck->y ())
            return "JTTY contest fields and Lower case must fit between decodes and operating controls.";
          right->setFocus ();
          if (!focusNextChild () || focusWidget () != ui->logQSOButton)
            return "JTTY options interrupted tab traversal from Rx Frequency to Log QSO.";
          ui->outAttenuation->setFocus ();
          for (QWidget * expected : {static_cast<QWidget *> (ui->cbLowerCase), static_cast<QWidget *> (ui->jttyCallEntry),
                                     static_cast<QWidget *> (ui->jttySentEntry), static_cast<QWidget *> (ui->jttyReceivedEntry)})
            {
              if (!focusNextChild () || focusWidget () != expected)
                return "Tab did not traverse JTTY live-entry controls after the operating controls.";
            }
          on_actionFT8_triggered ();
          if (!options->isHidden ()) return "FT8 retained the JTTY options row.";
          on_actionCW_triggered ();
          if (!ui->cbLowerCase->isVisible () || ui->jttyQsoFieldsWidget->isVisible ())
            return "CW must show Lower case without JTTY contest fields.";
        }
      on_actionJTTY_triggered ();
      ui->pbJttyChat->click ();
      if (!ui->pbJttyChat->isChecked () || !ui->cbLowerCase->isVisible () || ui->jttyQsoFieldsWidget->isVisible ())
        return "JTTY Chat must show Lower case without contest fields.";
      on_actionFT8_triggered ();
      on_actionJTTY_triggered ();
      if (!ui->pbJttyChat->isChecked () || !ui->cbLowerCase->isVisible () || ui->jttyQsoFieldsWidget->isVisible ())
        return "Returning from FT8 lost the JTTY Chat options.";
      for (bool jtty : {true, false})
        {
          if (jtty) ui->pbJttyRun->click ();
          else on_actionCW_triggered ();
          ui->cbMenus->setChecked (false);
          paneLayout->activate ();
          if (!deck->isVisible () || !ui->cbLowerCase->isVisible ()
              || ui->jttyQsoFieldsWidget->isVisible () != jtty
              || options->y () <= splitter->geometry ().bottom () || options->geometry ().bottom () >= deck->y ())
            return "Hiding menus disrupted the live entry options row.";
          ui->cbMenus->setChecked (true);
          ui->actionSWL_Mode->trigger ();
          paneLayout->activate ();
          if (!deck->isHidden () || !ui->cbLowerCase->isVisible ()
              || ui->jttyQsoFieldsWidget->isVisible () != jtty || options->y () <= splitter->geometry ().bottom ())
            return "SWL must keep the live entry options below the decodes.";
          ui->actionSWL_Mode->trigger ();
        }
      on_actionFT8_triggered ();
      paneLayout->activate ();
      auto * row = paneLayout->itemAt (paneLayout->indexOf (options));
      if (!ui->rh_decodes_widget->isVisible () || !row || !row->isEmpty ()
          || row->expandingDirections ().testFlag (Qt::Horizontal))
        return "FT8 did not restore Rx Frequency or remove the entire options row.";

      // Earlier versions saved their startup size for views that were never used.
      auto const upgraded = size ();
      m_settings->setValue ("MainWindow/ShowMenus", true);
      m_settings->setValue ("MainWindow/geometry", saveGeometry ());
      resize (900, 700);
      auto const legacySize = size ();
      m_settings->setValue ("MainWindow/SWLModeGeometry", saveGeometry ());
      m_settings->setValue ("MainWindow/geometryNoControls", saveGeometry ());
      m_settings->remove ("MainWindow/CarriedGeometry");
      readViewSettings ();
      layout ();
      ui->cbMenus->setChecked (false);
      layout ();
      if (size () != upgraded) failures << "First Menus trim shrank a window from an earlier version.";
      ui->cbMenus->setChecked (true);
      layout ();
      ui->actionSWL_Mode->trigger ();
      layout ();
      if (size () != upgraded) failures << "First SWL entry shrank a window from an earlier version.";
      ui->actionSWL_Mode->trigger ();
      layout ();
      for (bool listening : {false, true})
        {
          resize (upgraded);
          m_settings->setValue ("MainWindow/SWLView", listening);
          m_settings->setValue ("MainWindow/ShowMenus", false);
          readViewSettings ();
          layout ();
          if (size () != legacySize)
            failures << (listening ? "Upgrading lost the active SWL size." : "Upgrading lost the active Menus-off size.");
        }
      return failures.join ('\n');
    }

  if (m_ActiveStationsWidget || m_heardByWindow || !m_liveCQViewWindow
      || ui->actionActiveStations->isChecked () || ui->actionHeard_by->isChecked ()
      || !ui->actionLiveCQView->isChecked () || !m_liveCQViewDock->isFloating ())
    return "Startup did not open just the requested LiveCQ window.";

  if (ui->dxCallEntry->text () != "K2XYZ" || waitDecodeEligible (source, m_mode, m_specOp))
    return "Restoring a no-Tx station allowed automatic replies.";
  ui->dxCallEntry->clear ();

  QSet<QDate> const days {QDate {2026, 1, 4}};
  m_liveCQViewWindow->set_wanted_days (true, days);
  m_liveCQViewWindow->wanted_days_changed (true, days);
  ui->actionActiveStations->trigger ();
  ui->actionHeard_by->trigger ();
  if (!m_ActiveStationsWidget || !m_heardByWindow || m_ActiveStationsWidget->wantedDays () != days)
    return "The View actions lost the wanted days set before opening Active Stations.";
  m_ActiveStationsWidget->setWantedDays (false, days);
  m_ActiveStationsWidget->wantedDaysEdited ();
  if (!m_liveCQViewWindow->wanted_days ().isEmpty ()) return "LiveCQ did not follow Active Stations.";

  auto * area = manager->addDockWidget (ads::RightDockWidgetArea, m_activeStationsDock);
  auto * controls = manager->centralWidget ()->dockAreaWidget ();
  auto const centralHeight = controls->minimumHeight ();
  auto * lower = manager->addDockWidget (ads::BottomDockWidgetArea, m_liveCQViewDock, area);
  m_liveCQViewWindow->set_only_my_call (false);
  resize (controls->minimumWidth () + 900, 800);
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  manager->setSplitterSizes (controls, {width (), 1});
  manager->setSplitterSizes (lower, {height (), 1});
  auto * latest = m_liveCQViewWindow->findChild<QCheckBox *> ("latest");
  auto * table = m_liveCQViewWindow->findChild<QTableView *> ();
  if (!latest || !table || !latest->isVisible () || !table->isVisible ()
      || !m_liveCQViewWindow->rect ().contains (latest->geometry ())
      || latest->geometry ().bottom () >= table->y () || table->viewport ()->height () <= 0)
    return "Most Recent overlaps the table at the minimum LiveCQ split.";
  auto const narrowHeight = lower->height ();
  manager->setSplitterSizes (controls, {1, width ()});
  manager->setSplitterSizes (lower, {height (), 1});
  if (lower->height () >= narrowHeight || controls->minimumHeight () != centralHeight)
    return "Widening LiveCQ kept the wrapped height or changed the operating controls' minimum.";

  manager->addDockWidgetTabToArea (m_heardByDock, area);
  manager->addDockWidgetTabToArea (m_liveCQViewDock, area);
  area->setCurrentDockWidget (m_heardByDock);
  if (!ui->actionActiveStations->isChecked () || !ui->actionHeard_by->isChecked ()
      || !ui->actionLiveCQView->isChecked () || m_ActiveStationsWidget->isVisible ())
    return "Choosing Heard by changed the open state of a background tab.";

  auto const standardWidth = controls->minimumWidth ();
  on_actionQ65_triggered ();
  if (m_ActiveStationsWidget->showingRoster () || controls->minimumWidth () <= standardWidth)
    return "Q65 did not make room for submode and drift beside the legacy station list.";
  on_actionFT8_triggered ();
  if (!m_ActiveStationsWidget->showingRoster () || controls->minimumWidth () != standardWidth
      || area->currentDockWidget () != m_heardByDock)
    return "Returning to FT8 lost the compact layout or selected tab.";

  if (m_astroWidget || m_sunNoiseDialog || m_foxLogWindow || m_contestLogWindow)
    return "An unrequested companion opened at startup.";
  ui->actionAstronomical_data->trigger ();
  ui->actionSun_noise_predictor->trigger ();
  ui->contest_log_action->trigger ();
  m_specOp = SpecOp::FOX;
  setupFT8 ();
  for (auto * dock : {m_astroDock, m_sunNoiseDock, m_foxLogDock, m_contestLogDock})
    if (!dock->isFloating () || DockWorkspace::isHidden (dock))
      return "A new companion did not open in its own floating window.";

  resize (1346, 757);
  auto * tracking = m_astroWidget->findChild<QCheckBox *> ("cbDopplerTracking");
  auto * keepAbove = m_astroWidget->findChild<QCheckBox *> ("cbKeepAboveMainWindow");
  auto * method = m_astroWidget->findChild<QRadioButton *> ("rbConstFreqOnMoon");
  if (!tracking || !keepAbove || !method) return "Missing Doppler or window-layering controls.";
  if (!keepAbove->isVisible () || keepAbove->isChecked ())
    return "Floating Astro did not show an unchecked Keep above Main Window option.";
  astroUpdate ();
  auto * astroWindow = m_astroDock->floatingDockContainer ();
  auto * scroll = m_astroDock->widget ()->findChild<QScrollArea *> ();
  auto * data = m_astroWidget->findChild<QLabel *> ("text_label");
  auto * doppler = m_astroWidget->findChild<QWidget *> ("doppler_widget");
  if (!scroll || !data || !doppler) return "Missing Astro content.";
  auto const compact = astroWindow->size ();
  auto const sideBySideFits = [this] (ads::CFloatingDockContainer * window) {
    auto * screen = window->screen ();
    if (!screen) return true;
    auto const frame = window->frameGeometry ().size () - m_astroDock->widget ()->size ();
    auto const needed = m_astroWidget->sideBySideSizeHint () + frame;
    auto const available = screen->availableGeometry ();
    return needed.width () <= available.width () && needed.height () <= available.height ();
  };
  keepAbove->click ();
  if (!DockWorkspace::floatingKeepAboveMainWindow (m_astroDock)
      || astroWindow->parentWidget () != manager
      || astroWindow->windowFlags ().testFlag (Qt::WindowStaysOnTopHint)
      || astroWindow->size () != compact)
    return "Keep above Main Window did not attach floating Astro to MainWindow cleanly.";
  tracking->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (!doppler->isVisible ()
      || (sideBySideFits (astroWindow)
          ? (doppler->x () <= data->geometry ().right ()
             || !scroll->viewport ()->rect ().contains (m_astroWidget->geometry ()))
          : astroWindow->width () <= compact.width ()))
    return "Floating Astro did not fit tracking beside the ephemeris.";
  method->click ();
  m_settings->remove ("Astro/DopplerTracking");
  ui->actionAstronomical_data->trigger ();
  if (!m_astroDock->isClosed () || !m_settings->value ("Astro/DopplerTracking").toBool ())
    return "Closing Astro from View did not save tracking.";
  ui->actionAstronomical_data->trigger ();
  tracking->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (astroWindow->size () != compact || doppler->isVisible ())
    return "Floating Astro did not return to its compact size.";

  // Manual floating sizes stay put across Doppler method changes and disabling tracking.
  tracking->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  auto * ownEcho = m_astroWidget->findChild<QRadioButton *> ("rbOwnEcho");
  if (!ownEcho) return "Missing Own Echo radio button.";
  QSize const shrunk {380, 420};
  astroWindow->resize (shrunk);
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  method->click ();
  ownEcho->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (astroWindow->size () != shrunk)
    return "Changing Doppler mode snapped floating Astro back from the operator's size.";
  QSize const enlarged {900, 700};
  astroWindow->resize (enlarged);
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  tracking->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (astroWindow->size () != enlarged)
    return "Disabling tracking snapped an enlarged floating Astro window back.";
  astroWindow->resize (compact);
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);

  auto * sunButtons = m_sunNoiseDialog->findChild<QDialogButtonBox *> ();
  if (!sunButtons || !sunButtons->isVisible ()
      || sunButtons->button (QDialogButtonBox::Close)->focusPolicy () != Qt::StrongFocus)
    return "Floating Sun Noise has no keyboard-accessible Close button.";
  manager->addDockWidgetTabToArea (m_astroDock, m_sunNoiseDock->dockAreaWidget ());
  auto * shared = m_sunNoiseDock->floatingDockContainer ();
  auto const sharedSize = shared->size ();
  m_astroDock->setAsCurrentTab ();
  tracking->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (shared->size () != sharedSize
      || (shared->width () >= m_astroWidget->sideBySideSizeHint ().width ()
          + (shared->width () - m_astroDock->widget ()->width ())
          && doppler->x () <= data->geometry ().right ()))
    return "Tracking did not use the existing width of the shared floating window.";
  tracking->click ();
  m_sunNoiseDock->setAsCurrentTab ();
  if (sunButtons->isVisible ()) return "A shared Sun Noise tab kept its standalone Close button.";

  for (auto * dock : {m_foxLogDock, m_contestLogDock}) dock->floatingDockContainer ()->hide ();
  if (!flushSettingsForBackup () || !m_settings->value ("MainWindow/FoxLogDisplayed").toBool ()
      || !m_settings->value ("MainWindow/ContestLogDisplayed").toBool ())
    return "Temporarily hiding the floating windows lost an open log.";
  for (auto * dock : {m_foxLogDock, m_contestLogDock}) DockWorkspace::ensureVisible (dock);

  for (auto edge : {ads::BottomDockWidgetArea, ads::RightDockWidgetArea})
    {
      manager->addDockWidget (edge, m_astroDock, controls);
      if (!sunButtons->isVisible ()) return "Separating the floating tabs lost the Sun Noise Close button.";
      if (!keepAbove->isHidden ()) return "Docked Astro kept the floating-only Keep above Main Window option visible.";
      tracking->click ();
      QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
      if (!method->isVisible () || minimumSizeHint ().height () > 757)
        return "Showing Doppler controls expanded the operating window.";
      tracking->click ();
      if (method->isVisible ()) return "Doppler controls stayed visible after disabling tracking.";
    }

  // Dragging docked Astro out with Doppler tracking already on must widen it side by side.
  {
    manager->addDockWidget (ads::RightDockWidgetArea, m_astroDock, controls);
    if (auto * hsplit = m_astroDock->dockAreaWidget ()->parentSplitter ())
      hsplit->setSizes ({width () - 300, 300});
    tracking->click ();
    method->click ();
    QCoreApplication::processEvents ();
    if (doppler->y () <= data->geometry ().bottom ())
      return "Narrow docked Astro did not stack Doppler controls below the ephemeris.";

    auto * tab = m_astroDock->tabWidget ();
    QPoint const localStart = tab->rect ().center ();
    QPoint const globalStart = tab->mapToGlobal (localStart);
    QPoint const globalMid = globalStart + QPoint {60, 60};
    QPoint const globalDrop = mapToGlobal (QPoint {width () + 200, 150});
    QMouseEvent press {QEvent::MouseButtonPress, QPointF {localStart}, QPointF {globalStart},
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier};
    QMouseEvent move1 {QEvent::MouseMove, QPointF {tab->mapFromGlobal (globalMid)}, QPointF {globalMid},
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier};
    QMouseEvent move2 {QEvent::MouseMove, QPointF {tab->mapFromGlobal (globalDrop)}, QPointF {globalDrop},
                       Qt::NoButton, Qt::LeftButton, Qt::NoModifier};
    QMouseEvent release {QEvent::MouseButtonRelease, QPointF {tab->mapFromGlobal (globalDrop)}, QPointF {globalDrop},
                         Qt::LeftButton, Qt::NoButton, Qt::NoModifier};
    QApplication::sendEvent (tab, &press);
    QApplication::sendEvent (tab, &move1);
    QApplication::sendEvent (tab, &move2);
    QApplication::sendEvent (tab, &release);
    QCoreApplication::sendPostedEvents (nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents ();
    QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
    QCoreApplication::processEvents ();

    auto * draggedWindow = m_astroDock->floatingDockContainer ();
    if (!draggedWindow || !m_astroDock->isFloating ()
        || draggedWindow->parentWidget () != manager
        || !keepAbove->isVisible ()
        || (sideBySideFits (draggedWindow)
            ? (doppler->x () <= data->geometry ().right ()
               || !scroll->viewport ()->rect ().contains (m_astroWidget->geometry ()))
            : draggedWindow->width () <= 300))
      return "Dragging docked Astro out with tracking on did not widen it to side by side.";
    if (tracking->isChecked ()) tracking->click ();
    QCoreApplication::processEvents ();
  }

  // Q65 with a wide microwave dial and larger font must not crush or overlap central controls beside Astro.
  {
    auto const savedFont = m_config.text_font ();
    auto const savedDial = ui->labDialFreq->text ();
    on_actionQ65_triggered ();
    auto largeFont = savedFont;
    largeFont.setPointSizeF (13.0);
    applyApplicationStyle (largeFont);
    ui->labDialFreq->setText (QStringLiteral ("10,489.540 000"));
    updateCentralMinimumWidth ();
    manager->addDockWidget (ads::RightDockWidgetArea, m_astroDock, controls);
    QCoreApplication::processEvents ();
    if (auto * hsplit = m_astroDock->dockAreaWidget ()->parentSplitter ())
      hsplit->setSizes ({controls->minimumWidth (), 320});
    QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
    QCoreApplication::processEvents ();
    auto mapToWin = [this] (QWidget * w) {
      return QRect (w->mapTo (this, QPoint {0, 0}), w->size ());
    };
    if (mapToWin (ui->TxFreqSpinBox).intersects (mapToWin (m_submodeLabel))
        || mapToWin (ui->RxFreqSpinBox).intersects (mapToWin (m_maxDriftLabel))
        || mapToWin (ui->genStdMsgsPushButton).intersects (mapToWin (ui->label_5))
        || ui->QSO_controls_widget->width () < ui->QSO_controls_widget->minimumSizeHint ().width ())
      return "Docking Astro beside Q65 at the minimum split overlapped the operating controls.";
    ui->labDialFreq->setText (savedDial);
    applyApplicationStyle (savedFont);
    on_actionFT8_triggered ();
    resize (1346, 757);
    QCoreApplication::processEvents ();
  }
  auto * eme = manager->addDockWidget (ads::BottomDockWidgetArea, m_astroDock, area);
  manager->setSplitterSizes (controls, {1000, 340});
  manager->setSplitterSizes (eme, {480, 260});
  tracking->click ();
  method->click ();
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (!m_astroController.doppler_tracking () || !method->isVisible () || minimumSizeHint ().height () > 757)
    return "Doppler tracking did not fit the split workspace.";

  manager->addDockWidgetTabToArea (m_sunNoiseDock, eme);
  manager->addDockWidgetTabToArea (m_liveCQViewDock, eme);
  manager->addDockWidgetTabToArea (m_heardByDock, eme);
  eme->setCurrentDockWidget (m_sunNoiseDock);
  if (!m_astroController.doppler_tracking () || !ui->actionAstronomical_data->isChecked ())
    return "Selecting Sun Noise stopped tracking or unchecked Astronomical Data.";
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  auto * buttons = m_sunNoiseDock->widget ()->findChild<QDialogButtonBox *> ();
  if (!buttons || buttons->isVisible ()) return "The floating Close button remained in the Sun Noise tab.";
  auto const before = eme->geometry ();
  m_sunNoiseDialog->learmonth_page ("Learmonth  24/11/26   04:11    final    1415       62       good\n"
                                   "                                        2695       85       good\n");
  QCoreApplication::sendPostedEvents (m_sunNoiseDialog.data (), QEvent::MetaCall);
  QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
  if (!m_sunNoiseDialog->result ().sun_valid || eme->geometry () != before
      || !m_sunNoiseDock->widget ()->rect ().contains (m_sunNoiseDialog->geometry ()))
    return "Updating solar flux failed or resized the docked predictor.";
  m_astroDock->closeDockWidget ();
  if (ui->actionAstronomical_data->isChecked () || !astroDataEnabled () || !m_astroController.doppler_tracking ()
      || !m_settings->value ("Astro/DopplerTracking").toBool ())
    return "Closing Astronomical Data lost tracking or its saved state.";
  ui->actionAstronomical_data->trigger ();
  if (m_astroDock->dockAreaWidget () != eme || !tracking->isChecked ())
    return "Reopening Astronomical Data lost its dock or tracking selection.";

  tracking->click ();
  tracking->click ();
  if (!m_astroController.doppler_tracking ()) return "Could not resume tracking in an Astro tab.";

  manager->addDockWidgetTabToArea (m_foxLogDock, area);
  manager->addDockWidgetTabToArea (m_contestLogDock, area);
  resize (1346, 757);
  manager->setSplitterSizes (area, {260, 480});
  m_foxLogWindow->rate (QStringLiteral ("Last 10: 123, Last 100: 234, Last 60m: 345"));
  for (auto * dock : {m_contestLogDock, m_foxLogDock})
    {
      area->setCurrentDockWidget (dock);
      QCoreApplication::sendPostedEvents (nullptr, QEvent::LayoutRequest);
      auto * log = dock->widget ()->findChild<QTableView *> ();
      if (!log || !log->isVisible () || log->viewport ()->height () <= 0 || minimumSizeHint ().height () > 757)
        return "The log table has no room in a short companion split.";
    }
  auto * rate = m_foxLogWindow->findChild<QLabel *> ("rate_label");
  if (!rate || !m_foxLogWindow->rect ().contains (rate->geometry ())
      || rate->height () < rate->heightForWidth (rate->width ()))
    return "The Fox rate does not fit below the table.";
  area->setCurrentDockWidget (m_activeStationsDock);
  m_specOp = SpecOp::FOX;
  setupFT8 ();
  if (area->currentDockWidget () != m_activeStationsDock || m_foxLogDock->dockAreaWidget () != area)
    return "Automatically showing Fox Log interrupted the active tab.";
  eme->setCurrentDockWidget (m_heardByDock);
  m_liveCQViewWindow->set_latest_only (true);
  m_heardByWindow->set_source (HeardByWindow::Source::PskReporter);
  QTemporaryDir dir;
  if (!dir.isValid () || !flushSettingsForBackup ()) return "Could not flush the open panels.";
  auto const copy = SettingsBackup::save_copy (m_settings->fileName (), dir.filePath ("copy.ini"));
  if (!copy.ok) return "Could not copy the current layout.";
  QSettings saved {copy.file, QSettings::IniFormat};
  if (!saved.value ("MainWindow/ActiveStationsDisplayed").toBool ()
      || !saved.value ("MainWindow/HeardByDisplayed").toBool ()
      || !saved.value ("MainWindow/LiveCQViewDisplayed").toBool ()
      || !saved.value ("MainWindow/AstroDisplayed").toBool ()
      || !saved.value ("Astro/KeepAboveMainWindow").toBool ()
      || !saved.value ("MainWindow/FoxLogDisplayed").toBool ()
      || !saved.value ("MainWindow/ContestLogDisplayed").toBool ()
      || saved.value ("SunNoise/S1415").toDouble () != 62.
      || saved.value ("MainWindow/adsState").toByteArray () != manager->saveState (1)
      || !saved.value ("LiveCQView/latestOnly").toBool ()
      || saved.value ("HeardBy/source").toInt () != int (HeardByWindow::Source::PskReporter))
    return "The backup lost the layout or options of an open panel.";

  for (auto const& key : saved.allKeys ())
    if (!key.startsWith ("MultiSettings/"))
      m_settings->setValue ("MultiSettings/Restored/" + key, saved.value (key));
  m_multi_settings->select_configuration ("Restored");
  if (!m_closing) return "The companion configuration switch was not accepted.";
  return {};
}
