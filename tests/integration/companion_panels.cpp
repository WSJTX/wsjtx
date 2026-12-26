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
      auto const checkView = [&] (QString const& step, bool menus) {
        layout ();
        bool const titles = menus && twoPanes;
        if (ui->lh_decodes_title_label->isVisible () != titles
            || ui->rh_decodes_title_label->isVisible () != titles
            || ui->rh_decodes_title_label->isHidden () == titles)
          failures << mode->text () + " has incorrect decode titles " + step;
      };
      checkView ("on entry", true);
      ui->cbMenus->setChecked (false);
      checkView ("without Menus", false);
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
  return failures.join ('\n');
}
