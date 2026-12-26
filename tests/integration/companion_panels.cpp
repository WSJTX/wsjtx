// SPDX-License-Identifier: GPL-3.0-or-later
#include "widgets/mainwindow.h"

#include <QCheckBox>
#include <QSettings>
#include <QTableView>
#include <QTemporaryDir>

#include "DockAreaWidget.h"
#include "DockManager.h"
#include "DockWidget.h"
#include "SettingsBackup.hpp"
#include "widgets/DockWorkspace.hpp"
#include "widgets/activeStations.h"
#include "ui_mainwindow.h"

QString MainWindow::checkCompanionPanelsTest ()
{
  if (m_ActiveStationsWidget || m_heardByWindow || !m_liveCQViewWindow
      || ui->actionActiveStations->isChecked () || ui->actionHeard_by->isChecked ()
      || !ui->actionLiveCQView->isChecked () || !m_liveCQViewDock->isFloating ())
    return "Startup did not open just the requested LiveCQ window.";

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

  auto * manager = m_dockWorkspace->manager ();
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
      || saved.value ("MainWindow/adsState").toByteArray () != manager->saveState (1)
      || !saved.value ("LiveCQView/latestOnly").toBool ()
      || saved.value ("HeardBy/source").toInt () != int (HeardByWindow::Source::PskReporter))
    return "The backup lost the layout or options of an open panel.";

  m_heardByDock->closeDockWidget ();
  if (ui->actionHeard_by->isChecked () || !ui->actionActiveStations->isChecked ()
      || !ui->actionLiveCQView->isChecked ()) return "Closing one tab changed another View action.";
  ui->actionLiveCQView->trigger ();
  ui->actionReset_Window_Layout->trigger ();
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
  ui->actionSWL_Mode->trigger ();
  layout ();
  resize (1000, 600);
  auto const swl = size ();
  ui->actionSWL_Mode->trigger ();
  layout ();
  if (size () != normal) failures << "Leaving SWL did not restore the normal size.";
  writeSettings ();
  auto const savedTrim = m_settings->value ("MainWindow/geometryNoControls").toByteArray ();
  auto const savedSwl = m_settings->value ("MainWindow/SWLModeGeometry").toByteArray ();
  readViewSettings ();

  manager->addDockWidget (ads::BottomDockWidgetArea, m_wideGraphDock);
  area = manager->addDockWidget (ads::RightDockWidgetArea, m_activeStationsDock);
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
      resize (1346, mode == ui->actionCW || mode == ui->actionJTTY ? 900 : 757);
      layout ();
      auto const workspace = size ();
      auto const decodeHeight = ui->decodedTextBrowser->viewport ()->height ();
      auto const checkView = [&] (QString const& step, bool menus) {
        layout ();
        bool const titles = menus && twoPanes;
        if (ui->lh_decodes_title_label->isVisible () != titles
            || ui->rh_decodes_title_label->isVisible () != titles
            || ui->rh_decodes_title_label->isHidden () == titles)
          failures << mode->text () + " has incorrect decode titles " + step;
        if (size () != workspace)
          failures << QString ("%1 changed from %2x%3 to %4x%5 %6")
            .arg (mode->text ()).arg (workspace.width ()).arg (workspace.height ())
            .arg (width ()).arg (height ()).arg (step);
      };
      checkView ("on entry", true);
      ui->cbMenus->setChecked (false);
      checkView ("without Menus", false);
      if (mode == ui->actionFT8 && ui->decodedTextBrowser->viewport ()->height () <= decodeHeight)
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
  if (!ui->lh_decodes_title_label->isVisible () || !ui->rh_decodes_title_label->isVisible ())
    failures << "Changing mode in SWL with Menus off hid the decode titles.";
  ui->actionSWL_Mode->trigger ();
  ui->actionFT8->trigger ();
  ui->cbMenus->setChecked (true);
  layout ();
  ui->cbMenus->setChecked (false);
  layout ();
  auto const docked = size ();
  writeSettings ();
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
