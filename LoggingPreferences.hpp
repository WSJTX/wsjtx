#ifndef LOGGING_PREFERENCES_HPP_
#define LOGGING_PREFERENCES_HPP_

class QSettings;

struct LoggingPreferences final
{
  bool log_as_rtty {false};
  bool report_in_comments {false};
  bool spec_op_in_comments {false};
  bool prompt_to_log {false};
  bool auto_log {true};
  bool contesting_only {true};
  bool zz00 {false};
  bool log_4_digit_grids {false};

  void load (QSettings& root);
  void save (QSettings& root) const;
};

#endif
