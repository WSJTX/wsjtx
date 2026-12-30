#ifndef QSYMONITOR_H
#define QSYMONITOR_H

#include <functional>

#include <QWidget>

#include "models/IARURegions.hpp"

class QSettings;
class QFont;

namespace Ui {
class QSYMonitor;
}

class QSYMonitor : public QWidget
{
  Q_OBJECT

public:
  using RegionProvider = std::function<IARURegions::Region ()>;

  explicit QSYMonitor(QSettings *, QFont const&, RegionProvider region_provider = {}, QWidget *parent = nullptr);
  ~QSYMonitor();
  void changeFont (QFont const&);
  Q_SLOT void getQSYData(QString value);
  void getBandModeFreq(QString theTime, QString theCall, QString value);

  void write_settings ();

protected:
  void closeEvent(QCloseEvent *event) override;
  void keyPressEvent (QKeyEvent *) override;

private:
  QSettings * settings_;
  RegionProvider region_provider_;
  Ui::QSYMonitor *ui;
  void read_settings ();
  void createQSYLine (QString value);


private slots:
  void on_clearButton_clicked();
};

#endif // QSYMONITOR_H
