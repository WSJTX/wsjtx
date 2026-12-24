#include "DockWorkspace.hpp"
#include "WindowGeometryGuard.hpp"

#include <algorithm>

#include <QApplication>
#include <QByteArray>
#include <QChildEvent>
#include <QDropEvent>
#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPointer>
#include <QRect>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSettings>
#include <QSize>
#include <QSplitter>
#include <QXmlStreamReader>

#include "DockAreaTitleBar.h"
#include "DockAreaWidget.h"
#include "DockManager.h"
#include "DockOverlay.h"
#include "DockWidget.h"
#include "DockWidgetTab.h"
#include "FloatingDockContainer.h"


namespace
{
  constexpr auto state_key = "MainWindow/adsState";
  constexpr int state_version = 1;

  ads::CDockOverlayCross * find_overlay_cross (ads::CDockOverlay * overlay)
  {
    if (!overlay || !overlay->parentWidget ()) return nullptr;
    auto const& siblings = overlay->parentWidget ()->children ();
    auto const index = siblings.indexOf (overlay);
    if (index >= 0)
      {
        for (int i = index + 1; i < siblings.size (); ++i)
          {
            if (auto * cross = qobject_cast<ads::CDockOverlayCross *> (siblings.at (i)))
              {
                return cross;
              }
          }
      }
    return nullptr;
  }

  // Qt ADS rebuilds the overlay masks on hover and reads them back on drop.
  // Filter indicator show events synchronously so both use the dragged panel's mask.
  class AllowedAreasGuard final : public QObject
  {
  public:
    explicit AllowedAreasGuard (ads::CDockOverlay * overlay, ads::CDockOverlayCross * cross,
                                ads::CDockOverlay::eMode mode,
                                std::function<ads::DockWidgetAreas ()> allowedAreas, QObject * parent)
      : QObject {parent}
      , m_overlay {overlay}
      , m_cross {cross}
      , m_allowedAreas {std::move (allowedAreas)}
    {
      if (m_overlay)
        {
          m_overlay->installEventFilter (this);
        }
      if (m_cross)
        {
          m_cross->setupOverlayCross (mode);
          m_cross->installEventFilter (this);
          for (auto * child : m_cross->findChildren<QWidget *> (QString {}, Qt::FindDirectChildrenOnly))
            {
              watchIndicator (child);
            }
        }
      clamp (true);
    }

  protected:
    bool eventFilter (QObject * watched, QEvent * event) override
    {
      if (watched == m_cross && event->type () == QEvent::ChildAdded)
        {
          auto const * childEvent = static_cast<QChildEvent *> (event);
          if (auto * widget = qobject_cast<QWidget *> (childEvent->child ()))
            {
              watchIndicator (widget);
            }
        }
      else if (!m_clamping
               && (event->type () == QEvent::Show || event->type () == QEvent::ShowToParent))
        {
          clamp (watched != m_overlay && watched != m_cross);
        }
      return QObject::eventFilter (watched, event);
    }

  private:
    void watchIndicator (QWidget * indicator)
    {
      indicator->installEventFilter (this);
      auto const area = static_cast<ads::DockWidgetArea> (indicator->property ("dockWidgetArea").toInt ());
      if (ads::DockWidgetAreas {ads::OuterDockAreas}.testFlag (area) && area != ads::NoDockWidgetArea)
        {
          // Keep the grid centered when only some indicators are visible.
          auto policy = indicator->sizePolicy ();
          policy.setRetainSizeWhenHidden (true);
          indicator->setSizePolicy (policy);
        }
    }

    void clamp (bool forceCrossReset = false)
    {
      if (!m_overlay || m_clamping) return;
      QScopedValueRollback<bool> const guard {m_clamping, true};
      auto const clamped = m_overlay->allowedAreas () & m_allowedAreas ();
      if (m_overlay->allowedAreas () != clamped)
        {
          m_overlay->setAllowedAreas (clamped);
        }
      else if (forceCrossReset && m_cross)
        {
          m_cross->reset ();
        }
    }

