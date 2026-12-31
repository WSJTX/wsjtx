// -*- Mode: C++ -*-
#ifndef EXPORTCABRILLO_H
#define EXPORTCABRILLO_H

#include <QDialog>
#include <QDir>
#include <QScopedPointer>

class QSettings;
class CabrilloLog;
namespace Ui {
  class ExportCabrillo;
}

class ExportCabrillo final
  : public QDialog
{
  Q_OBJECT

public:
  explicit ExportCabrillo (QSettings *, QDir const& writeable_data_dir
                           , CabrilloLog const *, QWidget * parent = nullptr);
  ~ExportCabrillo ();
  
private:
  void read_settings();
  void write_settings();
  void save_log ();

  QSettings * settings_;
  QDir writeable_data_dir_;
  CabrilloLog const * log_;
  QScopedPointer<Ui::ExportCabrillo> ui;
};

#endif
