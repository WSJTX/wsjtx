#ifndef AUDIO_INPUT_CLOCK_HPP_
#define AUDIO_INPUT_CLOCK_HPP_

#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <limits>

// Arrival observations discipline an estimate, never establish capture UTC.
class AudioInputClock
{
public:
  static constexpr qint64 observationWindowNs = 2000000000;
  static constexpr qint64 maximumPhaseErrorNs = 250000000;
  static constexpr qint64 maximumHoldoverNs = 120000000000;

  void reset (qint64 firstObservationNs = 0, qint64 frames = 0, int rate = 12000)
  {
    rate_ = rate;
    originNs_ = firstObservationNs - static_cast<long double> (frames) * 1.e9L / rate;
    lastObservationNs_ = firstObservationNs;
    lastDrainedNs_ = firstObservationNs;
    clearWindow ();
    step_ = 1.;
  }

  double step () const { return step_; }

  void rebase (long double frames)
  {
    originNs_ += frames * 1.e9L / rate_;
    clearWindow ();
  }

  void clearWindow ()
  {
    windowStartNs_ = 0;
    minimumResidualNs_ = std::numeric_limits<long double>::infinity ();
  }

  bool observe (qint64 completionNs, long double mappedEndFrames,
                bool locallyDrained, bool countedGap, bool interrupted)
  {
    if (completionNs < lastObservationNs_) return false;
    lastObservationNs_ = completionNs;
    auto const residual = static_cast<long double> (completionNs) - originNs_
      - mappedEndFrames * 1.e9L / rate_;
    if (interrupted && std::abs (residual) > maximumPhaseErrorNs) return false;
    if (countedGap || !locallyDrained)
      {
        if (countedGap) clearWindow ();
        if (locallyDrained)
          {
            if (std::abs (residual) > maximumPhaseErrorNs) return false;
            lastDrainedNs_ = completionNs;
            return true;
          }
        // At the maximum slew, two minutes of holdover can add 120 ms of error.
        return completionNs - lastDrainedNs_ <= maximumHoldoverNs;
      }
    lastDrainedNs_ = completionNs;
    // Beyond this acquisition budget, delay and missing capture time are ambiguous.
    if (std::abs (residual) > maximumPhaseErrorNs) return false;
    if (!windowStartNs_) windowStartNs_ = completionNs;
    minimumResidualNs_ = std::min (minimumResidualNs_, residual);
    if (completionNs - windowStartNs_ >= observationWindowNs)
      {
        // A 60-second phase servo bounds steady 20-ppm error near 1.2 ms.
        // Limit correction to 1000 ppm; this is a policy bound, not a device rating.
        step_ = 1. - std::clamp (double (minimumResidualNs_ / 60.e9L), -.001, .001);
        clearWindow ();
      }
    return true;
  }

private:
  int rate_ {12000};
  long double originNs_ {0};
  qint64 lastObservationNs_ {0};
  qint64 lastDrainedNs_ {0};
  qint64 windowStartNs_ {0};
  long double minimumResidualNs_ {std::numeric_limits<long double>::infinity ()};
  double step_ {1.};
};

#endif