    QPointer<ads::CDockOverlay> m_overlay;
    QPointer<ads::CDockOverlayCross> m_cross;
    std::function<ads::DockWidgetAreas ()> m_allowedAreas;
    bool m_clamping {false};
  };

  class FloatingStyleSync final : public QObject
  {
  public:
    explicit FloatingStyleSync (ads::CDockManager * manager)
      : m_manager {manager}
    {
      if (m_manager) m_manager->installEventFilter (this);
    }

    ~FloatingStyleSync () override
    {
      for (auto const& widget : m_detachedOverlays)
        {
          delete widget.data ();
        }
    }

    void applyTo (QWidget * widget) const
    {
      if (!widget || !m_manager) return;
      auto const sheet = m_manager->styleSheet ();
      if (widget->styleSheet () != sheet)
        {
          widget->setStyleSheet (sheet);
        }
    }

    void detachOverlay (QWidget * overlay)
    {
      if (!overlay) return;
      overlay->setAttribute (Qt::WA_ShowWithoutActivating, true);
      auto const flags = overlay->windowFlags ()
        | Qt::WindowStaysOnTopHint
        | Qt::WindowDoesNotAcceptFocus;
      if (overlay->parentWidget ())
        {
          overlay->setParent (nullptr, flags);
        }
      else if (overlay->windowFlags () != flags)
        {
          overlay->setWindowFlags (flags);
        }
      applyTo (overlay);
      m_detachedOverlays.append (overlay);
    }

  protected:
    bool eventFilter (QObject * watched, QEvent * event) override
    {
      if (watched == m_manager
          && (event->type () == QEvent::StyleChange
              || event->type () == QEvent::PaletteChange
              || event->type () == QEvent::ApplicationPaletteChange))
        {
          for (auto * floating : m_manager->floatingWidgets ())
            {
              applyTo (floating);
            }
          for (auto const& overlay : m_detachedOverlays)
            {
              applyTo (overlay.data ());
            }
        }
      return QObject::eventFilter (watched, event);
    }

  private:
    ads::CDockManager * m_manager {nullptr};
    QList<QPointer<QWidget>> m_detachedOverlays;
  };

  class DockWidget final : public ads::CDockWidget
  {
  public:
    DockWidget (ads::CDockManager * manager, DockWorkspace::PanelSpec spec)
      : ads::CDockWidget {manager, spec.title}
      , spec {std::move (spec)}
    {
      setObjectName (this->spec.objectName);
      connect (this, &ads::CDockWidget::topLevelChanged, this, &DockWidget::updateTitle);
    }

    void saveSettings () const
    {
      if (widget () && spec.saveSettings) spec.saveSettings ();
    }

    void updateTitle ()
    {
      auto const appName = QApplication::applicationName ();
      bool const floatingTitle = isFloating () || (isClosed () && isInFloatingContainer ());
      setWindowTitle (floatingTitle && !appName.isEmpty ()
                      ? appName + QStringLiteral (" - ") + spec.title
                      : spec.title);
    }

    DockWorkspace::PanelSpec const spec;

  protected:
    bool event (QEvent * event) override
    {
      bool const handled = ads::CDockWidget::event (event);
      if (event->type () == QEvent::ParentChange) updateTitle ();
      return handled;
    }

    void keyPressEvent (QKeyEvent * event) override
    {
      if (spec.escapePolicy == DockWorkspace::EscapePolicy::CloseFloatingPanel
          && isFloating () && event->matches (QKeySequence::Cancel))
        {
          closeDockWidget ();
          return;
        }
      ads::CDockWidget::keyPressEvent (event);
    }
  };

