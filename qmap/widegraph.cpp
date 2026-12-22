#include "widegraph.h"
#include <QSettings>
#include <QMessageBox>
#include "SettingsGroup.hpp"
#include "ui_widegraph.h"
#include "spectrum_columns.h"


WideGraph::WideGraph (QString const& settings_filename, QWidget * parent)
  : QDialog {parent},
    ui {new Ui::WideGraph},
    m_settings_filename {settings_filename}
{
  ui->setupUi(this);
  setWindowTitle("Horizontal Waterfall");
  setWindowFlags(Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint);
  installEventFilter(parent); //Installing the filter
  ui->widePlot->setCursor(Qt::CrossCursor);
  setMaximumWidth(2048);
  setMaximumHeight(880);
  ui->widePlot->setMaximumHeight(800);
  connect(ui->widePlot, SIGNAL(freezeDecode1(int)),this,
          SLOT(wideFreezeDecode(int)));
  connect(ui->widePlot, &CPlotter::decodeLabelClicked,
          this, &WideGraph::decodeLabelClicked2);

  //Restore user's settings
  QSettings settings {m_settings_filename, QSettings::IniFormat};
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  settings.setIniCodec ("UTF-8");
#endif
  QRect geom;
  {
    SettingsGroup g {&settings, "MainWindow"}; // historical reasons
    geom = settings.value ("WideGraphGeom", QRect {45,30,1023,340}).toRect ();
    setGeometry (geom);
  }
  SettingsGroup g {&settings, "WideGraph"};
  ui->widePlot->setPlotZero(settings.value("PlotZero", 20).toInt());
  ui->widePlot->setPlotGain(settings.value("PlotGain", 0).toInt());
  ui->zeroSpinBox->setValue(ui->widePlot->getPlotZero());
  ui->gainSpinBox->setValue(ui->widePlot->getPlotGain());
  int n = settings.value("FreqSpan",60).toInt();
  int w = settings.value("PlotWidth",1000).toInt();
  //The widest selectable span is 90 kHz at 96 kHz, and scales with the sample rate.  A span saved
  //at a higher rate must be brought within range here, so that the plot and the spin box agree.
  ui->freqSpanSpinBox->setMaximum(qmap_runtime::maxSpanKHz(qmap_runtime::activeRateHz()));
  n = qmap_runtime::clampSpanKHz(n, qmap_runtime::activeRateHz());
  ui->freqSpanSpinBox->setValue(n);
  ui->widePlot->setNSpan(n);
  int nbpp = n * double(qmap_runtime::activeNfft())/(w*0.001*qmap_runtime::activeRateHz()) + 0.5;
  ui->widePlot->setBinsPerPixel(nbpp);
  m_waterfallAvg = settings.value("WaterfallAvg",10).toInt();
  ui->waterfallAvgSpinBox->setValue(m_waterfallAvg);

  ui->widePlot->ensureSized(w, qMax(100, geom.height()-60));
}

WideGraph::~WideGraph()
{
  saveSettings();
  delete ui;
}

void WideGraph::resizeEvent(QResizeEvent* )                    //resizeEvent()
{
  if(!size().isValid()) return;
  int w = size().width();
  int h = size().height();
  ui->labFreq->setGeometry(QRect(w-256,h-100,227,41));
}

void WideGraph::saveSettings()
{
  //Save user's settings
  QSettings settings {m_settings_filename, QSettings::IniFormat};
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  settings.setIniCodec ("UTF-8");
#endif
  {
    SettingsGroup g {&settings, "MainWindow"}; // for historical reasons
    settings.setValue ("WideGraphGeom", geometry());
  }
  SettingsGroup g {&settings, "WideGraph"};
  settings.setValue("PlotZero",ui->widePlot->m_plotZero);
  settings.setValue("PlotGain",ui->widePlot->m_plotGain);
  settings.setValue("PlotWidth",ui->widePlot->plotWidth());
  settings.setValue("FreqSpan",ui->freqSpanSpinBox->value());
  settings.setValue("WaterfallAvg",ui->waterfallAvgSpinBox->value());
}

void WideGraph::dataSink2(float s[], int nkhz, int ihsym, int ndiskdata,
                          uchar lstrong[])
{
  static float splot[qmap_runtime::MAX_NFFT];
  const int nfft=qmap_runtime::activeNfft();
  float swide[2048];
  double df;
  int nbpp = ui->widePlot->binsPerPixel();
  static int n=0;
  static int nkhz0=-999;
  static int ntrz=0;

  df = m_fSample/double(nfft);
  if(nkhz != nkhz0) {
    ui->widePlot->setNkhz(nkhz);                   //Why do we need both?
    ui->widePlot->SetCenterFreq(nkhz);             //Why do we need both?
    ui->widePlot->setFQSO(nkhz,true);
    nkhz0 = nkhz;
    // A click is converted with the start frequency and the zoom with nkhz: move the start now,
    // not with the next averaged row, so the two never disagree in between.
    int const w0=ui->widePlot->plotWidth();
    if(w0>0) {
      double const sf0 = nkhz - 0.5*w0*nbpp*df/1000.0;
      if(sf0 != ui->widePlot->startFreq()) ui->widePlot->SetStartFreq(sf0);
    }
  }

  //Average spectra over specified number, m_waterfallAvg
  if (n==0) {
    for (int i=0; i<nfft; i++)
      splot[i]=s[i];
  } else {
    for (int i=0; i<nfft; i++)
      splot[i] += s[i];
  }
  n++;

  if (n>=m_waterfallAvg) {
    for (int i=0; i<nfft; i++) {
      splot[i] /= n;                       //Normalize the average
    }
    n=0;

    if (ui->widePlot->plotWidth() <= 0) return;   // not yet sized (window never shown)

    int w=ui->widePlot->plotWidth();
    double sf = nkhz - 0.5*w*nbpp*df/1000.0;
    if(sf != ui->widePlot->startFreq()) ui->widePlot->SetStartFreq(sf);
    int i0=nfft/2+(ui->widePlot->startFreq()-nkhz+0.001*m_fCal) * 1000.0/df + 0.5;
    //Only the visible columns are needed, and the span may reach past the sampled band
    //lstrong has 1024 entries spanning the whole sampled bandwidth (32 bins each at 96 kHz)
    qmap_runtime::reduceToColumns(splot, nfft, i0, nbpp, qMin(w,2048), lstrong, swide, 2048);

// Time according to this computer
    qint64 ms = QDateTime::currentMSecsSinceEpoch() % 86400000;
    int ntr = (ms/1000) % m_TRperiod;

    if((ndiskdata && ihsym <= m_waterfallAvg) || (!ndiskdata && ntr<ntrz)) {
      for (int i=0; i<2048; i++) {
        swide[i] = 1.e30;
      }
      for (int i=0; i<nfft; i++) {
        splot[i] = 1.e30;
      }
    }
    ntrz=ntr;
    ui->widePlot->draw(swide,i0,splot);
    emit spectrumReady(swide, qMin(w,2048), ui->widePlot->startFreq(), ui->widePlot->m_fSpan,
                       ui->widePlot->getPlotZero(), ui->widePlot->getPlotGain());
  }
}

