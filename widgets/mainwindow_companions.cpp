// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QEvent>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableView>
#include <QVBoxLayout>

#include "CallRosterWidget.hpp"
#include "DockManager.h"
#include "DockWidget.h"
#include "DockWidgetTab.h"
#include "DockWorkspace.hpp"
#include "FloatingDockContainer.h"
#include "SunNoiseDialog.hpp"
#include "WantedDaysControl.hpp"
#include "activeStations.h"
#include "models/Bands.hpp"
#include "revision_utils.hpp"
#include "ui_mainwindow.h"

namespace
{
  // ADS hides and reparents the unselected tab. Only the host's visibility
  // tells us whether an open panel should continue receiving spots.
  class HostVisibility final : public QTimer
  {
  public:
    explicit HostVisibility (QObject * parent) : QTimer {parent} { setSingleShot (true); }

    bool eventFilter (QObject *, QEvent * event) override
    {
      if (!event->spontaneous () && (event->type () == QEvent::Show || event->type () == QEvent::Hide))
        start (0);
      return false;
    }
  };
}

void MainWindow::registerCompanionPanels ()
{
  auto * manager = m_dockWorkspace->manager ();
  auto * visibility = new HostVisibility {this};
  connect (visibility, &QTimer::timeout, this, &MainWindow::updateCompanionActivity);
  manager->installEventFilter (visibility);
  connect (manager, &ads::CDockManager::floatingWidgetCreated, visibility,
           [visibility] (ads::CFloatingDockContainer * window) { window->installEventFilter (visibility); });

  auto add = [this] (QAction * action, QString const& name, QString const& title,
                     QString const& geometry, QSize size, std::function<void ()> save,
                     QString const& group = {}, QPoint offset = {}, QString const& tabTitle = {}) {
    auto * host = new QWidget;
    host->setMinimumSize (300, 160);
    auto * layout = new QVBoxLayout {host};
    layout->setContentsMargins (0, 0, 0, 0);
    auto * dock = m_dockWorkspace->addPanel (
        {name, title, ads::LeftDockWidgetArea | ads::RightDockWidgetArea | ads::BottomDockWidgetArea,
         geometry, size, DockWorkspace::FloatingPlacement::ScreenCenter, std::move (save),
         DockWorkspace::EscapePolicy::CloseFloatingPanel, DockWorkspace::TabGroup::Companions, group, offset, tabTitle}, host);
    if (action == ui->actionAstronomical_data)
      connect (action, &QAction::toggled, this, [this, dock] (bool open) {
        setCompanionOpen (dock, open, !m_arrangingCompanions);
      });
    else
      connect (action, &QAction::triggered, this, [this, dock, action] (bool checked) {
        setCompanionOpen (dock, !action->isCheckable () || checked);
      });
    connect (dock, &ads::CDockWidget::viewToggled, this, [this] { updateCompanionActivity (); });
    connect (dock->tabWidget (), &ads::CDockWidgetTab::clicked, this, [this, dock] {
      if (dock->isVisible () && dock->isCurrentTab ()) focusCompanion (dock);
    }, Qt::QueuedConnection);
    return dock;
  };

  m_activeStationsDock = add (ui->actionActiveStations, "activeStationsDock", tr ("Active Stations"),
                              "ActiveStations/window/geometry", {720, 380},
                              [this] { if (m_ActiveStationsWidget) m_ActiveStationsWidget->saveSettings (); });
  m_heardByDock = add (ui->actionHeard_by, "heardByDock", tr ("Heard by"),
                       "HeardBy/geometry", {640, 360},
                       [this] { if (m_heardByWindow) m_heardByWindow->write_settings (); }, "HeardBy", {32, 32});
  m_liveCQViewDock = add (ui->actionLiveCQView, "liveCQViewDock", tr ("LiveCQ"),
                          "LiveCQView/geometry", {720, 360},
                          [this] { if (m_liveCQViewWindow) m_liveCQViewWindow->write_settings (); }, "LiveCQView", {64, 64});
  m_astroDock = add (ui->actionAstronomical_data, "astroDock", tr ("Astronomical Data"),
                     {}, {350, 500}, [this] {
                       m_astroController.write_settings ();
                       m_settings->setValue ("Astro/KeepAboveMainWindow",
                                             DockWorkspace::floatingKeepAboveMainWindow (m_astroDock));
                       if (m_astroWidget) DockWorkspace::saveFloatingGeometry (m_astroDock, *m_settings);
                     }, "Astro", {}, tr ("Astro"));
  m_dockWorkspace->setFloatingKeepAboveMainWindow (
      m_astroDock, m_settings->value ("Astro/KeepAboveMainWindow", false).toBool ());
  m_sunNoiseDock = add (ui->actionSun_noise_predictor, "sunNoiseDock", tr ("Sun Noise Predictor"),
                        "SunNoise/window/geometryTabs", {800, 560},
                        [this] {
                          if (!m_sunNoiseDialog) return;
                          m_sunNoiseDialog->write_settings ();
                          DockWorkspace::saveFloatingGeometry (m_sunNoiseDock, *m_settings);
                        }, {}, {}, tr ("Sun Noise"));
  m_foxLogDock = add (ui->fox_log_action, "foxLogDock", tr ("Fox Log"),
                      "Fox Log Window/window/geometry", {453, 238}, [this] {
                        if (m_foxLogWindow) DockWorkspace::saveFloatingGeometry (m_foxLogDock, *m_settings);
                      });
  m_contestLogDock = add (ui->contest_log_action, "contestLogDock", tr ("Contest Log"),
                          "Cabrillo Log Window/window/geometry", {493, 210}, [this] {
                            if (m_contestLogWindow) DockWorkspace::saveFloatingGeometry (m_contestLogDock, *m_settings);
                          });
}

