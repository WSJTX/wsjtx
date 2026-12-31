#include "widegraph.h"
#include "DockWorkspace.hpp"
#include "WindowGeometryGuard.hpp"
#include <utility>

#include <algorithm>
#include <QApplication>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSignalBlocker>
#include <QDateTime>
#include <QKeyEvent>
#include <QKeySequence>
#include <QTranslator>
#include <QTimer>
#include <math.h>
#include "ui_widegraph.h"
#include "commons.h"
#include "KeyboardFocusFrame.hpp"
#include "MessageBox.hpp"
#include "SettingsGroup.hpp"
#include "PerformanceTrace.hpp"
#include "moc_widegraph.cpp"

namespace
{
  QString const user_defined_palette_id {QStringLiteral ("User Defined")};

  bool is_legacy_user_palette (QString const& name)
  {
    QDir const translations {":/Translations"};
    for (auto const& catalog : translations.entryList ({"wsjtx_*.qm"}, QDir::Files))
      {
        QTranslator translator;
        if (translator.load (catalog, translations.path ()))
          {
            auto const label = translator.translate ("WideGraph", "User Defined");
            if (!label.isEmpty () && label == name) return true;
          }
      }
    return false;
  }

  void invalidate_layout_tree (QLayout * layout)
  {
    if (!layout) return;
    for (int i = 0; i < layout->count (); ++i)
      invalidate_layout_tree (layout->itemAt (i)->layout ());
    layout->invalidate ();
  }
}

ads::CDockWidget * WideGraph::addToWorkspace (DockWorkspace& workspace)
{
  return workspace.addPanel ({"wideGraphDock", tr ("Wide Graph"),
                              ads::TopDockWidgetArea | ads::BottomDockWidgetArea,
                              "WideGraph/geometry", {845, 270},
                              DockWorkspace::FloatingPlacement::BesideMainWindow,
                              [this] { saveSettings (); }, DockWorkspace::EscapePolicy::CloseFloatingPanel},
                             this);
}

