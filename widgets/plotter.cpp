#include "plotter.h"
#include "PlotterHiDpi.hpp"
#include <math.h>
#include <QAction>
#include <QEvent>
#include <QMenu>
#include <QPainter>
#include <QDateTime>
#include <QPen>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QDebug>
#include "qt_helpers.hpp"
#include "commons.h"
#include "moc_plotter.cpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <utility>

#define MAX_SCREENSIZE 8192
namespace
{
  // Matches WideGraph's m_swide capacity and dialog width limit.
  constexpr int kWaterfallStorageWidth = 2048;
  constexpr int kScaleHeight = 30;

  int drawablePixel(int x, int extent)
  {
    if(extent <= 1) return 0;
    if(x < 0) return 0;
    if(x >= extent) return extent - 1;
    return x;
  }

  struct PlotColors
  {
    QColor receive;
    QColor transmit;
    QColor receiveBoundary;
    QColor transmitBoundary;
    QColor spectrumTop;
    QColor spectrumBottom;
    QColor grid;
    QColor linearAverage;
    QColor reference;
    QColor addressedCall;
    QColor cqCall;
  };

  PlotColors const& plotColors (Theme::Id theme)
  {
    static PlotColors const light {
      Qt::green, Qt::red, Qt::green, Qt::red,
      Qt::darkBlue, Qt::black, Qt::white, Qt::yellow, Qt::blue,
      QColor {"#FF7070"}, QColor {"#5EE05E"}
    };
    static PlotColors const dark {
      QColor {"#3DDC84"}, QColor {"#FF5C5C"}, QColor {"#2EA043"}, QColor {"#D9534F"},
      QColor {"#161B22"}, QColor {"#0A0C10"}, QColor {"#5C6673"},
      QColor {"#F2CA60"}, QColor {"#85A8FF"}, light.addressedCall, light.cqCall
    };
    static PlotColors const colorblind {
      QColor {"#4CC2FF"}, QColor {"#FF7A59"}, QColor {"#4CC2FF"}, QColor {"#FF7A59"},
      dark.spectrumTop, dark.spectrumBottom, dark.grid, dark.linearAverage, dark.reference,
      QColor {"#FF7A59"}, QColor {"#4CC2FF"}
    };
    switch (theme) {
    case Theme::Id::Dark: return dark;
    case Theme::Id::ColorblindSafe: return colorblind;
    default: return light;
    }
  }
}

extern "C" {
  void flat4_(float swide[], int* iz, int* nflatten);
  void plotsave_(float swide[], int* m_w , int* m_h1, int* irow);
}

static void flattenWaterfallRow (float * samples, int begin, int end, int flatten)
{
  int count = end - begin;
  if (count <= 0) return;
  // flat4 divides npts by nseg (10); avoid zero-length segments on tiny slices.
  int mode = count >= 10 ? flatten : 0;
  flat4_ (samples + begin, &count, &mode);
}

extern dec_data_t& dec_data;

CPlotter::CPlotter(QWidget *parent) :                  //CPlotter Constructor
  QFrame {parent},
//  m_set_freq_action {new QAction {tr ("&Set Rx && Tx Offset"), this}},
  m_bScaleOK {false},
  m_bCurrent {false},
  m_bCumulative {true},
  m_bLinearAvg {false},
  m_bReference {false},
  m_bReference0 {false},
  m_bQ65_Sync {false},
  m_bResized {false},
  m_bars {true},
  m_plotZero {0},
  m_plotGain {0},
  m_plot2dGain {0},
  m_plot2dZero {0},
  m_waterfallAvg {2},
  m_Flatten {1},
  m_nSubMode {0},
  m_nfa {600},
  m_nfb {1400},
  m_nUTC {-1},
  m_timestamp {1},
  m_Running {false},
  m_paintEventBusy {false},
  m_dialFreq {0.},
  m_TRperiod {0.},
  m_sum {},
  m_dBStepSize {10},
  m_line {0},
  m_fSample {12000},
  m_nsps {6912},
  m_Percent2DScreen {30},      //percent of screen used for 2D display
  m_Percent2DScreen0 {0},
  m_rxFreq {1020},
  m_txFreq {0},
  m_tol {100},
  m_lastMouseX {-1},
  m_lastPaintedX {-1}
{
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setFocusPolicy(Qt::ClickFocus);
  setAttribute(Qt::WA_PaintOnScreen,false);
  setAutoFillBackground(false);
  setAttribute(Qt::WA_OpaquePaintEvent, false);
  setAttribute(Qt::WA_NoSystemBackground, true);
  setMouseTracking(true);
  m_bReplot=false;

  // contextual pop up menu
//  setContextMenuPolicy (Qt::CustomContextMenu);
//  connect (this, &QWidget::customContextMenuRequested, [this] (QPoint const& pos) {
//      QMenu menu {this};
//      menu.addAction (m_set_freq_action);
//      auto const& connection = connect (m_set_freq_action, &QAction::triggered, [this, pos] () {
//          int newFreq = FreqfromX (pos.x ()) + .5;
//          emit setFreq1 (newFreq, newFreq);
//        });
//      menu.exec (mapToGlobal (pos));
//      disconnect (connection);
//    });
}

CPlotter::~CPlotter() { }                                      // Destructor

QSize CPlotter::minimumSizeHint() const
{
  return QSize(50, 50);
}

QSize CPlotter::sizeHint() const
{
  return QSize(180, 180);
}

void CPlotter::ensureBackingPixmaps (bool forceRedraw, bool triggerUpdate)
{
  if (!size ().isValid () || size ().isEmpty ()) return;
  auto const dpr = PlotterHiDpi::effectiveDpr (*this);
  bool const sizeChanged = (m_Size != size () || (m_bReference != m_bReference0)
                            || m_Percent2DScreen != m_Percent2DScreen0);
  bool const dprChanged = !qFuzzyCompare (m_dpr, dpr);
  if (!sizeChanged && !dprChanged && !forceRedraw) return;

  if (sizeChanged || dprChanged) {
    m_dpr = dpr;
    if (sizeChanged) {
      m_Size = size ();
      m_scale.setWidth (m_Size.width ());
      updateAutoBins ();
      m_h = m_Size.height ();
      m_h2 = m_Percent2DScreen * m_h / 100.0;
      if (m_h2 > m_h - kScaleHeight) m_h2 = m_h - kScaleHeight;
      if (m_bReference) m_h2 = m_h - kScaleHeight;
      if (m_h2 < 1) m_h2 = 1;
      m_h1 = m_h - m_h2;
      m_WaterfallPixmap = QPixmap (kWaterfallStorageWidth, m_h1);
      m_WaterfallPixmap.fill (plotBackground (Qt::black));
      auto const waterfallHeight = static_cast<std::size_t> (std::max (0, m_h1));
      if (m_waterfallRows.size () > waterfallHeight) m_waterfallRows.resize (waterfallHeight);
      m_Percent2DScreen0 = m_Percent2DScreen;
      m_bReference0 = m_bReference;
      m_bResized = true;
      m_vpixperdiv = float (m_h2) / float (VERT_DIVS);
      m_x = 0;
    }
    m_DialOverlayPixmap = PlotterHiDpi::makePixmap ({m_Size.width (), m_h}, m_dpr);
    m_DialOverlayPixmap.fill (Qt::transparent);
    m_HoverOverlayPixmap = PlotterHiDpi::makePixmap ({m_Size.width (), m_h}, m_dpr);
    m_HoverOverlayPixmap.fill (Qt::transparent);
    m_2DPixmap = PlotterHiDpi::makePixmap ({m_Size.width (), m_h2}, m_dpr);
    m_2DPixmap.fill (plotBackground (Qt::black));
    m_OverlayPixmap = PlotterHiDpi::makePixmap ({m_Size.width (), m_h2}, m_dpr);
    m_OverlayPixmap.fill (plotBackground (Qt::black));
    m_ScalePixmap = PlotterHiDpi::makePixmap ({m_scale.width (), kScaleHeight}, m_dpr);
    m_ScalePixmap.fill (plotBackground (Qt::white));
    if (m_WaterfallPixmap.isNull ()) {
      m_WaterfallPixmap = QPixmap (kWaterfallStorageWidth, m_h1);
      m_WaterfallPixmap.fill (plotBackground (Qt::black));
    }
  }
  DrawOverlay ();
  if (m_bScaleOK) {
    if (sizeChanged || forceRedraw) {
      drawSavedWaterfall ();
    } else {
      int waterfallWidth = m_WaterfallPixmap.width ();
      if (!m_waterfallRows.empty () && waterfallWidth > 0) {
        QScopedValueRollback<bool> const repainting {m_bReplot, true};
        m_bFirst = true;
        draw (nullptr, false, m_mode == "Q65" && m_bQ65_Sync);
      } else {
        m_2DPixmap = m_OverlayPixmap;
      }
    }
  } else if (m_plotTheme == Theme::Id::Dark || colorblindPlot () || monochromePlot ()) {
    m_2DPixmap = m_OverlayPixmap;
  }
  if (triggerUpdate) update ();
}

