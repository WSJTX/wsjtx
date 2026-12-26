#ifndef ECHOGRAPH_H
#define ECHOGRAPH_H

#include <QWidget>
#include <QScopedPointer>
#include <QPalette>

#include <optional>
#include "Theme.hpp"

namespace Ui {
  class EchoGraph;
}

class QSettings;
class DockWorkspace;

namespace ads
{
  class CDockWidget;
}

class EchoGraph : public QWidget
{
  Q_OBJECT

protected:
  void showEvent (QShowEvent *) override;
  void closeEvent (QCloseEvent *) override;
  void keyPressEvent (QKeyEvent *) override;

public:
  explicit EchoGraph(QSettings *, QWidget *parent = 0);
  ads::CDockWidget * addToWorkspace (DockWorkspace& workspace);
  ~EchoGraph();

  void   plotSpec();
  void setPlotAppearance (Theme::Id theme, std::optional<QPalette> systemContrast = {});
  void   saveSettings();
  void   clearAvg();
  bool   baseline();

private slots:
  void on_smoothSpinBox_valueChanged(int n);
  void on_gainSlider_valueChanged(int value);
  void on_zeroSlider_valueChanged(int value);  
  void on_binsPerPixelSpinBox_valueChanged(int n);
  void on_pbColors_clicked();
  void on_cbBaseline_toggled(bool b);

private:
  QSettings * m_settings;
  qint32 m_nColor;

  QScopedPointer<Ui::EchoGraph> ui;
};

#endif // ECHOGRAPH_H
