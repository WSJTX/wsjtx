// -*- Mode: C++ -*-
#ifndef WIDEGRAPH_H_
#define WIDEGRAPH_H_

#include <QWidget>
#include <QScopedPointer>
#include <QDir>
#include <QPalette>

#include <optional>
#include "WFPalette.hpp"
#include "JttySpectrum.hpp"
#include "WaterfallCalls.hpp"
#include "Theme.hpp"
#include "plotter.h"

#define MAX_SCREENSIZE 2048

namespace Ui {
  class WideGraph;
}

class QSettings;
class DockWorkspace;

namespace ads
{
  class CDockWidget;
}

class WideGraph : public QWidget
{
  Q_OBJECT

public:
  explicit WideGraph(QSettings *, QWidget *parent = 0);
  ads::CDockWidget * addToWorkspace (DockWorkspace& workspace);
  ~WideGraph ();

  void   dataSink2(float s[], float df3, int ihsym, int ndiskdata, float pdB);
  void   jttyDataSink (JttySpectrumFrame const& frame);
  void   jttyReceptionEnded (bool endOfFile = false);
  // Callsign labels on the waterfall (JTTY): fed with live and WAV decode updates.
  void   jttyCallUpdate (qint64 messageId, QString const& text, float frequency,
                         bool growing, QString const& myCall, bool fromFile = false);
  // FT8, FT4: the fields of one decoded message (see parseDecodedMessage), its
  // frequency (lowest tone), the length of the transmit period and the whole
  // decoded line (what a double-click on the label acts on).
  void   callUpdate (QString const& destination, QString const& sender, bool cq,
                     float frequency, double periodSeconds, QString const& myCall,
                     QString const& line);
  void   clearCalls ();
  void   removeCallLabels (std::function<bool (QString const&, WaterfallCalls::Kind)> const&);
  void   removeCallLabelsWhere (std::function<bool (QString const&, WaterfallCalls::Kind, QString const&)> const&);
  // JTTY: a WAV file's labels stay until the next file or until live decodes.
  void   setJttyCallsFromFile (bool fromFile);
  // Width of a signal of the current mode, and the Rx and Tx bars drawn for it.
  float  signalBandwidth () const;
  CPlotter::AudioBars audioBars () const;
  void   setRxFreq(int n);
  int    rxFreq();
  int    nStartFreq();
  int    Fmax();
  int    fSpan();
#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
  void   setFrequencyScale(int startFrequency, int binsPerPixel, int plotWidth);
#endif
  void   saveSettings();
  void   setFsample(int n);
  void   setPeriod(double trperiod, int nsps);
  void   setTxFreq(int n);
  void   setMode(QString mode);
  void   setSubMode(int n);
  bool   flatten();
  bool   useRef();
  void   setReferenceSpectrumAvailable(bool available);
  void   clearReferenceSpectrum(bool reference_spectrum_available);
  void   setTol(int n);
  void   setSuperFox(bool b);
  void   setSuperHound(bool b);
  int    smoothYellow();
  void   setRxBand (QString const& band);
  void   setWSPRtransmitted();
  void   drawRed(int ia, int ib);
  void   setVHF(bool bVHF);
  void   setRedFile(QString fRed);
  void   setFST4_FreqRange(int fLow,int fHigh);
  void   setSingleDecode(bool b);
  void   setDiskUTC(int nutc);
  void   restartTotalPower();
  void setPlotAppearance (Theme::Id, std::optional<QPalette> systemContrast = {});

signals:
  void freezeDecode2(int n);
  void f11f12(int n);
  void setXIT2(int n);
  void setFreq3(int rxFreq, int txFreq);
  void jttyDecodeAgainAtSample (quint64 reception, qint64 endSample);
  // A click on a callsign label: the call, its frequency, and whether the
  // "Tx on call" box asks for the Tx frequency to follow. Only JTTY acts on the
  // call and on setTx; in FT8 and FT4 the plotter has already moved Rx.
  void callClicked (QString const& call, int frequency, bool setTx);
  // A double-click on a call label (FT8, FT4): the decoded line to start a QSO from.
  void callDoubleClicked (QString const& line, Qt::KeyboardModifiers modifiers);

public slots:
  void wideFreezeDecode(int n);
  void setFreq2(int rxFreq, int txFreq);
  void setDialFreq(double d);

protected:
  bool eventFilter (QObject *, QEvent *) override;
  void keyPressEvent (QKeyEvent *e) override;
  void closeEvent (QCloseEvent *) override;

private slots:
  void on_waterfallAvgSpinBox_valueChanged(int arg1);
  void on_bppSpinBox_valueChanged(int arg1);
  void on_spec2dComboBox_currentIndexChanged(int);
  void on_fStartSpinBox_valueChanged(int n);
  void on_paletteComboBox_activated(int index);
  void on_timestampComboBox_currentIndexChanged(int n);
  void on_cbFlatten_toggled(bool b);
  void on_cbRef_toggled(bool b);
  void on_cbControls_toggled(bool b);
  void on_cbBars_toggled(bool b);
  void on_cbFreq_toggled(bool b);
  void on_cbCalls_toggled(bool b);
  void on_adjust_palette_push_button_clicked (bool);
  void on_gainSlider_valueChanged(int value);
  void on_zeroSlider_valueChanged(int value);
  void on_gain2dSlider_valueChanged(int value);
  void on_zero2dSlider_valueChanged(int value);
  void on_smoSpinBox_valueChanged(int n);  
  void on_sbPercent2dPlot_valueChanged(int n);

private:
  void setCompactControls (bool compact);
  int currentControlRowWidth (bool preferred) const;
  void invalidateControlMetrics ();
  void refreshControlMetrics ();
  void updateControlLayout ();
  void readPalette ();
  void replot();
  void drawJttyAverage ();
  void refreshCalls ();
  bool callsMode () const {return m_mode == "FT8" || m_mode == "FT4";}
  WaterfallCalls::Board m_calls;

  QScopedPointer<Ui::WideGraph> ui;

  QSettings * m_settings;
  QDir m_palettes_path;
  WFPalette m_userPalette;
  QString m_paletteEditorTooltip;
  bool m_compactControls = false;
  bool m_controlMetricsDirty = true;
  bool m_updatingControls = false;
  int m_fullRowWidth = 0;
  int m_compactRowWidth = 0;
  int m_compactMinWidth = 0;

  double m_tr0;
  double m_TRperiod;

  qint32 m_waterfallAvg;
  qint32 m_nsps;
  qint32 m_nSubMode;
  qint32 m_nsmo;
  qint32 m_Percent2DScreen;
  qint32 m_jz=MAX_SCREENSIZE;
  qint32 m_n;
  qint32 m_timestamp;

  bool	 m_bars;
  bool	 m_freq;
  bool   m_bFlatten;
  bool   m_bRef;
  bool   m_bHaveTransmitted;    //Set true at end of a WSPR or FT4 transmission

  QString m_rxBand;
  QString m_mode;
  QString m_waterfallPalette;  
  float   m_swide[MAX_SCREENSIZE] {};
  std::array<double, JttySpectrumFrame::BinCount> m_jttySpectrumSum {};
  JttyWaterfallRow m_jttyAverageRow;
  JttyWaterfallRow m_jttyLastRow;
  int m_jttySpectrumCount = 0;
};

#endif // WIDEGRAPH_H
