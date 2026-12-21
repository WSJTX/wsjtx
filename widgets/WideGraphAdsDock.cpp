#include "WideGraphAdsDock.hpp"

#include <algorithm>

#include <QApplication>
#include <QByteArray>
#include <QChildEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QPointer>
#include <QRect>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSettings>
#include <QSize>
#include <QSplitter>

#include "DockAreaWidget.h"
#include "DockManager.h"
#include "DockOverlay.h"
#include "DockWidget.h"
#include "FloatingDockContainer.h"
#include "widegraph.h"

namespace WideGraphAdsDock
{
  namespace
  {
    constexpr QSize default_floating_size {845, 270};
    constexpr ads::DockWidgetAreas allowed_dock_areas {
      ads::TopDockWidgetArea | ads::BottomDockWidgetArea
    };

    QString base_title ()
    {
      return QCoreApplication::translate ("WideGraph", "Wide Graph");
    }

    class DockManager final : public ads::CDockManager
    {
    public:
      using ads::CDockManager::CDockManager;
      using ads::CDockManager::containerOverlay;
      using ads::CDockManager::dockAreaOverlay;
    };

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

    // Qt-ADS resets containerOverlay()->setAllowedAreas() to AllDockAreas or
    // OuterDockAreas on every drag hover in CDockContainerWidget::showDropOverlays().
    // Intercept indicator show events synchronously to keep only top/bottom
    // outer drop targets enabled and visible.
    class AllowedAreasGuard final : public QObject
    {
    public:
      explicit AllowedAreasGuard (ads::CDockOverlay * overlay, ads::CDockOverlayCross * cross,
                                  ads::CDockOverlay::eMode mode, QObject * parent)
        : QObject {parent}
        , m_overlay {overlay}
        , m_cross {cross}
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
        auto const area = indicator->property ("dockWidgetArea").toInt ();
        if (area == ads::LeftDockWidgetArea || area == ads::RightDockWidgetArea)
          {
            // Keep the grid symmetric while Qt-ADS briefly shows each side during a drag.
            auto policy = indicator->sizePolicy ();
            policy.setRetainSizeWhenHidden (true);
            indicator->setSizePolicy (policy);
          }
      }

      void clamp (bool forceCrossReset = false)
      {
        if (!m_overlay || m_clamping) return;
        QScopedValueRollback<bool> const guard {m_clamping, true};
        auto const clamped = m_overlay->allowedAreas () & allowed_dock_areas;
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
      bool m_clamping {false};
    };

    bool has_disallowed_dock_placement (ads::CDockManager * manager, ads::CDockWidget * dock)
    {
      if (!manager || !dock || dock->isInFloatingContainer ()) return false;
      auto * area = dock->dockAreaWidget ();
      if (!area) return false;
      if (auto * central = manager->centralWidget ();
          central && central->dockAreaWidget () == area)
        {
          return true;
        }
      for (auto * parent = area->parentWidget (); parent && parent != manager;
           parent = parent->parentWidget ())
        {
          if (auto * splitter = qobject_cast<QSplitter *> (parent);
              splitter && splitter->orientation () == Qt::Horizontal && splitter->count () > 1)
            {
              return true;
            }
        }
      return false;
    }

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

    class DockWidget final : public ads::CDockWidget
    {
    public:
      explicit DockWidget (ads::CDockManager * manager, QString const& title)
        : ads::CDockWidget {manager, title}
      {
      }

      void setWideGraph (WideGraph * wideGraph)
      {
        m_wideGraph = wideGraph;
      }

      bool isRestoringPlacement () const
      {
        return m_restoringPlacement;
      }

      bool restorePlacement (QMainWindow * mainWindow, ads::CDockManager * manager,
                             QByteArray const& savedState,
                             QByteArray const& legacyWideGraphGeometry);

    protected:
      bool event (QEvent * event) override
      {
        bool const handled = ads::CDockWidget::event (event);
        if (event->type () == QEvent::ParentChange)
          {
            updateTitle (this);
          }
        return handled;
      }

      void keyPressEvent (QKeyEvent * event) override
      {
        if (isFloating () && event->matches (QKeySequence::Cancel))
          {
            closeDockWidget ();
            return;
          }
        ads::CDockWidget::keyPressEvent (event);
      }

    private:
      QPointer<WideGraph> m_wideGraph;
      bool m_restoringPlacement {false};
    };

