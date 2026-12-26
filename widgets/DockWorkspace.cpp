#include "DockWorkspace.hpp"
#include "WindowGeometryGuard.hpp"

#include <algorithm>

#include <QApplication>
#include <QByteArray>
#include <QChildEvent>
#include <QDropEvent>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLayout>
#include <QList>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPointer>
#include <QRect>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QSplitter>
#include <QStyle>
#include <QTimer>
#include <QWindow>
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
      : QObject {manager}
      , m_manager {manager}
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

  class ContentHeightDock : public ads::CDockWidget
  {
  public:
    using ads::CDockWidget::CDockWidget;

  protected:
    bool event (QEvent * event) override
    {
      auto const handled = ads::CDockWidget::event (event);
      // ADS caches the hint when the dock is added, before mode selection
      // hides unused rows. Keep enough height for the current controls.
      if ((event->type () == QEvent::Show || event->type () == QEvent::LayoutRequest || event->type () == QEvent::Resize)
          && isVisible () && dockAreaWidget () && widget () && !isInFloatingContainer ())
        {
          auto * area = dockAreaWidget ();
          auto const titleHeight = area->titleBar ()->isVisible () ? area->titleBar ()->minimumSizeHint ().height () : 0;
          int height = qMax (widget ()->minimumHeight (), widget ()->minimumSizeHint ().height ()) + titleHeight;
          if (auto * layout = area->layout (); layout && layout->hasHeightForWidth ())
            {
              auto const margins = area->contentsMargins ();
              auto const contentHeight = layout->minimumHeightForWidth (area->contentsRect ().width ());
              height = qMax (height, contentHeight + margins.top () + margins.bottom ());
            }
          if (area->minimumHeight () != height) area->setMinimumHeight (height);
        }
      return handled;
    }
  };

  bool has_own_floating_window (ads::CDockWidget const * dock);

  void update_floating_bounds (ads::CFloatingDockContainer * floating);

  class DockWidget final : public ContentHeightDock
  {
  public:
    DockWidget (ads::CDockManager * manager, DockWorkspace::PanelSpec spec)
      : ContentHeightDock {manager, spec.title}
      , spec {std::move (spec)}
    {
      setObjectName (this->spec.objectName);
      if (this->spec.tabGroup != DockWorkspace::TabGroup::None)
        {
          // ADS uses palette(light) for inactive labels, a dark shade in our night themes.
          tabWidget ()->setStyleSheet (QStringLiteral (
            "#dockWidgetTabLabel { color: palette(text); }"
            "ads--CDockWidgetTab { border-bottom: 2px solid transparent; }"
            "ads--CDockWidgetTab[activeTab=\"true\"] { border-bottom-color: palette(highlight); }"));
        }
      connect (this, &ads::CDockWidget::topLevelChanged, this, &DockWidget::updateTitle);
    }

    void saveSettings () const
    {
      if (widget () && spec.saveSettings) spec.saveSettings ();
    }

    void saveFloatingGeometry (QSettings& settings) const
    {
      if (standalone && has_own_floating_window (this))
        settings.setValue (spec.legacyGeometryKey, floatingDockContainer ()->saveGeometry ());
    }

    void updateTitle ()
    {
      auto const appName = QApplication::applicationName ();
      auto * floating = floatingDockContainer ();
      bool const floatingTitle = floating && floating->dockWidgets ().size () == 1;
      if (floatingTitle && !appName.isEmpty ())
        setWindowTitle (appName + QStringLiteral (" - ") + spec.title);
      else
        setWindowTitle (floatingTitle || spec.tabTitle.isEmpty () ? spec.title : spec.tabTitle);
    }

    DockWorkspace::PanelSpec const spec;
    bool standalone {false};
    bool keepAboveMainWindow {false};
    std::function<void ()> onParentChanged {};

  protected:
    bool event (QEvent * event) override
    {
      bool const handled = ContentHeightDock::event (event);
      if (event->type () == QEvent::ParentChange)
        {
          updateTitle ();
          if (onParentChanged) onParentChanged ();
        }
      if ((event->type () == QEvent::Show || event->type () == QEvent::LayoutRequest)
          && isVisible () && standalone && isInFloatingContainer ())
        update_floating_bounds (floatingDockContainer ());
      if (event->type () == QEvent::Show && isInFloatingContainer () && isCurrentTab ())
        {
          auto * floating = floatingDockContainer ();
          if (floating->dockContainer ()->dockAreaCount () == 1 && floating->windowTitle () != windowTitle ())
            {
              // After restore ADS can miss the selection change. Its title
              // handler updates both native and custom floating title bars.
              QEvent title {QEvent::WindowTitleChange};
              ContentHeightDock::event (&title);
            }
        }
      return handled;
    }

    void keyPressEvent (QKeyEvent * event) override
    {
      if (spec.escapePolicy == DockWorkspace::EscapePolicy::CloseFloatingPanel
          && isInFloatingContainer () && event->matches (QKeySequence::Cancel))
        {
          closeDockWidget ();
          return;
        }
      ads::CDockWidget::keyPressEvent (event);
    }
  };

  void update_floating_bounds (ads::CFloatingDockContainer * floating)
  {
    auto const docks = floating->dockWidgets ();
    QSize maximum {QWIDGETSIZE_MAX, QWIDGETSIZE_MAX};
    for (auto * item : docks)
      {
        auto * dock = dynamic_cast<DockWidget *> (item);
        if (!dock || !dock->standalone || !dock->isVisible () || !dock->dockAreaWidget ()) continue;
        auto * area = dock->dockAreaWidget ();
        auto * content = dock->widget ();
        // ADS caches the content hint on insertion, before the graph changes
        // its plot height. Include styled borders without sampling a resize in progress.
        QMargins areaMargins;
        for (QWidget * parent = dock; parent; parent = parent == area ? nullptr : parent->parentWidget ())
          areaMargins += parent->contentsMargins ();
        QSize areaExtra {areaMargins.left () + areaMargins.right (),
                         areaMargins.top () + areaMargins.bottom ()};
        if (area->titleBar ()->isVisible ()) areaExtra.rheight () += area->titleBar ()->minimumSizeHint ().height ();
        auto const minimum = content->minimumSizeHint () + areaExtra;
        if (area->minimumSize () != minimum) area->setMinimumSize (minimum);
        if (docks.size () == 1)
          {
            QMargins outerMargins;
            for (QWidget * parent = area->parentWidget (); parent;
                 parent = parent == floating ? nullptr : parent->parentWidget ())
              outerMargins += parent->contentsMargins ();
            QSize outerExtra {outerMargins.left () + outerMargins.right (),
                              outerMargins.top () + outerMargins.bottom ()};
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
            int const frame = floating->style ()->pixelMetric (QStyle::PM_DockWidgetFrameWidth, nullptr, floating);
            outerExtra += QSize {2 * frame, 2 * frame};
            if (auto * titleBar = floating->titleBarWidget (); titleBar && titleBar->isVisible ())
              outerExtra.rheight () += titleBar->sizeHint ().height ();
#endif
            maximum = (content->maximumSize () + areaExtra + outerExtra).boundedTo (maximum);
          }
      }
    if (floating->maximumSize () != maximum) floating->setMaximumSize (maximum);
    if (auto * layout = floating->layout ()) layout->activate ();
  }

  using TabGroup = DockWorkspace::TabGroup;

  TabGroup tab_group (QList<ads::CDockWidget *> const& docks)
  {
    auto const * first = docks.isEmpty () ? nullptr : dynamic_cast<DockWidget *> (docks.front ());
    if (!first) return TabGroup::None;
    auto const group = first->spec.tabGroup;
    for (auto * dock : docks)
      {
        auto const * panel = dynamic_cast<DockWidget *> (dock);
        if (!panel || panel->spec.tabGroup != group) return TabGroup::None;
      }
    return group;
  }

  ads::DockWidgetAreas restored_edges (ads::CDockAreaWidget * area, ads::CDockContainerWidget * container)
  {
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
    floating->move (floating->pos () + position + spec.floatingOffset - frame.topLeft ());
    WindowGeometryGuard::fitOnScreen (*floating, *screen);
  }

  // ADS accepts repeated widget IDs and an absent central widget. Check these
  // before it reparents any widgets, and collect geometry once per container.
  bool read_layout (QByteArray const& state, ads::CDockWidget * central,
                    QHash<QString, QByteArray>& geometries)
  {
    QXmlStreamReader xml {state.startsWith ("<?xml") ? state : qUncompress (state)};
    QSet<QString> names;
    bool haveContainer = false;
    bool floating = false;
    QByteArray geometry;
    while (!xml.atEnd ())
      {
        xml.readNext ();
        if (!xml.isStartElement ()) continue;
        auto const attributes = xml.attributes ();
        if (xml.name () == QLatin1String ("Container"))
          {
            floating = attributes.value (QLatin1String ("Floating")) == QLatin1String ("1");
            if (floating != haveContainer) return false;
            haveContainer = true;
            geometry.clear ();
          }
        else if (xml.name () == QLatin1String ("Geometry"))
          {
            geometry = QByteArray::fromHex (xml.readElementText ().toLatin1 ());
          }
        else if (xml.name () == QLatin1String ("Widget"))
          {
            auto const name = attributes.value (QLatin1String ("Name")).toString ();
            if (names.contains (name)) return false;
            names.insert (name);
            if (central && name == central->objectName ()
                && (floating || attributes.value (QLatin1String ("Closed")) != QLatin1String ("0")))
              return false;
            if (floating) geometries.insert (name, geometry);
          }
      }
    return !xml.hasError () && haveContainer && (!central || names.contains (central->objectName ()));
  }

  bool valid_placement (DockWidget * dock)
  {
    auto * area = dock->dockAreaWidget ();
    if (!area || dock->isAutoHide ()) return false;
    if (area->dockWidgetsCount () > 1 && tab_group (area->dockWidgets ()) == TabGroup::None)
      return false;

    // In a floating split the original panel is an anchor with no required edge.
    return dock->isInFloatingContainer ()
      || bool (restored_edges (area, dock->dockContainer ()) & dock->spec.allowedAreas);
  }

  void float_panel (DockWidget * dock)
  {
    if (!has_own_floating_window (dock))
      dock->dockManager ()->addDockWidgetFloating (dock);
  }

  bool wants_floating_owner (ads::CFloatingDockContainer const * floating)
  {
    if (!floating) return false;
    auto const docks = floating->dockWidgets ();
    for (auto * item : docks)
      {
        auto const * dock = dynamic_cast<DockWidget const *> (item);
        if (dock && dock->keepAboveMainWindow && (!dock->isClosed () || docks.size () == 1))
          return true;
      }
    return false;
  }

  void update_floating_owner (QMainWindow& mainWindow, ads::CDockManager * manager,
                              ads::CFloatingDockContainer * floating)
  {
    if (!floating) return;
    bool const keepAbove = wants_floating_owner (floating);
    QWidget * const targetParent = keepAbove ? static_cast<QWidget *> (manager) : nullptr;
    auto flags = floating->windowFlags ();
    if (keepAbove)
      {
#ifdef Q_OS_MACOS
        // Cocoa keeps owned windows above their parent when they are Dialog
        // windows without hiding on deactivation or rising above other apps.
        flags = (flags & ~Qt::WindowType_Mask) | Qt::Dialog;
#endif
        flags &= ~Qt::WindowMinimizeButtonHint;
      }
    else
      {
#ifdef Q_OS_MACOS
        flags = (flags & ~Qt::WindowType_Mask) | Qt::Window;
#endif
        flags |= Qt::WindowMinimizeButtonHint;
      }

    if (floating->parentWidget () != targetParent || floating->windowFlags () != flags)
      {
        bool const wasVisible = floating->isVisible ();
        bool const wasActive = floating->isActiveWindow ();
        auto const geometry = floating->geometry ();
        auto const state = floating->windowState ();
        floating->setParent (targetParent, flags);
        if (auto * handle = floating->windowHandle ())
          handle->setTransientParent (keepAbove ? mainWindow.windowHandle () : nullptr);
        if (geometry.isValid () && !geometry.isEmpty ()) floating->setGeometry (geometry);
        if (wasVisible)
          {
            if (state & Qt::WindowMaximized) floating->showMaximized ();
            else floating->show ();
            if (wasActive)
              {
                floating->raise ();
                floating->activateWindow ();
              }
          }
      }
    else if (auto * handle = floating->windowHandle ())
      {
        auto * desiredTransient = keepAbove ? mainWindow.windowHandle () : nullptr;
        if (handle->transientParent () != desiredTransient)
          handle->setTransientParent (desiredTransient);
      }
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
  QList<DockWidget *> selectedTabs;

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  bool eventFilter (QObject * watched, QEvent * event) override
  {
    // Outside xcb/Wayland (e.g. headless offscreen tests), Qt-ADS's stays-on-top
    // emulation calls setWindowFlag() without re-showing, hiding every floating window.
    if ((event->type () == QEvent::WindowActivate || event->type () == QEvent::WindowDeactivate)
        && QGuiApplication::platformName () != QLatin1String ("xcb"))
      return false;
    return ads::CDockManager::eventFilter (watched, event);
  }
#endif

  void setDragSource (QWidget * source)
  {
    m_dragSource = source;
    auto const group = tab_group (draggedDocks ());
    // ADS accepts drops on a title bar from the area's own mask, even when
    // the overlay center is disabled. Include closed tabs in the policy.
    for (auto * container : dockContainers ())
      {
        for (int i = 0; i < container->dockAreaCount (); ++i)
          {
            auto * area = container->dockArea (i);
            bool const compatible = group != TabGroup::None && group == tab_group (area->dockWidgets ());
            area->setAllowedAreas (compatible ? ads::AllDockAreas : ads::OuterDockAreas);
          }
      }
  }

  ads::DockWidgetAreas dragAreas ()
  {
    // Native title-bar drags can update the overlays before Qt delivers a mouse event.
    for (auto * floating : floatingWidgets ())
      {
        if (floating->isDraggingActive () && m_dragSource != floating) setDragSource (floating);
      }
    auto const docks = draggedDocks ();
    if (docks.isEmpty () && panels.size () == 1) return panels.front ()->spec.allowedAreas;
    ads::DockWidgetAreas areas = ads::OuterDockAreas;
    for (auto * dock : docks)
      {
        auto * panel = dynamic_cast<DockWidget *> (dock);
        areas &= panel ? panel->spec.allowedAreas : ads::NoDockWidgetArea;
      }
    if (tab_group (docks) != TabGroup::None) areas |= ads::CenterDockWidgetArea;
    return docks.isEmpty () ? ads::NoDockWidgetArea : areas;
  }

private:
  QList<ads::CDockWidget *> draggedDocks () const
  {
    if (auto * tab = qobject_cast<ads::CDockWidgetTab *> (m_dragSource.data ()))
      {
        return {tab->dockWidget ()};
      }
    if (auto * titleBar = qobject_cast<ads::CDockAreaTitleBar *> (m_dragSource.data ()))
      {
        return titleBar->dockAreaWidget ()->dockWidgets ();
      }
    if (auto * floating = qobject_cast<ads::CFloatingDockContainer *> (m_dragSource.data ()))
      {
        return floating->dockWidgets ();
      }
    return {};
  }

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
      if ((event->type () == QEvent::MouseButtonPress || event->type () == QEvent::NonClientAreaMouseButtonPress)
          && static_cast<QMouseEvent *> (event)->button () == Qt::LeftButton)
        {
          m_manager->selectDragSource (qobject_cast<QWidget *> (watched));
        }
      else if (m_manager->m_dragSource
               && (event->type () == QEvent::MouseButtonRelease || event->type () == QEvent::NonClientAreaMouseButtonRelease
                   || event->type () == QEvent::Drop
                   || (event->type () == QEvent::Hide && watched == m_manager->containerOverlay ())
                   || (event->type () == QEvent::KeyPress && static_cast<QKeyEvent *> (event)->key () == Qt::Key_Escape)))
        {
          // ADS processes queued events between resizing the floating window
          // and committing the drop. Keep the target mask until the overlays close.
          QTimer::singleShot (0, m_manager, [manager = m_manager, source = m_manager->m_dragSource] {
            if (manager->m_dragSource == source && !(QApplication::mouseButtons () & Qt::LeftButton)
                && !manager->containerOverlay ()->isVisible () && !manager->dockAreaOverlay ()->isVisible ())
              manager->setDragSource (nullptr);
          });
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
            setDragSource (tab);
            return;
          }
        if (auto * titleBar = qobject_cast<ads::CDockAreaTitleBar *> (parent);
            titleBar && titleBar->dockAreaWidget ()->dockManager () == this)
          {
            setDragSource (titleBar);
            return;
          }
        if (auto * floating = qobject_cast<ads::CFloatingDockContainer *> (parent);
            floating && floating->dockContainer ()->dockManager () == this)
          {
            setDragSource (floating);
            return;
          }
      }
    setDragSource (nullptr);
  }

  QPointer<QWidget> m_dragSource;
  DragSourceFilter m_dragFilter;
};

