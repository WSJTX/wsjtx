#ifndef DOCK_WORKSPACE_HPP__
#define DOCK_WORKSPACE_HPP__

#include <functional>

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
  };

  explicit DockWorkspace (QMainWindow& mainWindow);

  // Workspace panels occupy separate split areas. Each starts hidden and floating.
  ads::CDockWidget * addPanel (PanelSpec spec, QWidget * content);
  ads::CDockManager * manager () const;

  void saveLayout (QSettings& settings) const;
  void savePanelSettings () const;
  bool restoreLayout (QSettings const& settings);
  void resetLayout ();
  void hideFloatingWindows ();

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
