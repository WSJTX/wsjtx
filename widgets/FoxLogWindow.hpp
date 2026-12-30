#ifndef FOX_LOG_WINDOW_HPP_
#define FOX_LOG_WINDOW_HPP_

#include <QDir>

#include "AbstractLogWindow.hpp"
#include "pimpl_h.hpp"

class Bands;
class QSettings;
class QFont;
class FoxLog;

class FoxLogWindow final
  : public AbstractLogWindow
{
  Q_OBJECT

public:
  explicit FoxLogWindow (QSettings *, QFont const& decoded_text_font, Bands const * bands
                         , QDir const& writeable_data_dir, FoxLog * fox_log
                         , QWidget * parent = nullptr);
  ~FoxLogWindow ();

  void callers (int);
  void queued (int);
  void rate (int);
  void rate (QString);

  Q_SIGNAL void reset_log_model () const;

private:
  void log_model_changed (int row) override;

  class impl;
  pimpl<impl> m_;
};

#endif
