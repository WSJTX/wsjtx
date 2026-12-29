// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QEvent>
#include <QSignalBlocker>
#include <QTableView>
#include <QVBoxLayout>

#include "CallRosterWidget.hpp"
#include "DockManager.h"
#include "DockWidget.h"
#include "DockWidgetTab.h"
#include "DockWorkspace.hpp"
#include "FloatingDockContainer.h"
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
                     QString const& group = {}, QPoint offset = {}) {
    auto * host = new QWidget;
    host->setMinimumSize (300, 160);
    auto * layout = new QVBoxLayout {host};
    layout->setContentsMargins (0, 0, 0, 0);
    auto * dock = m_dockWorkspace->addPanel (
        {name, title, ads::LeftDockWidgetArea | ads::RightDockWidgetArea | ads::BottomDockWidgetArea,
         geometry, size, DockWorkspace::FloatingPlacement::ScreenCenter, std::move (save),
         DockWorkspace::EscapePolicy::CloseFloatingPanel, DockWorkspace::TabGroup::Companions, group, offset}, host);
    connect (action, &QAction::triggered, this, [this, dock] (bool open) { setCompanionOpen (dock, open); });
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
}

void MainWindow::updateCompanionActivity ()
{
  if (m_arrangingCompanions) return;
  auto active = [this] (ads::CDockWidget * dock, QAction * action) {
    QSignalBlocker const block {action};
    action->setChecked (!dock->isClosed ());
    return !m_closing && m_dockWorkspace->manager ()->isVisible () && !DockWorkspace::isHidden (dock);
  };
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
      else prepareLiveCQView ();
    }

  if (!activate)
    {
      DockWorkspace::ensureVisible (dock);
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
  }
  configActiveStations ();
  if (m_specOp == SpecOp::ARRL_DIGI) updateRate ();
  else m_ActiveStationsWidget->setScore(m_score);
  showQ65QsoCount();
}