WideGraph::WideGraph(QSettings * settings, QWidget *parent) :
  QWidget(parent),
  ui(new Ui::WideGraph),
  m_settings (settings),
  m_palettes_path {":/Palettes"},
  m_tr0 {0.0},
  m_TRperiod {0.0},
  m_nsps {6912},
  m_nSubMode {0},
  m_n {0},
  m_bHaveTransmitted {false}
{
  PerformanceTrace::Phase construction {"widegraph.construct"};
  ui->setupUi(this);
  ui->smoSpinBox->hide ();
  ui->controls_widget->installEventFilter (this);
  m_paletteEditorTooltip = ui->adjust_palette_push_button->toolTip ();

  setWindowTitle (QApplication::applicationName () + " - " + tr ("Wide Graph"));
  if (isWindow ())
    {
      setWindowFlags (Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint);
    }
  setMaximumWidth (MAX_SCREENSIZE);
  setMaximumHeight (880);

  ui->widePlot->setCursor(Qt::CrossCursor);
  ui->widePlot->setMaximumHeight(800);
  ui->widePlot->setCurrent(false);
  ui->cbControls->setCursor(Qt::ArrowCursor);
  // The scale behind the checkbox can be white even with a dark control palette.
  ui->cbControls->setAutoFillBackground (true);
  ui->cbBars->setCursor(Qt::ArrowCursor);

  ui->widePlot->setAccessibleName (tr ("Wide Graph waterfall and spectrum"));
  ui->cbControls->setAccessibleName (tr ("Show Wide Graph controls"));
  ui->cbBars->setAccessibleName (tr ("Show frequency bars"));
  ui->cbFreq->setAccessibleName (tr ("Show frequency at cursor"));
  ui->cbCalls->setAccessibleName (tr ("Show decoded callsigns"));
  ui->cbCallTx->setAccessibleName (tr ("Set transmit frequency on callsign click"));
  ui->bppSpinBox->setAccessibleName (tr ("Bins per pixel"));
  ui->cbAutoBins->setAccessibleName (tr ("Automatic bins per pixel"));
  ui->cbAutoBins->setFocusPolicy (Qt::StrongFocus);
  ui->labTime->setBuddy (ui->timestampComboBox);
  ui->timestampComboBox->setAccessibleName (tr ("Time stamp position"));
  ui->fStartSpinBox->setAccessibleName (tr ("Start frequency (Hz)"));
  ui->waterfallAvgSpinBox->setAccessibleName (tr ("Waterfall averaging"));
  ui->labPalette->setBuddy (ui->paletteComboBox);
  ui->paletteComboBox->setAccessibleName (tr ("Waterfall palette"));
  ui->adjust_palette_push_button->setAccessibleName (tr ("Adjust waterfall palette"));
  ui->cbFlatten->setAccessibleName (tr ("Flatten spectrum"));
  ui->cbRef->setAccessibleName (tr ("Use reference spectrum"));
  ui->spec2dComboBox->setAccessibleName (tr ("Spectrum display"));
  ui->sbPercent2dPlot->setAccessibleName (tr ("Spectrum height (%)"));
  ui->smoSpinBox->setAccessibleName (tr ("Linear average smoothing"));
  for (auto * box : {ui->cbControls, ui->cbBars, ui->cbFreq, ui->cbCalls, ui->cbCallTx, ui->cbFlatten, ui->cbRef})
    box->setFocusPolicy (Qt::StrongFocus);
  for (auto * combo : {ui->timestampComboBox, ui->paletteComboBox, ui->spec2dComboBox})
    combo->setFocusPolicy (Qt::StrongFocus);
  ui->adjust_palette_push_button->setFocusPolicy (Qt::StrongFocus);
  for (auto * slider : {ui->gainSlider, ui->zeroSlider, ui->gain2dSlider, ui->zero2dSlider})
    {
      slider->setAccessibleName (slider->toolTip ());
      slider->setFocusPolicy (Qt::StrongFocus);
      new KeyboardFocusFrame {slider};
    }

  connect(ui->widePlot, SIGNAL(freezeDecode1(int)),this,
          SLOT(wideFreezeDecode(int)));

  connect(ui->widePlot, SIGNAL(setFreq1(int,int)),this,
          SLOT(setFreq2(int,int)));

  connect (ui->widePlot, &CPlotter::jttyDecodeAgainAtSample,
           this, &WideGraph::jttyDecodeAgainAtSample);
  connect (ui->widePlot, &CPlotter::callClicked, this, [this] (QString const& call, int frequency) {
      emit callClicked (call, frequency, ui->cbCallTx->isChecked ());
    });

  connect (ui->widePlot, &CPlotter::callDoubleClicked, this, &WideGraph::callDoubleClicked);

  // labels expire on their own, whether or not anything new is decoded
  auto * callTimer = new QTimer {this};
  callTimer->setInterval (1000);
  connect (callTimer, &QTimer::timeout, this, &WideGraph::refreshCalls);
  callTimer->start ();

  {
    //Restore user's settings
    SettingsGroup g {m_settings, "WideGraph"};
    if (isWindow ())
      {
        WindowGeometryGuard::restore (*this, m_settings->value ("geometry", saveGeometry ()).toByteArray ());
      }
    ui->widePlot->setPlotZero(m_settings->value("PlotZero", 0).toInt());
    ui->widePlot->setPlotGain(m_settings->value("PlotGain", 0).toInt());
    ui->widePlot->setPlot2dGain(m_settings->value("Plot2dGain", 0).toInt());
    ui->widePlot->setPlot2dZero(m_settings->value("Plot2dZero", 0).toInt());
    ui->zeroSlider->setValue(ui->widePlot->plotZero());
    ui->gainSlider->setValue(ui->widePlot->plotGain());
    ui->gain2dSlider->setValue(ui->widePlot->plot2dGain());
    ui->zero2dSlider->setValue(ui->widePlot->plot2dZero());
    m_timestamp = 1; int itstamp=m_settings->value("Timestamp",1).toInt();
    QString ststamp=m_settings->value("Timestamp","1").toString();
    if(ststamp == "0" || ststamp == "1" || ststamp == "2") m_timestamp = itstamp;
    ui->timestampComboBox->setCurrentIndex(m_timestamp); ui->widePlot->setTimestamp(m_timestamp);
    m_bars=m_settings->value("Bars",true).toBool();
    ui->cbBars->setChecked(m_bars);
    ui->widePlot->setBars(m_bars);
    m_freq=m_settings->value("Freq",true).toBool();
    ui->cbFreq->setChecked(m_freq);
    ui->cbCallTx->setChecked (m_settings->value ("CallClickSetsTx", false).toBool ());
    ui->cbCalls->setChecked (m_settings->value ("CallLabels", true).toBool ());
    ui->widePlot->setCallsEnabled (ui->cbCalls->isChecked ());
    ui->widePlot->showFreq(m_freq);
    m_bFlatten=m_settings->value("Flatten",true).toBool();
    m_bRef=m_settings->value("UseRef",false).toBool();
    ui->cbFlatten->setChecked(m_bFlatten);
    ui->widePlot->setFlatten(m_bFlatten,m_bRef);
    ui->cbRef->setChecked(m_bRef);
    ui->widePlot->setBreadth(m_settings->value("PlotWidth",1000).toInt());
    m_nsmo=m_settings->value("SmoothYellow",1).toInt();
    ui->smoSpinBox->setValue(m_nsmo);
    m_Percent2DScreen=m_settings->value("Percent2D",30).toInt();
    m_waterfallAvg = m_settings->value("WaterfallAvg",2).toInt();
    ui->waterfallAvgSpinBox->setValue(m_waterfallAvg);
    ui->widePlot->setWaterfallAvg(m_waterfallAvg);
    ui->widePlot->setCurrent(m_settings->value("Current",false).toBool());
    ui->widePlot->setCumulative(m_settings->value("Cumulative",true).toBool());
    ui->widePlot->setLinearAvg(m_settings->value("LinearAvg",false).toBool());
    ui->widePlot->setReference(m_settings->value("Reference",false).toBool());
    ui->widePlot->setQ65_Sync(m_settings->value("Q65_Sync",false).toBool());
    ui->widePlot->setTotalPower(m_settings->value("TotalPower",false).toBool());
    if(ui->widePlot->current()) ui->spec2dComboBox->setCurrentIndex(0);
    if(ui->widePlot->cumulative()) ui->spec2dComboBox->setCurrentIndex(1);
    if(ui->widePlot->linearAvg()) ui->spec2dComboBox->setCurrentIndex(2);
    if(ui->widePlot->Reference()) ui->spec2dComboBox->setCurrentIndex(3);
    if(ui->widePlot->Q65_Sync()) ui->spec2dComboBox->setCurrentIndex(4);
    if(ui->widePlot->TotalPower()) ui->spec2dComboBox->setCurrentIndex(5);
    ui->bppSpinBox->setValue (m_settings->value ("BinsPerPixel", 4).toInt ());
    ui->widePlot->setBinsPerPixel (ui->bppSpinBox->value ());
    ui->sbPercent2dPlot->setValue(m_Percent2DScreen);
    ui->widePlot->setStartFreq(m_settings->value("StartFreq",0).toInt());
    ui->fStartSpinBox->setValue(ui->widePlot->startFreq());
    connect (ui->widePlot, &CPlotter::autoBinsChanged, this, [this] (int bins) {
        QSignalBlocker blocker {ui->bppSpinBox};
        ui->bppSpinBox->setValue (bins);
      });
    int const endHz = m_settings->value ("AutoEndHz", 0).toInt ();
    ui->cbAutoBins->setChecked (endHz > 0 && endHz <= 5000);
    auto setAutoEnd = [this, manualTip = ui->cbAutoBins->toolTip ()] (int target) {
      ui->bppSpinBox->setEnabled (!target);
      ui->widePlot->setAutoBins (target, ui->bppSpinBox->maximum ());
      ui->cbAutoBins->setToolTip (target
        ? tr ("Keeping %L1 Hz in view. Uncheck Auto to restore manual Bins/Pixel and select a different range.").arg (target)
        : manualTip);
    };
    if (ui->cbAutoBins->isChecked ()) setAutoEnd (endHz);
    connect (ui->cbAutoBins, &QCheckBox::toggled, this, [this, setAutoEnd] (bool enabled) {
        setAutoEnd (enabled ? Fmax () : 0);
      });
    m_waterfallPalette=m_settings->value("WaterfallPalette","Default").toString();
    m_userPalette = WFPalette {m_settings->value("UserPalette").value<WFPalette::Colours> ()};
    ui->controls_widget->setVisible(!m_settings->value("HideControls",false).toBool());
    ui->cbControls->setChecked(!m_settings->value("HideControls",false).toBool());
  }

  for (QString const& file:
         m_palettes_path.entryList(QDir::NoDotAndDotDot |
                                   QDir::System | QDir::Hidden |
                                   QDir::AllDirs | QDir::Files,
                                   QDir::DirsFirst)) {
    QString t=file.mid(0,file.length()-4);
    ui->paletteComboBox->addItem(t, t);
  }
  ui->paletteComboBox->addItem (tr ("User Defined"), user_defined_palette_id);
  auto index = ui->paletteComboBox->findData (m_waterfallPalette);
  if (index < 0 && (m_waterfallPalette == tr ("User Defined")
                    || is_legacy_user_palette (m_waterfallPalette)))
    {
      // Legacy settings can identify the custom palette by any bundled translation.
      m_waterfallPalette = user_defined_palette_id;
      index = ui->paletteComboBox->findData (m_waterfallPalette);
    }
  if (index >= 0) ui->paletteComboBox->setCurrentIndex (index);
  readPalette ();
  refreshControlMetrics ();
}

