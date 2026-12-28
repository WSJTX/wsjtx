// -*- Mode: C++ -*-
///////////////////////////////////////////////////////////////////////////
// Some code in this file and accompanying files is based on work by
// Moe Wheatley, AE4Y, released under the "Simplified BSD License".
// For more details see the accompanying file LICENSE_WHEATLEY.TXT
///////////////////////////////////////////////////////////////////////////

#ifndef PLOTTER_H_
#define PLOTTER_H_

#include <QFrame>
#include <QSize>
#include <QImage>
#include <QPalette>

#include <deque>
#include <optional>
#include <QVector>
#include <QColor>
#include <QToolTip>

#include "WaterfallScale.hpp"
#include "JttySpectrum.hpp"
#include "WaterfallCalls.hpp"
#include "Theme.hpp"

#define VERT_DIVS 7	//specify grid screen divisions

extern bool g_single_decode;

class QAction;
class QPainter;

class CPlotter : public QFrame
{
  Q_OBJECT

public:
  explicit CPlotter(QWidget *parent = 0);
  ~CPlotter();

  QSize minimumSizeHint() const Q_DECL_OVERRIDE;
  QSize sizeHint() const Q_DECL_OVERRIDE;

  void draw(float swide[], bool bScroll, bool bRed);		//Update the waterfall
  void drawTotalPower(float pdB);
  void replot();
  void SetRunningState(bool running);
  void setPlotZero(int plotZero);
  int  plotZero();
  void setPlotGain(int plotGain);
  int  plotGain();
  int  plot2dGain();
  void setPlot2dGain(int n);
  int  plot2dZero();
  void setPlot2dZero(int plot2dZero);
  void setStartFreq(int f);
  int startFreq();
  int  plotWidth();
  void UpdateOverlay();
  void setDataFromDisk(bool b);
  void setBinsPerPixel(int n);
  void setAutoBins (int endHz, int maximum);
  int manualBins () const {return m_manualBins;}
  int autoEndHz () const {return m_autoEndHz;}
  int  binsPerPixel();
  void setWaterfallAvg(int n);
  void setRxFreq(int n);
  void DrawOverlay();
  int  rxFreq();
  void setFsample(int n);
  void setNsps(double trperiod, int nsps);

  // Width in Hz of a signal of the current mode, from its lowest to its
  // highest tone (the width of the Rx and Tx passband bars).
  float signalBandwidth () const;

  // The same for any mode: sub-mode index (A is 0), T/R period in seconds, and the JT9 symbol length.
  static float signalBandwidth (QString const& mode, int nSubMode, double TRperiod, int jt9_nsps);

  // The Rx and Tx passband bars of the current mode: whether each is drawn,
  // its width, and where it starts relative to the audio frequency.
  struct AudioBars
  {
    bool rx {false};
    bool tx {false};
    float rx_bandwidth {0.0f};
    float tx_bandwidth {0.0f};
    float tx_offset {0.0f};
  };
  AudioBars audioBars () const;

