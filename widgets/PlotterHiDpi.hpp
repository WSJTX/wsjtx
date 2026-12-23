#ifndef WSJTX_PLOTTER_HIDPI_HPP_
#define WSJTX_PLOTTER_HIDPI_HPP_

#include <QPixmap>
#include <QSize>
#include <QWidget>

#include <algorithm>
#include <cmath>

namespace PlotterHiDpi
{
  inline qreal effectiveDpr (QWidget const& widget)
  {
    return std::max<qreal> (1.0, widget.devicePixelRatioF ());
  }

  inline QPixmap makePixmap (QSize logicalSize, qreal dpr)
  {
    auto const scale = std::max<qreal> (1.0, dpr);
    int const physicalWidth = logicalSize.width () > 0
      ? static_cast<int> (std::ceil (logicalSize.width () * scale)) : 0;
    int const physicalHeight = logicalSize.height () > 0
      ? static_cast<int> (std::ceil (logicalSize.height () * scale)) : 0;
    QPixmap pixmap {physicalWidth, physicalHeight};
    pixmap.setDevicePixelRatio (scale);
    return pixmap;
  }
}

#endif