DockWorkspace::DockWorkspace (QMainWindow& mainWindow)
  : m_mainWindow {mainWindow}
{
  ads::CDockManager::setConfigFlag (ads::CDockManager::OpaqueSplitterResize, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::FloatingContainerHasWidgetTitle, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaHasTabsMenuButton, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaDynamicTabsMenuButtonVisibility, true);
  ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaHasCloseButton, false);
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
                    [&mainWindow, manager, styleSync] (ads::CFloatingDockContainer * floating) {
                      if (!floating) return;
                      // Detach floating containers from MainWindow's widget parent
                      // chain before first show so they behave as peer top-level
                      // windows (allowing MainWindow to rise in front on Windows
                      // and macOS) unless a hosted panel opts in to staying above
                      // MainWindow. CDockManager still tracks and deletes
                      // registered floating containers in its destructor.
                      update_floating_owner (mainWindow, manager, floating);
                      styleSync->applyTo (floating);
                      auto * container = floating->dockContainer ();
                      auto update = [&mainWindow, manager, floating] {
                        update_floating_bounds (floating);
                        update_floating_owner (mainWindow, manager, floating);
                      };
                      QObject::connect (container, &ads::CDockContainerWidget::dockAreasAdded, floating, update);
                      QObject::connect (container, &ads::CDockContainerWidget::dockAreasRemoved, floating, update);
                    });

  QObject::connect (manager, &ads::CDockManager::dockAreaCreated, manager,
                    [] (ads::CDockAreaWidget * area) {
                      // ADS also accepts tab drops directly over the title bar.
                      area->setAllowedAreas (ads::OuterDockAreas);
                    });
  if (centralContent)
    {
      auto * centralDock = new ContentHeightDock {manager, QStringLiteral ("MainWindowCentral")};
      centralDock->setObjectName (QStringLiteral ("mainWindowCentral"));
      centralDock->setWidget (centralContent, ads::CDockWidget::ForceNoScrollArea);
      // The original window minimum belongs to the operating controls. A
      // side dock needs additional room even at the smallest window size.
      centralDock->setMinimumSize (mainWindow.minimumSize ().expandedTo (centralDock->minimumSizeHint ()));
      centralDock->setMinimumSizeHintMode (ads::CDockWidget::MinimumSizeHintFromDockWidgetMinimumSize);
      mainWindow.setMinimumSize (0, 0);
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
  if (dock->spec.tabGroup == TabGroup::Companions)
    dock->setMinimumSizeHintMode (ads::CDockWidget::MinimumSizeHintFromContentMinimumSize);
  dock->setFeature (ads::CDockWidget::DockWidgetClosable, true);
  dock->setFeature (ads::CDockWidget::DockWidgetMovable, true);
  dock->setFeature (ads::CDockWidget::DockWidgetFloatable, true);
  dock->setFeature (ads::CDockWidget::DockWidgetDeleteOnClose, false);
  dock->setFeature (ads::CDockWidget::DockWidgetPinnable, false);
  m_manager->addDockWidgetFloating (dock);
  dock->toggleView (false);
  auto syncOwners = [this] {
    for (auto * floating : m_manager->floatingWidgets ())
      update_floating_owner (m_mainWindow, m_manager, floating);
  };
  dock->onParentChanged = [dock, syncOwners] {
    if (dock->keepAboveMainWindow) syncOwners ();
  };
  QObject::connect (dock, &ads::CDockWidget::viewToggled, m_manager, [dock, syncOwners] {
    if (dock->keepAboveMainWindow) syncOwners ();
  });
  QObject::connect (dock, &ads::CDockWidget::closed, m_manager, [manager = m_manager, dock] {
    if (!manager->restoringLayout) dock->saveSettings ();
  });
  dock->updateTitle ();
  return dock;
}