WideGraph::~WideGraph ()
{
}

void WideGraph::setCompactControls (bool compact)
{
  if (compact == m_compactControls) return;
  m_compactControls = compact;
  ui->line->setVisible (!compact);
  ui->gridLayout->setHorizontalSpacing (compact ? 2 : 5);
  ui->spectrumLayout->setHorizontalSpacing (compact ? 2 : 5);
  ui->bppSpinBox->setPrefix (compact ? tr ("Bins ") : tr ("Bins/Pixel  "));
  ui->labTime->setText (compact ? tr ("Stamp ") : tr ("Time stamp "));
  ui->waterfallAvgSpinBox->setPrefix (compact ? tr ("Avg ") : tr ("N Avg "));
  ui->fStartSpinBox->setSuffix (compact ? QString {} : tr (" Hz"));
  ui->labPalette->setVisible (!compact);
  ui->adjust_palette_push_button->setText (compact ? tr ("Palette…") : tr ("Adjust..."));
  ui->cbRef->setText (compact ? tr ("Ref") : tr ("Ref Spec"));
  ui->sbPercent2dPlot->setPrefix (compact ? tr ("2D ") : tr ("Spec "));
  ui->smoSpinBox->setPrefix (compact ? tr ("Sm ") : tr ("Smooth  "));
  for (auto * combo : {ui->paletteComboBox, ui->spec2dComboBox})
    combo->setSizePolicy (compact ? QSizePolicy::Ignored : QSizePolicy::Preferred, QSizePolicy::Fixed);
  invalidate_layout_tree (ui->controlRows);
}

