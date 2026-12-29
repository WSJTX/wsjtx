#include "WindowGeometryGuard.hpp"

#include <QDataStream>
#include <QGuiApplication>
#include <QScreen>
#include <QStyle>
#include <QVariant>
#include <QWidget>

namespace
{
  QRect fitFrame (QRect const& frame, QRect const& workArea)
  {
    auto const size = frame.size ().boundedTo (workArea.size ());
    return {QPoint {qBound (workArea.left (), frame.left (), workArea.right () - size.width () + 1),
                    qBound (workArea.top (), frame.top (), workArea.bottom () - size.height () + 1)},
            size};
  }

  bool canAdjust (QWidget const& window)
  {
    return window.isWindow ()
      && !(window.windowState () & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen));
  }

  QList<QRect> screenWorkAreas ()
  {
    QList<QRect> workAreas;
    auto const * primary = QGuiApplication::primaryScreen ();
    if (primary) workAreas.append (primary->availableGeometry ());
    for (auto const * screen : QGuiApplication::screens ())
      if (screen != primary)
        workAreas.append (screen->availableGeometry ());
    return workAreas;
  }

  int titleHeight (QWidget const& window, int topMargin)
  {
    return topMargin > 0 ? topMargin
      : window.style ()->pixelMetric (QStyle::PM_TitleBarHeight, nullptr, &window);
  }

  bool readNormalGeometry (QByteArray const& saved, QRect& frame, QRect& client)
  {
    QDataStream stream {saved};
    stream.setVersion (QDataStream::Qt_4_0);
    quint32 magic;
    quint16 major, minor;
    stream >> magic >> major >> minor;
    if (stream.status () != QDataStream::Ok || magic != 0x01d9d0cb || major != 3 || minor != 0)
      return false;

    QRect normal;
    qint32 screenIndex, screenWidth;
    quint8 maximized, fullscreen;
    stream >> frame >> normal >> screenIndex >> maximized >> fullscreen >> screenWidth >> client;
    return stream.status () == QDataStream::Ok && !maximized && !fullscreen
      && frame.isValid () && client.isValid () && frame.contains (client);
  }

  void applyFrame (QWidget& window, QRect const& target)
  {
    auto const frame = window.frameGeometry ();
    if (target == frame) return;
    if (target.size () != frame.size ())
      {
        auto const decorations = frame.size () - window.size ();
        window.resize ((target.size () - decorations).expandedTo (QSize {1, 1}));
      }
    // The window's minimum size can leave it larger than the work area.
    window.move (window.pos () + target.topLeft () - window.frameGeometry ().topLeft ());
  }
}

namespace WindowGeometryGuard
{
  QRect reachableFrame (QRect const& frame, int titleHeight, QList<QRect> const& workAreas)
  {
    if (!frame.isValid ()) return frame;

    int const title = qBound (1, titleHeight, frame.height ());
    QRect const grabRegion {frame.topLeft (), QSize {frame.width (), title}};
    QRect const body = frame.adjusted (0, title, 0, 0);
    int const grabWidth = qMin (48, frame.width ());
    int const grabHeight = qMin (16, title);
    int const bodyHeight = qMin (16, body.height ());
    QRect target;
    qint64 largestOverlap = -1;
    bool canGrab = false;
    bool canSeeBody = !body.isValid ();
    for (auto const& workArea : workAreas)
      {
        if (!workArea.isValid ()) continue;
        auto const grab = grabRegion.intersected (workArea);
        auto const content = body.intersected (workArea);
        canGrab |= grab.width () >= grabWidth && grab.height () >= grabHeight;
        canSeeBody |= content.width () >= grabWidth && content.height () >= bodyHeight;
        if (canGrab && canSeeBody) return frame;

        auto const overlap = frame.intersected (workArea);
        auto const area = qint64 {overlap.width ()} * overlap.height ();
        if (area > largestOverlap)
          {
            target = workArea;
            largestOverlap = area;
          }
      }
    return target.isValid () ? fitFrame (frame, target) : frame;
  }

  void ensureReachable (QWidget& window)
  {
    if (!canAdjust (window)) return;

    auto const frame = window.frameGeometry ();
    int const topMargin = window.geometry ().top () - frame.top ();
    applyFrame (window, reachableFrame (frame, titleHeight (window, topMargin), screenWorkAreas ()));
  }

  void fitOnScreen (QWidget& window, QScreen const& screen)
  {
    auto const workArea = screen.availableGeometry ();
    if (canAdjust (window) && workArea.isValid ())
      applyFrame (window, fitFrame (window.frameGeometry (), workArea));
  }

  bool restore (QWidget& window, QByteArray const& geometry)
  {
    if (!window.isWindow ()) return false;
    QRect frame, client;
    // Qt 5.15 and Qt 6 save both rectangles in version 3. Qt's restore
    // confines them to a saved screen index, which can change after a display
    // rearrangement. Restore normal windows using the current work areas.
    if (canAdjust (window) && readNormalGeometry (geometry, frame, client))
      {
        auto const workAreas = screenWorkAreas ();
        auto const target = reachableFrame (frame, titleHeight (window, client.top () - frame.top ()), workAreas);
        auto const decorations = frame.size () - client.size ();
        window.setGeometry (QRect {target.topLeft () + client.topLeft () - frame.topLeft (),
                                  (target.size () - decorations).expandedTo (QSize {1, 1})});
      }
    else if (!window.restoreGeometry (geometry))
      {
        return false;
      }
    ensureReachable (window);
    return true;
  }

  void restorePosition (QWidget& window, QVariant const& position)
  {
    if (!canAdjust (window) || !position.canConvert<QPoint> ()) return;
    window.move (position.toPoint ());
    ensureReachable (window);
  }
}