  ads::DockWidgetAreas restored_edges (ads::CDockAreaWidget * area, ads::CDockContainerWidget * container)
  {
    if (area->dockWidgetsCount () != 1) return ads::NoDockWidgetArea;

    // ADS saves the split tree without the original drop target. A panel
    // between siblings may have reached the same position from either side.
    ads::DockWidgetAreas edges;
    for (QWidget * branch = area; branch && branch != container; branch = branch->parentWidget ())
      {
        auto * splitter = qobject_cast<QSplitter *> (branch->parentWidget ());
        if (!splitter || splitter->count () < 2) continue;

        auto const index = splitter->indexOf (branch);
        bool const horizontal = splitter->orientation () == Qt::Horizontal;
        if (index + 1 < splitter->count ()) edges |= horizontal ? ads::LeftDockWidgetArea : ads::TopDockWidgetArea;
        if (index > 0) edges |= horizontal ? ads::RightDockWidgetArea : ads::BottomDockWidgetArea;
      }
    return edges;
  }

  bool has_own_floating_window (ads::CDockWidget const * dock)
  {
    auto * floating = dock->floatingDockContainer ();
    return floating && floating->dockWidgets ().size () == 1;
  }

  void apply_default_floating_geometry (QMainWindow& mainWindow, ads::CFloatingDockContainer * floating,
                                        DockWorkspace::PanelSpec const& spec)
  {
    if (!floating
        || (floating->windowState () & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
      return;

    floating->resize (spec.floatingSize);
    auto * screen = mainWindow.screen () ? mainWindow.screen ()
      : QGuiApplication::primaryScreen ();
    if (!screen) return;

    auto const available = screen->availableGeometry ();
    if (!available.isValid ()) return;

    auto const frame = floating->frameGeometry ();
    auto const size = frame.size ().boundedTo (available.size ());
    auto position = available.topLeft ()
      + QPoint {(available.width () - size.width ()) / 2, (available.height () - size.height ()) / 2};
    if (spec.floatingPlacement == DockWorkspace::FloatingPlacement::BesideMainWindow
        && mainWindow.width () > 0 && mainWindow.height () > 0)
      {
        auto const host = mainWindow.frameGeometry ();
        position.setX (host.left ());
        if (host.top () - size.height () >= available.top ())
          {
            position.setY (host.top () - size.height ());
          }
        else if (host.bottom () + size.height () <= available.bottom ())
          {
            position.setY (host.bottom () + 1);
          }
        else
          {
            position.setY (host.top ());
          }
      }
    floating->move (floating->pos () + position - frame.topLeft ());
    WindowGeometryGuard::fitOnScreen (*floating, *screen);
  }

  QByteArray saved_floating_geometry (QByteArray const& state, QString const& dockName)
  {
    // Qt-ADS stores QWidget geometry as hex inside the floating container.
    QXmlStreamReader xml {state.startsWith ("<?xml") ? state : qUncompress (state)};
    if (!xml.readNextStartElement ()) return {};
    while (xml.readNextStartElement ())
      {
        if (xml.name () != QLatin1String ("Container")
            || xml.attributes ().value (QLatin1String ("Floating")) != QLatin1String ("1"))
          {
            xml.skipCurrentElement ();
            continue;
          }
        if (!xml.readNextStartElement () || xml.name () != QLatin1String ("Geometry")) return {};
        auto const geometry = QByteArray::fromHex (xml.readElementText ().toLatin1 ());
        while (!xml.atEnd ())
          {
            xml.readNext ();
            if (xml.isEndElement () && xml.name () == QLatin1String ("Container")) break;
            if (xml.isStartElement () && xml.name () == QLatin1String ("Widget")
                && xml.attributes ().value (QLatin1String ("Name")) == dockName)
              return geometry;
          }
      }
    return {};
  }

  void float_panel (DockWidget * dock)
  {
    if (dock->isClosed ()) dock->toggleView (true);
    if (!dock->isFloating ()) dock->setFloating ();
  }
}

class DockWorkspace::Manager final : public ads::CDockManager
{
public:
  explicit Manager (QMainWindow * window)
    : ads::CDockManager {window}
    , m_dragFilter {this}
  {
    qApp->installEventFilter (&m_dragFilter);
  }

  using ads::CDockManager::containerOverlay;
  using ads::CDockManager::dockAreaOverlay;

  QList<DockWidget *> panels;
  bool restoringLayout {false};

  ads::DockWidgetAreas dragAreas ()
  {
    // Native title-bar drags can update the overlays before Qt delivers a mouse event.
    for (auto * floating : floatingWidgets ())
      {
        if (floating->isDraggingActive ()) m_dragSource = floating;
      }

    if (auto * tab = qobject_cast<ads::CDockWidgetTab *> (m_dragSource.data ()))
      {
        return areasFor ({tab->dockWidget ()});
      }
    if (auto * titleBar = qobject_cast<ads::CDockAreaTitleBar *> (m_dragSource.data ()))
      {
        return areasFor (titleBar->dockAreaWidget ()->dockWidgets ());
      }
    if (auto * floating = qobject_cast<ads::CFloatingDockContainer *> (m_dragSource.data ()))
      {
        return areasFor (floating->dockWidgets ());
      }
    if (panels.size () == 1) return panels.front ()->spec.allowedAreas;
    return ads::NoDockWidgetArea;
  }

private:
  class DragSourceFilter final : public QObject
  {
  public:
    explicit DragSourceFilter (Manager * manager)
      : m_manager {manager}
    {
    }

  protected:
    bool eventFilter (QObject * watched, QEvent * event) override
    {
      if (event->type () == QEvent::MouseButtonPress
          && static_cast<QMouseEvent *> (event)->button () == Qt::LeftButton)
        {
          m_manager->selectDragSource (qobject_cast<QWidget *> (watched));
        }
      else if (event->type () == QEvent::DragEnter || event->type () == QEvent::DragMove)
        {
          // On Wayland Qt carries the source widget through the platform drag.
          auto * target = qobject_cast<ads::CDockContainerWidget *> (watched);
          if (target && target->dockManager () == m_manager)
            {
              m_manager->selectDragSource (qobject_cast<QWidget *> (static_cast<QDropEvent *> (event)->source ()));
            }
        }
      return false;
    }

  private:
    Manager * m_manager;
  };

  void selectDragSource (QWidget * widget)
  {
    for (auto * parent = widget; parent; parent = parent->parentWidget ())
      {
        if (auto * tab = qobject_cast<ads::CDockWidgetTab *> (parent);
            tab && tab->dockWidget ()->dockManager () == this)
          {
            m_dragSource = tab;
            return;
          }
        if (auto * titleBar = qobject_cast<ads::CDockAreaTitleBar *> (parent);
            titleBar && titleBar->dockAreaWidget ()->dockManager () == this)
          {
            m_dragSource = titleBar;
            return;
          }
        if (auto * floating = qobject_cast<ads::CFloatingDockContainer *> (parent);
            floating && floating->dockContainer ()->dockManager () == this)
          {
            m_dragSource = floating;
            return;
          }
      }
    m_dragSource.clear ();
  }

  ads::DockWidgetAreas areasFor (QList<ads::CDockWidget *> const& docks) const
  {
    ads::DockWidgetAreas areas = ads::OuterDockAreas;
    for (auto * dock : docks)
      {
        auto * panel = dynamic_cast<DockWidget *> (dock);
        areas &= panel ? panel->spec.allowedAreas : ads::NoDockWidgetArea;
      }
    return docks.isEmpty () ? ads::NoDockWidgetArea : areas;
  }

  QPointer<QWidget> m_dragSource;
  DragSourceFilter m_dragFilter;
};

DockWorkspace::DockWorkspace (QMainWindow& mainWindow)
  : m_mainWindow {mainWindow}
{
  ads::CDockManager::setConfigFlag (ads::CDockManager::OpaqueSplitterResize, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::FloatingContainerHasWidgetTitle, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaHasTabsMenuButton, false);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaHideDisabledButtons, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DoubleClickUndocksWidget, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::FocusHighlighting, false);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DragPreviewIsDynamic, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DragPreviewShowsContentPixmap, true);

