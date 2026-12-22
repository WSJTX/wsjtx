// -*- Mode: C++ -*-
#ifndef IQ_STREAM_RATE_HPP__
#define IQ_STREAM_RATE_HPP__

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

// The radio's IQ stream rate and what each rate can carry. The stream is the
// largest share of the radio's network traffic (about 6.8 Mbit/s at 96 kHz),
// so the rate is chosen by the user to fit the link.
namespace IqStreamRate
{
  constexpr int default_hz {96000};
  constexpr std::array<int, 3> rates_hz {24000, 48000, 96000};

  // Channels must lie within +-usable_fraction of the rate around the IQ centre;
  // the radio's filter rolls off near the band edges.
  constexpr double usable_fraction {0.42};
  constexpr double channel_pitch_hz {3000.0};

  // The rate the user chose, shared with the transceiver thread, which opens the stream at it
  // and reopens the stream when it changes.
  inline std::atomic<int>& requested ()
  {
    static std::atomic<int> rate {default_hz};
    return rate;
  }

  inline bool valid (int rate_hz)
  {
    return std::find (rates_hz.begin (), rates_hz.end (), rate_hz) != rates_hz.end ();
  }

  inline int validOrDefault (int rate_hz)
  {
    return valid (rate_hz) ? rate_hz : default_hz;
  }

  // Half of the band the channels may occupy, relative to the IQ centre.
  inline double usableHz (int rate_hz)
  {
    return usable_fraction * rate_hz;
  }

  // Most channels the usable band can hold: the same edges as
  // IqMultiChannelRx::planZeroOffsets (200 Hz flat edge, 100 Hz taper, 12 Hz
  // margin, 4800 Hz upper audio edge) at the channel pitch.
  inline int maxChannels (int rate_hz)
  {
    double const limit = usableHz (rate_hz);
    double const lowest = -limit + 100.0 + 12.0 - 200.0;
    double const highest = limit - 100.0 - 12.0 - 4800.0;
    if (highest < lowest) return 1;
    return static_cast<int> (std::ceil ((highest - lowest) / channel_pitch_hz)) + 1;
  }

  // The view widths the IQ window offers, widest first: those that fit in the
  // usable band at this rate.
  inline std::vector<double> spansHz (int rate_hz)
  {
    constexpr double all[] = {80000.0, 60000.0, 40000.0, 30000.0, 20000.0, 10000.0, 5000.0};
    std::vector<double> spans;
    for (double s : all)
      if (s <= 2.0 * usableHz (rate_hz)) spans.push_back (s);
    if (spans.empty ()) spans.push_back (all[std::size (all) - 1]);
    return spans;
  }

  // An FFT size that gives the bin width it has at the default rate: the spectrum
  // tiers (5.9, 2.9 and 0.49 Hz) are the same at every rate.
  inline std::size_t fftSizeFor (int rate_hz, std::size_t size_at_default_rate)
  {
    return size_at_default_rate * static_cast<std::size_t> (rate_hz) / static_cast<std::size_t> (default_hz);
  }

  // The stream rate a spectrum row was made at, from its bin width and size;
  // 0 when it is none of the rates.
  inline int rateOfRow (double bin_hz, std::size_t bins)
  {
    double const hz = bin_hz * static_cast<double> (bins);
    for (int r : rates_hz)
      if (std::abs (hz - r) < 1.0) return r;
    return 0;
  }
}

#endif
