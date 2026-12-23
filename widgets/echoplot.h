///////////////////////////////////////////////////////////////////////////
// Some code in this file and accompanying files is based on work by
// Moe Wheatley, AE4Y, released under the "Simplified BSD License".
// For more details see the accompanying file LICENSE_WHEATLEY.TXT
///////////////////////////////////////////////////////////////////////////

#ifndef EPLOTTER_H_
#define EPLOTTER_H_

#include <QFrame>
#include <QSize>
#include <QImage>
#include <QString>
#include <QPalette>

#include <optional>
#include "Theme.hpp"

#define VERT_DIVS 7	//specify grid screen divisions
#define HORZ_DIVS 20

class QPaintEvent;
class QResizeEvent;

class EPlotter : public QFrame
{
  Q_OBJECT
public:
  explicit EPlotter(QWidget *parent = 0);
  ~EPlotter();

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;
  float   m_fSpan;
  qint32  m_TxFreq;
  qint32  m_w;
  qint32  m_plotZero;
  qint32  m_plotGain;
  qint32  m_smooth;
  qint32  m_binsPerPixel;
  qint32  m_nColor;
  bool    m_blue;
  bool    m_bBaseline;

  void draw();		                                    //Update the Echo plot
  void SetRunningState(bool running);
  void setPlotZero(int plotZero);
  int  getPlotZero();
  void setPlotGain(int plotGain);
  int  getPlotGain();
  int  plotWidth();
  void UpdateOverlay();
  void DrawOverlay();
  void setSmooth(int n);
  int  getSmooth();
  void setColors(qint32 n);
  void setBaseline(bool b);
  void setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast = {});

//  void SetPercent2DScreen(int percent){m_Percent2DScreen=percent;}

protected:
  //re-implemented widget event handlers
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent* event) override;
  void changeEvent(QEvent *event) override;

private:

  void ensureBackingPixmaps (bool forceRedraw, bool triggerUpdate);
  void MakeFrequencyStrs();
  int XfromFreq(float f);
  float FreqfromX(int x);
  qint64 RoundFreq(qint64 freq, int resolution);

  QColor plotForeground (QColor const& legacy) const;
  QColor plotBackground (QColor const& legacy) const;
  bool nightPlot () const {return m_plotTheme == Theme::Id::NightRed;}
  bool monochromePlot () const {return nightPlot () || m_systemContrast.has_value ();}
  Theme::Id m_plotTheme {Theme::Id::Light};
  std::optional<QPalette> m_systemContrast;

  QPixmap m_2DPixmap;
  QPixmap m_ScalePixmap;
  QPixmap m_OverlayPixmap;
  QSize   m_Size;
  qreal   m_dpr {0.0};
  QString m_Str;
  QString m_HDivText[483];

  double  m_fftBinWidth;

  qint64  m_StartFreq;

  qint32  m_dBStepSize;
  qint32  m_hdivs;
  qint32  m_line;
  qint32  m_freqPerDiv;
  qint32  m_h;
  qint32  m_h1;
  qint32  m_h2;

  bool    m_Running;
  bool    m_paintEventBusy;

};

extern "C" {
//--------------------------------------------------- C and Fortran routines

void smo121_(float x[], int* npts);
}
#endif // EPLOTTER_H
