#include "echoplot.h"
#include "PlotterHiDpi.hpp"
#include "commons.h"
#include <algorithm>
#include <cmath>
#include <QEvent>
#include <QPainter>
#include <utility>
#include <QPen>
#include <QPolygon>
#include <QDebug>
#include "moc_echoplot.cpp"


EPlotter::EPlotter(QWidget *parent) :                  //EPlotter Constructor
  QFrame(parent)
{
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setFocusPolicy(Qt::ClickFocus);
  setAttribute(Qt::WA_PaintOnScreen,false);
  setAutoFillBackground(false);
  setAttribute(Qt::WA_OpaquePaintEvent, false);
  setAttribute(Qt::WA_NoSystemBackground, true);

  m_StartFreq = -200;
  m_fftBinWidth=12000.0/32768.0;
  m_binsPerPixel=1;
  m_fSpan=1000.0;
  m_hdivs = HORZ_DIVS;
  m_Running = false;
  m_paintEventBusy=false;
  m_2DPixmap = QPixmap(0,0);
  m_ScalePixmap = QPixmap(0,0);
  m_OverlayPixmap = QPixmap(0,0);
  m_Size = QSize(0,0);
  m_TxFreq = 1500;
  m_line = 0;
  m_dBStepSize=10;
  m_bBaseline=false;
}

EPlotter::~EPlotter() { }                                      // Destructor

QSize EPlotter::minimumSizeHint() const
{
  return QSize(50, 50);
}

QSize EPlotter::sizeHint() const
{
  return QSize(180, 180);
}

void EPlotter::ensureBackingPixmaps (bool forceRedraw, bool triggerUpdate)
{
  if (!size ().isValid () || size ().isEmpty ()) return;
  auto const dpr = PlotterHiDpi::effectiveDpr (*this);
  bool const sizeChanged = (m_Size != size ());
  bool const dprChanged = !qFuzzyCompare (m_dpr, dpr);
  if (!sizeChanged && !dprChanged && !forceRedraw) return;

  if (sizeChanged || dprChanged) {
    m_dpr = dpr;
    m_Size = size ();
    m_w = m_Size.width ();
    m_h = m_Size.height ();
    m_h1 = 30;
    m_h2 = std::max (1, m_h - m_h1);
    m_2DPixmap = PlotterHiDpi::makePixmap ({m_w, m_h2}, m_dpr);
    m_2DPixmap.fill (plotBackground (Qt::black));
    m_OverlayPixmap = PlotterHiDpi::makePixmap ({m_w, m_h2}, m_dpr);
    m_ScalePixmap = PlotterHiDpi::makePixmap ({m_w, m_h1}, m_dpr);
    m_ScalePixmap.fill (plotBackground (m_plotTheme == Theme::Id::Light ? Qt::white : Qt::black));
    m_fSpan = m_w * m_fftBinWidth * m_binsPerPixel;
    m_StartFreq = 50 * int ((-0.5 * m_fSpan) / 50.0 - 0.5);
  }
  DrawOverlay ();
  draw ();
  if (triggerUpdate) update ();
}

void EPlotter::resizeEvent(QResizeEvent* )                    //resizeEvent()
{
  ensureBackingPixmaps (true, false);
}

void EPlotter::changeEvent (QEvent * event)
{
  QFrame::changeEvent (event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
  if (event->type () == QEvent::DevicePixelRatioChange) {
    ensureBackingPixmaps (false, true);
  }
#endif
}

void EPlotter::paintEvent(QPaintEvent *)                    // paintEvent()
{
  if(m_paintEventBusy) return;
  m_paintEventBusy=true;
  if (!qFuzzyCompare (m_dpr, PlotterHiDpi::effectiveDpr (*this))) {
    ensureBackingPixmaps (false, false);
  }
  QPainter painter(this);
  painter.drawPixmap(0,0,m_ScalePixmap);
  painter.drawPixmap(0,m_h1,m_2DPixmap);
  m_paintEventBusy=false;
}

QColor EPlotter::plotForeground (QColor const& legacy) const
{
  if (m_systemContrast) return m_systemContrast->color (QPalette::Text);
  if (nightPlot ()) return {0xf4, 0, 0};
  return legacy;
}

QColor EPlotter::plotBackground (QColor const& legacy) const
{
  if (m_systemContrast) return m_systemContrast->color (QPalette::Base);
  if (nightPlot ()) return Qt::black;
  return legacy;
}

void EPlotter::setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast)
{
  if (m_plotTheme == theme && m_systemContrast == systemContrast) return;
  m_plotTheme = theme;
  m_systemContrast = std::move (systemContrast);
  DrawOverlay ();
  draw ();
}

