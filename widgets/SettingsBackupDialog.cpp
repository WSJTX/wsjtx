#include "SettingsBackupDialog.h"

#include <algorithm>

#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "MessageBox.hpp"
#include "SettingsBackup.hpp"
#include "SettingsGroup.hpp"

#include "moc_SettingsBackupDialog.cpp"

namespace
{
  QString native (QString const& path)
  {
    return QDir::toNativeSeparators (path);
  }
}

SettingsBackupDialog::SettingsBackupDialog (QSettings * settings, std::function<bool ()> flush,
                                            QWidget * parent)
  : QDialog {parent}
  , settings_ {settings}
  , flush_ {std::move (flush)}
  , settings_path_ {settings->fileName ()}
{
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Settings backup"));
  setObjectName ("SettingsBackupDialog");

  auto * layout = new QVBoxLayout {this};

  auto * intro = new QLabel {
    tr ("Settings file:<br><b>%1</b><br>It holds all configurations, and also any passwords "
        "and API keys you have entered. Keep copies on removable media safe.")
    .arg (native (settings_path_).toHtmlEscaped ())};
  intro->setTextFormat (Qt::RichText);
  intro->setWordWrap (true);
  intro->setTextInteractionFlags (Qt::TextSelectableByMouse);
  layout->addWidget (intro);

  // --- save
  auto * save_box = new QGroupBox {tr ("Save the settings now")};
  auto * save_layout = new QVBoxLayout {save_box};
  to_default_ = new QCheckBox {tr ("Default location: %1")
                               .arg (native (SettingsBackup::backup_directory (settings_path_)))};
  to_default_->setObjectName ("saveToDefault");
  save_layout->addWidget (to_default_);
  auto * folder_row = new QHBoxLayout;
  to_folder_ = new QCheckBox {tr ("Another folder:")};
  to_folder_->setObjectName ("saveToFolder");
  folder_ = new QLineEdit;
  folder_->setObjectName ("saveFolder");
  folder_->setPlaceholderText (tr ("for example a folder on a thumb drive"));
  browse_folder_ = new QPushButton {tr ("Browse…")};
  folder_row->addWidget (to_folder_);
  folder_row->addWidget (folder_, 1);
  folder_row->addWidget (browse_folder_);
  save_layout->addLayout (folder_row);
  save_button_ = new QPushButton {tr ("Save now")};
  save_button_->setObjectName ("saveNow");
  save_button_->setAutoDefault (false);
  auto * save_button_row = new QHBoxLayout;
  save_button_row->addWidget (save_button_);
  save_button_row->addStretch ();
  save_layout->addLayout (save_button_row);
  save_log_ = new QPlainTextEdit;
  save_log_->setObjectName ("saveLog");
  save_log_->setReadOnly (true);
  save_log_->setMaximumHeight (90);
  save_layout->addWidget (save_log_);
  layout->addWidget (save_box);

  // --- restore
  auto * restore_box = new QGroupBox {tr ("Restore the settings")};
  auto * restore_layout = new QVBoxLayout {restore_box};
  auto * restore_note = new QLabel {
    tr ("Choose a copy from the default location, or another file. The restore is done when "
        "%1 is next started; the file it replaces is kept. All configurations are replaced, "
        "not only the current one.").arg (QApplication::applicationName ())};
  restore_note->setWordWrap (true);
  restore_layout->addWidget (restore_note);
  copies_ = new QListWidget;
  copies_->setObjectName ("copies");
  copies_->setMinimumHeight (110);
  restore_layout->addWidget (copies_);
  auto * choose_row = new QHBoxLayout;
  auto * choose_button = new QPushButton {tr ("Another file…")};
  choose_button->setAutoDefault (false);
  chosen_label_ = new QLabel;
  chosen_label_->setWordWrap (true);
  choose_row->addWidget (choose_button);
  choose_row->addWidget (chosen_label_, 1);
  restore_layout->addLayout (choose_row);
  auto * restore_row = new QHBoxLayout;
  restore_button_ = new QPushButton {tr ("Restore at next start")};
  restore_button_->setObjectName ("restore");
  restore_button_->setAutoDefault (false);
  cancel_button_ = new QPushButton {tr ("Cancel the waiting restore")};
  cancel_button_->setObjectName ("cancelRestore");
  cancel_button_->setAutoDefault (false);
  pending_label_ = new QLabel;
  pending_label_->setObjectName ("pending");
  pending_label_->setWordWrap (true);
  restore_row->addWidget (restore_button_);
  restore_row->addWidget (cancel_button_);
  restore_row->addStretch ();
  restore_layout->addLayout (restore_row);
  restore_layout->addWidget (pending_label_);
  layout->addWidget (restore_box);

  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Close};
  layout->addWidget (buttons);

  read_settings ();
  fill_copies ();
  update_buttons ();
  // wide enough for the longest entry in the list; a narrower saved size is not used
  setMinimumWidth (680);
  copies_->setTextElideMode (Qt::ElideMiddle);

  connect (buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect (to_default_, &QCheckBox::toggled, this, [this] {update_buttons ();});
  connect (to_folder_, &QCheckBox::toggled, this, [this] {update_buttons ();});
  connect (folder_, &QLineEdit::textChanged, this, [this] {update_buttons (); fill_copies ();});
  connect (browse_folder_, &QPushButton::clicked, this, &SettingsBackupDialog::choose_folder);
  connect (save_button_, &QPushButton::clicked, this, &SettingsBackupDialog::save_now);
  connect (choose_button, &QPushButton::clicked, this, &SettingsBackupDialog::choose_file);
  connect (copies_, &QListWidget::currentItemChanged, this, [this] (QListWidgetItem * item)
           {
             if (item)
               {
                 chosen_ = item->data (Qt::UserRole).toString ();
                 chosen_from_list_ = true;
                 chosen_label_->setText (native (chosen_));
                 update_buttons ();
               }
           });
  connect (restore_button_, &QPushButton::clicked, this, &SettingsBackupDialog::restore);
  connect (cancel_button_, &QPushButton::clicked, this, &SettingsBackupDialog::cancel_restore);
}