void WideGraph::addDecodeLabel(QMapDecodeRecord const& record)
{
  pruneQMapDecodeLabels(m_decodeLabels, record.secondsSinceMidnight);
  upsertQMapDecodeLabel(m_decodeLabels, record);
  if (ui && ui->widePlot) ui->widePlot->setDecodeLabels(m_decodeLabels);
}

void WideGraph::pruneDecodeLabels(int nowSeconds)
{
  auto const previousSize = m_decodeLabels.size();
  pruneQMapDecodeLabels(m_decodeLabels, nowSeconds);
  if (m_decodeLabels.size() != previousSize && ui && ui->widePlot) {
    ui->widePlot->setDecodeLabels(m_decodeLabels);
  }
}

void WideGraph::clearDecodeLabels()
{
  if (m_decodeLabels.isEmpty ()) return;
  m_decodeLabels.clear ();
  if (ui && ui->widePlot) ui->widePlot->setDecodeLabels (m_decodeLabels);
}

void WideGraph::on_freqSpanSpinBox_valueChanged(int n)
{
  // Takes effect at once: the span used to be read only at start-up
  ui->widePlot->applySpan(n);
}

void WideGraph::on_waterfallAvgSpinBox_valueChanged(int n)
{
  m_waterfallAvg = n;
}

void WideGraph::on_zeroSpinBox_valueChanged(int value)
{
  ui->widePlot->setPlotZero(value);
}

void WideGraph::on_gainSpinBox_valueChanged(int value)
{
  ui->widePlot->setPlotGain(value);
}

void WideGraph::keyPressEvent(QKeyEvent *e)
{  
  switch(e->key())
  {
  case Qt::Key_F11:
    emit f11f12(11);
    break;
  case Qt::Key_F12:
    emit f11f12(12);
    break;
  default:
    e->ignore();
  }
}

int WideGraph::QSOfreq()
{
  return ui->widePlot->fQSO();
}

int WideGraph::nSpan()
{
  return ui->widePlot->m_nSpan;
}

float WideGraph::fSpan()
{
  return ui->widePlot->m_fSpan;
}

int WideGraph::nStartFreq()
{
  return ui->widePlot->startFreq();
}

void WideGraph::wideFreezeDecode(int n)
{
  emit freezeDecode2(n);
}

void WideGraph::setTol(int n)
{
  ui->widePlot->m_tol=n;
  ui->widePlot->DrawOverlay();
  ui->widePlot->update();
}

int WideGraph::Tol()
{
  return ui->widePlot->m_tol;
}

void WideGraph::setDF(int n)
{
  ui->widePlot->m_DF=n;
  ui->widePlot->DrawOverlay();
  ui->widePlot->update();
}

void WideGraph::setFcal(int n)
{
  m_fCal=n;
  ui->widePlot->setFcal(n);
}

void WideGraph::setDecodeFinished()
{
  ui->widePlot->DecodeFinished();
}

int WideGraph::DF()
{
  return ui->widePlot->m_DF;
}

void WideGraph::on_autoZeroPushButton_clicked()
{
   int nzero=ui->widePlot->autoZero();
   ui->zeroSpinBox->setValue(nzero);
}

void WideGraph::setPalette(QString palette)
{
  ui->widePlot->setPalette(palette);
}
void WideGraph::setFsample(int n)
{
  m_fSample=n;
  ui->widePlot->setFsample(n);
}

void WideGraph::setMode65(int n)
{
  m_mode65=n;
  ui->widePlot->setMode65(n);
}

void WideGraph::on_cbSpec2d_toggled(bool b)
{
  ui->widePlot->set2Dspec(b);
}

double WideGraph::fGreen()
{
  return ui->widePlot->fGreen();
}

void WideGraph::setPeriod(int n)
{
  m_TRperiod=n;
}

void WideGraph::updateFreqLabel()
{
  auto rxFreq = QString {"%1"}.arg (ui->widePlot->rxFreq (), 10, 'f', 6);
  rxFreq.insert (rxFreq.size () - 3, '.');
  ui->labFreq->setText (QString {"Center freq:  %1"}.arg (rxFreq));
}
