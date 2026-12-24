#include "fastplot.h"
#include "PlotterHiDpi.hpp"
#include "commons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include <QDateTime>
#include <QEvent>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include "moc_fastplot.cpp"

namespace
{
  constexpr int kFastColumns = 703;
  constexpr int kFastFreqBins = 64;
  constexpr double kLegacyPanelHeight = 100.0;
  constexpr double kLegacyGreenBase = 0.9 * 220.0 + 40.0;

  struct FastPlotColors
  {
    QColor background;
    QColor foreground;
    QColor divider;
    QColor curve;
    QColor accent;
  };

  FastPlotColors const& fastPlotColors (Theme::Id theme)
  {
    static FastPlotColors const light {
      Qt::black, Qt::white, Qt::white, Qt::green, Qt::yellow
    };
    static FastPlotColors const dark {
      QColor {"#0A0C10"}, QColor {"#E8E8E8"}, QColor {"#5C6673"},
      QColor {"#3DDC84"}, QColor {"#F2CA60"}
    };
    static FastPlotColors const colorblind {
      QColor {"#0A0C10"}, QColor {"#E8E8E8"}, QColor {"#5C6673"},
      QColor {"#4CC2FF"}, QColor {"#F2CA60"}
    };
    switch (theme) {
    case Theme::Id::Dark: return dark;
    case Theme::Id::ColorblindSafe: return colorblind;
    default: return light;
    }
  }

  QFont fastScaleFont ()
  {
    QFont font ("Arial");
    font.setPointSize (8);
    font.setWeight (QFont::Normal);
    return font;
  }

  // The part of each source cell covered by one cell of a reduced axis.
  struct AxisSpan
  {
    int first;
    int last;
    double begin;
    double end;

    AxisSpan (int index, int outputSize, int sourceSize)
      : first {index * sourceSize / outputSize}
      , last {((index + 1) * sourceSize - 1) / outputSize}
      , begin {static_cast<double> (index) * sourceSize / outputSize}
      , end {static_cast<double> (index + 1) * sourceSize / outputSize}
    {
    }

    float weight (int source) const
    {
      return static_cast<float> (std::min (end, source + 1.0) - std::max (begin, static_cast<double> (source)));
    }
  };
}

FPlotter::FPlotter(QWidget *parent) :
  QFrame {parent},
  m_plotZero {0},
  m_plotGain {0},
  m_greenZero {0},
  m_UTCdisk {0},
  m_diskData {false},
  m_TRperiod {30.0},
  m_lastColumn {-1},
  m_rebuildSpectra {true}
{
  setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Expanding);
  setFocusPolicy(Qt::ClickFocus);
  setAttribute(Qt::WA_PaintOnScreen,false);
  setAutoFillBackground(false);
  setAttribute(Qt::WA_OpaquePaintEvent, false);
  setAttribute(Qt::WA_NoSystemBackground, true);
  setMouseTracking(true);

  ensureBackingPixmaps ();
}

FPlotter::~FPlotter() { }

QSize FPlotter::minimumSizeHint () const
{
  return QSize {420, 180};
}

QSize FPlotter::sizeHint () const
{
  return QSize {kFastColumns, 220};
}

double FPlotter::colsPerSecond () const
{
  return m_TRperiod < 30.0 ? (12000.0 / 256.0) : (12000.0 / 512.0);
}

double FPlotter::pixelsPerColumn () const
{
  return m_plotWidth > 0 ? static_cast<double> (m_plotWidth) / kFastColumns : 1.0;
}

double FPlotter::pixelsPerSecond () const
{
  return colsPerSecond () * pixelsPerColumn ();
}

int FPlotter::panelHeight () const
{
  return std::max (1, m_contentHeight / 2);
}

int FPlotter::specHeight () const
{
  return std::max (1, qRound (panelHeight () * (static_cast<double> (kFastFreqBins) / kLegacyPanelHeight)));
}