int WideGraph::currentControlRowWidth (bool preferred) const
{
  auto const margins = ui->controlRows->contentsMargins ();
  int const waterfallWidth = preferred ? ui->gridLayout->sizeHint ().width ()
                                       : ui->gridLayout->minimumSize ().width ();
  int const spectrumWidth = preferred ? ui->spectrumLayout->sizeHint ().width ()
                                      : ui->spectrumLayout->minimumSize ().width ();
  return waterfallWidth + spectrumWidth
    + 2 * ui->controlRows->spacing ()
    + ui->line_2->sizeHint ().width ()
    + margins.left () + margins.right ();
}

void WideGraph::invalidateControlMetrics ()
{
  m_controlMetricsDirty = true;
  if (!ui->controls_widget->isVisible ()) {
    refreshControlMetrics ();
  } else {
    updateControlLayout ();
  }
}

void WideGraph::refreshControlMetrics ()
{
  QScopedValueRollback<bool> guard {m_updatingControls, true};
  invalidate_layout_tree (ui->controlRows);
  bool const wasCompact = m_compactControls;
  auto const measureCurrent = [&] {
    if (m_compactControls) {
      m_compactRowWidth = currentControlRowWidth (false);
      m_compactMinWidth = std::max (ui->gridLayout->minimumSize ().width (),
                                    ui->spectrumLayout->minimumSize ().width ());
    } else {
      m_fullRowWidth = std::max (currentControlRowWidth (false), currentControlRowWidth (true));
    }
  };
  measureCurrent ();
  setCompactControls (!wasCompact);
  measureCurrent ();
  setCompactControls (wasCompact);
  m_controlMetricsDirty = false;
  ui->controls_widget->setMinimumWidth (m_compactMinWidth);
}

void WideGraph::updateControlLayout ()
{
  if (m_updatingControls || !ui->controls_widget->isVisible ()) return;
  QScopedValueRollback<bool> guard {m_updatingControls, true};
  if (m_controlMetricsDirty) {
    refreshControlMetrics ();
  }
  int const width = ui->controls_widget->width ();
  bool const compact = width < m_fullRowWidth;
  setCompactControls (compact);
  int const rowWidth = compact ? m_compactRowWidth : m_fullRowWidth;
  bool const wrap = width < rowWidth;
  auto const direction = wrap ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
  if (direction != ui->controlRows->direction ()) {
    ui->line_2->setVisible (!wrap);
    ui->controlRows->setDirection (direction);
    ui->widePlot->setMinimumHeight (wrap ? ui->widePlot->minimumSizeHint ().height () : 100);
    ui->controlRows->activate ();
  }
}

bool WideGraph::eventFilter (QObject * object, QEvent * event)
{
  if (object == ui->controls_widget) {
    switch (event->type ()) {
    case QEvent::FontChange:
    case QEvent::StyleChange:
    case QEvent::LocaleChange:
    case QEvent::LanguageChange:
      // Defer re-measurement until child widgets finish propagating font/style changes.
      m_controlMetricsDirty = true;
      break;
    case QEvent::Show:
      m_controlMetricsDirty = true;
      updateControlLayout ();
      break;
    case QEvent::Hide:
      if (ui->controls_widget->isHidden ()) {
        ui->widePlot->setMinimumHeight (100);
      }
      break;
    case QEvent::Resize:
    case QEvent::LayoutRequest:
      updateControlLayout ();
      break;
    default:
      break;
    }
  }
  return QWidget::eventFilter (object, event);
}

void WideGraph::closeEvent (QCloseEvent * e)
{
  saveSettings ();
  QWidget::closeEvent (e);
}

void WideGraph::saveSettings()                                           //saveSettings
{
  SettingsGroup g {m_settings, "WideGraph"};
  if (isWindow ())
    {
      m_settings->setValue ("geometry", saveGeometry ());
    }
  m_settings->setValue ("PlotZero", ui->widePlot->plotZero());
  m_settings->setValue ("PlotGain", ui->widePlot->plotGain());
  m_settings->setValue ("Plot2dGain", ui->widePlot->plot2dGain());
  m_settings->setValue ("Plot2dZero", ui->widePlot->plot2dZero());
  m_settings->setValue ("PlotWidth", ui->widePlot->plotWidth ());
  m_settings->setValue ("BinsPerPixel", ui->widePlot->manualBins ());
  m_settings->setValue ("AutoEndHz", ui->widePlot->autoEndHz ());
  m_settings->setValue ("SmoothYellow", ui->smoSpinBox->value ());
  m_settings->setValue ("Percent2D",m_Percent2DScreen);
  m_settings->setValue ("WaterfallAvg", ui->waterfallAvgSpinBox->value ());
  m_settings->setValue ("Current", ui->widePlot->current());
  m_settings->setValue ("Cumulative", ui->widePlot->cumulative());
  m_settings->setValue ("LinearAvg", ui->widePlot->linearAvg());
  m_settings->setValue ("Reference", ui->widePlot->Reference());
  m_settings->setValue ("Q65_Sync", ui->widePlot->Q65_Sync());
  m_settings->setValue ("TotalPower", ui->widePlot->TotalPower());
  m_settings->setValue ("StartFreq", ui->widePlot->startFreq ());
  m_settings->setValue ("WaterfallPalette", m_waterfallPalette);
  m_settings->setValue ("UserPalette", QVariant::fromValue (m_userPalette.colours ()));
  m_settings->setValue("Flatten",m_bFlatten);
  m_settings->setValue("UseRef",m_bRef);
  m_settings->setValue ("HideControls", ui->controls_widget->isHidden ());
  m_settings->setValue ("Timestamp",m_timestamp);
  m_settings->setValue ("Bars", m_bars);
  m_settings->setValue ("Freq", m_freq);
  m_settings->setValue ("CallClickSetsTx", ui->cbCallTx->isChecked ());
  m_settings->setValue ("CallLabels", ui->cbCalls->isChecked ());
}

