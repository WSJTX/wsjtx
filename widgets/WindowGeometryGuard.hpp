#ifndef WINDOW_GEOMETRY_GUARD_HPP_
#define WINDOW_GEOMETRY_GUARD_HPP_

#include <QList>
#include <QRect>

class QByteArray;
class QScreen;
class QVariant;
class QWidget;

namespace WindowGeometryGuard
{
  // Screen work areas are in Qt logical coordinates, with the fallback first.
  QRect reachableFrame (QRect const& frame, int titleHeight, QList<QRect> const& workAreas);
  void ensureReachable (QWidget& window);
  void fitOnScreen (QWidget& window, QScreen const& screen);
  bool restore (QWidget& window, QByteArray const& geometry);
  void restorePosition (QWidget& window, QVariant const& position);
}

#endif