SettingsBackupDialog::~SettingsBackupDialog ()
{
  write_settings ();
}

void SettingsBackupDialog::read_settings ()
{
  SettingsGroup group {settings_, "SettingsBackup"};
  to_default_->setChecked (settings_->value ("ToDefault", true).toBool ());
  to_folder_->setChecked (settings_->value ("ToFolder", false).toBool ());
  folder_->setText (settings_->value ("Folder").toString ());
  restoreGeometry (settings_->value ("geometry").toByteArray ());
}

void SettingsBackupDialog::write_settings ()
{
  SettingsGroup group {settings_, "SettingsBackup"};
  settings_->setValue ("ToDefault", to_default_->isChecked ());
  settings_->setValue ("ToFolder", to_folder_->isChecked ());
  settings_->setValue ("Folder", folder_->text ());
  settings_->setValue ("geometry", saveGeometry ());
}

void SettingsBackupDialog::fill_copies ()
{
  struct Entry {QString file; QString kind;};
  QList<Entry> entries;
  for (auto const& file : SettingsBackup::restore_candidates (settings_path_))
    {
      auto const file_name = QFileInfo {file}.fileName ();
      entries << Entry {file, file.endsWith (".saved-previous") ? tr ("previous save")
                              : file_name.contains (".manual-") || file.endsWith (".saved")
                                ? tr ("saved by you") : tr ("automatic")};
    }
  // copies in the other folder (a thumb drive), if it differs from the default one
  auto const other = folder_->text ().trimmed ();
  if (!other.isEmpty ()
      && QFileInfo {other}.absoluteFilePath ()
         != QFileInfo {SettingsBackup::backup_directory (settings_path_)}.absoluteFilePath ())
    {
      for (auto const& file : SettingsBackup::saved_copies_in (settings_path_, other))
        {
          entries << Entry {file, file.endsWith (".saved-previous")
                                  ? tr ("previous save, on %1").arg (native (other))
                                  : tr ("saved by you, on %1").arg (native (other))};
        }
    }
  std::sort (entries.begin (), entries.end (), [] (Entry const& a, Entry const& b)
             {
               return QFileInfo {a.file}.lastModified () > QFileInfo {b.file}.lastModified ();
             });

  QSignalBlocker blocker {copies_};
  bool found {false};
  copies_->clear ();
  for (auto const& entry : entries)
    {
      QFileInfo const info {entry.file};
      auto * item = new QListWidgetItem {
        tr ("%1   %2   (%3 bytes)")
          .arg (QLocale::system ().toString (info.lastModified (), QLocale::ShortFormat)
                , entry.kind
                , QLocale::system ().toString (info.size ()))};
      item->setData (Qt::UserRole, entry.file);
      item->setToolTip (native (entry.file));
      copies_->addItem (item);
      if (entry.file == chosen_) {copies_->setCurrentItem (item); found = true;}
    }
  // a copy chosen from the list that is no longer there (the drive was
  // unplugged) must not stay chosen
  if (chosen_from_list_ && !chosen_.isEmpty () && !found)
    {
      chosen_.clear ();
      chosen_label_->clear ();
      chosen_from_list_ = false;
      update_buttons ();
    }
}