  void setTxFreq(int n);
  void setMode(QString mode);
  void setSubMode(int n);
  void SetPercent2DScreen(int percent);
  int  Fmax();
  void setDialFreq(double d);
  void setCurrent(bool b) {m_bCurrent = b;}
  bool current() const {return m_bCurrent;}
  void setCumulative(bool b) {m_bCumulative = b;}
  bool cumulative() const {return m_bCumulative;}
  void setLinearAvg(bool b) {m_bLinearAvg = b;}
  bool linearAvg() const {return m_bLinearAvg;}
  void setBreadth(qint32 w) {m_scale.setWidth(w);}
  qint32 breadth() const {return m_scale.width();}
  float fSpan() const {return m_scale.spanHz();}
  void setColours(QVector<QColor> const& cl);
  void setTimestamp(int n);
  void setBars(bool b);
  void showFreq(bool b);
  void setFlatten(bool b1, bool b2);
  void setTol(int n);
  void setSuperFox(bool b);
  void setSuperHound(bool b);
  void setRxBand(QString band);
  void setReference(bool b) {m_bReference = b;}
  bool Reference() const {return m_bReference;}
  void setQ65_Sync(bool b) {m_bQ65_Sync = b;}
  bool Q65_Sync() const {return m_bQ65_Sync;}
  void setTotalPower(bool b) {m_bTotalPower = b;}
  bool TotalPower() const {return m_bTotalPower;}
  void drawRed(int ia, int ib, float swide[]);
  void setVHF(bool bVHF);
  void setRedFile(QString fRed);
  void setFST4_FreqRange(int fLow,int fHigh);
  void setSingleDecode(bool b);
  void setDiskUTC(int nutc);
  void restartTotalPower();
  bool scaleOK () const {return m_bScaleOK;}
  void setPlotAppearance (Theme::Id, std::optional<QPalette> systemContrast = {});
  void setJttyRow (JttyWaterfallRow const& row) { m_pendingJttyRow = row; }
  void setJttySpectrum (std::array<float, JttySpectrumFrame::BinCount> const& cumulative,
                        std::array<float, JttySpectrumFrame::BinCount> const& linearAverage);

  // The callsign strip: always in JTTY, in FT8 and FT4 when the Wide Graph's
  // "Calls" box is ticked.
  static constexpr int callStripHeight = 32;
  void setCallsEnabled (bool enabled);                // the FT8/FT4 strip on or off
  void setCallLabels (QVector<WaterfallCalls::Label> const& labels);
  QStringList shownCallLabels () const;               // placed, in priority order
  QRect callLabelRect (QString const& call) const;    // in widget coordinates
  bool isOnCallLabel (QPoint const& pos) const;       // on a label's dark box
  int  waterfallTop () const;                         // y of the first waterfall row
  // y of the top of the label rows: on the lower edge of the waterfall, just
  // above the spectrum (or above the controls when the spectrum is 0 %). The
  // waterfall keeps its place; only a label's own box covers it.
  int  callStripTop () const;

signals:
  void autoBinsChanged (int bins);
  void freezeDecode1(int n);
  void setFreq1(int rxFreq, int txFreq);
  void jttyDecodeAgainAtSample (quint64 reception, qint64 endSample);
  void callClicked (QString const& call, int frequency);   // a click on a call label
  // A double-click on a call label (FT8, FT4): the decoded line behind it
  void callDoubleClicked (QString const& line, Qt::KeyboardModifiers modifiers);

protected:
  //re-implemented widget event handlers
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent* event) override;
  void changeEvent(QEvent *event) override;
  void mouseMoveEvent(QMouseEvent * event) override;
  void mouseReleaseEvent (QMouseEvent * event) override;
  void mouseDoubleClickEvent (QMouseEvent * event) override;