  auto * centralContent = mainWindow.takeCentralWidget ();
  auto * manager = m_manager = new Manager {&mainWindow};
  auto dragAreas = [manager] { return manager->dragAreas (); };
  manager->setColorSchemeMode (ads::CDockManager::ColorSchemeMode::FollowPalette);
  auto * styleSync = new FloatingStyleSync {manager};
  if (auto * overlay = manager->containerOverlay ())
    {
      new AllowedAreasGuard {overlay, find_overlay_cross (overlay),
                             ads::CDockOverlay::ModeContainerOverlay, dragAreas, manager};
    }
  if (auto * overlay = manager->dockAreaOverlay ())
    {
      new AllowedAreasGuard {overlay, find_overlay_cross (overlay),
                             ads::CDockOverlay::ModeDockAreaOverlay, dragAreas, manager};
    }
#ifdef Q_OS_WIN
  // On Windows, showing an overlay Qt::Tool window owned by MainWindow raises
  // MainWindow above unowned floating containers mid-drag. Detach the drop
  // overlays (crosses first so teardown destroys them before their overlay)
  // as non-activating stays-on-top windows so dragging stays smoothly on top.
  for (auto * cross : manager->findChildren<ads::CDockOverlayCross *> ())
    {
      styleSync->detachOverlay (cross);
    }
  for (auto * overlay : manager->findChildren<ads::CDockOverlay *> ())
    {
      styleSync->detachOverlay (overlay);
    }
#endif