void CPlotter::resizeEvent(QResizeEvent* )                    //resizeEvent()
{
  ensureBackingPixmaps (true, false);
}

void CPlotter::changeEvent (QEvent * event)
{
  QFrame::changeEvent (event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
  if (event->type () == QEvent::DevicePixelRatioChange) {
    ensureBackingPixmaps (false, true);
  }
#endif
}

void CPlotter::paintEvent(QPaintEvent *)                                // paintEvent()
{
  if(m_paintEventBusy) return;
  m_paintEventBusy=true;
  if (!qFuzzyCompare (m_dpr, PlotterHiDpi::effectiveDpr (*this))) {
    ensureBackingPixmaps (false, false);
  }
  QPainter painter(this);
  painter.drawPixmap(0,0,m_ScalePixmap);
  int const waterfallWidth = std::min (m_scale.width (), m_WaterfallPixmap.width ());
  if (waterfallWidth > 0 && m_h1 > 0) {
    painter.drawPixmap (0, waterfallTop (), m_WaterfallPixmap, 0, 0, waterfallWidth, m_h1);
  }
  drawWaterfallLabels (painter);
  if (hasCallStrip ()) drawCallStrip (painter);
  painter.drawPixmap(0,m_h1,m_2DPixmap);
  int x = XfromFreq(m_rxFreq);
  if (m_bars) {
    painter.drawPixmap(0,kScaleHeight,m_DialOverlayPixmap);
    if(m_lastMouseX >= 0 && m_lastMouseX != x){
      painter.drawPixmap(m_lastMouseX, 0, m_HoverOverlayPixmap);
    }
  }
  m_lastPaintedX = m_lastMouseX;
  m_paintEventBusy=false;
}

void CPlotter::draw(float swide[], bool bScroll, bool bRed)
{
  if (m_mode != "JTTY" && !m_TRperiod) return;
  int j,j0;
  float y,y2,ymin;
  bool const drawWaterfall = (bScroll || bRed) && !m_bReplot;
  double gain2d = pow(10.0,0.02*(m_plot2dGain));

  if (!m_bReplot && m_bReference != m_bReference0) {
    resizeEvent(NULL);
  }

//move current data down one line (must do this before attaching a QPainter object)
  int waterfallWidth = m_WaterfallPixmap.width();
  if(waterfallWidth<1) return;
  if(bScroll and !m_bReplot) {
    m_WaterfallPixmap.scroll(0,1,0,0,waterfallWidth,m_h1);
    m_waterfallRows.push_front ({m_pendingJttyRow,
        m_pendingJttyRow.reception && m_jttyRowsSinceTimestamp >= fontMetrics ().height (), {}, m_scale});
    if (m_waterfallRows.front ().timestamp) m_jttyRowsSinceTimestamp = 0;
    ++m_jttyRowsSinceTimestamp;
    if (m_waterfallRows.size () > static_cast<std::size_t> (m_h1)) m_waterfallRows.pop_back ();
    m_pendingJttyRow = {};
  }
  QPainter painter1(&m_WaterfallPixmap);
  if(m_bFirst or bRed or !m_bQ65_Sync or m_mode!=m_mode0
     or m_bResized or m_rxFreq!=m_rxFreq0) {
    m_2DPixmap = m_OverlayPixmap;
    m_bFirst=false;
    m_bResized=false;
    m_rxFreq0=m_rxFreq;
  }
  m_mode0=m_mode;
  QPainter painter2D(&m_2DPixmap);
  if(!painter2D.isActive()) return;
  QFont Font("Arial");
  Font.setPointSize(12);
  Font.setWeight(QFont::Normal);
  painter2D.setFont(Font);

  auto const& colors = plotColors (m_plotTheme);
  if(m_bLinearAvg) {
    painter2D.setPen (plotForeground (colors.linearAverage));
  } else if(m_bReference) {
    painter2D.setPen (plotForeground (colors.reference));
  } else {
    painter2D.setPen (plotForeground (colors.receive));
  }
  static QPoint LineBuf[MAX_SCREENSIZE];
  static QPoint LineBuf2[MAX_SCREENSIZE];
  static QPoint LineBuf3[MAX_SCREENSIZE];
  static QPoint LineBuf4[MAX_SCREENSIZE];
  j=0;
  j0=int(m_scale.startHz()/m_scale.fftBinWidthHz() + 0.5);
  int izVisible=XfromFreq(5000.0);
  if(izVisible>waterfallWidth) izVisible=waterfallWidth;
  if(izVisible<0) izVisible=0;
  int jz=izVisible*m_scale.binsPerPixel();

  if(bScroll and !m_bReplot) {
    m_j=0;
    int irow=-1;
    plotsave_(swide,&waterfallWidth,&m_h1,&irow);
  }

  int validBegin = 0;
  int validEnd = izVisible;
  if (!bScroll && !m_waterfallRows.empty ()) {
    auto const& saved = m_waterfallRows.front ().scale;
    if (!swide || saved.startHz () != m_scale.startHz () || saved.hzPerPixel () != m_scale.hzPerPixel ()) {
      std::tie (validBegin, validEnd) = loadWaterfallRow (0, izVisible);
      swide = m_replotRow.data ();
    }
  }
  if (!swide) return;
  m_swideDisplay.resize(waterfallWidth);
  std::copy(swide, swide + waterfallWidth, m_swideDisplay.data());
  float *swidePlot = m_swideDisplay.data();
  if (swidePlot[0] < 1.e29 && validEnd > validBegin) {
    flattenWaterfallRow (swidePlot, validBegin, validEnd, m_Flatten);
  }

  if(bScroll and !m_bReplot) {
    m_savgDisplay.clear();
    int savgBins = jz;
    int availableBins = NSMAX - j0;
    if(savgBins > availableBins) savgBins = availableBins;
    if(savgBins > 0) {
      m_savgDisplay.resize(savgBins);
      auto const * average = m_mode == "JTTY" ? m_jttyCumulative.data () : dec_data.savg;
      std::copy(average + j0, average + j0 + savgBins, m_savgDisplay.data());
      flat4_(m_savgDisplay.data(),&savgBins,&m_Flatten);
    }
  }

  ymin = 0;
  if (drawWaterfall) {
    drawWaterfallRow (painter1, swidePlot, m_j, izVisible);
    ++m_line;
  }

  auto const& saved = m_waterfallRows.empty () ? m_scale : m_waterfallRows.front ().scale;
  int const averageOffset = j0 - int (saved.startHz () / saved.fftBinWidthHz () + 0.5);
  float y2min=1.e30;
  float y2max=-1.e30;
  for(int i=0; i<izVisible; i++) {
    y=swidePlot[i] - ymin;
    y2=0;
    if(m_bCurrent) y2 = gain2d*y + m_plot2dZero;            //Current

    if (bScroll || m_bReplot) {
      float sum=0.0;
      int j = averageOffset + m_scale.binsPerPixel () * i;
      for(int k=0; k<m_scale.binsPerPixel() && j<m_savgDisplay.size(); ++k, ++j) {
        if (j >= 0 && saved.fftBinWidthHz () == m_scale.fftBinWidthHz ()) sum += m_savgDisplay[j];
      }
      m_sum[i]=sum;
    }
    if(m_bCumulative) y2=gain2d*(m_sum[i]/m_scale.binsPerPixel() + m_plot2dZero);
    if(m_Flatten==0) y2 += 15;                      //### could do better! ###

    if(m_bLinearAvg) {                                   //Linear Avg (yellow)
      float sum=0.0;
      int j=j0+m_scale.binsPerPixel()*i;
      int n=0;
      for(int k=0; k<m_scale.binsPerPixel() and j<NSMAX; k++) {
        sum += m_mode == "JTTY" ? m_jttyLinearAverage[j++] : spectra_.syellow[j++];
        n++;
      }
      if(n>0) y2=2.0*gain2d*sum/n + m_plot2dZero;
    }

    if(m_bReference) {                                   //Reference (red)
      float df_ref=12000.0/6912.0;
      int j=FreqfromX(i)/df_ref + 0.5;
      y2=spectra_.ref[j] + m_plot2dZero;
//      if(gain2d>1.5) y2=spectra_.filter[j] + m_plot2dZero;

    }

    if(i==izVisible-1 and !m_bQ65_Sync and !m_bTotalPower and (!m_bCurrent || j > 0)) {
      painter2D.drawPolyline(LineBuf,j);
    }
    if (m_bCurrent && (i < validBegin || i >= validEnd)) continue;
    LineBuf[j].setX(i);
    LineBuf[j].setY(int(0.9*m_h2-y2*m_h2/70.0));
    if(y2<y2min) y2min=y2;
    if(y2>y2max) y2max=y2;
    j++;
  }

  if(!drawWaterfall && !m_bReplot) {
    update();
    m_bScaleOK=true;
    return;
  }

  if (drawWaterfall && (swidePlot[0] > 1.0e29 || (m_mode == "FT4" && m_line == 34))) m_line = 0;
  if (drawWaterfall && m_mode != "JTTY" && m_line == fontMetrics ().height () && m_timestamp) {
    QString t;
    if(m_nUTC<0) {
      auto start = qt_truncate_date_time_to (QDateTime::currentDateTimeUtc(), m_TRperiod * 1e3)
        .toString (m_TRperiod < 60. ? "hh:mm:ss" : "hh:mm");
      t = QString {"%1    %2"}.arg (start, m_rxBand);
    } else {
      auto hr = m_nUTC / 10000;
      auto start = QTime {hr, (m_nUTC - 10000 * hr) / 100, m_nUTC % 100}
         .toString ((m_TRperiod < 60.0) or (m_mode=="JTTY") ? "hh:mm:ss" : "hh:mm");
      t = QString {"%1    %2"}.arg (start).arg (m_rxBand);
    }
    if (!m_waterfallRows.empty ()) m_waterfallRows.front ().intervalLabel = t;
  }

  if(m_mode=="JT4" or (m_mode=="Q65" and m_nSubMode>=3)) {
    DrawOverlay();
    QPen pen3 (plotForeground (Qt::yellow));                     //Mark freqs of JT4/Q65 single-tone msgs
    painter2D.setPen(pen3);
    Font.setWeight(QFont::Bold);
    painter2D.setFont(Font);
    int x1=XfromFreq(m_rxFreq);
    y=0.25*m_h2;
    painter2D.drawText(x1-4,y,"T");
    x1=XfromFreq(m_rxFreq+250);
    painter2D.drawText(x1-4,y,"M");
    x1=XfromFreq(m_rxFreq+500);
    painter2D.drawText(x1-4,y,"R");
    x1=XfromFreq(m_rxFreq+750);
    painter2D.drawText(x1-4,y,"73");
  }

  if(bRed and m_bQ65_Sync) {      //Plot the Q65 orange (current) and red (average) sync curves
    int k=0;
    int k2=0;
    std::ifstream f;
    f.open(m_redFile.toLatin1());
    if(f) {
      int x,y;
      float freq,xdt,smin,smax,sync_avg,sync_current;
      if(f >> xdt >> smin >> smax) {
        for(int i=0; i<99999; i++) {
          f >> freq >> sync_avg >> sync_current;
          if(!f or f.eof() or k>=MAX_SCREENSIZE or k2>=MAX_SCREENSIZE) break;
          x=XfromFreq(freq);
          // Plot the red curve only if we have averaged 2 or more Rx sequences.
          if(sync_avg > -99.0 and (smin!=0.0 or smax != 0.0)) {
            y=m_h2*(0.9 - 0.09*gain2d*gain2d*sync_avg) - m_plot2dZero - 10;
            LineBuf2[k2].setX(x);                            //Red sync curve
            LineBuf2[k2].setY(y);
            k2++;
          }
          y=m_h2*(0.9 - 0.09*gain2d*gain2d*sync_current) - m_plot2dZero;
          LineBuf3[k].setX(x);                            //Orange sync curve
          LineBuf3[k].setY(y);
          k++;
        }
        QPen pen0 (plotForeground (colors.transmit), 2);
        painter2D.setPen(pen0);
        if(smin!=0.0 or smax != 0.0) {
          painter2D.drawPolyline(LineBuf2,k2);
        }
        pen0.setColor (plotForeground (QColor {"orange"}));
        if (monochromePlot () || colorblindPlot ()) pen0.setStyle (Qt::DashLine);
        painter2D.setPen(pen0);
        painter2D.drawPolyline(LineBuf3,k);
        QString t;
        t = t.asprintf("DT = %6.2f",xdt);
        painter2D.setPen (plotForeground (Qt::white));
        Font.setWeight(QFont::Bold);
        painter2D.setFont(Font);
        painter2D.drawText(m_scale.width()-100,m_h2/2,t);
      }
    }
  }

  if(m_bTotalPower and m_pdB>1.0) {
    painter2D.setPen (plotForeground (colors.receive));
    if (!m_bReplot) {
      if(m_x==m_scale.width()-1) {
        for (int i=0; i<m_scale.width()-1; i++) {
          LineBuf4[i].setY(LineBuf4[i+1].y());
        }
      }
      int yy=m_h2 - 0.1*m_vpixperdiv*(m_pdB-20.0);
      LineBuf4[m_x].setX(m_x);
      LineBuf4[m_x].setY(yy);
      if(LineBuf4[m_scale.width()-1].y()==0) LineBuf4[m_scale.width()-1].setY(yy);
    }
    painter2D.drawPolyline(LineBuf4,m_x);
    if (!m_bReplot && m_x < m_scale.width()-1) ++m_x;
  }

  update();                                    //trigger a new paintEvent
  m_bScaleOK=true;
}

void CPlotter::drawRed(int ia, int ib, float swide[])
{
  m_ia=ia;
  m_ib=ib;
  draw(swide,false,true);
}

void CPlotter::replot()
{
  resizeEvent(NULL);
}

double CPlotter::waterfallGain () const
{
  return std::sqrt (m_scale.binsPerPixel () * m_waterfallAvg / 15.0) * std::pow (10.0, 0.015 * m_plotGain);
}

void CPlotter::drawWaterfallRow (QPainter& painter, float const * samples, int row, int visible, int start)
{
  auto const& plot = plotColors (m_plotTheme);
  if (visible > 0 && samples[0] > 1.4e30 && colorblindPlot ()) {
    // The saved row marks a TX period. Clear the gaps even when the pixmap scrolled.
    painter.fillRect (start, row, visible, 1, Qt::black);
    painter.setPen (QPen {plot.transmitBoundary, 1, Qt::DashLine});
    painter.drawLine (start, row, start + visible - 1, row);
    return;
  }
  painter.setPen (plotBackground (Qt::black));
  if (samples[0] > 1.e29 && samples[0] < 1.5e30) {
    painter.setPen (nightPlot () ? QColor {0x74, 0, 0} : plotForeground (plot.receiveBoundary));
  }
  if (samples[0] > 1.4e30) painter.setPen (plotForeground (plot.transmitBoundary));
  auto const& colors = m_appearanceColors.isEmpty () ? g_ColorTbl : m_appearanceColors;
  auto const gain = waterfallGain ();
  for (int i = 0; i < visible; ++i) {
    auto const sample = samples[i];
    auto const level = std::isnan (sample) ? 0.f : sample;
    float const scaled = 10.0 * gain * level + m_plotZero;
    auto const colorIndex = static_cast<int> (std::clamp (scaled, 0.f, 254.f));
    if (sample < 1.e29) painter.setPen (colors[colorIndex]);
    painter.drawPoint (start + i, row);
  }
}

void CPlotter::drawWaterfallLabel (QPainter& painter, int y, QString const& label)
{
  painter.setPen (plotForeground (Qt::white));
  QRect const rect {5, y, m_scale.width () - 10, painter.fontMetrics ().height ()};
  auto const alignment = (m_timestamp == 2 ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignTop;
  if (monochromePlot ()) {
    auto const box = painter.fontMetrics ().boundingRect (rect, alignment, label).adjusted (-1, 0, 1, 0);
    painter.fillRect (box, plotBackground (Qt::black));
  }
  painter.drawText (rect, alignment, label);
}

void CPlotter::drawWaterfallLabels (QPainter& painter)
{
  if (!m_timestamp || m_waterfallRows.empty ()) return;
  int const visibleHeight = std::max (0, m_h1 - waterfallTop ());
  if (visibleHeight <= 0 || m_scale.width () <= 10) return;
  painter.save ();
  painter.setClipRect (0, waterfallTop (), m_scale.width (), visibleHeight);
  int const rowCount = std::min (static_cast<int> (m_waterfallRows.size ()), visibleHeight);
  if (m_mode == "JTTY") {
    for (int row = 0; row < rowCount; ++row) {
      auto const& saved = m_waterfallRows[row];
      if (!saved.audio.reception || (!saved.timestamp && !saved.audio.gap)) continue;
      QString label = QDateTime::fromMSecsSinceEpoch (saved.audio.utcEndMs, Qt::UTC).toString ("hh:mm:ss");
      if (saved.audio.gap && !saved.audio.endOfFile) label += "  " + tr ("Input interrupted");
      drawWaterfallLabel (painter, waterfallTop () + row, label);
    }
  } else {
    for (int row = 0; row < rowCount; ++row) {
      auto const& label = m_waterfallRows[row].intervalLabel;
      if (!label.isEmpty ()) drawWaterfallLabel (painter, waterfallTop () + row, label);
    }
  }
  painter.restore ();
}

std::pair<int, int> CPlotter::loadWaterfallRow (int row, int visible)
{
  int width = m_WaterfallPixmap.width ();
  m_replotRow.resize (width);
  plotsave_ (m_replotRow.data (), &width, &m_h1, &row);
  if (visible <= 0 || m_replotRow[0] > 1.e29) return {0, 0};

  auto const& saved = m_waterfallRows[row].scale;
  double const hzPerPixel = saved.hzPerPixel ();
  int const srcBegin = saved.startHz () < 0
    ? std::clamp (int (std::ceil (-saved.startHz () / hzPerPixel)), 0, width)
    : 0;
  double const maxSrcHz = (NSMAX - 1) * saved.fftBinWidthHz ();
  int const srcEnd = std::clamp (
    int (std::floor ((maxSrcHz - saved.startHz ()) / hzPerPixel)), 0, width);
  if (saved.startHz () == m_scale.startHz () && hzPerPixel == m_scale.hzPerPixel ()) {
    return {std::min (srcBegin, visible), std::min (srcEnd, visible)};
  }

  // Always sample the original row so repeated resizing cannot blur a trace.
  // Keep narrow peaks when several saved pixels fall in one display pixel.
  m_swideDisplay.fill (0.f, width);
  double const offset = (m_scale.startHz () - saved.startHz ()) / hzPerPixel;
  double const step = m_scale.hzPerPixel () / hzPerPixel;
  int validBegin = visible;
  int validEnd = 0;
  for (int x = 0; x < visible; ++x) {
    int const rawFirst = qRound (offset + x * step);
    int const rawLast = std::max (rawFirst + 1, qRound (offset + (x + 1) * step));
    int const first = std::max (srcBegin, rawFirst);
    int const last = std::min (srcEnd, rawLast);
    if (first >= last) continue;
    float peak = m_replotRow[first];
    for (int i = first + 1; i < last; ++i) peak = std::max (peak, m_replotRow[i]);
    m_swideDisplay[x] = peak;
    validBegin = std::min (validBegin, x);
    validEnd = x + 1;
  }
  m_replotRow.swap (m_swideDisplay);
  return validBegin < validEnd ? std::pair {validBegin, validEnd} : std::pair {0, 0};
}

void CPlotter::drawSavedWaterfall()
{
  if (m_bReplot || m_WaterfallPixmap.isNull ()) return;
  int waterfallWidth = m_WaterfallPixmap.width ();
  int visible = qMin (XfromFreq (5000.), waterfallWidth);
  QScopedValueRollback<bool> const repainting {m_bReplot, true};
  m_WaterfallPixmap.fill (plotBackground (Qt::black));
  if (m_waterfallRows.empty ()) {
    m_2DPixmap = m_OverlayPixmap;
    update ();
    return;
  }
  int const rowCount = static_cast<int> (m_waterfallRows.size ());
  {
    QPainter painter (&m_WaterfallPixmap);
    for (int row = 0; row < rowCount; ++row) {
      auto const [validBegin, validEnd] = loadWaterfallRow (row, visible);
      if (m_replotRow[0] > 1.e29) {
        drawWaterfallRow (painter, m_replotRow.constData (), row, visible);
      } else if (validEnd > validBegin) {
        flattenWaterfallRow (m_replotRow.data (), validBegin, validEnd, m_Flatten);
        drawWaterfallRow (painter, m_replotRow.constData () + validBegin, row,
                          validEnd - validBegin, validBegin);
      }
    }
  }
  m_bFirst = true;
  draw (nullptr, false, m_mode == "Q65" && m_bQ65_Sync);
  update ();
}

void CPlotter::setJttySpectrum (
    std::array<float, JttySpectrumFrame::BinCount> const& cumulative,
    std::array<float, JttySpectrumFrame::BinCount> const& linearAverage)
{
  m_jttyCumulative = cumulative;
  m_jttyLinearAverage = linearAverage;
}

int CPlotter::waterfallTop () const
{
  return 30;
}

int CPlotter::callStripTop () const
{
  return std::max (waterfallTop (), m_h1 - callStripHeight);
}

void CPlotter::setCallsEnabled (bool enabled)
{
  if (enabled == m_callsEnabled) return;
  m_callsEnabled = enabled;
  if (m_mode == "FT8" || m_mode == "FT4") update ();   // the waterfall moves up or down
}

void CPlotter::setCallLabels (QVector<WaterfallCalls::Label> const& labels)
{
  if (labels.size () == m_callLabels.size ()) {
    bool same = true;
    for (int i = 0; i < labels.size () && same; ++i) {
      same = labels[i].call == m_callLabels[i].call && labels[i].freq == m_callLabels[i].freq
        && labels[i].kind == m_callLabels[i].kind && labels[i].line == m_callLabels[i].line;
    }
    if (same) return;
  }
  m_callLabels = labels;
  if (hasCallStrip ()) update ();
}

// The one font of the call labels: layout (and so the click boxes) and drawing
// both use it, so the boxes always match the drawn text.
QFont CPlotter::callLabelFont ()
{
  QFont font ("Arial");
  font.setPointSize (10);       // two rows in a 32 px strip
  font.setBold (true);
  return font;
}

QVector<CPlotter::PlacedCall> CPlotter::layoutCallLabels () const
{
  if (!hasCallStrip ()) return {};
  int const width = m_scale.width ();
  if (width <= 0 || !(m_scale.hzPerPixel () > 0.0)) return {};
  int const rowHeight = callStripHeight / 2;
  int const top = callStripTop ();
  int const rows = (m_h1 - top) / rowHeight;
  if (rows <= 0) return {};
  QFontMetrics const fm {callLabelFont ()};
  auto const placed = WaterfallCalls::place (
      m_callLabels,
      [this] (double f) {return m_scale.unclampedXFromFreqHz (f);},
      [&fm] (QString const& call) {return double (fm.horizontalAdvance (call));},
      width, rows);
  QVector<PlacedCall> out;
  for (auto const& p : placed) {
    auto const& label = m_callLabels[p.index];
    int const w = fm.horizontalAdvance (label.call);
    int const x = int (p.xCentre) - w / 2;
    out.append ({label, QRect (x, top + p.row * rowHeight, w, rowHeight)});
  }
  return out;
}

QStringList CPlotter::shownCallLabels () const
{
  QStringList calls;
  for (auto const& p : layoutCallLabels ()) calls << p.label.call;
  return calls;
}

QRect CPlotter::callLabelBox (QRect const& textRect)
{
  return textRect.adjusted (-3, 0, 3, 0);
}

bool CPlotter::isOnCallLabel (QPoint const& pos) const
{
  if (!hasCallStrip ()) return false;
  for (auto const& p : layoutCallLabels ()) {
    if (callLabelBox (p.rect).contains (pos)) return true;
  }
  return false;
}

QRect CPlotter::callLabelRect (QString const& call) const
{
  for (auto const& p : layoutCallLabels ()) {
    if (p.label.call == call) return p.rect;
  }
  return {};
}

void CPlotter::drawCallStrip (QPainter& painter)
{
  painter.save ();
  painter.setFont (callLabelFont ());
  auto const& colors = plotColors (m_plotTheme);
  auto const background = colorblindPlot () ? QColor {"#181818"} : QColor {0x18, 0x18, 0x18, 0xe0};
  for (auto const& p : layoutCallLabels ()) {
    QColor colour {0xe0, 0xe0, 0xe0};
    switch (p.label.kind) {
    case WaterfallCalls::Kind::Me: colour = colors.addressedCall; break;
    case WaterfallCalls::Kind::Own: colour = QColor (0xff, 0xe0, 0x60); break;
    case WaterfallCalls::Kind::Cq: colour = colors.cqCall; break;
    case WaterfallCalls::Kind::Other: break;
    }
    // Glyphs can extend past their advance width into the box padding.
    auto const box = callLabelBox (p.rect);
    painter.fillRect (box, plotBackground (background));
    painter.setPen (plotForeground (colour));
    painter.drawText (box, Qt::AlignCenter, p.label.call);
  }
  painter.restore ();
}

void CPlotter::DrawOverlay()                   //DrawOverlay()
{
  if(m_OverlayPixmap.isNull()) return;
  if(m_WaterfallPixmap.isNull()) return;
  auto const grid = m_scale.gridLayout();
  int x,y,x1,x2,x3,x4,x5,x6;

  auto const& colors = plotColors (m_plotTheme);
  auto const light = m_plotTheme == Theme::Id::Light;
  QPen penOrange (plotForeground (QColor {255, 165, 0}), 3);
  QPen const receivePen (plotForeground (light ? QColor {15, 153, 105} : colors.receive), 3);
  QPen const transmitPen (plotForeground (colors.transmit), 3, monochromePlot () ? Qt::DashLine : Qt::SolidLine);
  auto const gridColor = nightPlot () ? QColor {0x74, 0, 0} : plotForeground (colors.grid);
  QPainter painter(&m_OverlayPixmap);
  painter.setBackground (palette ().brush (backgroundRole ()));
  int const overlayWidth = m_Size.width ();
  int const overlayHeight = m_h2;
  int const overlayRight = drawablePixel (overlayWidth, overlayWidth);
  int const overlayBottom = drawablePixel (overlayHeight, overlayHeight);
  QLinearGradient gradient(0, 0, 0 ,m_h2);     //fill background with gradient
  gradient.setColorAt (1, plotBackground (colors.spectrumBottom));
  gradient.setColorAt (0, plotBackground (colors.spectrumTop));
  if (monochromePlot ()) painter.setPen (plotBackground (Qt::black));
  painter.setBrush(gradient);
  painter.drawRect(0, 0, overlayRight, overlayBottom);
  painter.setBrush(Qt::SolidPattern);

  if(!m_bTotalPower) {
    for( int i=1; i<grid.overlayDivisionCount; i++) { //draw vertical grids
      x = int(i*grid.pixelsPerDivision) - grid.verticalGridOffsetPixels;
      if(x >= 0 and x<=m_scale.width()) {
        painter.setPen(QPen (gridColor, 1, Qt::DotLine));
        x = drawablePixel (x, overlayWidth);
        painter.drawLine(x, 0, x , overlayBottom);
      }
    }
  }

  painter.setPen(QPen (gridColor, 1, Qt::DotLine));
  if(m_bTotalPower) painter.setPen(QPen (gridColor, 1, Qt::DashLine));
  for( int i=1; i<VERT_DIVS; i++) {                 //draw horizontal grids
    y = int(i*m_vpixperdiv);
    if(m_bTotalPower) {
        painter.drawLine(15, y, overlayRight, y);
    } else {
        painter.drawLine(0, y, overlayRight, y);
    }
  }

  if(m_bTotalPower) {
    painter.setPen (plotForeground (Qt::white));
    for( int i=1; i<VERT_DIVS; i++) {               //draw horizontal grids
      y = int(i*m_vpixperdiv);
      painter.drawText(0,y+5,QString::number(10*(VERT_DIVS-i) + 20));
    }
  }

  if(m_bTotalPower and m_h2>100) {
    painter.setPen(QPen (gridColor, 1, Qt::DotLine));
    for( int i=1; i<5*VERT_DIVS; i++) {             //draw horizontal 2 dB grids
      if(i%5 > 0) {
        y = int(0.2*i*m_vpixperdiv);
        painter.drawLine(0, y, overlayRight, y);
      }
    }
  }

  QRect rect0;
  m_ScalePixmap.fill (plotBackground (light ? Qt::white : Qt::black));
  QPainter painter0(&m_ScalePixmap);
  painter0.setBackground (palette ().brush (backgroundRole ()));
  int const scaleWidth = m_scale.width ();
  int const scaleRight = drawablePixel (scaleWidth, scaleWidth);
  int const scaleBottom = drawablePixel (kScaleHeight, kScaleHeight);

  //create Font to use for scales
  QFont Font("Arial");
  Font.setPointSize(12);
  Font.setWeight(QFont::Normal);
  painter0.setFont(Font);
  painter0.setPen (plotForeground (light ? Qt::black : Qt::white));
  painter0.drawRect(0, 0, scaleRight, scaleBottom);
//draw tick marks on upper scale
  for( int i=0; i<grid.scaleDivisionCount; i++) {    //major ticks
    x = (int)((grid.firstMajorDivisionOffset+i)*grid.pixelsPerDivision);
    painter0.drawLine(drawablePixel(x, scaleWidth), 18,
                      drawablePixel(x, scaleWidth), scaleBottom);
  }
  for( int i=1; i<grid.minorDivisionCount*grid.scaleDivisionCount; i++) { //minor ticks
    x = i*grid.pixelsPerDivision/grid.minorDivisionCount;
    painter0.drawLine(drawablePixel(x, scaleWidth), 24,
                      drawablePixel(x, scaleWidth), scaleBottom);
  }

  //draw frequency values
  for( int i=0; i<=grid.scaleDivisionCount; i++) {
    x = (int)((grid.firstMajorDivisionOffset+i)*grid.pixelsPerDivision
              - grid.pixelsPerDivision/2);
    if(int(x+grid.pixelsPerDivision/2) > 70) {
      rect0.setRect(x,0, (int)grid.pixelsPerDivision, 20);
      painter0.drawText(rect0, Qt::AlignHCenter|Qt::AlignVCenter,grid.labels[i]);
    }
  }

  float bw=signalBandwidth();
  if(m_mode=="JT4") {                        //JT4
    painter0.setPen(receivePen);
    x1=XfromFreq(m_rxFreq-m_tol);
    x2=XfromFreq(m_rxFreq+m_tol);
    painter0.drawLine(drawablePixel(x1, scaleWidth), scaleBottom,
                      drawablePixel(x2, scaleWidth), scaleBottom);
    for(int i=0; i<4; i++) {
      x1=XfromFreq(m_rxFreq+bw*i/3.0);
      int j=24;
      if(i==0) j=18;
      painter0.drawLine(drawablePixel(x1, scaleWidth), j,
                        drawablePixel(x1, scaleWidth), scaleBottom);
    }
    painter0.setPen(transmitPen);
    for(int i=0; i<4; i++) {
      x1=XfromFreq(m_txFreq+bw*i/3.0);
      painter0.drawLine(drawablePixel(x1, scaleWidth), 12,
                        drawablePixel(x1, scaleWidth), 18);
    }
  }

  painter0.setPen(receivePen);
  if(m_mode=="WSPR") {
    x1=XfromFreq(1400);
    x2=XfromFreq(1600);
    painter0.drawLine(drawablePixel(x1, scaleWidth), 26,
                      drawablePixel(x2, scaleWidth), 26);
  }

  if(m_mode=="FST4W") {
    x1=XfromFreq(m_rxFreq-m_tol);
    x2=XfromFreq(m_rxFreq+m_tol);
    painter0.drawLine(drawablePixel(x1, scaleWidth), 26,
                      drawablePixel(x2, scaleWidth), 26);
  }

  if(m_mode=="FreqCal") {                   //FreqCal
    x1=XfromFreq(m_rxFreq-m_tol);
    x2=XfromFreq(m_rxFreq+m_tol);
    painter0.drawLine(drawablePixel(x1, scaleWidth), scaleBottom,
                      drawablePixel(x2, scaleWidth), scaleBottom);
    x1=XfromFreq(m_rxFreq);
    painter0.drawLine(drawablePixel(x1, scaleWidth), 24,
                      drawablePixel(x1, scaleWidth), scaleBottom);
  }

  int yh=5;
  int yTxTop=12;
  int yRxBottom=yTxTop + 2*yh + 4;
  if(m_mode=="JT9" or m_mode=="JT65" or m_mode=="Q65" or m_mode=="FT8"
     or m_mode=="FT4" or m_mode.startsWith("FST4") or m_mode=="JTTY") {

    if(m_mode=="FST4" and !m_bSingleDecode) {
      x1=XfromFreq(m_nfa);
      x2=XfromFreq(m_nfb);
      painter0.drawLine(drawablePixel(x1, scaleWidth), 25,
                        drawablePixel(x1 + 5, scaleWidth), scaleBottom);
      painter0.drawLine(drawablePixel(x1, scaleWidth), 25,
                        drawablePixel(x1 + 5, scaleWidth), 20);
      painter0.drawLine(drawablePixel(x2, scaleWidth), 25,
                        drawablePixel(x2 - 5, scaleWidth), scaleBottom);
      painter0.drawLine(drawablePixel(x2, scaleWidth), 25,
                        drawablePixel(x2 - 5, scaleWidth), 20);
    }

    if(m_mode=="Q65" or m_mode=="JTTY" or (m_mode=="JT65" and m_bVHF) or
            (m_mode=="FT8" and m_bSuperHound)) {
      painter0.setPen(receivePen);
      x1=XfromFreq(m_rxFreq-m_tol);
      x2=XfromFreq(m_rxFreq+m_tol);
      painter0.drawLine(drawablePixel(x1, scaleWidth), 26,
                        drawablePixel(x2, scaleWidth), 26);
      x1=XfromFreq(m_rxFreq);
      painter0.drawLine(drawablePixel(x1, scaleWidth), 20,
                        drawablePixel(x1, scaleWidth), 26);

      if(m_mode=="JT65") {
        painter0.setPen(penOrange);
        x3=XfromFreq(m_rxFreq+20.0*bw/65.0);    //RO
        painter0.drawLine(drawablePixel(x3, scaleWidth), 20,
                          drawablePixel(x3, scaleWidth), 26);
        x4=XfromFreq(m_rxFreq+30.0*bw/65.0);    //RRR
        painter0.drawLine(drawablePixel(x4, scaleWidth), 20,
                          drawablePixel(x4, scaleWidth), 26);
        x5=XfromFreq(m_rxFreq+40.0*bw/65.0);    //73
        painter0.drawLine(drawablePixel(x5, scaleWidth), 20,
                          drawablePixel(x5, scaleWidth), 26);
      }
      painter0.setPen(receivePen);
      x6=XfromFreq(m_rxFreq+bw);             //Highest tone
      if(m_mode=="FT8" and m_bSuperHound) x6=XfromFreq(m_rxFreq+1500.0);
      painter0.drawLine(drawablePixel(x6, scaleWidth), 20,
                        drawablePixel(x6, scaleWidth), 26);

    } else {
      // RX goalpost opens upward.
      painter0.setPen(receivePen);
      x1=XfromFreq(m_rxFreq);
      x2=XfromFreq(m_rxFreq+bw);
      painter0.drawLine(drawablePixel(x1, scaleWidth), yRxBottom-yh,
                        drawablePixel(x1, scaleWidth), yRxBottom);
      painter0.drawLine(drawablePixel(x1, scaleWidth), yRxBottom,
                        drawablePixel(x2, scaleWidth), yRxBottom);
      painter0.drawLine(drawablePixel(x2, scaleWidth), yRxBottom-yh,
                        drawablePixel(x2, scaleWidth), yRxBottom);
      if(m_mode.startsWith("FST4")) {
        x1=XfromFreq(m_rxFreq-m_tol);
        x2=XfromFreq(m_rxFreq+m_tol);
        painter0.drawLine(drawablePixel(x1, scaleWidth), 26,
                          drawablePixel(x2, scaleWidth), 26);
      }
    }
  }

  QPainter overPainter(&m_DialOverlayPixmap);
  if (m_bars) {
    if (!overPainter.isActive()) overPainter.begin(this);
    overPainter.setCompositionMode(QPainter::CompositionMode_Source);
    overPainter.fillRect(0, 0, m_Size.width(), m_h, Qt::transparent);
  }

  auto const drawPassband = [&] (int left, int right, QColor color, bool transmit) {
    int const bottom = drawablePixel (m_h, m_h);
    QLine const edges[] {
      {drawablePixel (left, m_Size.width ()), 0,
       drawablePixel (left, m_Size.width ()), bottom},
      {drawablePixel (right, m_Size.width ()), 0,
       drawablePixel (right, m_Size.width ()), bottom}
    };
    auto const dashed = transmit && (colorblindPlot () || monochromePlot ());
    QPen pen {plotForeground (color), 1, dashed ? Qt::DashLine : Qt::SolidLine};
    if (colorblindPlot ()) {
      QPen outline {Qt::black, 3, Qt::SolidLine, Qt::FlatCap};
      pen.setCapStyle (Qt::FlatCap);
      if (dashed) {
        // QPen measures dashes in pen widths. Keep the outline out of the RX gaps.
        pen.setDashPattern ({6., 4.});
        outline.setDashPattern ({2., 4. / 3.});
      }
      overPainter.setPen (outline);
      overPainter.drawLines (edges, 2);
    }
    overPainter.setPen (pen);
    overPainter.drawLines (edges, 2);
  };

  if(m_mode.startsWith("FT") or m_mode.startsWith("JT") or m_mode=="Q65" or m_mode.startsWith("FST4")) {
    x1=XfromFreq(m_rxFreq);
    if(m_mode=="FT8" and m_bSuperHound) {
      x2=XfromFreq(m_rxFreq+1500);
    } else {
      x2=XfromFreq(m_rxFreq+bw);
    }
    if (m_bars) {
      drawPassband (x1, x2, colors.receive, false);
    }
  }

  // TX passband bars
  if(m_mode.startsWith("FT") or m_mode.startsWith("JT") or m_mode=="Q65" or m_mode.startsWith("FST4")
     or m_mode.mid(0,4)=="WSPR") {
    x1=XfromFreq(m_txFreq);
    x2=XfromFreq(m_txFreq+bw);
    if(m_mode=="FT8" and m_bSuperFox) x2=XfromFreq(m_txFreq+1500.0);
    if(m_mode=="WSPR") {
      bw=4*12000.0/8192.0;                  //WSPR
      x1=XfromFreq(m_txFreq-0.5*bw); x2=XfromFreq(m_txFreq+0.5*bw);
    }
    if (m_bars) {
      drawPassband (x1, x2, colors.transmit, true);
    }
  }

  // TX goalpost opens downward.
  if(m_mode=="JT9" or m_mode=="JT65" or m_mode.mid(0,4)=="WSPR" or m_mode=="Q65"
     or m_mode=="FT8" or m_mode=="FT4" or m_mode.startsWith("FST4") or m_mode=="JTTY") {
    painter0.setPen(transmitPen);
    x1=XfromFreq(m_txFreq);
    if(m_mode=="FT8" and m_bSuperFox) {
      x2=XfromFreq(m_txFreq+1500.0);
    } else {
      x2=XfromFreq(m_txFreq+bw);
    }
    if(m_mode=="WSPR") {
      bw=4*12000.0/8192.0;                  //WSPR
      x1=XfromFreq(m_txFreq-0.5*bw);
      x2=XfromFreq(m_txFreq+0.5*bw);
    }
    x1 = drawablePixel(x1, scaleWidth);
    x2 = drawablePixel(x2, scaleWidth);
    painter0.drawLine(x1,yTxTop,x1,yTxTop+yh);
    painter0.drawLine(x1,yTxTop,x2,yTxTop);
    painter0.drawLine(x2,yTxTop,x2,yTxTop+yh);
  }

  QPainter hoverPainter(&m_HoverOverlayPixmap);
  if (m_bars) {
    if (!hoverPainter.isActive()) hoverPainter.begin(this);
//    if(m_mode=="FT8" and m_bSuperHound) bw=1500;  // not useful for the white bars
    int const fwidth = (m_scale.hzPerPixel () > 0.0 && bw > 0.0f)
      ? qRound (bw / m_scale.hzPerPixel ()) : 0;
    hoverPainter.setCompositionMode(QPainter::CompositionMode_Source);
    hoverPainter.fillRect(0, 0, m_Size.width(), m_h, Qt::transparent);
    hoverPainter.setPen (plotForeground (Qt::white));
    int const hoverBottom = drawablePixel (m_h, m_h);
    hoverPainter.drawLine(0, kScaleHeight, 0, hoverBottom);              // first slot, left line hover
    if (fwidth > 0 && fwidth < m_Size.width ()) {
      hoverPainter.drawLine(fwidth, kScaleHeight, fwidth, hoverBottom);
    }
  }

  if(m_dialFreq>10.13 and m_dialFreq< 10.15 and m_mode.mid(0,4)!="WSPR" and m_mode!="FST4W") {
    float f1=1.0e6*(10.1401 - m_dialFreq);
    float f2=f1+200.0;
    x1=XfromFreq(f1);
    x2=XfromFreq(f2);
    if(x1<=m_scale.width() and x2>=0) {
      painter0.setPen(penOrange);               //Mark WSPR sub-band orange
      painter0.drawLine(drawablePixel(x1, scaleWidth), 9,
                        drawablePixel(x2, scaleWidth), 9);
    }
  }
}

int CPlotter::XfromFreq(float f)                               //XfromFreq()
{
  return m_scale.xFromFreqHz(f);
}

float CPlotter::FreqfromX(int x)                               //FreqfromX()
{
  return m_scale.freqHzFromX(x);
}

void CPlotter::SetRunningState(bool running)              //SetRunningState()
{
  m_Running = running;
}

void CPlotter::setPlotZero(int plotZero)                  //setPlotZero()
{
  m_plotZero=plotZero;
}

int CPlotter::plotZero()                                  //PlotZero()
{
  return m_plotZero;
}

void CPlotter::setPlotGain(int plotGain)                  //setPlotGain()
{
  m_plotGain=plotGain;
}

int CPlotter::plotGain()                                 //plotGain()
{
  return m_plotGain;
}

int CPlotter::plot2dGain()                                //plot2dGain
{
  return m_plot2dGain;
}

void CPlotter::setPlot2dGain(int n)                       //setPlot2dGain
{
  m_plot2dGain=n;
  update();
}

int CPlotter::plot2dZero()                                //plot2dZero
{
  return m_plot2dZero;
}

void CPlotter::setPlot2dZero(int plot2dZero)              //setPlot2dZero
{
  m_plot2dZero=plot2dZero;
}

void CPlotter::setStartFreq(int f)                    //SetStartFreq()
{
  m_scale.setStartHz(f);
  updateAutoBins ();
  resizeEvent(NULL);
  DrawOverlay();
  update();
}

int CPlotter::startFreq()                              //startFreq()
{
  return m_scale.startHz();
}

int CPlotter::plotWidth(){return m_scale.width();}                //plotWidth
void CPlotter::UpdateOverlay() {DrawOverlay();}                  //UpdateOverlay
void CPlotter::setDataFromDisk(bool b) {m_dataFromDisk=b;}       //setDataFromDisk

void CPlotter::updateAutoBins ()
{
  int const bins = m_autoEndHz ? m_scale.binsToCover (m_autoEndHz, m_maxBins) : m_manualBins;
  if (bins == m_scale.binsPerPixel ()) return;
  m_scale.setBinsPerPixel (bins);
  emit autoBinsChanged (bins);
}

void CPlotter::setAutoBins (int endHz, int maximum)
{
  m_autoEndHz = endHz;
  m_maxBins = maximum;
  updateAutoBins ();
  ensureBackingPixmaps (true, true);
}

void CPlotter::setBinsPerPixel(int n)                         //setBinsPerPixel
{
  m_manualBins = n;
  if (m_autoEndHz) return;
  m_scale.setBinsPerPixel(n);
  if (!m_waterfallRows.empty ()) {
    ensureBackingPixmaps (true, true);
    return;
  }
  DrawOverlay();                         //Redraw scales and ticks
  update();                              //trigger a new paintEvent}
}

int CPlotter::binsPerPixel()                                   //binsPerPixel
{
  return m_scale.binsPerPixel();
}

void CPlotter::setWaterfallAvg(int n)                         //setNavg
{
  m_waterfallAvg = n;
}

void CPlotter::setRxFreq (int x)                               //setRxFreq
{
  m_rxFreq = x;         // x is freq in Hz
  DrawOverlay();
  update();
}

int CPlotter::rxFreq() {return m_rxFreq;}                      //rxFreq

void CPlotter::leaveEvent(QEvent *event)
{
    m_lastMouseX = -1;
    m_lastPaintedX = -1;
    event->ignore();
}

void CPlotter::mouseMoveEvent (QMouseEvent * event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
  auto const global_position = event->globalPosition().toPoint();
#else
  auto const global_position = event->globalPos();
#endif
  int x=event->pos().x();
  if(x < 0) x = 0;
  if(x>m_Size.width()) x = m_Size.width();
  if(m_freq) m_pos = global_position;
  m_lastMouseX = x;
  update();

  event->ignore();
  if(m_freq) {
    if (!m_bTotalPower){
        QToolTip::showText(global_position,QString::number(int(FreqfromX(x))),this);
    } else {
        int y=event->pos().y();
        float pdB=10.0*(m_h-y)/m_vpixperdiv + 20.0;
        if(y<(m_h-m_h2)) {
            QToolTip::showText(global_position,QString::number(int(FreqfromX(x))),this);
        } else {
            QString t;
            t=t.asprintf("%4.1f dB",pdB);
            QToolTip::showText(global_position,t,this);
        }
    }
  }
  QWidget::mouseMoveEvent(event);
}

void CPlotter::mouseReleaseEvent (QMouseEvent * event)
{
  bool rightbutton = (event->button() & Qt::RightButton);
  bool leftbutton = (event->button() & Qt::LeftButton);
  bool shift = (event->modifiers() & Qt::ShiftModifier);
  if (rightbutton) {
     leftbutton = true;
     shift = true;
  }
  if (leftbutton) {
    int x=event->pos().x();
    if(x<0) x=0;
    if(x>m_Size.width()) x=m_Size.width();
    bool ctrl = (event->modifiers() & Qt::ControlModifier);
    if(!shift and m_mode=="FST4W") return;
    int newFreq = int(FreqfromX(x)+0.5);
    // A click on a call label = that signal. Keep this block above the read
    // of m_txFreq below: callClicked's slot in MainWindow sets the Tx
    // frequency (Tx on call) before oldTxFreq is read, and that is the only
    // reason setFreq1 (newFreq, oldTxFreq) does not put the old Tx frequency back.
    if (hasCallStrip ()) {
      for (auto const& p : layoutCallLabels ()) {
        if (callLabelBox (p.rect).contains (event->pos ())) {
          newFreq = int (p.label.freq + 0.5f);
          if (!shift) emit callClicked (p.label.call, newFreq);
          break;
        }
      }
    }
    int oldTxFreq = m_txFreq;
    int oldRxFreq = m_rxFreq;
    if (ctrl and m_mode!="FST4W") {
      emit setFreq1 (newFreq, newFreq);
    } else if (shift) {
      emit setFreq1 (oldRxFreq, newFreq);
    } else {
      emit setFreq1(newFreq,oldTxFreq);
    }

    int n=1;
    if(ctrl) n+=100;
    emit freezeDecode1(n);
  }
  else {
    event->ignore ();           // let parent handle
  }
//  replot();                // ### Not needed?  ###
}

void CPlotter::mouseDoubleClickEvent (QMouseEvent * event)
{
    bool rightbutton = (event->button() & Qt::RightButton);
    bool leftbutton = (event->button() & Qt::LeftButton);
    bool ctrl = (event->modifiers() & Qt::ControlModifier);
  // FT8, FT4: a double-click on a call label starts a QSO with that station,
  // as a double-click on its decode line does; the waterfall is not involved
  if (leftbutton && hasCallStrip () && m_mode != "JTTY") {
    for (auto const& p : layoutCallLabels ()) {
      if (callLabelBox (p.rect).contains (event->pos ())) {
        if (!p.label.line.isEmpty ()) emit callDoubleClicked (p.label.line, event->modifiers ());
        return;
      }
    }
  }
  if (leftbutton and m_mode=="JTTY" and !ctrl) {
    int const row = event->pos().y() - waterfallTop();
    bool const onLabel = isOnCallLabel (event->pos ());       // a label covers that row
    if (!onLabel && row >= 0 && static_cast<std::size_t> (row) < m_waterfallRows.size ()) {
      auto const& audio = m_waterfallRows[row].audio;
      if (audio.hasAudio ()) emit jttyDecodeAgainAtSample (audio.reception, audio.endSample);
    }
  } else if (leftbutton) {
    int n=2;
    if(ctrl) n+=100;
    emit freezeDecode1(n);
  } else if (rightbutton) {
      int x=event->pos().x();
      if(x<0) x=0;
      if(x>m_Size.width()) x=m_Size.width();
      int newFreq = int(FreqfromX(x)+0.5);
      if (m_mode!="FST4W") emit setFreq1 (newFreq, newFreq);
      int n=1;
      if(ctrl) n+=100;
      emit freezeDecode1(n);
  } else {
      event->ignore ();           // let parent handle
  }
}

float CPlotter::signalBandwidth (QString const& mode, int nSubMode, double TRperiod, int jt9_nsps)
{
  float bw=9.0*12000.0/jt9_nsps;               //JT9
  if(mode=="FT4") bw=3*12000.0/576.0;      //FT4  ### (3x, or 4x???) ###
  if(mode=="FT8") bw=7*12000.0/1920.0;     //FT8
  if(mode=="JTTY") bw=3*12000.0/384.0;     //JTTY
  if(mode.startsWith("FST4")) {
    int h=int(pow(2.0,nSubMode));
    int nsps=800;
    if(TRperiod==30) nsps=1680;
    if(TRperiod==60) nsps=4000;
    if(TRperiod==120) nsps=8400;
    if(TRperiod==300) nsps=21504;
    if(TRperiod==900) nsps=66560;
    if(TRperiod==1800) nsps=134400;
    float baud=12000.0/nsps;
    bw=3.0*h*baud;
  }
  if(mode=="JT4") {                        //JT4
    bw=3*11025.0/2520.0;                     //Max tone spacing (3/4 of actual BW)
    if(nSubMode==1) bw=2*bw;
    if(nSubMode==2) bw=4*bw;
    if(nSubMode==3) bw=9*bw;
    if(nSubMode==4) bw=18*bw;
    if(nSubMode==5) bw=36*bw;
    if(nSubMode==6) bw=72*bw;
  }
  if(mode=="JT9" and nSubMode>0) {     //JT9
    bw=8.0*12000.0/jt9_nsps;
    if(nSubMode==1) bw=2*bw;   //B
    if(nSubMode==2) bw=4*bw;   //C
    if(nSubMode==3) bw=8*bw;   //D
    if(nSubMode==4) bw=16*bw;  //E
    if(nSubMode==5) bw=32*bw;  //F
    if(nSubMode==6) bw=64*bw;  //G
    if(nSubMode==7) bw=128*bw; //H
  }
  if(mode=="Q65") {                      //Q65
    int h=int(pow(2.0,nSubMode));
    int nsps=1800;
    if(TRperiod==30) nsps=3600;
    if(TRperiod==60) nsps=7200;
    if(TRperiod==120) nsps=16000;
    if(TRperiod==300) nsps=41472;
    float baud=12000.0/nsps;
    bw=65.0*h*baud;
  }
  if(mode=="JT65") {                     //JT65
    bw=65.0*11025.0/4096.0;
    if(nSubMode==1) bw=2*bw;   //B
    if(nSubMode==2) bw=4*bw;   //C
  }
  return bw;
}

float CPlotter::signalBandwidth () const
{
  return signalBandwidth (m_mode, m_nSubMode, m_TRperiod, m_nsps);
}

CPlotter::AudioBars CPlotter::audioBars () const
{
  // the same modes and widths as the Rx and Tx passband bars drawn below
  AudioBars bars;
  float const bw = signalBandwidth ();
  bool const passband = m_mode.startsWith("FT") or m_mode.startsWith("JT") or m_mode=="Q65"
    or m_mode.startsWith("FST4");
  if (passband) {
    bars.rx = true;
    bars.rx_bandwidth = (m_mode=="FT8" and m_bSuperHound) ? 1500.0f : bw;
  }
  if (passband or m_mode.mid(0,4)=="WSPR") {
    bars.tx = true;
    bars.tx_bandwidth = (m_mode=="FT8" and m_bSuperFox) ? 1500.0f : bw;
    if (m_mode=="WSPR") {
      bars.tx_bandwidth = 4*12000.0f/8192.0f;
      bars.tx_offset = -0.5f*bars.tx_bandwidth;
    }
  }
  return bars;
}

void CPlotter::setNsps(double trperiod, int nsps)                    //setNsps
{
  m_TRperiod=trperiod;
  m_nsps=nsps;
  double fftBinWidth=1500.0/2048.0;
  if(m_nsps==15360)  fftBinWidth=1500.0/2048.0;
  if(m_nsps==40960)  fftBinWidth=1500.0/6144.0;
  if(m_nsps==82944)  fftBinWidth=1500.0/12288.0;
  if(m_nsps==252000) fftBinWidth=1500.0/32768.0;
  m_scale.setFftBinWidthHz(fftBinWidth);
  if (m_autoEndHz) {
    updateAutoBins ();
    ensureBackingPixmaps (true, true);
    return;
  }
  DrawOverlay();                         //Redraw scales and ticks
  update();                              //trigger a new paintEvent}
}

void CPlotter::setTxFreq(int n)                                 //setTxFreq
{
  m_txFreq=n;
  DrawOverlay();
  update();
}

void CPlotter::setMode(QString mode)                            //setMode
{
  if (m_mode == mode) return;
  bool const strip = hasCallStrip ();
  m_mode=mode;
  DrawOverlay();
  if (strip != hasCallStrip () || !m_OverlayPixmap.isNull ()) update ();
}

void CPlotter::setSubMode(int n)                                //setSubMode
{
  if (m_nSubMode == n) return;
  m_nSubMode=n;
  DrawOverlay();
  update();
}

int CPlotter::Fmax()
{
  return m_scale.maxFreqHz();
}

void CPlotter::setDialFreq(double d)
{
  m_dialFreq=d;
  DrawOverlay();
  update();
}

void CPlotter::setRxBand(QString band)
{
  m_rxBand=band;
}

void CPlotter::setFlatten(bool b1, bool b2)
{
  m_Flatten=0;
  if(b1) m_Flatten=1;
  if(b2) m_Flatten=2;
}

void CPlotter::setSuperFox(bool b)
{
  bool const changed = m_bSuperFox != b || (b && m_bSuperHound);
  m_bSuperFox=b;
  if(m_bSuperFox) m_bSuperHound=false;
  if (changed) {
    DrawOverlay();
    update();
  }
}
void CPlotter::setSuperHound(bool b)
{
  bool const changed = m_bSuperHound != b || (b && m_bSuperFox);
  m_bSuperHound=b;
  if(m_bSuperHound) m_bSuperFox=false;
  if (changed) {
    DrawOverlay();
    update();
  }
}

void CPlotter::setTol(int n)                                 //setTol()
{
  m_tol=n;
  DrawOverlay();
}

void CPlotter::setFST4_FreqRange(int fLow,int fHigh)
{
  m_nfa=fLow;
  m_nfb=fHigh;
  DrawOverlay();
  update();
}

void CPlotter::setSingleDecode(bool b)
{
  m_bSingleDecode=b;
}


void CPlotter::setColours(QVector<QColor> const& cl)
{
  g_ColorTbl = cl;
}

void CPlotter::SetPercent2DScreen(int percent)
{
  m_Percent2DScreen=percent;
  resizeEvent(NULL);
  update();
}
void CPlotter::setVHF(bool bVHF)
{
  if (m_bVHF == bVHF) return;
  m_bVHF=bVHF;
  DrawOverlay();
  update();
}

void CPlotter::setRedFile(QString fRed)
{
  m_redFile=fRed;
}

void CPlotter::setDiskUTC(int nutc)
{
  m_nUTC=nutc;
}

void CPlotter::drawTotalPower(float pdB)
{
  m_pdB=pdB;
}

void CPlotter::restartTotalPower()
{
  m_x=0;
}

void CPlotter::setTimestamp(int n)
{
  if (m_timestamp == n) return;
  m_timestamp = n;
  update ();
}

void CPlotter::setBars(bool b)
{
  setMouseTracking(b || m_freq);
  m_bars=b;
  DrawOverlay();
  update();
}

void CPlotter::showFreq(bool b)
{
  setMouseTracking(b || m_bars);
  m_freq=b;
}

QColor CPlotter::plotForeground (QColor const& legacy) const
{
  if (m_systemContrast) return m_systemContrast->color (QPalette::Text);
  if (nightPlot ()) return {0xf4, 0, 0};
  return legacy;
}

QColor CPlotter::plotBackground (QColor const& legacy) const
{
  if (m_systemContrast) return m_systemContrast->color (QPalette::Base);
  if (nightPlot ()) return Qt::black;
  return legacy;
}

void CPlotter::setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast)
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
  DrawOverlay ();
  if (m_bScaleOK) {
    drawSavedWaterfall ();
  } else {
    m_2DPixmap = m_OverlayPixmap;
    if (!m_WaterfallPixmap.isNull ()) m_WaterfallPixmap.fill (plotBackground (Qt::black));
  }
  update ();
}
