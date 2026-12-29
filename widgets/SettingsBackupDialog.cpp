#include "SettingsBackupDialog.h"
#include "WindowGeometryGuard.hpp"

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QUrl>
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
        "and API keys you have entered. Keep copies on removable media safe. This covers "
        "the settings and configurations only, not the ADIF log or ALL.TXT.")
    .arg (native (settings_path_).toHtmlEscaped ())};
  intro->setTextFormat (Qt::RichText);
  intro->setWordWrap (true);
  intro->setTextInteractionFlags (Qt::TextSelectableByMouse);
  layout->addWidget (intro);

  // --- save
  auto * save_box = new QGroupBox {tr ("Save a copy")};
  auto * save_layout = new QVBoxLayout {save_box};
  auto * save_note = new QLabel {
    tr ("Daily copies are made automatically (see the list below). Save a copy to keep a "
        "version you may want later, for example before an upgrade or a contest, or to "
        "move the settings to another PC.")};
  save_note->setWordWrap (true);
  save_layout->addWidget (save_note);
  auto * save_row = new QHBoxLayout;
  auto * save_button = new QPushButton {tr ("Save a copy…")};
  save_button->setObjectName ("saveCopy");
  save_button->setAutoDefault (false);
  auto * folder_button = new QPushButton {tr ("Open backup folder")};
  folder_button->setObjectName ("openFolder");
  folder_button->setAutoDefault (false);
  save_row->addWidget (save_button);
  save_row->addWidget (folder_button);
  save_row->addStretch ();
  save_layout->addLayout (save_row);
  status_ = new QLabel;
  status_->setObjectName ("status");
  status_->setWordWrap (true);
  status_->setTextInteractionFlags (Qt::TextSelectableByMouse);
  save_layout->addWidget (status_);
  layout->addWidget (save_box);

  // --- restore
  auto * restore_box = new QGroupBox {tr ("Restore the settings")};
  auto * restore_layout = new QVBoxLayout {restore_box};
  auto * restore_note = new QLabel {
    tr ("Choose a copy from the list, or another file. The restore is done when "
        "%1 is next started; the file it replaces is kept (\"before last restore\" in the "
        "list). All configurations are replaced, not only the current one.")
    .arg (QApplication::applicationName ())};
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
  connect (save_button, &QPushButton::clicked, this, &SettingsBackupDialog::save_copy);
  connect (folder_button, &QPushButton::clicked, this, &SettingsBackupDialog::open_backup_folder);
  connect (choose_button, &QPushButton::clicked, this, &SettingsBackupDialog::choose_file);
  connect (copies_, &QListWidget::itemSelectionChanged, this, [this] ()
           {
             // Keyboard focus can make the first row current without selecting it.
             auto const selected = copies_->selectedItems ();
             if (!selected.isEmpty ())
               {
                 chosen_ = selected.first ()->data (Qt::UserRole).toString ();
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
  last_folder_ = settings_->value ("Folder").toString ();
  WindowGeometryGuard::restore (*this, settings_->value ("geometry").toByteArray ());
}

void SettingsBackupDialog::write_settings ()
{
  SettingsGroup group {settings_, "SettingsBackup"};
  settings_->setValue ("Folder", last_folder_);
  settings_->setValue ("geometry", saveGeometry ());
}

void SettingsBackupDialog::fill_copies ()
{
  QSignalBlocker blocker {copies_};
  bool found {false};
  copies_->clear ();
  for (auto const& file : SettingsBackup::restore_candidates (settings_path_))
    {
      auto const file_name = QFileInfo {file}.fileName ();
      auto const kind = file_name.contains (".replaced-") ? tr ("before last restore")
                      : file_name.contains (".manual-") ? tr ("saved by you")
                      : tr ("automatic");
      QFileInfo const info {file};
      auto * item = new QListWidgetItem {
        tr ("%1   %2   (%3)")
          .arg (QLocale::system ().toString (info.lastModified (), QLocale::ShortFormat)
                , kind
                , QLocale::system ().formattedDataSize (info.size ()))};
      item->setData (Qt::UserRole, file);
      item->setToolTip (native (file));
      copies_->addItem (item);
      if (file == chosen_) {copies_->setCurrentItem (item); found = true;}
    }
  // a copy chosen from the list that is no longer there must not stay chosen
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
  restore_button_->setEnabled (!chosen_.isEmpty ());
  bool const pending {SettingsBackup::restore_pending (settings_path_)};
  cancel_button_->setVisible (pending);
  pending_label_->setVisible (pending);
  if (pending)
    {
      auto const source = SettingsBackup::pending_source (settings_path_);
      pending_label_->setText (
        (source.isEmpty ()
         ? tr ("<b>A restore is waiting.</b> ")
         : tr ("<b>A restore of %1 is waiting.</b> ").arg (native (source).toHtmlEscaped ()))
        + tr ("Close %1 and start it again to apply it.").arg (QApplication::applicationName ()));
    }
  else
    {
      pending_label_->clear ();
    }
  pending_label_->setTextFormat (Qt::RichText);
}

void SettingsBackupDialog::open_backup_folder ()
{
  auto const folder = SettingsBackup::backup_directory (settings_path_);
  if (!QDir {}.mkpath (folder) || !QDesktopServices::openUrl (QUrl::fromLocalFile (folder)))
    status_->setText (tr ("Could not open %1.").arg (native (folder)));
}

QString SettingsBackupDialog::start_folder ()
{
  if (!last_folder_.isEmpty () && QDir {last_folder_}.exists ()) return last_folder_;
  auto const folder = SettingsBackup::backup_directory (settings_path_);
  if (QDir {}.mkpath (folder)) return folder;
  status_->setText (tr ("Could not create %1. Choose another folder.").arg (native (folder)));
  return QDir::homePath ();
}

void SettingsBackupDialog::save_copy ()
{
  // Qt's own dialog, not the native one: the native Windows file dialog runs
  // its own message loop, and while it is open the decoder (monitoring goes
  // on) was reported as "could not be stopped" at the end of a period
  QFileDialog chooser {this, tr ("Save a copy of the settings")};
  chooser.setOption (QFileDialog::DontUseNativeDialog);
  chooser.setAcceptMode (QFileDialog::AcceptSave);
  chooser.setNameFilter (tr ("All files (*)"));
  chooser.setDirectory (start_folder ());
  chooser.selectFile (SettingsBackup::suggested_copy_name (settings_path_));
  if (QDialog::Accepted != chooser.exec ()) return;
  auto const target = chooser.selectedFiles ().value (0);
  if (target.isEmpty ()) return;
  last_folder_ = QFileInfo {target}.absolutePath ();

  // bring the file up to date with what the program holds in memory
  if (flush_ && !flush_ ())
    {
      // the file on disk may still hold older content: copying it would
      // report a success that is not one
      auto const text = tr ("NOT saved: the program could not write its current settings "
                            "to %1, so nothing was copied.").arg (native (settings_path_));
      status_->setText (text);
      MessageBox::warning_message (this, tr ("The settings were not saved."), text);
      return;
    }
  auto const r = SettingsBackup::save_copy (settings_path_, target);
  if (r.ok)
    {
      status_->setText (tr ("Saved: %1").arg (native (r.file)));
    }
  else
    {
      auto const text = tr ("NOT saved to %1: %2").arg (native (target), r.message);
      status_->setText (text);
      MessageBox::warning_message (this, tr ("The settings were not saved."), text);
    }
  fill_copies ();
  update_buttons ();
}

void SettingsBackupDialog::choose_file ()
{
  QFileDialog chooser {this, tr ("Settings file to restore")};    // not the native dialog, see save_copy ()
  chooser.setOption (QFileDialog::DontUseNativeDialog);
  chooser.setAcceptMode (QFileDialog::AcceptOpen);
  chooser.setFileMode (QFileDialog::ExistingFile);
  chooser.setDirectory (start_folder ());
  if (QDialog::Accepted != chooser.exec ()) return;
  auto const file = chooser.selectedFiles ().value (0);
  if (file.isEmpty ()) return;
  last_folder_ = QFileInfo {file}.absolutePath ();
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