  QObject::connect (manager, &ads::CDockManager::floatingWidgetCreated, manager,
                    [styleSync] (ads::CFloatingDockContainer * floating) {
                      if (!floating) return;
                      // Detach floating containers from MainWindow's widget parent
                      // chain before first show so they behave as peer top-level
                      // windows (allowing MainWindow to rise in front on Windows
                      // and macOS) instead of owned always-on-top tool windows.
                      // CDockManager still tracks and deletes registered floating
                      // containers in its destructor.
                      auto const flags = floating->windowFlags () | Qt::WindowMinimizeButtonHint;
                      if (floating->parentWidget ())
                        {
                          floating->setParent (nullptr, flags);
                        }
                      else if (floating->windowFlags () != flags)
                        {
                          floating->setWindowFlags (flags);
                        }
                      styleSync->applyTo (floating);
                    });

  QObject::connect (manager, &ads::CDockManager::dockAreaCreated, manager,
                    [] (ads::CDockAreaWidget * area) {
                      // ADS also accepts tab drops directly over the title bar.
                      area->setAllowedAreas (ads::OuterDockAreas);
                    });
  if (centralContent)
    {
      auto * centralDock = new ads::CDockWidget {manager, QStringLiteral ("MainWindowCentral")};
      centralDock->setObjectName (QStringLiteral ("mainWindowCentral"));
      centralDock->setWidget (centralContent, ads::CDockWidget::ForceNoScrollArea);
      manager->setCentralWidget (centralDock);
    }
}

ads::CDockWidget * DockWorkspace::addPanel (PanelSpec spec, QWidget * content)
{
  Q_ASSERT (!spec.objectName.isEmpty () && !m_manager->findDockWidget (spec.objectName));
  Q_ASSERT ((spec.allowedAreas & ads::OuterDockAreas) == spec.allowedAreas);
  auto * dock = new DockWidget {m_manager, std::move (spec)};
  m_manager->panels.append (dock);
  dock->setWidget (content, ads::CDockWidget::ForceNoScrollArea);
  dock->setFeature (ads::CDockWidget::DockWidgetClosable, true);
  dock->setFeature (ads::CDockWidget::DockWidgetMovable, true);
  dock->setFeature (ads::CDockWidget::DockWidgetFloatable, true);
  dock->setFeature (ads::CDockWidget::DockWidgetDeleteOnClose, false);
  dock->setFeature (ads::CDockWidget::DockWidgetPinnable, false);
  m_manager->addDockWidgetFloating (dock);
  dock->toggleView (false);
  QObject::connect (dock, &ads::CDockWidget::closed, m_manager, [manager = m_manager, dock] {
    if (!manager->restoringLayout) dock->saveSettings ();
  });
  dock->updateTitle ();
  return dock;
}

