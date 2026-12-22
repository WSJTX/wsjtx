#ifndef SETTINGS_BACKUP_DIALOG_H
#define SETTINGS_BACKUP_DIALOG_H

#include <functional>

#include <QDialog>
#include <QString>

class QSettings;
class QLabel;
class QListWidget;
class QPushButton;

//
// Save a copy of the settings (.ini) file now, wherever the user
// chooses (a thumb drive, say), and restore it from one of the copies
// kept automatically or by hand.  A restore is staged and applied when
// the program is next started (see SettingsBackup.hpp).  Only the
// settings and configurations are covered, not the ADIF log or ALL.TXT.
//
class SettingsBackupDialog final
  : public QDialog
{
  Q_OBJECT

public:
  // flush () must write the program's current settings to the settings
  // file, so that a copy made now is up to date; it returns false unless
  // it has seen the new content reach the file, in which case nothing is
  // copied.
  explicit SettingsBackupDialog (QSettings * settings, std::function<bool ()> flush,
                                 QWidget * parent = nullptr);
  ~SettingsBackupDialog ();

private:
  void read_settings ();
  void write_settings ();
  void fill_copies ();
  void update_buttons ();
  QString start_folder ();
  void save_copy ();
  void open_backup_folder ();
  void choose_file ();
  void restore ();
  void cancel_restore ();

  QSettings * settings_;
  std::function<bool ()> flush_;
  QString settings_path_;
  QString last_folder_;
  QString chosen_;
  bool chosen_from_list_ {false};

  QLabel * status_;
  QListWidget * copies_;
  QLabel * chosen_label_;
  QPushButton * restore_button_;
  QPushButton * cancel_button_;
  QLabel * pending_label_;
};

#endif
