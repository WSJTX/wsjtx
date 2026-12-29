#include "LoggingPreferences.hpp"

#include <QSettings>

#include "SettingsGroup.hpp"

void LoggingPreferences::load (QSettings& root)
{
  SettingsGroup g {&root, "Configuration"};
  log_as_rtty = root.value ("toRTTY", false).toBool ();
  report_in_comments = root.value ("dBtoComments", false).toBool ();
  spec_op_in_comments = root.value ("specOptoComments", false).toBool ();
  prompt_to_log = root.value ("PromptToLog", false).toBool ();
  auto_log = root.value ("AutoLog", true).toBool ();
  if (prompt_to_log && auto_log) prompt_to_log = false;
  contesting_only = root.value ("ContestingOnly", true).toBool ();
  zz00 = root.value ("ZZ00", false).toBool ();
  log_4_digit_grids = root.value ("Log4digitGrids", false).toBool ();
}

void LoggingPreferences::save (QSettings& root) const
{
  SettingsGroup g {&root, "Configuration"};
  root.setValue ("toRTTY", log_as_rtty);
  root.setValue ("dBtoComments", report_in_comments);
  root.setValue ("specOptoComments", spec_op_in_comments);
  root.setValue ("PromptToLog", prompt_to_log);
  root.setValue ("AutoLog", auto_log);
  root.setValue ("ContestingOnly", contesting_only);
  root.setValue ("ZZ00", zz00);
  root.setValue ("Log4digitGrids", log_4_digit_grids);
}