ads::CDockManager * DockWorkspace::manager () const
{
  return m_manager;
}

void DockWorkspace::saveLayout (QSettings& settings) const
{
  settings.setValue (state_key, m_manager->saveState (state_version));
}

void DockWorkspace::savePanelSettings () const
{
  for (auto * dock : m_manager->panels) dock->saveSettings ();
}

bool DockWorkspace::restoreLayout (QSettings const& settings)
{
  QScopedValueRollback<bool> const restoring {m_manager->restoringLayout, true};
  auto const state = settings.value (state_key).toByteArray ();
  bool const restored = !state.isEmpty () && m_manager->restoreState (state, state_version);
  // ADS restores visibility with placement. Mode setup decides which panels to show.
  bool allRestored = restored;
  for (auto * dock : m_manager->panels)
    {
      auto * area = dock->dockAreaWidget ();
      bool const valid = area && !dock->isAutoHide ()
        && (has_own_floating_window (dock)
            || bool (restored_edges (area, dock->dockContainer ()) & dock->spec.allowedAreas));
      if (!restored || !valid)
        {
          allRestored = false;
          if (!has_own_floating_window (dock)) float_panel (dock);
          if (auto * floating = dock->floatingDockContainer ())
            {
              auto const legacy = dock->spec.legacyGeometryKey.isEmpty () ? QByteArray {}
                : settings.value (dock->spec.legacyGeometryKey).toByteArray ();
              if (!WindowGeometryGuard::restore (*floating, legacy))
                {
                  apply_default_floating_geometry (m_mainWindow, floating, dock->spec);
                }
            }
        }
      else if (auto * floating = dock->floatingDockContainer ())
        {
          auto const geometry = saved_floating_geometry (state, dock->objectName ());
          if (!WindowGeometryGuard::restore (*floating, geometry))
            WindowGeometryGuard::ensureReachable (*floating);
        }
      hide (dock);
      dock->updateTitle ();
    }

  // ADS reads target area masks from the saved layout, including older layouts.
  for (auto * container : m_manager->dockContainers ())
    {
      for (int i = 0; i < container->dockAreaCount (); ++i)
        {
          container->dockArea (i)->setAllowedAreas (ads::OuterDockAreas);
        }
    }
  return allRestored;
}

void DockWorkspace::ensureVisible (ads::CDockWidget * dock)
{
  if (!dock) return;
  if (dock->isClosed ())
    {
      dock->toggleView (true);
    }
  if (auto * floating = dock->floatingDockContainer ())
    {
      // Qt-ADS showNormal() on Linux ignores windows that are only minimized.
      if (floating->isMinimized ())
        {
          floating->setWindowState (floating->windowState () & ~Qt::WindowMinimized);
        }
      // Changing window flags can hide the floating host while its dock stays open.
      if (floating->isHidden ())
        {
          floating->show ();
        }
    }
}

void DockWorkspace::activate (ads::CDockWidget * dock)
{
  if (!dock) return;
  ensureVisible (dock);
  dock->raise ();
  if (auto * floating = dock->floatingDockContainer ())
    {
      floating->raise ();
      floating->activateWindow ();
    }
}

void DockWorkspace::hide (ads::CDockWidget * dock)
{
  if (!dock) return;
  if (!dock->isClosed ())
    {
      dock->toggleView (false);
    }
}

bool DockWorkspace::isHidden (ads::CDockWidget const * dock)
{
  if (!dock || dock->isClosed ()) return true;
  if (auto * floating = dock->floatingDockContainer ())
    {
      return floating->isHidden ();
    }
  return false;
}

void DockWorkspace::hideFloatingWindows ()
{
  for (auto * floating : m_manager->floatingWidgets ()) floating->hide ();
}

void DockWorkspace::resetLayout ()
{
  for (auto * dock : m_manager->panels)
    {
      float_panel (dock);
      apply_default_floating_geometry (m_mainWindow, dock->floatingDockContainer (), dock->spec);
      activate (dock);
      dock->updateTitle ();
    }
}
