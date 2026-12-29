#include "IqHuntSlots.hpp"

#include <algorithm>
#include <cmath>

#include "IqMultiChannelRx.hpp"

namespace IqHuntSlots
{
  std::optional<double> pickFrequency (std::vector<Entry> const& table, int mode,
                                       int region_of_station)
  {
    auto choose = [&] (int region) -> std::optional<double>
      {
        std::optional<double> first;
        for (auto const& e : table)
          {
            if (!e.in_band || e.mode != mode || e.region != region) continue;
            if (e.preferred) return e.frequency_hz;
            if (!first) first = e.frequency_hz;
          }
        return first;
      };
    if (region_of_station != 0)
      {
        if (auto f = choose (region_of_station)) return f;
      }
    return choose (0);
  }

  std::vector<double> slotZeroOffsets (double table_hz, double centre_hz, int channels,
                                       int input_rate_hz, double usable_fraction,
                                       double max_slide, double * slide_hz,
                                       std::vector<double> const& previous_rf)
  {
    std::vector<double> zeros;
    if (slide_hz) *slide_hz = 0.0;
    double lowest, highest;
    if (channels < 1 || !IqMultiChannelRx::zeroOffsetLimits (input_rate_hz, usable_fraction, 4800.0,
                                                              lowest, highest)) return zeros;
    if (max_slide < 0.0) max_slide = 0.0;
    for (int k = 0; k < channels; ++k)
      {
        double const z = table_hz - centre_hz + k * channel_pitch_hz;
        double fitted = std::max (lowest, std::min (highest, z));
        if (std::fabs (fitted - z) > 0.5)
          {
            // keep the previous slid frequency while it still fits and is not slid too far
            double nearest = 1e18;
            double kept = fitted;
            for (double p : previous_rf)
              {
                double const zp = p - centre_hz;
                if (zp < lowest || zp > highest || std::fabs (zp - z) > max_slide) continue;
                if (std::fabs (zp - fitted) < nearest)
                  {
                    nearest = std::fabs (zp - fitted);
                    kept = zp;
                  }
              }
            fitted = kept;
          }
        // 0.5 Hz: a channel the planner would place within rounding of z is not slid
        double const slide = std::fabs (fitted - z) <= 0.5 ? 0.0 : std::fabs (fitted - z);
        if (slide > max_slide) continue;
        double const at = slide == 0.0 ? z : fitted;
        if (!zeros.empty () && std::fabs (zeros.back () - at) <= 0.5) continue;
        zeros.push_back (at);
        if (slide_hz) *slide_hz = std::max (*slide_hz, slide);
      }
    return zeros;
  }

  DialTarget wideDial (double rf_hz, double dial_hz, double low_hz, double high_hz)
  {
    if (high_hz < low_hz) return {};
    double const margin = std::min (retune_margin_hz, (high_hz - low_hz) / 2.0);
    double const wanted = std::min (std::max (rf_hz - dial_hz, low_hz + margin), high_hz - margin);
    double const dial = std::round (rf_hz - wanted);
    return {true, dial, static_cast<int> (std::lround (rf_hz - dial))};
  }

  DialTarget slotDial (double rf_hz, double table_hz, double low_hz, double high_hz)
  {
    if (high_hz < low_hz) return {};
    double const offset = rf_hz - table_hz;
    if (offset >= low_hz && offset <= high_hz)
      return {true, table_hz, static_cast<int> (std::lround (offset))};
    // below the working frequency there is no channel to step to
    if (offset < low_hz) return wideDial (rf_hz, table_hz, low_hz, high_hz);
    double const steps = std::ceil ((offset - high_hz) / channel_pitch_hz);
    double const audio = offset - steps * channel_pitch_hz;
    if (audio >= low_hz)
      return {true, table_hz + steps * channel_pitch_hz, static_cast<int> (std::lround (audio))};
    return wideDial (rf_hz, table_hz, low_hz, high_hz);
  }

  std::optional<Placement> place (std::vector<Entry> const& table, int mode, int region_of_station,
                                  double centre_hz, int channels, int input_rate_hz,
                                  double usable_fraction, double max_slide,
                                  std::vector<double> const& previous_rf)
  {
    auto const f = pickFrequency (table, mode, region_of_station);
    if (!f) return std::nullopt;
    Placement p {*f, {}, 0.0};
    p.zero_offsets = slotZeroOffsets (*f, centre_hz, channels, input_rate_hz, usable_fraction, max_slide, &p.slide_hz,
                                      previous_rf);
    return p;
  }
}