QRect FPlotter::specDeviceRect (int panel) const
{
  // Leave the first row of each panel to the scale frame or divider.
  auto const devicePixels = [this] (int logical) {return qRound (logical * m_dpr);};
  int const top = panel * panelHeight () + 1;
  return QRect {QPoint {0, devicePixels (top)},
                QPoint {devicePixels (m_plotWidth) - 1, devicePixels (top + specHeight ()) - 1}};
}

QColor FPlotter::plotForeground (QColor const& legacy) const
{
  if (m_systemContrast) return m_systemContrast->color (QPalette::Text);
  if (nightPlot ()) return {0xf4, 0, 0};
  return legacy;
}

QColor FPlotter::plotBackground (QColor const& legacy) const
{
  if (m_systemContrast) return m_systemContrast->color (QPalette::Base);
  if (nightPlot ()) return Qt::black;
  return legacy;
}

void FPlotter::setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast)
{
  if (m_plotTheme == theme && m_systemContrast == systemContrast) return;
  m_plotTheme = theme;
  m_systemContrast = std::move (systemContrast);

  m_appearanceColors.clear ();
  if (monochromePlot ()) {
    auto const low = plotBackground (Qt::black);
    auto const high = m_systemContrast ? plotForeground (Qt::white) : QColor {0xd0, 0, 0};
    auto const channel = [] (int minimum, int maximum, int level) {
      return minimum + (maximum - minimum) * level / 254;
    };
    m_appearanceColors.reserve (255);
    for (int level = 0; level <= 254; ++level) {
      m_appearanceColors.append (QColor {channel (low.red (), high.red (), level),
        channel (low.green (), high.green (), level), channel (low.blue (), high.blue (), level)});
    }
  }

  drawScale ();
  m_rebuildSpectra = true;
  drawContent (true);
}

void FPlotter::ensureBackingPixmaps ()
{
  auto const targetSize = size ().isEmpty () ? sizeHint () : size ();
  auto const dpr = PlotterHiDpi::effectiveDpr (*this);
  if (m_Size == targetSize && qFuzzyCompare (m_dpr, dpr)) return;

  if (m_Size.width () != targetSize.width ()) m_hoverSeconds.reset ();
  m_dpr = dpr;
  m_Size = targetSize;
  m_plotWidth = m_Size.width ();
  m_scaleHeight = std::max (20, QFontMetrics {fastScaleFont (), this}.height () + 6);
  m_contentHeight = std::max (2, m_Size.height () - m_scaleHeight);
  m_ScalePixmap = PlotterHiDpi::makePixmap ({m_plotWidth, m_scaleHeight}, m_dpr);
  m_HorizPixmap = PlotterHiDpi::makePixmap ({m_plotWidth, m_contentHeight}, m_dpr);
  drawScale ();
  m_rebuildSpectra = true;
  drawContent (false);
}

void FPlotter::resizeEvent (QResizeEvent *)
{
  ensureBackingPixmaps ();
}