void MainWindow::updateCompanionActivity ()
{
  if (m_arrangingCompanions) return;
  auto active = [this] (ads::CDockWidget * dock, QAction * action) {
    QSignalBlocker const block {action};
    action->setChecked (!dock->isClosed ());
    return !m_closing && m_dockWorkspace->manager ()->isVisible () && !DockWorkspace::isHidden (dock);
  };
  active (m_astroDock, ui->actionAstronomical_data);
  bool const stations = active (m_activeStationsDock, ui->actionActiveStations);
  bool const heard = active (m_heardByDock, ui->actionHeard_by);
  bool const live = active (m_liveCQViewDock, ui->actionLiveCQView);
  if (m_ActiveStationsWidget)
    m_ActiveStationsWidget->callRoster ()->setWorkspaceActive (stations && m_ActiveStationsWidget->showingRoster ());
  if (m_heardByWindow) m_heardByWindow->setWorkspaceActive (heard);
  if (m_liveCQViewWindow) m_liveCQViewWindow->setWorkspaceActive (live);
}

void MainWindow::setCompanionOpen (ads::CDockWidget * dock, bool open, bool activate)
{
  auto * floating = dock->floatingDockContainer ();
  if (!open && !(floating && floating->isMinimized ()))
    {
      DockWorkspace::hide (dock);
      return;
    }
  if (dock->isClosed ())
    {
      if (dock == m_activeStationsDock) prepareActiveStations ();
      else if (dock == m_heardByDock) prepareHeardBy ();
      else if (dock == m_liveCQViewDock) prepareLiveCQView ();
      else if (dock == m_astroDock) prepareAstro ();
      else if (dock == m_sunNoiseDock) prepareSunNoise ();
      else if (dock == m_foxLogDock) prepareFoxLog ();
      else if (dock == m_contestLogDock) prepareContestLog ();
    }

  if (!activate)
    {
      bool const suppressActivation = floating && !floating->testAttribute (Qt::WA_ShowWithoutActivating);
      if (suppressActivation) floating->setAttribute (Qt::WA_ShowWithoutActivating);
      DockWorkspace::ensureVisible (dock);
      if (suppressActivation) floating->setAttribute (Qt::WA_ShowWithoutActivating, false);
      return;
    }
  DockWorkspace::activate (dock);
  updateCompanionActivity ();
  focusCompanion (dock);
}

void MainWindow::focusCompanion (ads::CDockWidget * dock)
{
  if (dock == m_activeStationsDock && m_ActiveStationsWidget) m_ActiveStationsWidget->focusStationList ();
  else if (auto * table = dock->widget ()->findChild<QTableView *> ()) table->setFocus ();
}

void MainWindow::prepareHeardBy ()
{
  if (!m_heardByWindow) {
    auto context = [this] {
      return HeardByWindow::Context {m_config.my_callsign (), m_config.my_grid (), m_mode, nominalRxBand ()
                                     , static_cast<quint64> (m_operatingFrequency.rx ())};
    };
    auto band_of = [this] (quint64 frequency) {return m_config.bands ()->find (frequency);};
    m_heardByWindow.reset (new HeardByWindow {m_settings, m_config.decoded_text_font (),
                                              context, band_of, distance_to_grid (), bearing_to_grid (), m_heardByDock->widget ()});
    m_heardByWindow->setWorkspaceActive (false);
    m_heardByWindow->set_user_agent (http_user_agent ().toUtf8 ());
    if (!m_liveCqShare) m_liveCqShare = new LiveCQSpotsShare {this};
    m_heardByWindow->livecq ()->set_share (m_liveCqShare);
    if (!m_heardByMqttShare) m_heardByMqttShare = new HeardByMqttShare {this};
    m_heardByWindow->mqtt ()->set_share (m_heardByMqttShare);
    m_heardByDock->widget ()->layout ()->addWidget (m_heardByWindow.data ());
  }
}

