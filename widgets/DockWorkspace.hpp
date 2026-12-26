#ifndef DOCK_WORKSPACE_HPP__
#define DOCK_WORKSPACE_HPP__

#include <functional>

#include <QList>
#include <QPoint>
#include <QSize>
#include <QString>

#include "ads_globals.h"

class QMainWindow;
class QSettings;
class QWidget;

namespace ads
{
  class CDockManager;
  class CDockWidget;
}

class DockWorkspace
{
public:
  enum class FloatingPlacement { BesideMainWindow, ScreenCenter };
  enum class TabGroup { None, Companions };
  enum class EscapePolicy { Propagate, CloseFloatingPanel };

  struct PanelSpec
  {
    QString objectName;
    QString title;
    ads::DockWidgetAreas allowedAreas;
    QString legacyGeometryKey;
    QSize floatingSize;
    FloatingPlacement floatingPlacement;
    std::function<void ()> saveSettings;
    EscapePolicy escapePolicy;
    TabGroup tabGroup {TabGroup::None};
    QString legacyWindowGroup {};
    QPoint floatingOffset {};
    QString tabTitle {};
  };

  explicit DockWorkspace (QMainWindow& mainWindow);

  // Panels start hidden and floating. Only members of the same non-None group can share tabs.
  ads::CDockWidget * addPanel (PanelSpec spec, QWidget * content);
  // Preserve standalone size limits and geometry when the panel floats on its own.
  ads::CDockWidget * addStandalonePanel (PanelSpec spec, QWidget * content, QSettings& settings);
  ads::CDockManager * manager () const;

  void saveLayout (QSettings& settings) const;
  static void saveFloatingGeometry (ads::CDockWidget const *, QSettings&);
  void savePanelSettings () const;
  bool restoreLayout (QSettings const& settings);
  // Apply after mode and View settings have reopened the startup panels.
  void restoreTabSelection ();
  void resetLayout (QList<ads::CDockWidget *> const& openGraphs = {});
  void hideFloatingWindows ();
  void setFloatingKeepAboveMainWindow (ads::CDockWidget * dock, bool keepAbove);
  static bool floatingKeepAboveMainWindow (ads::CDockWidget const * dock);

  static void ensureVisible (ads::CDockWidget * dock);
  static void activate (ads::CDockWidget * dock);
  static void hide (ads::CDockWidget * dock);
  static bool isHidden (ads::CDockWidget const * dock);

private:
  class Manager;
  QMainWindow& m_mainWindow;
  Manager * m_manager;
};

#endif
