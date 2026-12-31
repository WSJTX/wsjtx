// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef QSO_POWER_HPP_
#define QSO_POWER_HPP_

#include <QString>

/**
 * Retain the peak transmit power for one QSO. The rig meter often
 * returns to zero on receive before the Log QSO dialog opens.
 */
class QsoPower
{
public:
  /** Record a higher meter reading only during a non-Tune transmission. */
  void observe (unsigned milliwatts, bool transmitting, bool tuning)
  {
    if (transmitting && !tuning && milliwatts > peak_) peak_ = milliwatts;
  }

  /** Discard the peak so it cannot carry over to the next contact. */
  void clear () {peak_ = 0;}

  /** Return watts for the log, or an empty string if no power was measured. */
  QString watts () const
  {
    if (!peak_) return {};
    return QString::number (peak_ / 1000., 'g', 10);
  }

private:
  unsigned peak_ = 0;
};

#endif // QSO_POWER_HPP_
