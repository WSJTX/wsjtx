#include "UpdateBanner.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QToolButton>

UpdateBanner::UpdateBanner (QWidget * parent)
  : QFrame {parent}
{
  setObjectName (QStringLiteral ("updateBanner"));
  setFrameShape (QFrame::StyledPanel);
  setFrameShadow (QFrame::Plain);
  setAutoFillBackground (true);
  setSizePolicy (QSizePolicy::Preferred, QSizePolicy::Fixed);
  setAccessibleName (tr ("Software update notification"));

  auto * layout = new QHBoxLayout {this};
  layout->setContentsMargins (8, 4, 8, 4);
  layout->setSpacing (8);

  message_label_ = new QLabel {this};
  message_label_->setTextFormat (Qt::PlainText);
  message_label_->setSizePolicy (QSizePolicy::Expanding, QSizePolicy::Preferred);
  layout->addWidget (message_label_, 1);

  details_button_ = new QPushButton {tr ("View && Download..."), this};
  details_button_->setToolTip (tr ("View release notes and download options for this update."));
  connect (details_button_, &QPushButton::clicked, this, [this] {
    Q_EMIT details_requested (release_);
  });
  layout->addWidget (details_button_);

  skip_button_ = new QPushButton {tr ("Skip This Version"), this};
  skip_button_->setToolTip (tr ("Don't notify about this version again. Future releases will still be shown."));
  connect (skip_button_, &QPushButton::clicked, this, [this] {
    hide ();
    Q_EMIT skip_version_requested (release_.version_string);
  });
  layout->addWidget (skip_button_);

  dismiss_button_ = new QToolButton {this};
  dismiss_button_->setAutoRaise (true);
  dismiss_button_->setText (QStringLiteral ("\u00D7"));
  dismiss_button_->setAccessibleName (tr ("Dismiss update notification"));
  dismiss_button_->setToolTip (tr ("Dismiss for this session."));
  connect (dismiss_button_, &QToolButton::clicked, this, [this] {
    hide ();
    Q_EMIT dismissed (release_.version_string);
  });
  layout->addWidget (dismiss_button_);

  hide ();
}

void UpdateBanner::show_release (UpdateChecker::ReleaseInfo const& release)
{
  release_ = release;
  auto const label = release.prerelease
    ? tr ("WSJT-X %1 (Beta) is available.").arg (release.version_string)
    : tr ("WSJT-X %1 is available.").arg (release.version_string);
  message_label_->setText (label);
  show ();
}