void FPlotter::changeEvent (QEvent * event)
{
  QFrame::changeEvent (event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
  if (event->type () == QEvent::DevicePixelRatioChange) {
    ensureBackingPixmaps ();
    update ();
  }
#endif
}

void FPlotter::leaveEvent (QEvent * event)
{
  if (m_hoverSeconds) {
    m_hoverSeconds.reset ();
    update ();
  }
  QFrame::leaveEvent (event);
}

void FPlotter::paintEvent(QPaintEvent *)
{
  ensureBackingPixmaps ();
  QPainter painter(this);
  painter.drawPixmap(0,0,m_ScalePixmap);
  painter.drawPixmap(0,m_scaleHeight,m_HorizPixmap);

  auto const& colors = fastPlotColors (m_plotTheme);
  auto const bg = plotBackground (colors.background);
  int const panelH = panelHeight ();
  int const specH = specHeight ();

  if (m_hoverSeconds) {
    auto const text = QString::asprintf ("%5.2f", *m_hoverSeconds);
    auto const fm = painter.fontMetrics ();
    int const baselineY = m_scaleHeight + panelH - 5;
    int const textX = std::max (80, 10 + fm.horizontalAdvance (QStringLiteral ("00:00:00")) + 12);
    QRect const box {textX - 2, baselineY - fm.ascent () - 1,
                     fm.horizontalAdvance (text) + 4, fm.height () + 2};
    painter.fillRect (box, bg);
    painter.setPen (plotForeground (colors.accent));
    painter.drawText (textX, baselineY, text);
  }

  if (m_pickPanel > 0) {
    qreal const pxPerCol = pixelsPerColumn ();
    qreal const x0 = m_pickCol0 * pxPerCol;
    qreal const x1 = m_pickCol1 * pxPerCol;
    qreal const y0 = m_scaleHeight + (m_pickPanel == 2 ? panelH : 0) + specH;
    painter.setPen (plotForeground (colors.accent));
    painter.drawLine (QPointF {x0, y0}, QPointF {x1, y0});
    painter.drawLine (QPointF {x0, y0 - 3}, QPointF {x0, y0 + 3});
    painter.drawLine (QPointF {x1, y0 - 3}, QPointF {x1, y0 + 3});
  }
}

void FPlotter::drawScale()
{
  if(m_ScalePixmap.isNull() || m_plotWidth <= 0 || m_scaleHeight <= 0) return;

  auto const& colors = fastPlotColors (m_plotTheme);
  m_ScalePixmap.fill (plotBackground (colors.background));
  QPainter painter0(&m_ScalePixmap);

  painter0.setFont (fastScaleFont ());
  painter0.setPen (plotForeground (colors.foreground));
  painter0.drawRect (0, 0, m_plotWidth - 1, m_scaleHeight - 1);

  double const pps = pixelsPerSecond ();
  int const seconds = qRound (kFastColumns / colsPerSecond ());
  for (int i = 0; i <= seconds; ++i) {
    int const x = std::min (qRound (i * pps), m_plotWidth - 1);
    painter0.drawLine (x, m_scaleHeight - 5, x, m_scaleHeight - 1);
  }

  // The end labels sit inside the frame, closer to their neighbours
  // than the centred labels. Keep every tick even when numbers thin out.
  auto const metrics = painter0.fontMetrics ();
  auto const labelRect = [&] (int i) {
    int const w = metrics.horizontalAdvance (QString::number (i)) + 4;
    int const left = std::clamp (qRound (i * pps) - w / 2, 0, std::max (0, m_plotWidth - w));
    return QRect {left, 0, w, m_scaleHeight - 4};
  };
  for (int step : {1, 2, 5, 15}) {
    if (seconds % step) continue;
    bool fits = true;
    for (int i = step; i <= seconds; i += step) {
      if (labelRect (i - step).right () >= labelRect (i).left ()) {
        fits = false;
        break;
      }
    }
    if (!fits) continue;
    for (int i = 0; i <= seconds; i += step)
      painter0.drawText (labelRect (i), Qt::AlignCenter, QString::number (i));
    break;
  }
}

void FPlotter::setPlotZero(int plotZero)
{
  m_plotZero = plotZero;
  m_rebuildSpectra = true;
}

void FPlotter::setPlotGain(int plotGain)
{
  m_plotGain = plotGain;
  m_rebuildSpectra = true;
}

void FPlotter::setGreenZero(int n)
{
  m_greenZero = n;
}

void FPlotter::setTRperiod(double p)
{
  if (!std::isfinite (p) || p <= 0 || p == m_TRperiod) return;
  m_TRperiod = p;
  m_pickPanel = 0;
  m_hoverSeconds.reset ();
  drawScale();
  update();
}

void FPlotter::draw()
{
  drawContent (true);
}

void FPlotter::drawContent (bool triggerUpdate)
{
  if (m_HorizPixmap.isNull () || m_plotWidth <= 0 || m_contentHeight <= 0) return;

  auto const& colors = fastPlotColors (m_plotTheme);
  auto const bg = plotBackground (colors.background);
  auto const fg = plotForeground (colors.foreground);
  auto const dividerColor = nightPlot () ? QColor {0x74, 0, 0} : plotForeground (colors.divider);
  auto const curveColor = plotForeground (colors.curve);
  auto const& specColors = m_appearanceColors.isEmpty () ? g_ColorTbl : m_appearanceColors;
  auto const colorAt = [&] (int index) -> QRgb {
    if (specColors.isEmpty ()) return bg.rgb ();
    return specColors[std::clamp (index, 0, static_cast<int> (specColors.size ()) - 1)].rgb ();
  };

  bool const newPeriod = fast_jh < m_lastColumn;
  if (newPeriod) {
    m_pickPanel = 0;
    m_previousTime = m_currentTime;
    m_currentTime.clear ();
  }
  if (m_diskData) {
    int const ih = m_UTCdisk / 10000;
    int const im = (m_UTCdisk / 100) % 100;
    int const is = m_UTCdisk % 100;
    m_currentTime = QString::asprintf ("%2.2d:%2.2d:%2.2d", ih, im, is);
  } else if (fast_jh > 0 && m_currentTime.isEmpty ()) {
    m_currentTime = QDateTime::currentDateTimeUtc ().toString ("hh:mm:ss");
  }

  float const gain = 0.005f * std::pow (10.0f, m_plotGain / 20.0f);
  // Average power when the display has fewer pixels than the signal has cells,
  // so short signals survive and the background keeps its brightness.
  auto const fillSpectrogram = [&] (QImage& image, float const * specData, int colBegin, int colEnd) {
    if (colBegin >= colEnd) return;
    int const width = image.width ();
    int const height = image.height ();
    int const xEnd = AxisSpan {colEnd - 1, kFastColumns, width}.last + 1;
    for (int x = AxisSpan {colBegin, kFastColumns, width}.first; x < xEnd; ++x) {
      AxisSpan const cols {x, width, kFastColumns};
      int const lastCol = std::min (cols.last, colEnd - 1);
      std::array<float, kFastFreqBins> power {};
      float colWeight {0.f};
      for (int j = cols.first; j <= lastCol; ++j) {
        float const weight = cols.weight (j);
        colWeight += weight;
        for (int i = 0; i < kFastFreqBins; ++i) power[i] += weight * specData[kFastFreqBins * j + i];
      }
      for (int y = 0; y < height; ++y) {
        AxisSpan const bins {y, height, kFastFreqBins};
        float sum {0.f};
        float weightSum {0.f};
        for (int i = bins.first; i <= bins.last; ++i) {
          float const weight = bins.weight (i);
          sum += weight * power[i];
          weightSum += weight;
        }
        float const level = gain * (sum / (weightSum * colWeight)) + m_plotZero;
        reinterpret_cast<QRgb *> (image.scanLine (height - 1 - y))[x]
          = colorAt (static_cast<int> (std::clamp (level, 0.f, 254.f)));
      }
    }
  };

  // hspec reports the index of the newest column, including column zero.
  int const upperSpecCols = fast_jh > 0 ? std::min (fast_jh + 1, kFastColumns) : 0;
  int const lowerSpecCols = fast_jh2 > 0 ? std::min (fast_jh2 + 1, kFastColumns) : 0;
  int const firstColumn = std::clamp (m_lastColumn, 0, kFastColumns);
  QRect const upperRect = specDeviceRect (0);
  QRect const lowerRect = specDeviceRect (1);
  if (newPeriod || m_rebuildSpectra) {
    auto const reducedSize = [] (QRect const& target) {
      return QSize {std::clamp (target.width (), 1, kFastColumns), std::clamp (target.height (), 1, kFastFreqBins)};
    };
    m_upperSpecImage = QImage {reducedSize (upperRect), QImage::Format_RGB32};
    m_lowerSpecImage = QImage {reducedSize (lowerRect), QImage::Format_RGB32};
    m_upperSpecImage.fill (bg);
    m_lowerSpecImage.fill (bg);
    fillSpectrogram (m_upperSpecImage, fast_s, 0, upperSpecCols);
    fillSpectrogram (m_lowerSpecImage, fast_s2, 0, lowerSpecCols);
    m_rebuildSpectra = false;
  } else if (upperSpecCols > firstColumn) {
    fillSpectrogram (m_upperSpecImage, fast_s, firstColumn, upperSpecCols);
  }

  m_HorizPixmap.fill (bg);
  QPainter painter1 (&m_HorizPixmap);
  int const panelH = panelHeight ();
  double const pxPerCol = pixelsPerColumn ();
  double const yScale = panelH / kLegacyPanelHeight;
  float const greenGain = std::pow (10.0f, m_greenGain / 20.0f);

  auto const drawSpectrogram = [&] (QRect const& target, QImage const& image) {
    painter1.drawImage (QRectF {target.x () / m_dpr, target.y () / m_dpr,
                                target.width () / m_dpr, target.height () / m_dpr}, image);
  };
  drawSpectrogram (upperRect, m_upperSpecImage);
  drawSpectrogram (lowerRect, m_lowerSpecImage);

  auto const drawGreenCurve = [&] (float const * values, int maxIdx, double panelTop) {
    int const last = std::clamp (maxIdx, -1, kFastColumns - 1);
    if (last <= 0) return;
    QPolygonF poly;
    poly.reserve (last + 1);
    for (int x = 0; x <= last; ++x) {
      double const yRel = std::clamp ((kLegacyGreenBase - greenGain * values[x] - m_greenZero) * yScale,
                                      0.0, static_cast<double> (panelH - 1));
      poly.append (QPointF {x * pxPerCol, panelTop + yRel});
    }
    if (monochromePlot ()) {
      painter1.setPen (QPen {bg, 2});
      painter1.drawPolyline (poly);
    }
    painter1.setPen (QPen {curveColor, 1});
    painter1.drawPolyline (poly);
  };

  drawGreenCurve (fast_green, fast_jh, 0.0);
  drawGreenCurve (fast_green2, fast_jh2, static_cast<double> (panelH));

  painter1.setPen (fg);
  auto timeBackground = bg;
  if (!m_systemContrast) timeBackground.setAlpha (185);
  auto const drawTime = [&] (int y, QString const& time) {
    if (time.isEmpty ()) return;
    auto const rect = painter1.fontMetrics ().boundingRect (time).translated (10, y);
    painter1.fillRect (rect.adjusted (-2, -1, 2, 1), timeBackground);
    painter1.drawText (10, y, time);
  };
  if (fast_jh > 0) drawTime (panelH - 5, m_currentTime);
  if (fast_jh2 > 0) drawTime (2 * panelH - 5, m_previousTime);

  double const dividerTop = qRound (panelH * m_dpr) / m_dpr;
  painter1.fillRect (QRectF {0.0, dividerTop, static_cast<double> (m_plotWidth), lowerRect.y () / m_dpr - dividerTop},
                     dividerColor);

  m_lastColumn = fast_jh;
  if (triggerUpdate) update ();
}

void FPlotter::mouseMoveEvent(QMouseEvent *event)
{
  m_hoverSeconds = std::clamp (event->pos ().x () / pixelsPerSecond (), 0.0, kFastColumns / colsPerSecond ());
  update ();
}

void FPlotter::mousePressEvent(QMouseEvent *event)
{
  if(m_mode=="MSK144") return;
  int const x = event->pos ().x ();
  int const y = event->pos ().y ();
  int const n = event->button ();
  double const col = x / pixelsPerColumn ();
  double const cps = colsPerSecond ();
  int const xmax = std::min (kFastColumns - 1, static_cast<int> (m_TRperiod * cps));
  int x0 = std::clamp (static_cast<int> (col - n * cps), 0, kFastColumns - 1);
  int x1 = std::clamp (static_cast<int> (col + n * cps), 0, xmax);
  if (x0 > x1) x0 = x1;
  bool const lowerPanel = y >= m_scaleHeight + panelHeight ();
  // MainWindow still distinguishes the two periods using the original plot coordinates.
  int const legacyY = lowerPanel ? 164 : 64;
  m_pickCol0 = x0;
  m_pickCol1 = x1;
  m_pickPanel = lowerPanel ? 2 : 1;
  Q_EMIT fastPick (x0, x1, legacyY);
  update ();
}

void FPlotter::setMode(QString mode)
{
  if (mode == m_mode) return;
  m_mode = std::move (mode);
  m_pickPanel = 0;
  m_hoverSeconds.reset ();
  update ();
}