void MainWindow::prepareLiveCQView ()
{
  if (!m_liveCQViewWindow) {
    auto context = [this] {
      return LiveCQViewWindow::Context {m_config.my_callsign (), m_mode, nominalRxBand ()
                                        , static_cast<quint64> (m_operatingFrequency.rx ())};
    };
    auto band_of = [this] (quint64 frequency) {return m_config.bands ()->find (frequency);};
    m_liveCQViewWindow.reset (new LiveCQViewWindow {m_settings, m_config.decoded_text_font (),
                                                    context, band_of, m_liveCQViewDock->widget ()});
    m_liveCQViewWindow->setWorkspaceActive (false);
    m_liveCQViewWindow->set_user_agent (http_user_agent ().toUtf8 ());
    if (!m_liveCqShare) m_liveCqShare = new LiveCQSpotsShare {this};
    m_liveCQViewWindow->livecq ()->set_share (m_liveCqShare);
    m_liveCQViewWindow->set_wanted ([this] (QString const& call, QString const& band) {
      return band.isEmpty () || !m_logBook.call_worked_on_band (call, band, m_liveCQViewWindow->wanted_days ());
    });
    {
      auto const shared = m_ActiveStationsWidget
        ? WantedDaysControl::Choice {m_ActiveStationsWidget->wantedDaysOn (), m_ActiveStationsWidget->chosenDays ()}
        : WantedDaysControl::load (m_settings, "ActiveStations");
      m_liveCQViewWindow->set_wanted_days (shared.on, shared.days);
    }
    connect (m_liveCQViewWindow.data (), &LiveCQViewWindow::station_clicked, this, &MainWindow::liveCQStationClicked);
    connect (m_liveCQViewWindow.data (), &LiveCQViewWindow::wanted_days_changed, this,
             [this] (bool on, QSet<QDate> const& days) {
      if (m_ActiveStationsWidget) {
        m_ActiveStationsWidget->setWantedDays (on, days);
      } else {
        WantedDaysControl::save (m_settings, "ActiveStations", {on, days});
      }
    });
    m_liveCQViewDock->widget ()->layout ()->addWidget (m_liveCQViewWindow.data ());
  }
}

void MainWindow::prepareActiveStations ()
{
  if (!m_ActiveStationsWidget) {
    m_ActiveStationsWidget.reset (new ActiveStations {m_settings, m_config.decoded_text_font (),
                                                      m_activeStationsDock->widget (), m_callRosterModel.get ()});
    m_ActiveStationsWidget->callRoster ()->setWorkspaceActive (false);
    m_ActiveStationsWidget->setBandLookup ([this] (quint64 freq) {
        return m_config.bands ()->find (freq);
      });
    if (!m_heardByMqttShare) m_heardByMqttShare = new HeardByMqttShare {this};
    m_ActiveStationsWidget->setMqttShare (m_heardByMqttShare);
    m_activeStationsDock->widget ()->layout ()->addWidget (m_ActiveStationsWidget.data ());
    connect (m_ActiveStationsWidget.data (), &ActiveStations::callSandP, this, &MainWindow::callSandP2);
    connect (m_ActiveStationsWidget.data (), SIGNAL(queueActiveWindowHound(QString)), this, SLOT(queueActiveWindowHound2(QString)));
    connect (m_ActiveStationsWidget.data (), SIGNAL(activeStationsDisplay()), this, SLOT(ARRL_Digi_Display()));
    connect (m_ActiveStationsWidget.data (), &ActiveStations::wantedDaysEdited, this, [this] {
      if (m_liveCQViewWindow)
        m_liveCQViewWindow->set_wanted_days (m_ActiveStationsWidget->wantedDaysOn (), m_ActiveStationsWidget->chosenDays ());
    });
    connect (m_ActiveStationsWidget.data (), &ActiveStations::callRosterCallRequested,
             this, &MainWindow::callFromRoster);
    auto * roster = m_ActiveStationsWidget->callRoster ();
    roster->setHiddenStationQuery ([this] (QString const& call) { return isStationHidden (call); });
    roster->setHiddenPortableQuery ([this] (QString const& base) { return isStationHiddenPortable (base); });
    roster->setKnownPrefixResolver ([this] (QString const& token) { return isKnownDxccPrefix (token); });
    connect (roster, &CallRosterWidget::hideStationRequested, this, &MainWindow::hideStation);
    connect (roster, &CallRosterWidget::unhideStationRequested, this, &MainWindow::unhideStation);
    connect (roster, &CallRosterWidget::manageFiltersRequested, this, &MainWindow::openDecodeRulesEditor);
  }
  configActiveStations ();
  if (m_specOp == SpecOp::ARRL_DIGI) updateRate ();
  else m_ActiveStationsWidget->setScore(m_score);
  showQ65QsoCount();
}
