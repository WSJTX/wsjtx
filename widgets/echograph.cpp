#include "echograph.h"
#include "DockWorkspace.hpp"
#include "WindowGeometryGuard.hpp"
#include "commons.h"
#include <QMainWindow>
#include <QSettings>
#include <QApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QDebug>
#include <utility>
#include "echoplot.h"
#include "KeyboardFocusFrame.hpp"
#include "ui_echograph.h"
#include "moc_echograph.cpp"
#include "PerformanceTrace.hpp"

#define NSMAX2 1366

ads::CDockWidget * EchoGraph::addToWorkspace (DockWorkspace& workspace)
{
  return workspace.addStandalonePanel (
      {"echoGraphDock", tr ("Echo Graph"),
       ads::TopDockWidgetArea | ads::BottomDockWidgetArea,
       "EchoGraph/geometry", size (), DockWorkspace::FloatingPlacement::ScreenCenter,
       [this] { saveSettings (); }, DockWorkspace::EscapePolicy::CloseFloatingPanel}, this, *m_settings);
}

void EchoGraph::showEvent (QShowEvent * event)
{
  bool const docked = qobject_cast<QMainWindow *> (window ());
  setMaximumSize (docked ? QSize {QWIDGETSIZE_MAX, QWIDGETSIZE_MAX} : QSize {2048, 880});
  ui->echoPlot->setMinimumHeight (docked ? 100 : 200);
  ui->echoPlot->setMaximumHeight (docked ? QWIDGETSIZE_MAX : 800);
  QWidget::showEvent (event);
}

EchoGraph::EchoGraph(QSettings * settings, QWidget *parent) :
  QWidget {parent},
  m_settings (settings),
  ui(new Ui::EchoGraph)
{
  PerformanceTrace::Phase construction {"echograph.construct"};
  ui->setupUi(this);
  if (isWindow ())
    {
      setWindowFlags (Qt::WindowCloseButtonHint | Qt::WindowMinimizeButtonHint);
    }
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Echo Graph"));
  installEventFilter(parent);                   //Installing the filter
  ui->echoPlot->setCursor(Qt::CrossCursor);
  ui->echoPlot->setAccessibleName (tr ("Echo spectrum"));
  ui->binsPerPixelSpinBox->setAccessibleName (tr ("Bins per pixel"));
  ui->gainSlider->setAccessibleName (tr ("Echo spectrum gain"));
  ui->zeroSlider->setAccessibleName (tr ("Echo spectrum zero"));
  ui->smoothSpinBox->setAccessibleName (tr ("Echo spectrum smoothing"));
  for (auto * slider : {ui->gainSlider, ui->zeroSlider})
    {
      slider->setFocusPolicy (Qt::StrongFocus);
      new KeyboardFocusFrame {slider};
    }
  ui->cbBaseline->setFocusPolicy (Qt::StrongFocus);
  ui->pbColors->setFocusPolicy (Qt::StrongFocus);
  setMaximumSize (2048, 880);
  ui->echoPlot->setMaximumHeight (800);

//Restore user's settings
  m_settings->beginGroup("EchoGraph");
  if (isWindow ())
    {
      WindowGeometryGuard::restore (*this, m_settings->value ("geometry", saveGeometry ()).toByteArray ());
    }
  ui->echoPlot->setPlotZero(m_settings->value("PlotZero", 0).toInt());
  ui->echoPlot->setPlotGain(m_settings->value("PlotGain", 0).toInt());
  ui->zeroSlider->setValue(ui->echoPlot->getPlotZero());
  ui->gainSlider->setValue(ui->echoPlot->getPlotGain());
  int n=m_settings->value("Smooth",0).toInt();
  ui->echoPlot->m_smooth=n;
  ui->smoothSpinBox->setValue(n);
  n=m_settings->value("EchoBPP",1).toInt();
  ui->echoPlot->m_binsPerPixel=n;
  ui->binsPerPixelSpinBox->setValue(n);
  ui->echoPlot->m_blue=m_settings->value("BlueCurve",false).toBool();
  m_nColor=m_settings->value("EchoColors",0).toInt();
  ui->cbBaseline->setChecked(m_settings->value("Baseline",false).toBool());
  m_settings->endGroup();
  ui->echoPlot->setColors(m_nColor);
}

EchoGraph::~EchoGraph()
{
  if (isWindow ()) saveSettings ();
}

void EchoGraph::closeEvent (QCloseEvent * e)
{
  saveSettings ();
  QWidget::closeEvent (e);
}

void EchoGraph::keyPressEvent (QKeyEvent * e)
{
  if (isWindow () && e->matches (QKeySequence::Cancel))
    {
      close ();
      return;
    }
  QWidget::keyPressEvent (e);
}

void EchoGraph::saveSettings()
{
//Save user's settings
  m_settings->beginGroup("EchoGraph");
  if (isWindow ())
    {
      m_settings->setValue ("geometry", saveGeometry ());
    }
  m_settings->setValue("PlotZero",ui->echoPlot->m_plotZero);
  m_settings->setValue("PlotGain",ui->echoPlot->m_plotGain);
  m_settings->setValue("Smooth",ui->echoPlot->m_smooth);
  m_settings->setValue("EchoBPP",ui->echoPlot->m_binsPerPixel);
  m_settings->setValue("BlueCurve",ui->echoPlot->m_blue);
  m_settings->setValue("EchoColors",m_nColor);
  m_settings->setValue("Baseline",ui->cbBaseline->isChecked());
  m_settings->endGroup();
}

void EchoGraph::setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast)
{
  ui->echoPlot->setPlotAppearance (theme, std::move (systemContrast));
}

void EchoGraph::plotSpec()
{
  ui->echoPlot->draw();
  ui->nsum_label->setText("N: " + QString::number(echocom_.nsum));
}

void EchoGraph::on_smoothSpinBox_valueChanged(int n)
{
  ui->echoPlot->setSmooth(n);
  ui->echoPlot->draw();
}

void EchoGraph::on_gainSlider_valueChanged(int value)
{
  ui->echoPlot->setPlotGain(value);
  ui->echoPlot->draw();
}

void EchoGraph::on_zeroSlider_valueChanged(int value)
{
  ui->echoPlot->setPlotZero(value);
  ui->echoPlot->draw();
}

void EchoGraph::on_binsPerPixelSpinBox_valueChanged(int n)
{
  ui->echoPlot->m_binsPerPixel=n;
  ui->echoPlot->DrawOverlay();
  ui->echoPlot->draw();
}

void EchoGraph::on_pbColors_clicked()
{
  m_nColor = (m_nColor+1) % 6;
  ui->echoPlot->setColors(m_nColor);
}

void EchoGraph::on_cbBaseline_toggled(bool b)
{
  ui->echoPlot->setBaseline(b);
}

bool EchoGraph::baseline()
{
  return ui->cbBaseline->isChecked();
}

void EchoGraph::clearAvg()
{
  for(int i=0; i<4096; i++) {
    echocom_.blue[i]=0;
    echocom_.red[i]=0;
  }
  echocom_.nsum=0;
  plotSpec();
}