void WideGraph::drawRed(int ia, int ib)
{
  ui->widePlot->drawRed(ia,ib,m_swide);
}

void WideGraph::dataSink2(float s[], float df3, int ihsym, int ndiskdata, float pdB)  //dataSink2
{
  static float splot[NSMAX];
  int nbpp = ui->widePlot->binsPerPixel();

  if(ui->widePlot->TotalPower()) ui->widePlot->drawTotalPower(pdB);
//Average spectra over specified number, m_waterfallAvg
  if (m_n==0) {
    for (int i=0; i<NSMAX; i++)
      splot[i]=s[i];
  } else {
    for (int i=0; i<NSMAX; i++)
      splot[i] += s[i];
  }
  m_n++;

  if (m_n>=m_waterfallAvg) {
    for (int i=0; i<NSMAX; i++)
        splot[i] /= m_n;        //Normalize the average
    m_n=0;
    int i=int(ui->widePlot->startFreq()/df3 + 0.5);
    int jz=5000.0/(nbpp*df3);
		if(jz>MAX_SCREENSIZE) jz=MAX_SCREENSIZE;
    m_jz=jz;
    std::fill (m_swide + jz, std::end (m_swide), 0.f);
    for (int j=0; j<jz; j++) {
      float ss=0.0;
      float smax=0;
      for (int k=0; (k<nbpp && i<NSMAX-1); k++) {
        float sp=splot[i++];
        ss += sp;
        smax=qMax(smax,sp);
      }
//      m_swide[j]=nbpp*smax;
      m_swide[j]=nbpp*ss;
    }

// Time according to this computer
    qint64 ms = QDateTime::currentMSecsSinceEpoch() % 86400000;
    double tr = fmod(0.001*ms,m_TRperiod);
    if((ndiskdata && ihsym <= m_waterfallAvg) || (!ndiskdata && (tr<m_tr0))) {
      float flagValue=1.0e30;
      if(m_bHaveTransmitted) flagValue=2.0e30;
      for(int i=0; i<MAX_SCREENSIZE; i++) {
        m_swide[i] = flagValue;
      }
      for(int i=0; i<NSMAX; i++) {
        splot[i] = flagValue;
      }
      m_bHaveTransmitted=false;
    }
    m_tr0=tr;
    ui->widePlot->draw(m_swide,true,false);
  }
}

void WideGraph::on_bppSpinBox_valueChanged(int n)                            //bpp
{
  ui->widePlot->setBinsPerPixel(n);
}

void WideGraph::jttyDataSink (JttySpectrumFrame const& frame)
{
  if (m_jttyLastRow.reception &&
      (m_jttyLastRow.reception != frame.row.reception ||
       m_jttyLastRow.endSample != frame.row.beginSample)) {
    jttyReceptionEnded ();
  }
  ui->widePlot->setJttySpectrum (frame.cumulative, frame.linearAverage);
  if (ui->widePlot->TotalPower ()) ui->widePlot->drawTotalPower (frame.powerDb);
  if (!m_jttySpectrumCount) m_jttyAverageRow = frame.row;
  m_jttyAverageRow.endSample = frame.row.endSample;
  m_jttyAverageRow.utcEndMs = frame.row.utcEndMs;
  m_jttyLastRow = frame.row;
  for (int i = 0; i < JttySpectrumFrame::BinCount; ++i) m_jttySpectrumSum[i] += frame.bins[i];
  if (++m_jttySpectrumCount >= std::max (1, m_waterfallAvg)) drawJttyAverage ();
}

void WideGraph::drawJttyAverage ()
{
  if (!m_jttySpectrumCount) return;
  int const nbpp = ui->widePlot->binsPerPixel ();
  int bin = int (ui->widePlot->startFreq () / JttySpectrumFrame::BinWidth + 0.5);
  m_jz = std::min (MAX_SCREENSIZE, int (5000.0f / (nbpp * JttySpectrumFrame::BinWidth)));
  std::fill (std::begin (m_swide), std::end (m_swide), 0);
  for (int pixel = 0; pixel < m_jz; ++pixel) {
    double sum = 0;
    for (int k = 0; k < nbpp; ++k, ++bin) {
      if (bin >= 0 && bin < JttySpectrumFrame::BinCount - 1) sum += m_jttySpectrumSum[bin];
    }
    m_swide[pixel] = nbpp * sum / m_jttySpectrumCount;
  }
  ui->widePlot->setJttyRow (m_jttyAverageRow);
  ui->widePlot->draw (m_swide, true, false);
  m_jttySpectrumCount = 0;
  m_jttySpectrumSum.fill (0);
}