ads::CDockWidget * DockWorkspace::addStandalonePanel (PanelSpec spec, QWidget * content, QSettings& settings)
{
  auto * dock = static_cast<DockWidget *> (addPanel (std::move (spec), content));
  dock->standalone = true;
  QObject::connect (dock, &ads::CDockWidget::closed, &settings, [manager = m_manager, dock, &settings] {
    if (!manager->restoringLayout) dock->saveFloatingGeometry (settings);
  });
  return dock;
}

ads::CDockManager * DockWorkspace::manager () const
{
  return m_manager;
}

void DockWorkspace::saveLayout (QSettings& settings) const
{
  settings.setValue (state_key, m_manager->saveState (state_version));
  for (auto * dock : m_manager->panels)
    if (dock->isVisible ()) dock->saveFloatingGeometry (settings);
}

void DockWorkspace::saveFloatingGeometry (ads::CDockWidget const * dock, QSettings& settings)
{
  auto const * panel = dynamic_cast<DockWidget const *> (dock);
  if (!panel || !has_own_floating_window (panel)) return;
  auto const& spec = panel->spec;
  auto * floating = panel->floatingDockContainer ();
  if (!spec.legacyGeometryKey.isEmpty ())
    settings.setValue (spec.legacyGeometryKey, floating->saveGeometry ());
  else if (!spec.legacyWindowGroup.isEmpty ())
    settings.setValue (spec.legacyWindowGroup + "/window/pos", floating->pos ());
}

