///////////////////////////////////////////////////////////////////////////
// Some code in this file and accompanying files is based on work by
// Moe Wheatley, AE4Y, released under the "Simplified BSD License".
// For more details see the accompanying file LICENSE_WHEATLEY.TXT
///////////////////////////////////////////////////////////////////////////

#ifndef FPLOTTER_H_
#define FPLOTTER_H_

#include <QFrame>
#include <QImage>
#include <QPalette>
#include <QSize>
#include <QString>
#include <QPixmap>
#include <QRect>
#include <QVector>
#include <QColor>

#include <optional>

#include "Theme.hpp"

class QEvent;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;

class FPlotter : public QFrame
{
  Q_OBJECT
public:
  explicit FPlotter(QWidget *parent = 0);
  ~FPlotter();

  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;

  qint32  m_plotZero;
  qint32  m_plotGain;
  qint32  m_greenGain {10};
  qint32  m_greenZero;
  qint32  m_UTCdisk;
  bool    m_diskData;

  void draw();
  void setPlotZero(int plotZero);
  void setPlotGain(int plotGain);
  void setGreenZero(int n);
  void setTRperiod(double p);
  void setMode(QString mode);
  void setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast = {});

signals:
  void fastPick (int x0, int x1, int y);

protected:
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void changeEvent(QEvent *event) override;
  void leaveEvent(QEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;

private:
  void ensureBackingPixmaps ();
  void drawScale ();
  void drawContent (bool triggerUpdate);
  double colsPerSecond() const;
  double pixelsPerColumn() const;
  double pixelsPerSecond() const;
  int panelHeight() const;
  int specHeight() const;
  QRect specDeviceRect (int panel) const;
  QColor plotForeground (QColor const& legacy) const;
  QColor plotBackground (QColor const& legacy) const;
  bool nightPlot () const {return m_plotTheme == Theme::Id::NightRed;}
  bool monochromePlot () const {return nightPlot () || m_systemContrast.has_value ();}

  Theme::Id m_plotTheme {Theme::Id::Light};
  std::optional<QPalette> m_systemContrast;
  QVector<QColor> m_appearanceColors;

  QPixmap m_ScalePixmap;
  QPixmap m_HorizPixmap;
  QImage  m_upperSpecImage;
  QImage  m_lowerSpecImage;
  QSize   m_Size;
  qreal   m_dpr {0.0};

  QString m_currentTime;
  QString m_previousTime;
  QString m_mode;

  double  m_TRperiod;

  qint32  m_plotWidth;
  qint32  m_scaleHeight;
  qint32  m_contentHeight;
  qint32  m_lastColumn;

  std::optional<double> m_hoverSeconds;
  qint32  m_pickCol0 {0};
  qint32  m_pickCol1 {0};
  qint32  m_pickPanel {0};

  bool    m_rebuildSpectra;
};

extern float fast_green[703];
extern float fast_green2[703];
extern float fast_s[44992];                                    //44992=64*703
extern float fast_s2[44992];
extern int   fast_jh;
extern int   fast_jh2;
extern QVector<QColor> g_ColorTbl;

#endif // FPLOTTER_H
