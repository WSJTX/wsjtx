#ifndef QSOREPEATBUDGET_HPP
#define QSOREPEATBUDGET_HPP

#include <algorithm>

// How long "Tx until 73 is received" (MSK144 and Q65) may keep repeating the
// final message: a user setting in minutes, a dead-man limit and not a target.
// A received 73, Halt or a changed QSO ends the repeat sooner.
constexpr int qsoRepeatLimitMinMinutes = 1;
constexpr int qsoRepeatLimitMaxMinutes = 60;
constexpr int qsoRepeatLimitDefaultMinutes = 30;

// Budget for one repeat run, from the setting (out-of-range values are
// brought into range).  It does not depend on the T/R period or on the
// Tx watchdog.
inline int qsoRepeatBudgetMs (int limitMinutes)
{
  return std::clamp (limitMinutes, qsoRepeatLimitMinMinutes,
                     qsoRepeatLimitMaxMinutes) * 60 * 1000;
}

#endif
