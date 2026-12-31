#ifndef ALERT_SOUNDS_DIALOG_HPP
#define ALERT_SOUNDS_DIALOG_HPP

#include <QDialog>
#include "Audio/AlertSoundSets.hpp"

class QAction;
class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

class AlertSoundsDialog final : public QDialog
{
  Q_OBJECT
public:
  AlertSoundsDialog (AlertSoundSets const&, int index, QWidget * parent, bool direct_apply = false);
  AlertSoundSets const& library () const { return library_; }
  int selection () const;

Q_SIGNALS:
  void preview (QString const& path);

private:
  void refresh (int index);
  void update_actions ();
  void choose ();
  QString key () const;
  QString request_name (QString const& title, QString const& proposed, int renaming = -1);

  AlertSoundSets library_;
  bool direct_apply_ {false};
  QComboBox * sets_;
  QTableWidget * table_;
  QLabel * hint_;
  QPushButton * restore_;
  QPushButton * play_;
  QPushButton * choose_file_;
  QString last_directory_;
  QAction * rename_;
  QAction * remove_;
};

#endif
