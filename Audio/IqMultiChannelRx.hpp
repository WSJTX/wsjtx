// -*- Mode: C++ -*-
#ifndef IQ_MULTI_CHANNEL_RX_HPP__
#define IQ_MULTI_CHANNEL_RX_HPP__

#include <cmath>
#include <complex>
#include <cstddef>
#include <memory>
#include <vector>

#include "Audio/IqReceivePipeline.hpp"
#include "Audio/IqStreamRate.hpp"

// Cuts several 12 kHz audio channels out of one IQ stream and hands them out
// one whole receive period at a time, so a decoder can be run on each channel.
//
// Channel k is the audio whose 0 Hz is at dial + offsets[k]; the application keeps
// the dial at 0 and gives radio frequencies. Every channel is one
// IqReceivePipeline, so each one follows the IQ center, fills source loss and is
// tied to UTC the way the single main channel is. A period is reported only when
// the channel saw all of it.
class IqMultiChannelRx
{
public:
  struct Period
  {
    long long id {0};                       // UTC seconds since the epoch / period length
    double start_utc_s {0.0};
    std::vector<std::vector<short>> audio;  // per channel, period * 12000 samples
  };

  // Channels are 200 Hz to flat_hi_hz wide (jt9 decodes up to 4900 Hz) and must
  // lie within +-usable_fraction of the input rate around the IQ center.
  // The default stream rate and the part of any rate the channels may use: the
  // planner and the channels must agree on both.
  static constexpr int stream_rate_hz = IqStreamRate::default_hz;
  static constexpr double default_usable_fraction = IqStreamRate::usable_fraction;

  explicit IqMultiChannelRx (int input_rate_hz = stream_rate_hz,
                             double usable_fraction = default_usable_fraction,
                             double flat_hi_hz = 4800.0);

  // Zero offsets (audio 0 Hz, relative to the IQ center) of channels that cover
  // [lo_hz, hi_hz] (relative to the IQ center) with a channel every pitch_hz,
  // at most max_channels of them, none outside what the stream carries. The
  // span is clipped to the stream; empty when nothing fits.
  static std::vector<double> planZeroOffsets (double lo_hz, double hi_hz, double pitch_hz,
                                              int max_channels, int input_rate_hz,
                                              double usable_fraction, double flat_hi_hz = 4800.0);

  // The lowest and highest zero offset (relative to the IQ center) at which a channel fits inside what
  // the stream carries; false when no channel fits at this rate.
  static bool zeroOffsetLimits (int input_rate_hz, double usable_fraction, double flat_hi_hz,
                                double& lowest_hz, double& highest_hz);

  // Replaces the channel set. Periods under way are dropped.
  void setOffsets (std::vector<double> const& offsets_hz);
  void setDialHz (double dial_hz);
  // Attenuation (negative) or gain applied to every channel on top of the fixed level the channels are set to.
  void setGainDb (double db) {user_gain_ = std::pow (10.0, db / 20.0);}
  void setPeriod (double seconds);
  std::vector<double> const& offsets () const {return offsets_;}

  void push (std::complex<float> const * iq, std::size_t count, IqReceivePipeline::Read const&);

  // Periods that completed in every channel since the last call.
  std::vector<Period> takePeriods ();

private:
  struct Channel
  {
    Channel (int rate, double usable, double flat_hi) : pipeline {rate, usable, flat_hi} {}
    IqReceivePipeline pipeline;
    long long id {-1};                      // period being filled, -1 before the first sample
    bool whole {false};                     // the period began on its boundary
    std::vector<short> buffer;
    double power {0.0};
    bool power_seeded {false};
  };

  struct Pending
  {
    Period period;
    int filled {0};
  };

  void drain (Channel&, std::size_t index, bool level_held);
  void deliver (long long id, double start_utc_s, std::size_t index, std::vector<short>&& audio);

  int rate_;
  double usable_;
  double flat_hi_;
  double period_ {60.0};
  double dial_hz_ {0.0};
  double user_gain_ {1.0};
  std::vector<double> offsets_;
  std::vector<std::unique_ptr<Channel>> channels_;
  std::vector<Pending> pending_;            // periods still collecting channels
  std::vector<Period> done_;
};

#endif
