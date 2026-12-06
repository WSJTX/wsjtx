#ifndef SETTINGS_BACKUP_DIALOG_H
#define SETTINGS_BACKUP_DIALOG_H

#include <functional>

#include <QDialog>
#include <QString>

class QSettings;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

//
// Save the settings (.ini) file now, to the default backup folder, to
// another folder (a thumb drive, say) or both; and restore it from one
// of those copies.  A restore is staged and applied when the program
// is next started (see SettingsBackup.hpp).
//
class SettingsBackupDialog final
  : public QDialog
{
  Q_OBJECT

public:
  // flush () must write the program's current settings to the settings
  // file, so that a copy made now is up to date; it returns false if the
  // file could not be written (QSettings::status () after sync ()), in
  // which case nothing is copied.
  explicit SettingsBackupDialog (QSettings * settings, std::function<bool ()> flush,
                                 QWidget * parent = nullptr);
  ~SettingsBackupDialog ();

private:
  void read_settings ();
  void write_settings ();
  void fill_copies ();
  void update_buttons ();
  void choose_folder ();
  void save_now ();
  void choose_file ();
  void restore ();
  void cancel_restore ();

  QSettings * settings_;
  std::function<bool ()> flush_;
  QString settings_path_;
  QString chosen_;
  bool chosen_from_list_ {false};

  QCheckBox * to_default_;
  QCheckBox * to_folder_;
  QLineEdit * folder_;
  QPushButton * browse_folder_;
  QPushButton * save_button_;
  QPlainTextEdit * save_log_;
  QListWidget * copies_;
  QLabel * chosen_label_;
  QPushButton * restore_button_;
  QPushButton * cancel_button_;
  QLabel * pending_label_;
};

#endif