void WideGraph::jttyReceptionEnded (bool endOfFile)
{
  drawJttyAverage ();
  if (m_jttyLastRow.reception) {
    auto gap = m_jttyLastRow;
    gap.beginSample = gap.endSample;
    gap.gap = true;
    gap.endOfFile = endOfFile;
    std::fill (std::begin (m_swide), std::end (m_swide), 1.0e30f);
    ui->widePlot->setJttyRow (gap);
    ui->widePlot->draw (m_swide, true, false);
  }
  m_jttyLastRow = {};
}

void WideGraph::on_waterfallAvgSpinBox_valueChanged(int n)                  //Navg
{
  if (m_mode == "JTTY") drawJttyAverage ();
  m_waterfallAvg = n;
  ui->widePlot->setWaterfallAvg(n);
}

void WideGraph::keyPressEvent(QKeyEvent *e)                                 //F11, F12
{
  if (isWindow () && e->matches (QKeySequence::Cancel))
    {
      close ();
      return;
    }
  switch(e->key())
  {
  int n;
  case Qt::Key_F11:
    n=11;
    if(e->modifiers() & Qt::ControlModifier) n+=100;
    emit f11f12(n);
    break;
  case Qt::Key_F12:
    n=12;
    if(e->modifiers() & Qt::ControlModifier) n+=100;
    emit f11f12(n);
    break;
  default:
    QWidget::keyPressEvent (e);
  }
}

void WideGraph::setRxFreq(int n)                                           //setRxFreq
{
  ui->widePlot->setRxFreq(n);
  if(m_mode!="Q65") ui->widePlot->draw(m_swide,false,false);
}

int WideGraph::rxFreq()                                                   //rxFreq
{
  return ui->widePlot->rxFreq();
}

int WideGraph::nStartFreq()                                             //nStartFreq
{
  return ui->widePlot->startFreq();
}

void WideGraph::wideFreezeDecode(int n)                              //wideFreezeDecode
{
  emit freezeDecode2(n);
}

int WideGraph::Fmax()                                              //Fmax
{
  return std::min(5000,ui->widePlot->Fmax());
}

int WideGraph::fSpan()
{
  return ui->widePlot->fSpan ();
}

#if defined (WSJT_ENABLE_LIVE_AUDIO_TEST)
void WideGraph::setFrequencyScale(int startFrequency, int binsPerPixel, int plotWidth)
{
  ui->cbAutoBins->setChecked (false);
  ui->widePlot->setFixedWidth(plotWidth);
  ui->widePlot->setStartFreq(startFrequency);
  ui->widePlot->setBinsPerPixel(binsPerPixel);
  ui->fStartSpinBox->setValue(startFrequency);
  ui->bppSpinBox->setValue(binsPerPixel);
}
#endif

void WideGraph::setPeriod(double trperiod, int nsps)                  //SetPeriod
{
  m_TRperiod=trperiod;
  m_nsps=nsps;
  ui->widePlot->setNsps(trperiod, nsps);
}

void WideGraph::setTxFreq(int n)                                   //setTxFreq
{
  emit setXIT2(n);
  ui->widePlot->setTxFreq(n);
}

void WideGraph::jttyCallUpdate (qint64 messageId, QString const& text, float frequency,
                                bool growing, QString const& myCall, bool fromFile)
{
  if (m_mode != "JTTY") return;
  setJttyCallsFromFile (fromFile);
  if (m_calls.update (messageId, text, frequency, growing, myCall,
                          QDateTime::currentMSecsSinceEpoch ())) {
    refreshCalls ();
  }
}

void WideGraph::callUpdate (QString const& destination, QString const& sender, bool cq,
                            float frequency, double periodSeconds, QString const& myCall,
                            QString const& line)
{
  if (!callsMode ()) return;
  if (m_calls.updateCall (WaterfallCalls::messageCall (destination, sender, cq, myCall),
                          frequency, QDateTime::currentMSecsSinceEpoch (),
                          WaterfallCalls::holdForPeriod (periodSeconds),
                          m_mode == "FT4" ? WaterfallCalls::ft4SignalWidth
                                          : WaterfallCalls::ft8SignalWidth, line)) {
    refreshCalls ();
  }
}

float WideGraph::signalBandwidth () const
{
  return ui->widePlot->signalBandwidth ();
}

CPlotter::AudioBars WideGraph::audioBars () const
{
  return ui->widePlot->audioBars ();
}

void WideGraph::clearCalls ()
{
  m_calls.clear ();
  ui->widePlot->setCallLabels ({});
}

