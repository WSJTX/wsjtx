#ifndef FASTGRAPH_H_
#define FASTGRAPH_H_

#include <QWidget>
#include <QScopedPointer>
#include <QPalette>

#include <optional>
#include "Theme.hpp"

namespace Ui {
  class FastGraph;
}

class QSettings;
class DockWorkspace;

namespace ads
{
  class CDockWidget;
}
class QCloseEvent;
class QKeyEvent;

class FastGraph : public QWidget
{
  Q_OBJECT

public:
  explicit FastGraph(QSettings *, QWidget *parent = 0);
  ads::CDockWidget * addToWorkspace (DockWorkspace& workspace);
  ~FastGraph ();

  void   plotSpec(bool diskData, int UTCdisk);
  void   setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast = {});
  void   saveSettings();
  void   setTRPeriod(double p);
  void   setMode(QString mode);

signals:
  void fastPick(int x0, int x1, int y);

private slots:
  void on_gainSlider_valueChanged(int value);
  void on_zeroSlider_valueChanged(int value);  
  void on_greenZeroSlider_valueChanged(int value);
  void on_pbAutoLevel_clicked();

protected:
  void showEvent (QShowEvent *) override;
  void closeEvent (QCloseEvent *) override;
  void keyPressEvent (QKeyEvent *) override;

private:
  QSettings * m_settings;
  float   m_ave;
  double  m_TRperiod;

  QScopedPointer<Ui::FastGraph> ui;
};

extern float fast_green[703];
extern int   fast_jh;

#endif // FASTGRAPH_H
