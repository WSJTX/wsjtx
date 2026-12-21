#ifndef WIDEGRAPH_ADS_DOCK_HPP__
#define WIDEGRAPH_ADS_DOCK_HPP__

class QByteArray;
class QMainWindow;
class QSettings;
class WideGraph;

namespace ads
{
  class CDockManager;
  class CDockWidget;
}

namespace WideGraphAdsDock
{
  inline constexpr auto object_name = "wideGraphDock";
  inline constexpr auto state_key = "adsState";
  inline constexpr int state_version = 1;

  struct Host
  {
    ads::CDockManager * manager {nullptr};
    ads::CDockWidget * dock {nullptr};
    WideGraph * wideGraph {nullptr};
  };

  Host create (QMainWindow * mainWindow, QSettings * settings);
  void updateTitle (ads::CDockWidget * dock);
  bool restoreState (QMainWindow * mainWindow, ads::CDockManager * manager,
                     ads::CDockWidget * dock, QByteArray const& savedState,
                     QByteArray const& legacyWideGraphGeometry);
  void ensureVisible (ads::CDockWidget * dock);
  void activate (ads::CDockWidget * dock);
  void hide (ads::CDockWidget * dock);
  bool isHidden (ads::CDockWidget const * dock);
  void hideFloatingWindows (ads::CDockManager * manager);
  void resetLayout (QMainWindow * mainWindow, ads::CDockManager * manager,
                    ads::CDockWidget * dock);
}

#endif