void WideGraph::removeCallLabels (std::function<bool (QString const&, WaterfallCalls::Kind)> const& remove)
{
  if (m_calls.removeCalls (remove)) refreshCalls ();
}

void WideGraph::removeCallLabelsWhere (std::function<bool (QString const&, WaterfallCalls::Kind, QString const&)> const& remove)
{
  if (m_calls.removeLabels ([&remove] (WaterfallCalls::Label const& label) {
    return remove (label.call, label.kind, label.line);
  }))
    refreshCalls ();
}

void WideGraph::setJttyCallsFromFile (bool fromFile)
{
  if (fromFile == m_calls.fromFile ()) return;
  m_calls.setFromFile (fromFile);
  refreshCalls ();
}

void WideGraph::refreshCalls ()
{
  ui->widePlot->setCallLabels (m_mode == "JTTY" || (callsMode () && ui->cbCalls->isChecked ())
                               ? m_calls.labels (QDateTime::currentMSecsSinceEpoch ())
                               : QVector<WaterfallCalls::Label> {});
}

void WideGraph::setMode(QString mode)                              //setMode
{
  if (m_mode == "JTTY" && mode != m_mode) jttyReceptionEnded ();
  if (mode != m_mode) clearCalls ();        // labels belong to one mode
  m_mode=mode;
  ui->cbCallTx->setVisible(m_mode == "JTTY");    // only used by the JTTY call labels
  ui->cbCalls->setVisible (callsMode ());        // JTTY always has its labels
  ui->labTime->setVisible(!m_mode.startsWith("FST4"));
  ui->timestampComboBox->setVisible(!m_mode.startsWith("FST4"));
  invalidateControlMetrics ();
  ui->widePlot->setMode(mode);
  ui->widePlot->DrawOverlay();
  ui->widePlot->update();
}

void WideGraph::setSubMode(int n)                                  //setSubMode
{
  m_nSubMode=n;
  ui->widePlot->setSubMode(n);
  ui->widePlot->DrawOverlay();
  ui->widePlot->update();
}

void WideGraph::on_spec2dComboBox_currentIndexChanged(int index)
{
  ui->widePlot->setCurrent(false);
  ui->widePlot->setCumulative(false);
  ui->widePlot->setLinearAvg(false);
  ui->widePlot->setReference(false);
  ui->widePlot->setQ65_Sync(false);
  ui->widePlot->setTotalPower(false);
  ui->smoSpinBox->setVisible (index == 2);
  invalidateControlMetrics ();
  switch (index)
    {
    case 0:                     // Current
      ui->widePlot->setCurrent(true);
      break;
    case 1:                     // Cumulative
      ui->widePlot->setCumulative(true);
      break;
    case 2:                     // Linear Avg
      ui->widePlot->setLinearAvg(true);
      break;
    case 3:                     // Reference
      ui->widePlot->setReference(true);
      break;
    case 4:
      ui->widePlot->setQ65_Sync(true);
      break;
    case 5:
      ui->widePlot->setTotalPower(true);
      break;
    }
  replot();
}

void WideGraph::setFreq2(int rxFreq, int txFreq)                  //setFreq2
{
  emit setFreq3(rxFreq,txFreq);
}

void WideGraph::setDialFreq(double d)                             //setDialFreq
{
  ui->widePlot->setDialFreq(d);
}

void WideGraph::setRxBand (QString const& band)
{
  if (band != m_rxBand) clearCalls ();      // other band, other stations
  m_rxBand = band;
  ui->widePlot->setRxBand(band);
}


void WideGraph::on_fStartSpinBox_valueChanged(int n)             //fStart
{
  ui->widePlot->setStartFreq(n);
}

void WideGraph::readPalette ()                                   //readPalette
{
  try
    {
      if (user_defined_palette_id == m_waterfallPalette)
        {
          ui->widePlot->setColours (WFPalette {m_userPalette}.interpolate ());
        }
      else
        {
          ui->widePlot->setColours (WFPalette {m_palettes_path.absoluteFilePath (m_waterfallPalette + ".pal")}.interpolate());
        }
    }
  catch (std::exception const& e)
    {
      MessageBox::warning_message (this, tr ("Read Palette"), e.what ());
    }
}

void WideGraph::on_paletteComboBox_activated (int index)    //palette selector
{
  m_waterfallPalette = ui->paletteComboBox->itemData (index).toString ();
  readPalette();
  replot();
}

void WideGraph::on_cbFlatten_toggled(bool b)                          //Flatten On/Off
{
  m_bFlatten=b;
  if(m_bRef and m_bFlatten) {
    m_bRef=false;
    ui->cbRef->setChecked(false);
  }
  ui->widePlot->setFlatten(m_bFlatten,m_bRef);
}

void WideGraph::on_cbRef_toggled(bool b)
{
  m_bRef=b;
  if(m_bRef and m_bFlatten) {
    m_bFlatten=false;
    ui->cbFlatten->setChecked(false);
  }
  ui->widePlot->setFlatten(m_bFlatten,m_bRef);
}

void WideGraph::on_cbControls_toggled(bool b)
{
  ui->controls_widget->setVisible(b);
}

