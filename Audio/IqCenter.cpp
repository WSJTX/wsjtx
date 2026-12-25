#include "IqCenter.hpp"

#include <algorithm>

#include "IqMultiChannelRx.hpp"

namespace IqCenter
{
  bool allowedRange (double dial_hz, int input_rate_hz, double usable_fraction,
                     double& lowest_hz, double& highest_hz)
  {
    // the dial's zero offset from the center must lie where a main channel (flat to 5800 Hz) fits
    double lowest_zero, highest_zero;
    if (dial_hz <= 0.0
        || !IqMultiChannelRx::zeroOffsetLimits (input_rate_hz, usable_fraction, 5800.0,
                                                lowest_zero, highest_zero)) return false;
    lowest_hz = dial_hz - highest_zero;
    highest_hz = dial_hz - lowest_zero;
    return true;
  }

  double clampRequest (double requested_hz, double dial_hz, int input_rate_hz, double usable_fraction)
  {
    if (requested_hz <= 0.0) return 0.0;
    double lo, hi;
    if (!allowedRange (dial_hz, input_rate_hz, usable_fraction, lo, hi)) return 0.0;
    return std::max (lo, std::min (hi, requested_hz));
  }

  Restore onBandReturn (double stored_hz, double dial_hz, int input_rate_hz, double usable_fraction)
  {
    if (stored_hz <= 0.0) return {0.0, 0.0};
    double lo, hi;
    if (allowedRange (dial_hz, input_rate_hz, usable_fraction, lo, hi)
        && stored_hz >= lo && stored_hz <= hi)
      return {stored_hz, stored_hz};
    return {dial_hz, dial_hz};
  }

  DialMove onDialMove (double held_hz, QString const& held_band, QString const& dial_band, double dial_hz,
                       int input_rate_hz, double usable_fraction)
  {
    if (held_hz <= 0.0 || dial_band != held_band) return {false, held_hz, held_hz};
    auto const back = onBandReturn (held_hz, dial_hz, input_rate_hz, usable_fraction);
    return {back.held_hz != held_hz, back.held_hz, back.store_hz};
  }
}
