#include "UpdateDialog.hpp"

#include <QCheckBox>
#include <QDesktopServices>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

UpdateDialog::UpdateDialog (UpdateChecker::ReleaseInfo const& release,
                            QString const& current_version,
                            bool auto_check_enabled,
                            QWidget * parent)
  : QDialog {parent}
  , release_ {release}
{
  setWindowTitle (tr ("WSJT-X Software Update"));
  setAttribute (Qt::WA_DeleteOnClose);
  resize (560, 420);

  auto * main_layout = new QVBoxLayout {this};
  main_layout->setSpacing (10);

  auto * heading = new QLabel {this};
  heading->setTextFormat (Qt::PlainText);
  auto heading_font = heading->font ();
  heading_font.setBold (true);
  heading_font.setPointSize (heading_font.pointSize () + 1);
  heading->setFont (heading_font);
  heading->setText (release.prerelease
                    ? tr ("A new Beta release of WSJT-X (%1) is available.").arg (release.version_string)
                    : tr ("A new version of WSJT-X (%1) is available.").arg (release.version_string));
  main_layout->addWidget (heading);

  auto * subheading = new QLabel {
    tr ("You are currently running WSJT-X %1.").arg (current_version),
    this
  };
  subheading->setTextFormat (Qt::PlainText);
  main_layout->addWidget (subheading);

  auto * notes_label = new QLabel {tr ("Release notes:"), this};
  main_layout->addWidget (notes_label);

  notes_edit_ = new QPlainTextEdit {this};
  notes_edit_->setReadOnly (true);
  notes_edit_->setAccessibleName (tr ("Release notes"));
  auto const formatted_notes = UpdateChecker::format_release_notes_for_display (release.release_notes);
  notes_edit_->setPlainText (formatted_notes.isEmpty ()
                             ? tr ("No release notes were provided for this release.")
                             : formatted_notes);
  main_layout->addWidget (notes_edit_, 1);

  auto const reenable_hint_text = tr (
    "Re-enable automatic checks in Settings \u2192 General. "
    "You can also use Check for Updates\u2026 at any time.");

  disable_auto_check_box_ = new QCheckBox {tr ("Don't check for updates automatically"), this};
  disable_auto_check_box_->setChecked (!auto_check_enabled);
  disable_auto_check_box_->setToolTip (reenable_hint_text);
  connect (disable_auto_check_box_, &QCheckBox::toggled, this, [this] (bool checked) {
    Q_EMIT auto_check_toggled (!checked);
  });
  main_layout->addWidget (disable_auto_check_box_);

  reenable_hint_label_ = new QLabel {reenable_hint_text, this};
  reenable_hint_label_->setWordWrap (true);
  auto hint_font = reenable_hint_label_->font ();
  if (hint_font.pointSize () > 2)
    {
      hint_font.setPointSize (hint_font.pointSize () - 1);
    }
  reenable_hint_label_->setFont (hint_font);
  reenable_hint_label_->setEnabled (false);
  main_layout->addWidget (reenable_hint_label_);

  auto * button_layout = new QHBoxLayout {};
  button_layout->setSpacing (8);

  skip_button_ = new QPushButton {tr ("Skip This Version"), this};
  skip_button_->setToolTip (tr ("Don't remind me about %1 again.").arg (release.version_string));
  connect (skip_button_, &QPushButton::clicked, this, [this] {
    Q_EMIT skip_version_requested (release_.version_string);
    accept ();
  });
  button_layout->addWidget (skip_button_);

  if (!release.html_url.isEmpty () && release.download_url != release.html_url)
    {
      release_notes_button_ = new QPushButton {tr ("Release Page"), this};
      release_notes_button_->setToolTip (tr ("Open the GitHub release page in your web browser."));
      connect (release_notes_button_, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl (QUrl {release_.html_url});
      });
      button_layout->addWidget (release_notes_button_);
    }

  button_layout->addStretch (1);

  remind_later_button_ = new QPushButton {tr ("Remind Me Later"), this};
  connect (remind_later_button_, &QPushButton::clicked, this, [this] {
    Q_EMIT remind_later_requested (release_.version_string);
    reject ();
  });
  button_layout->addWidget (remind_later_button_);

  auto const download_label = release.download_asset_name.isEmpty ()
    ? tr ("Open Download Page")
    : tr ("Download Update");
  download_button_ = new QPushButton {download_label, this};
  download_button_->setDefault (true);
  download_button_->setEnabled (!release.download_url.isEmpty ());
  if (!release.download_asset_name.isEmpty ())
    {
      download_button_->setToolTip (tr ("Download %1 in your web browser.").arg (release.download_asset_name));
    }
  connect (download_button_, &QPushButton::clicked, this, [this] {
    if (!release_.download_url.isEmpty ())
      {
        QDesktopServices::openUrl (QUrl {release_.download_url});
      }
    accept ();
  });
  button_layout->addWidget (download_button_);

  main_layout->addLayout (button_layout);
}