void WideGraph::on_timestampComboBox_currentIndexChanged(int n)
{
  m_timestamp = n;
  ui->widePlot->setTimestamp(n);
}

void WideGraph::on_cbBars_toggled(bool b)
{
  m_bars = b;
  ui->widePlot->setBars(m_bars);
}


void WideGraph::on_cbCalls_toggled(bool b)
{
  ui->widePlot->setCallsEnabled (b);
  refreshCalls ();
}

void WideGraph::on_cbFreq_toggled(bool b)
{
  m_freq = b;
  ui->widePlot->showFreq(m_freq);
}

void WideGraph::on_adjust_palette_push_button_clicked (bool)   //Adjust Palette
{
  try
    {
      if (m_userPalette.design ())
        {
          m_waterfallPalette = user_defined_palette_id;
          ui->paletteComboBox->setCurrentIndex (ui->paletteComboBox->findData (m_waterfallPalette));
          readPalette ();
        }
    }
  catch (std::exception const& e)
    {
      MessageBox::warning_message (this, tr ("Read Palette"), e.what ());
    }
}

bool WideGraph::flatten()                                              //Flatten
{
  return m_bFlatten;
}

bool WideGraph::useRef()                                              //Flatten
{
  return m_bRef;
}

void WideGraph::setReferenceSpectrumAvailable(bool available)
{
  if(!available) {
    m_bRef=false;
    ui->cbRef->setChecked(false);
    ui->widePlot->setFlatten(m_bFlatten,m_bRef);
  }
  ui->cbRef->setEnabled(available);
}

void WideGraph::clearReferenceSpectrum(bool reference_spectrum_available)
{
  m_bRef=false;
  ui->cbRef->setChecked(false);
  ui->widePlot->setFlatten(m_bFlatten,m_bRef);
  setReferenceSpectrumAvailable(reference_spectrum_available);
  m_n=0;
}

void WideGraph::replot()
{
  if(ui->widePlot->scaleOK()) {
    ui->widePlot->replot();
    ui->widePlot->draw(m_swide,false,false);
  }
}

void WideGraph::on_gainSlider_valueChanged(int value)                 //Gain
{
  ui->widePlot->setPlotGain(value);
  replot();
}

void WideGraph::on_zeroSlider_valueChanged(int value)                 //Zero
{
  ui->widePlot->setPlotZero(value);
  replot();
}

void WideGraph::on_gain2dSlider_valueChanged(int value)               //Gain2
{
  ui->widePlot->setPlot2dGain(value);
  if(ui->widePlot->TotalPower()) return;
  if(ui->widePlot->scaleOK ()) {
    ui->widePlot->draw(m_swide,false,false);
    if(m_mode=="Q65") ui->widePlot->draw(m_swide,false,true);
  }
}

void WideGraph::on_zero2dSlider_valueChanged(int value)               //Zero2
{
  ui->widePlot->setPlot2dZero(value);
  if(ui->widePlot->TotalPower()) return;
  if(ui->widePlot->scaleOK ()) {
    ui->widePlot->draw(m_swide,false,false);
    if(m_mode=="Q65") ui->widePlot->draw(m_swide,false,true);
  }
}

void WideGraph::setSuperFox(bool b)
{
  ui->widePlot->setSuperFox(b);
}

void WideGraph::setSuperHound(bool b)
{
  ui->widePlot->setSuperHound(b);
}

void WideGraph::setTol(int n)                                         //setTol
{
  ui->widePlot->setTol(n);
  ui->widePlot->DrawOverlay();
  ui->widePlot->update();
}

void WideGraph::setFST4_FreqRange(int fLow,int fHigh)
{
  ui->widePlot->setFST4_FreqRange(fLow,fHigh);
}

void WideGraph::setSingleDecode(bool b)
{
  ui->widePlot->setSingleDecode(b);
}

void WideGraph::on_smoSpinBox_valueChanged(int n)
{
  m_nsmo=n;
}

int WideGraph::smoothYellow()
{
  return m_nsmo;
}

void WideGraph::setWSPRtransmitted()
{
  m_bHaveTransmitted=true;
}

void WideGraph::setVHF(bool bVHF)
{
  ui->widePlot->setVHF(bVHF);
}

void WideGraph::on_sbPercent2dPlot_valueChanged(int n)
{
  m_Percent2DScreen=n;
  ui->widePlot->SetPercent2DScreen(n);
}

void WideGraph::setRedFile(QString fRed)
{
  ui->widePlot->setRedFile(fRed);
}

void WideGraph::setDiskUTC(int nutc)
{
  ui->widePlot->setDiskUTC(nutc);
}

void WideGraph::setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast)
{
  auto const night = theme == Theme::Id::NightRed;
  ui->adjust_palette_push_button->setEnabled (!night);
  ui->adjust_palette_push_button->setToolTip (night
    ? tr ("Switch interface theme to edit the waterfall palette.") : m_paletteEditorTooltip);
  ui->widePlot->setPlotAppearance (theme, std::move (systemContrast));
}

void WideGraph::restartTotalPower()
{
  ui->widePlot->restartTotalPower();
}
