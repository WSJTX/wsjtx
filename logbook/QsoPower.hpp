// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef QSO_POWER_HPP
#define QSO_POWER_HPP

#include <QString>

class QsoPower
{
public:
  // The rig meter returns to zero on receive, often before Log QSO opens.
  void observe (unsigned milliwatts, bool transmitting, bool tuning)
  {
    if (transmitting && !tuning && milliwatts > peak_) peak_ = milliwatts;
  }

  void clear () {peak_ = 0;}

  QString watts () const
  {
    if (!peak_) return {};
    return QString::number (peak_ / 1000., 'g', 10);
  }

private:
  unsigned peak_ = 0;
};

#endif