void DockWorkspace::savePanelSettings () const
{
  for (auto * dock : m_manager->panels) dock->saveSettings ();
}

bool DockWorkspace::restoreLayout (QSettings const& settings)
{
  QScopedValueRollback<bool> const restoring {m_manager->restoringLayout, true};
  auto const state = settings.value (state_key).toByteArray ();
  QHash<QString, QByteArray> geometries;
  bool const restored = !state.isEmpty () && read_layout (state, m_manager->centralWidget (), geometries)
    && m_manager->restoreState (state, state_version);

  // Snapshot membership before moving any panel. Removing one member of an
  // incompatible stack would otherwise make the remaining member look valid.
  m_manager->selectedTabs.clear ();
  QList<DockWidget *> fallback;
  QSet<ads::CFloatingDockContainer *> adjusted;
  for (auto * dock : m_manager->panels)
    {
      if (!restored || !valid_placement (dock))
        {
          fallback.append (dock);
          continue;
        }
      if (dock->isCurrentTab () && dock->dockAreaWidget ()->dockWidgetsCount () > 1)
        m_manager->selectedTabs.append (dock);
      if (auto * floating = dock->floatingDockContainer (); floating && !adjusted.contains (floating))
        {
          adjusted.insert (floating);
          if (!WindowGeometryGuard::restore (*floating, geometries.value (dock->objectName ())))
            WindowGeometryGuard::ensureReachable (*floating);
        }
    }

  for (auto * dock : fallback)
    {
      float_panel (dock);
      auto * floating = dock->floatingDockContainer ();
      auto const& spec = dock->spec;
      if (spec.legacyGeometryKey.isEmpty ()
          || !WindowGeometryGuard::restore (*floating, settings.value (spec.legacyGeometryKey).toByteArray ()))
        {
          apply_default_floating_geometry (m_mainWindow, floating, spec);
          if (!spec.legacyWindowGroup.isEmpty ())
            WindowGeometryGuard::restorePosition (*floating, settings.value (spec.legacyWindowGroup + "/window/pos"));
        }
      else if (!spec.legacyWindowGroup.isEmpty () && floating->screen () && !floating->isMaximized ())
        {
          // An empty spot table could cap the saved width below the operator's choice.
          auto const width = settings.value (spec.legacyWindowGroup + "/userWidth").toInt ();
          if (width > floating->width ())
            {
              floating->resize (qMin (width, floating->screen ()->availableGeometry ().width ()), floating->height ());
              WindowGeometryGuard::fitOnScreen (*floating, *floating->screen ());
            }
        }
    }

  // ADS restores visibility with placement. Mode setup decides which panels to show.
  for (auto * dock : m_manager->panels)
    {
      hide (dock);
      dock->updateTitle ();
    }
  m_manager->setDragSource (nullptr);
  return restored && fallback.isEmpty ();
}