void SettingsBackupDialog::update_buttons ()
{
  bool const have_target {to_default_->isChecked ()
                          || (to_folder_->isChecked () && !folder_->text ().trimmed ().isEmpty ())};
  save_button_->setEnabled (have_target);
  folder_->setEnabled (to_folder_->isChecked ());
  browse_folder_->setEnabled (to_folder_->isChecked ());
  restore_button_->setEnabled (!chosen_.isEmpty ());
  bool const pending {SettingsBackup::restore_pending (settings_path_)};
  cancel_button_->setVisible (pending);
  pending_label_->setVisible (pending);
  pending_label_->setText (pending
                           ? tr ("<b>A restore is waiting.</b> Close %1 and start it again to apply it.")
                             .arg (QApplication::applicationName ())
                           : QString {});
  pending_label_->setTextFormat (Qt::RichText);
}

void SettingsBackupDialog::choose_folder ()
{
  auto const dir = QFileDialog::getExistingDirectory (this, tr ("Folder for the copy"),
                                                      folder_->text ());
  if (!dir.isEmpty ()) folder_->setText (native (dir));
}

void SettingsBackupDialog::save_now ()
{
  save_log_->clear ();
  // bring the file up to date with what the program holds in memory
  if (flush_ && !flush_ ())
    {
      // the file on disk may still hold older content: copying it would
      // report a success that is not one
      save_log_->appendPlainText (tr ("NOT saved: the program could not write its current settings "
                                      "to %1, so nothing was copied.").arg (native (settings_path_)));
      MessageBox::warning_message (this, tr ("The settings were not saved."),
                                   save_log_->toPlainText ());
      return;
    }

  auto const now = QDateTime::currentDateTime ();
  bool all_ok {true};
  auto report = [&] (SettingsBackup::SaveResult const& r)
    {
      if (r.ok && r.unchanged)
        {
          save_log_->appendPlainText (tr ("Already up to date, nothing changed: %1").arg (native (r.file)));
        }
      else if (r.ok)
        {
          save_log_->appendPlainText (tr ("Saved: %1").arg (native (r.file)));
        }
      else
        {
          all_ok = false;
          save_log_->appendPlainText (tr ("NOT saved to %1: %2").arg (native (r.folder), r.message));
        }
    };
  if (to_default_->isChecked ())
    {
      report (SettingsBackup::save_copy (settings_path_,
                                         SettingsBackup::backup_directory (settings_path_), now,
                                         SettingsBackup::Naming::rolling));
    }
  if (to_folder_->isChecked ())
    {
      report (SettingsBackup::save_copy (settings_path_, folder_->text ().trimmed (), now,
                                         SettingsBackup::Naming::rolling));
    }
  save_log_->appendPlainText (all_ok ? tr ("Done.") : tr ("Not everything was saved - see above."));
  fill_copies ();
  update_buttons ();
  if (!all_ok)
    {
      MessageBox::warning_message (this, tr ("The settings were not saved everywhere."),
                                   save_log_->toPlainText ());
    }
}

void SettingsBackupDialog::choose_file ()
{
  auto const start = folder_->text ().trimmed ().isEmpty ()
    ? SettingsBackup::backup_directory (settings_path_) : folder_->text ().trimmed ();
  auto const file = QFileDialog::getOpenFileName (this, tr ("Settings file to restore"), start);
  if (file.isEmpty ()) return;
  copies_->clearSelection ();
  copies_->setCurrentRow (-1);
  chosen_ = file;
  chosen_from_list_ = false;
  chosen_label_->setText (native (chosen_));
  update_buttons ();
}

void SettingsBackupDialog::restore ()
{
  if (chosen_.isEmpty ()) return;
  auto const answer = MessageBox::query_message (
      this, tr ("Restore the settings from this copy?"),
      tr ("%1\n\nAll settings and configurations will be replaced when %2 is next started. "
          "The settings file now in use is kept in the backup folder, so this can be undone.")
      .arg (native (chosen_), QApplication::applicationName ()));
  if (MessageBox::Yes != answer) return;
  auto const problem = SettingsBackup::stage_restore (settings_path_, chosen_);
  if (!problem.isEmpty ())
    {
      MessageBox::warning_message (this, tr ("The restore was not prepared."), problem);
      return;
    }
  update_buttons ();
  MessageBox::information_message (
      this, tr ("The restore is ready."),
      tr ("Close %1 and start it again to apply it.").arg (QApplication::applicationName ()));
}

void SettingsBackupDialog::cancel_restore ()
{
  SettingsBackup::cancel_restore (settings_path_);
  update_buttons ();
}
