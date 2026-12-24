// -*- Mode: C++ -*-
#ifndef MESSAGEAVERAGING_H_
#define MESSAGEAVERAGING_H_

#include <QWidget>

class QSettings;
class QFont;

namespace Ui {
  class MessageAveraging;
}

class MessageAveraging
  : public QWidget
{
  Q_OBJECT

public:
  explicit MessageAveraging(QSettings *, QFont const&, QWidget * parent = 0);
  ~MessageAveraging();
  void displayAvg(QString const&);
  void changeFont (QFont const&);
  void write_settings ();

private:
  void closeEvent (QCloseEvent *) override;
  void keyPressEvent (QKeyEvent *) override;
  void read_settings ();
  void setContentFont (QFont const&);
  QSettings * settings_;

  QScopedPointer<Ui::MessageAveraging> ui;
};

#endif