void EPlotter::draw()                           //draw()
{
  int i,j,y;
  float blue[4096] {},red[4096] {};
  float gain = pow(10.0,(m_plotGain/20.0));
  QPen penBlue (plotForeground (Qt::cyan), 1, monochromePlot () ? Qt::DashLine : Qt::SolidLine);
  QPen penRed (plotForeground (Qt::red), 1);
  QPen penRed2 (plotForeground (Qt::red), 2);
  QPen penBlack (plotForeground (Qt::black), 1);
  QPen penBlack2 (plotForeground (Qt::black), 2);

  if(m_2DPixmap.size().width()==0) return;
  QPainter painter2D(&m_2DPixmap);
  QRect tmp(0,0,m_w,m_h2);
  if(m_nColor < 2) {
    painter2D.fillRect (tmp, plotBackground (Qt::black));
  } else {
    painter2D.fillRect (tmp, plotBackground (Qt::white));
    painter2D.setPen(penBlack);
    painter2D.drawLine(0,0,m_w,0);
  }

  m_binsPerPixel=std::max(1,std::min(4096,m_binsPerPixel));
  int compressedCount=4096/m_binsPerPixel;
  j=0;
  for(i=0; i<compressedCount; i++) {
    for(int k=0; k<m_binsPerPixel; k++) {
      blue[i]+=echocom_.blue[j];
      red[i]+=echocom_.red[j];
      j++;
    }
  }
  if(m_smooth>0) {
    for(i=0; i<m_smooth; i++) {
      smo121_(blue,&compressedCount);
      smo121_(red,&compressedCount);
    }
  }

  int i0=2048/m_binsPerPixel + int(m_StartFreq/(m_fftBinWidth*m_binsPerPixel));
  int const firstPixel=std::max(0,-i0);
  int const lastPixel=std::min(m_w,compressedCount-i0);
  QPolygon lineBuf;
  lineBuf.reserve(std::max(0,lastPixel-firstPixel));
  if(m_blue) {
    painter2D.setPen(penBlue);
    for(i=firstPixel; i<lastPixel; i++) {
      y = 0.9*m_h2 - gain*(m_h/10.0)*blue[i0+i] - 0.01*m_h2*m_plotZero;
      lineBuf.append(QPoint {i,y});
    }
    painter2D.drawPolyline(lineBuf);
  }
  switch (m_nColor) {
    case 0: painter2D.setPen(penRed); break;
    case 1: painter2D.setPen(penRed2); break;
    case 2: painter2D.setPen(penRed); break;
    case 3: painter2D.setPen(penRed2); break;
    case 4: painter2D.setPen(penBlack); break;
    case 5: painter2D.setPen(penBlack2); break;
  }

  lineBuf.clear();
  for(int i=firstPixel; i<lastPixel; i++) {
    y = 0.9*m_h2 - gain*(m_h/10.0)*red[i0+i] - 0.01*m_h2*m_plotZero;
    lineBuf.append(QPoint {i,y});
  }
  painter2D.drawPolyline(lineBuf);

  if(m_bBaseline) {
    // Draw the baseline
    y = 0.9*m_h2 - 0.01*m_h2*m_plotZero;
    painter2D.drawLine(0,y,m_w,y);
  }

  update();                              //trigger a new paintEvent
}

