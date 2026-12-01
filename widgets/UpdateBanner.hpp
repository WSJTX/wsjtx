#ifndef WSJTX_UPDATE_BANNER_HPP_
#define WSJTX_UPDATE_BANNER_HPP_

#include <QFrame>

#include "Network/UpdateChecker.hpp"

class QLabel;
class QPushButton;
class QToolButton;

// Compact, non-flashing, dismissible bar placed at the top of MainWindow when
// a newer WSJT-X release is available on the user's selected channel.
class UpdateBanner final
  : public QFrame
{
  Q_OBJECT

public:
  explicit UpdateBanner (QWidget * parent = nullptr);

  void show_release (UpdateChecker::ReleaseInfo const& release);
  UpdateChecker::ReleaseInfo const& release () const {return release_;}

  Q_SIGNAL void details_requested (UpdateChecker::ReleaseInfo const& release);
  Q_SIGNAL void skip_version_requested (QString const& version_string);
  Q_SIGNAL void dismissed (QString const& version_string);

private:
  UpdateChecker::ReleaseInfo release_;
  QLabel * message_label_ {nullptr};
  QPushButton * details_button_ {nullptr};
  QPushButton * skip_button_ {nullptr};
  QToolButton * dismiss_button_ {nullptr};
};

#endif