private:

  int XfromFreq(float f);
  float FreqfromX(int x);
  void ensureBackingPixmaps (bool forceRedraw, bool triggerUpdate);
  void drawSavedWaterfall();
  std::pair<int, int> loadWaterfallRow (int row, int visible);
  void updateAutoBins ();
  double waterfallGain () const;
  QColor plotForeground (QColor const& legacy) const;
  QColor plotBackground (QColor const& legacy) const;
  bool nightPlot () const {return m_plotTheme == Theme::Id::NightRed;}
  bool colorblindPlot () const {return m_plotTheme == Theme::Id::ColorblindSafe && !m_systemContrast;}
  bool monochromePlot () const {return nightPlot () || m_systemContrast.has_value ();}
  void drawWaterfallRow (QPainter&, float const *, int row, int visible, int start = 0);
  void drawWaterfallLabel (QPainter&, int y, QString const&);
  void drawWaterfallLabels (QPainter& painter);
  bool hasCallStrip () const
  {
    return m_mode == "JTTY" || ((m_mode == "FT8" || m_mode == "FT4") && m_callsEnabled);
  }
  bool m_callsEnabled {false};
  struct PlacedCall {
    WaterfallCalls::Label label;
    QRect rect;                 // widget coordinates
  };
  static QFont callLabelFont ();
  QVector<PlacedCall> layoutCallLabels () const;
  static QRect callLabelBox (QRect const& textRect);
  void drawCallStrip (QPainter& painter);
  QVector<WaterfallCalls::Label> m_callLabels;

  QAction * m_set_freq_action;

  bool    m_bScaleOK;
  bool    m_bCurrent;
  bool    m_bCumulative;
  bool    m_bLinearAvg;
  bool    m_bReference;
  bool    m_bReference0;
  bool    m_bQ65_Sync;
  bool    m_bTotalPower=false;
  bool    m_bVHF=false;
  bool    m_bSingleDecode=false;
  bool    m_bFirst=true;
  bool    m_bResized;
  bool    m_bSuperFox=false;
  bool    m_bSuperHound=false;
  bool	  m_bars;
  bool    m_freq=false;
  float   m_pdB=0.0;
  float   m_vpixperdiv;
  Theme::Id m_plotTheme = Theme::Id::Light;
  std::optional<QPalette> m_systemContrast;
  QVector<QColor> m_appearanceColors;

  qint32  m_plotZero;
  qint32  m_plotGain;
  qint32  m_plot2dGain;
  qint32  m_plot2dZero;
  qint32  m_waterfallAvg;
  qint32  m_Flatten;
  qint32  m_nSubMode;
  qint32  m_ia;
  qint32  m_ib;
  qint32  m_nfa;
  qint32  m_nfb;
  qint32  m_nUTC;
  qint32  m_x=0;
  qint32  m_timestamp;

  QPixmap m_DialOverlayPixmap;
  QPixmap m_HoverOverlayPixmap;
  QPixmap m_WaterfallPixmap;
  QPixmap m_2DPixmap;
  QPixmap m_ScalePixmap;
  QPixmap m_OverlayPixmap;
  QPoint  m_pos;
  QSize   m_Size;
  qreal   m_dpr {0.0};
  QString m_Str;
  QVector<float> m_swideDisplay;
  QVector<float> m_savgDisplay;
  QVector<float> m_replotRow;
  struct WaterfallRow {
    JttyWaterfallRow audio;
    bool timestamp = false;
    QString intervalLabel;
    WaterfallScale scale;
  };
  std::deque<WaterfallRow> m_waterfallRows;
  JttyWaterfallRow m_pendingJttyRow;
  std::array<float, JttySpectrumFrame::BinCount> m_jttyCumulative {};
  std::array<float, JttySpectrumFrame::BinCount> m_jttyLinearAverage {};
  int m_jttyRowsSinceTimestamp = 1000;
  QString m_mode;
  QString m_mode0;
  QString m_rxBand;
  QString m_redFile;

  bool    m_Running;
  bool    m_paintEventBusy;
  bool    m_dataFromDisk;
  bool    m_bReplot;

  double  m_dialFreq;
  double  m_TRperiod;

  float   m_sum[2048];

  qint32  m_dBStepSize;
  qint32  m_line;
  qint32  m_fSample;
  qint32  m_xClick;
  qint32  m_nsps;
  qint32  m_Percent2DScreen;
  qint32  m_Percent2DScreen0;
  qint32  m_h;
  qint32  m_h1 {0};
  qint32  m_h2;
  qint32  m_rxFreq;
  qint32  m_rxFreq0=0;
  qint32  m_txFreq;
  qint32  m_tol;
  qint32  m_lastMouseX;
  qint32  m_lastPaintedX;
  qint32  m_j = 0;
  char    m_sutc[6];

  WaterfallScale m_scale;
  int m_autoEndHz = 0;
  int m_manualBins = 1;
  int m_maxBins = 1;

private slots:
  void leaveEvent(QEvent *event) override;

};

extern QVector<QColor> g_ColorTbl;

#endif // PLOTTER_H
