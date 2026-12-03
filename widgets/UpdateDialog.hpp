#ifndef WSJTX_UPDATE_DIALOG_HPP_
#define WSJTX_UPDATE_DIALOG_HPP_

#include <QDialog>

#include "Network/UpdateChecker.hpp"

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

class UpdateDialog final
  : public QDialog
{
  Q_OBJECT

public:
  explicit UpdateDialog (UpdateChecker::ReleaseInfo const& release,
                         QString const& current_version,
                         bool auto_check_enabled,
                         QWidget * parent = nullptr);

  QString const& version_string () const {return release_.version_string;}

  Q_SIGNAL void skip_version_requested (QString const& version_string);
  Q_SIGNAL void remind_later_requested (QString const& version_string);
  Q_SIGNAL void auto_check_toggled (bool enabled);

private:
  UpdateChecker::ReleaseInfo release_;
  QCheckBox * disable_auto_check_box_ {nullptr};
  QLabel * reenable_hint_label_ {nullptr};
  QPlainTextEdit * notes_edit_ {nullptr};
  QPushButton * download_button_ {nullptr};
  QPushButton * release_notes_button_ {nullptr};
  QPushButton * skip_button_ {nullptr};
  QPushButton * remind_later_button_ {nullptr};
};

#endif