    void apply_default_floating_geometry (QMainWindow * mainWindow, ads::CFloatingDockContainer * floating)
    {
      if (!floating) return;

      auto size = default_floating_size;
      auto * screen = mainWindow && mainWindow->screen ()
        ? mainWindow->screen ()
        : QGuiApplication::primaryScreen ();
      if (!screen)
        {
          floating->resize (size);
          return;
        }

      auto const available = screen->availableGeometry ();
      if (available.isValid ())
        {
          size.setWidth (std::min (size.width (), available.width ()));
          size.setHeight (std::min (size.height (), available.height ()));
        }
      floating->resize (size);

      if (!available.isValid ()) return;

      int x = available.left () + std::max (0, (available.width () - size.width ()) / 2);
      int y = available.top () + std::max (0, (available.height () - size.height ()) / 2);
      if (mainWindow && mainWindow->width () > 0 && mainWindow->height () > 0)
        {
          auto const host = mainWindow->frameGeometry ();
          x = std::clamp (host.left (), available.left (),
                          std::max (available.left (), available.right () - size.width () + 1));
          if (host.top () - size.height () >= available.top ())
            {
              y = host.top () - size.height ();
            }
          else if (host.bottom () + 1 + size.height () <= available.bottom () + 1)
            {
              y = host.bottom () + 1;
            }
          else
            {
              y = std::clamp (host.top (), available.top (),
                              std::max (available.top (), available.bottom () - size.height () + 1));
            }
        }
      floating->move (x, y);
    }

    bool DockWidget::restorePlacement (QMainWindow * mainWindow, ads::CDockManager * manager,
                                       QByteArray const& savedState,
                                       QByteArray const& legacyWideGraphGeometry)
    {
      // Qt-ADS restores open/closed visibility alongside dock placement. Keep
      // the dock closed during restore so mode setup selects the visible graph
      // and restoring placement does not trigger premature settings writes.
      QScopedValueRollback<bool> const restoring {m_restoringPlacement, true};
      bool restored = manager && !savedState.isEmpty ()
        && manager->restoreState (savedState, state_version);
      if (auto * central = manager ? manager->centralWidget () : nullptr)
        {
          if (auto * centralArea = central->dockAreaWidget ())
            {
              centralArea->setAllowedAreas (allowed_dock_areas);
            }
        }
      if (restored && has_disallowed_dock_placement (manager, this))
        {
          restored = false;
        }
      if (!restored)
        {
          if (!isInFloatingContainer ())
            {
              if (isClosed ())
                {
                  toggleView (true);
                }
              setFloating ();
            }
          if (auto * floating = floatingDockContainer ())
            {
              if (legacyWideGraphGeometry.isEmpty () || !floating->restoreGeometry (legacyWideGraphGeometry))
                {
                  apply_default_floating_geometry (mainWindow, floating);
                }
            }
        }
      if (!isClosed ())
        {
          toggleView (false);
        }
      updateTitle (this);
      return restored;
    }
  }

  Host create (QMainWindow * mainWindow, QSettings * settings)
  {
    ads::CDockManager::setConfigFlag (ads::CDockManager::OpaqueSplitterResize, true);
    ads::CDockManager::setConfigFlag (ads::CDockManager::FloatingContainerHasWidgetTitle, true);
    ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaHasTabsMenuButton, false);
    ads::CDockManager::setConfigFlag (ads::CDockManager::DockAreaHideDisabledButtons, true);
    ads::CDockManager::setConfigFlag (ads::CDockManager::DoubleClickUndocksWidget, true);
    ads::CDockManager::setConfigFlag (ads::CDockManager::FocusHighlighting, false);
    ads::CDockManager::setConfigFlag (ads::CDockManager::DragPreviewIsDynamic, true);
    ads::CDockManager::setConfigFlag (ads::CDockManager::DragPreviewShowsContentPixmap, true);