void DockWorkspace::restoreTabSelection ()
{
  for (auto * dock : m_manager->selectedTabs)
    if (!dock->isClosed ()) dock->setAsCurrentTab ();
  m_manager->selectedTabs.clear ();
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

void DockWorkspace::setFloatingKeepAboveMainWindow (ads::CDockWidget * dock, bool keepAbove)
{
  auto * panel = dynamic_cast<DockWidget *> (dock);
  if (!panel || panel->keepAboveMainWindow == keepAbove) return;
  panel->keepAboveMainWindow = keepAbove;
  for (auto * floating : m_manager->floatingWidgets ())
    update_floating_owner (m_mainWindow, m_manager, floating);
}

bool DockWorkspace::floatingKeepAboveMainWindow (ads::CDockWidget const * dock)
{
  auto const * panel = dynamic_cast<DockWidget const *> (dock);
  return panel && panel->keepAboveMainWindow;
}

void DockWorkspace::resetLayout (QList<ads::CDockWidget *> const& openGraphs)
{
  QScopedValueRollback<bool> const restoring {m_manager->restoringLayout, true};
  m_manager->selectedTabs.clear ();
  m_manager->setDragSource (nullptr);
  for (auto * dock : m_manager->panels)
    {
      bool const keepClosed = dock->isClosed ()
        && (!openGraphs.isEmpty () ? !openGraphs.contains (dock) : dock->spec.tabGroup == TabGroup::Companions);
      float_panel (dock);
      auto * floating = dock->floatingDockContainer ();
      floating->setWindowState (Qt::WindowNoState);
      update_floating_owner (m_mainWindow, m_manager, floating);
      apply_default_floating_geometry (m_mainWindow, floating, dock->spec);
      if (keepClosed) hide (dock);
      else activate (dock);
      dock->updateTitle ();
    }
}