void EPlotter::DrawOverlay()                                 //DrawOverlay()
{
  if(m_OverlayPixmap.isNull() or m_2DPixmap.isNull()) return;
//  int w = m_WaterfallPixmap.width();
  int x,y;

  QPainter painter(&m_OverlayPixmap);
  painter.setBackground (palette ().brush (backgroundRole ()));
  QLinearGradient gradient(0, 0, 0 ,m_h2);  //fill background with gradient
  gradient.setColorAt (1, plotBackground (Qt::black));
  gradient.setColorAt (0, plotBackground (Qt::darkBlue));
  if (monochromePlot ()) painter.setPen (plotBackground (Qt::black));
  painter.setBrush(gradient);
  painter.drawRect(0, 0, m_w, m_h2);
  painter.setBrush(Qt::SolidPattern);

  m_fSpan = m_w*m_fftBinWidth*m_binsPerPixel;
  m_freqPerDiv=20;
  if(m_fSpan>250) m_freqPerDiv=50;
  if(m_fSpan>500) m_freqPerDiv=100;
  if(m_fSpan>1000) m_freqPerDiv=200;
  if(m_fSpan>2000) m_freqPerDiv=500;

//  m_StartFreq=50 * int((-0.5*m_fSpan)/50.0 - 0.5);
  m_StartFreq=m_freqPerDiv * int((-0.5*m_fSpan)/m_freqPerDiv - 0.5);

  float pixPerHdiv = m_freqPerDiv/(m_fftBinWidth*m_binsPerPixel);
  float pixPerVdiv = float(m_h2)/float(VERT_DIVS);

  m_hdivs = m_w*m_fftBinWidth*m_binsPerPixel/m_freqPerDiv + 0.9999;

  painter.setPen (QPen (nightPlot () ? QColor {0x74, 0, 0} : plotForeground (Qt::white), 1, Qt::DotLine));
  for( int i=1; i<m_hdivs; i++)                   //draw vertical grids
  {
    x=int(i*pixPerHdiv);
    painter.drawLine(x,0,x,m_h2);
  }

  for( int i=1; i<VERT_DIVS; i++)                 //draw horizontal grids
  {
    y = (int)( (float)i*pixPerVdiv );
    painter.drawLine(0,y,m_w,y);
  }

  bool const lightScale = (m_plotTheme == Theme::Id::Light);
  m_ScalePixmap.fill (plotBackground (lightScale ? Qt::white : Qt::black));
  QPainter painter0(&m_ScalePixmap);
  painter0.setBackground (palette ().brush (backgroundRole ()));

  //create Font to use for scales
  QFont Font("Arial");
  Font.setPointSize(12);
  QFontMetrics metrics(Font);
  Font.setWeight(QFont::Normal);
  painter0.setFont(Font);
  painter0.setPen (plotForeground (lightScale ? Qt::black : Qt::white));
  painter0.drawRect(0, 0, std::max (0, m_w - 1), std::max (0, m_h1 - 1));

//draw tick marks on upper scale
  for( int i=1; i<m_hdivs; i++) {         //major ticks
    x = (int)( (float)i*pixPerHdiv );
    painter0.drawLine(x,18,x,30);
  }
  int minor=5;
  if(m_freqPerDiv==200) minor=4;
  for( int i=1; i<minor*m_hdivs; i++) {   //minor ticks
    x = i*pixPerHdiv/minor;
    painter0.drawLine(x,24,x,30);
  }

  int const maxWidth = std::max (metrics.horizontalAdvance (QString::number (m_StartFreq)),
                                 metrics.horizontalAdvance (QString::number (m_StartFreq + m_hdivs * m_freqPerDiv)));
  int const step = pixPerHdiv > 0.0f
    ? std::max (1, static_cast<int> (std::ceil ((maxWidth + 6.0) / pixPerHdiv)))
    : 1;
  int const startDiv = m_freqPerDiv > 0 ? m_StartFreq / m_freqPerDiv : 0;
  int lastRight = -1;
  for (int i = 0; i <= m_hdivs; ++i) {
    if ((startDiv + i) % step != 0) continue;
    auto const label = QString::number (m_StartFreq + i * m_freqPerDiv);
    int const width = metrics.horizontalAdvance (label);
    int const left = i == 0 ? 1 : int (i * pixPerHdiv) - width / 2;
    if (left + width >= m_w) break;
    if (i == 0 && step <= m_hdivs) {
      auto const nextLabel = QString::number (m_StartFreq + step * m_freqPerDiv);
      int const nextLeft = int (step * pixPerHdiv) - metrics.horizontalAdvance (nextLabel) / 2;
      if (left + width + 6 > nextLeft) continue;
    }
    if (lastRight >= 0 && left < lastRight + 4) continue;
    painter0.drawText (QRect {left, 0, width, 20}, Qt::AlignCenter, label);
    lastRight = left + width;
  }

/*
  QPen pen1(Qt::red, 3);                         //Mark Tx Freq with red tick
  painter0.setPen(pen1);
  x = XfromFreq(m_TxFreq);
  painter0.drawLine(x,17,x,30);
*/
}

int EPlotter::XfromFreq(float f)                               //XfromFreq()
{
  int x = (int) m_w * (f - m_StartFreq)/m_fSpan;
  if(x<0 ) return 0;
  if(x>m_w) return m_w;
  return x;
}

float EPlotter::FreqfromX(int x)                               //FreqfromX()
{
  return float(m_StartFreq + x*m_fftBinWidth*m_binsPerPixel);
}

void EPlotter::SetRunningState(bool running)              //SetRunningState()
{
  m_Running = running;
}

void EPlotter::setPlotZero(int plotZero)                  //setPlotZero()
{
  m_plotZero=plotZero;
}

int EPlotter::getPlotZero()                               //getPlotZero()
{
  return m_plotZero;
}

void EPlotter::setPlotGain(int plotGain)                  //setPlotGain()
{
  m_plotGain=plotGain;
}

int EPlotter::getPlotGain()                               //getPlotGain()
{
  return m_plotGain;
}

void EPlotter::setSmooth(int n)                               //setSmooth()
{
  m_smooth=n;
}

int EPlotter::getSmooth()                                    //getSmooth()
{
  return m_smooth;
}

void EPlotter::setColors(qint32 n)                               //setSmooth()
{
  m_nColor=n;
  draw();
}

int EPlotter::plotWidth(){return m_w;}

void EPlotter::UpdateOverlay() {DrawOverlay();}

void EPlotter::setBaseline(bool b)
{
  m_bBaseline=b;
  draw();
}