    auto * centralContent = mainWindow ? mainWindow->takeCentralWidget () : nullptr;
    auto * manager = new DockManager {mainWindow};
    manager->setColorSchemeMode (ads::CDockManager::ColorSchemeMode::FollowPalette);
    auto * styleSync = new FloatingStyleSync {manager};
    if (auto * overlay = manager->containerOverlay ())
      {
        new AllowedAreasGuard {overlay, find_overlay_cross (overlay),
                               ads::CDockOverlay::ModeContainerOverlay, manager};
      }
    if (auto * overlay = manager->dockAreaOverlay ())
      {
        new AllowedAreasGuard {overlay, find_overlay_cross (overlay),
                               ads::CDockOverlay::ModeDockAreaOverlay, manager};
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

    if (centralContent)
      {
        auto * centralDock = new ads::CDockWidget {manager, QStringLiteral ("MainWindowCentral")};
        centralDock->setObjectName (QStringLiteral ("mainWindowCentral"));
        centralDock->setWidget (centralContent, ads::CDockWidget::ForceNoScrollArea);
        if (auto * centralArea = manager->setCentralWidget (centralDock))
          {
            centralArea->setAllowedAreas (allowed_dock_areas);
          }
      }

    auto * dock = new DockWidget {manager, base_title ()};
    dock->setObjectName (QString::fromLatin1 (object_name));
    auto * wideGraph = new WideGraph {settings, dock};
    dock->setWideGraph (wideGraph);
    dock->setWidget (wideGraph, ads::CDockWidget::ForceNoScrollArea);
    dock->setFeature (ads::CDockWidget::DockWidgetClosable, true);
    dock->setFeature (ads::CDockWidget::DockWidgetMovable, true);
    dock->setFeature (ads::CDockWidget::DockWidgetFloatable, true);
    dock->setFeature (ads::CDockWidget::DockWidgetDeleteOnClose, false);

    manager->addDockWidgetFloating (dock);
    dock->toggleView (false);

    QPointer<WideGraph> guardedWideGraph {wideGraph};
    QObject::connect (dock, &ads::CDockWidget::closed, dock, [dock, guardedWideGraph] {
      if (!dock->isRestoringPlacement () && guardedWideGraph)
        {
          guardedWideGraph->saveSettings ();
        }
    });
    QObject::connect (dock, &ads::CDockWidget::topLevelChanged, dock, [dock] (bool) {
      updateTitle (dock);
    });
    updateTitle (dock);
    return {manager, dock, wideGraph};
  }

  void updateTitle (ads::CDockWidget * dock)
  {
    if (!dock) return;
    auto const title = base_title ();
    auto const appName = QApplication::applicationName ();
    bool const floatingTitle = dock->isFloating ()
      || (dock->isClosed () && dock->isInFloatingContainer ());
    dock->setWindowTitle (floatingTitle && !appName.isEmpty ()
                          ? appName + QStringLiteral (" - ") + title
                          : title);
  }

  bool restoreState (QMainWindow * mainWindow, ads::CDockManager * manager,
                     ads::CDockWidget * dock, QByteArray const& savedState,
                     QByteArray const& legacyWideGraphGeometry)
  {
    if (auto * typedDock = dynamic_cast<DockWidget *> (dock))
      {
        return typedDock->restorePlacement (mainWindow, manager, savedState, legacyWideGraphGeometry);
      }
    bool const restored = manager && !savedState.isEmpty ()
      && manager->restoreState (savedState, state_version);
    updateTitle (dock);
    return restored;
  }

  void ensureVisible (ads::CDockWidget * dock)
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

  void activate (ads::CDockWidget * dock)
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

  void hide (ads::CDockWidget * dock)
  {
    if (!dock) return;
    if (!dock->isClosed ())
      {
        dock->toggleView (false);
      }
  }

  bool isHidden (ads::CDockWidget const * dock)
  {
    if (!dock || dock->isClosed ()) return true;
    if (auto * floating = dock->floatingDockContainer ())
      {
        return floating->isHidden ();
      }
    return false;
  }

  void hideFloatingWindows (ads::CDockManager * manager)
  {
    if (!manager) return;
    for (auto * floating : manager->floatingWidgets ())
      {
        if (floating) floating->hide ();
      }
  }

  void resetLayout (QMainWindow * mainWindow, ads::CDockManager * manager,
                    ads::CDockWidget * dock)
  {
    Q_UNUSED (manager);
    if (!dock) return;
    if (dock->isClosed ())
      {
        dock->toggleView (true);
      }
    if (!dock->isFloating ())
      {
        dock->setFloating ();
      }
    if (auto * floating = dock->floatingDockContainer ())
      {
        apply_default_floating_geometry (mainWindow, floating);
      }
    activate (dock);
    updateTitle (dock);
  }
}
