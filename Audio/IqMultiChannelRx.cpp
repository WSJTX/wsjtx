#include "IqMultiChannelRx.hpp"

#include <algorithm>
#include <cmath>

namespace
{
  constexpr double target_rms = 3000.0;
  constexpr double power_time_s = 30.0;
}

IqMultiChannelRx::IqMultiChannelRx (int input_rate_hz, double usable_fraction, double flat_hi_hz)
  : rate_ {input_rate_hz}
  , usable_ {usable_fraction}
  , flat_hi_ {flat_hi_hz}
{
}

bool IqMultiChannelRx::zeroOffsetLimits (int input_rate_hz, double usable_fraction, double flat_hi_hz,
                                         double& lowest_hz, double& highest_hz)
{
  constexpr double flat_lo = 200.0;
  double const taper = IqChannelizer::edge_taper_hz;
  double const margin = 12.0;                 // the channel grid rounds a zero offset to a bin
  double const limit = usable_fraction * input_rate_hz;
  lowest_hz = -limit + taper + margin - flat_lo;
  highest_hz = limit - taper - margin - flat_hi_hz;
  return highest_hz >= lowest_hz;
}

std::vector<double> IqMultiChannelRx::planZeroOffsets (double lo_hz, double hi_hz, double pitch_hz,
                                                       int max_channels, int input_rate_hz,
                                                       double usable_fraction, double flat_hi_hz)
{
  std::vector<double> zeros;
  constexpr double flat_lo = 200.0;
  double lowest, highest;
  if (!zeroOffsetLimits (input_rate_hz, usable_fraction, flat_hi_hz, lowest, highest)) return zeros;
  if (pitch_hz <= 0.0 || max_channels < 1 || hi_hz <= lo_hz) return zeros;
  double const first = std::max (lo_hz - flat_lo, lowest);
  for (double z = first; z <= highest && static_cast<int> (zeros.size ()) < max_channels; z += pitch_hz)
    {
      zeros.push_back (z);
      if (z + flat_hi_hz >= hi_hz) return zeros;
    }
  if (zeros.empty ()) return zeros;           // the span lies wholly beyond the top edge
  // the span runs past the last regular channel: one more at the top edge
  if (static_cast<int> (zeros.size ()) < max_channels && zeros.back () < highest
      && zeros.back () + flat_hi_hz < hi_hz)
    {
      zeros.push_back (highest);
    }
  return zeros;
}

void IqMultiChannelRx::setOffsets (std::vector<double> const& offsets)
{
  if (offsets == offsets_) return;
  offsets_ = offsets;
  channels_.clear ();
  pending_.clear ();
  done_.clear ();
  for (double o : offsets_)
    {
      channels_.emplace_back (new Channel {rate_, usable_, flat_hi_});
      channels_.back ()->pipeline.setDialHz (dial_hz_ + o);
    }
}

void IqMultiChannelRx::setDialHz (double dial_hz)
{
  dial_hz_ = dial_hz;
  for (std::size_t k = 0; k < channels_.size (); ++k)
    {
      channels_[k]->pipeline.setDialHz (dial_hz_ + offsets_[k]);
    }
}

void IqMultiChannelRx::setPeriod (double seconds)
{
  if (seconds <= 0.0 || seconds == period_) return;
  period_ = seconds;
  std::vector<double> const keep = offsets_;
  offsets_.clear ();
  setOffsets (keep);                  // starts every channel afresh
}

void IqMultiChannelRx::push (std::complex<float> const * iq, std::size_t count,
                             IqReceivePipeline::Read const& read)
{
  for (std::size_t k = 0; k < channels_.size (); ++k)
    {
      channels_[k]->pipeline.push (iq, count, read);
      drain (*channels_[k], k, read.own_tx);
    }
}

void IqMultiChannelRx::drain (Channel& ch, std::size_t index, bool level_held)
{
  std::size_t const n = ch.pipeline.available ();
  if (!n) return;
  std::vector<float> chunk (n);
  long long first = 0;
  chunk.resize (ch.pipeline.take (chunk.data (), chunk.size (), &first));
  if (!ch.pipeline.anchorValid ()) return;     // no time yet: nothing can be placed

  // the same slow level estimate IqReceiveWriter uses: decoders expect audio-level samples
  if (ch.pipeline.inRange () && !level_held)
    {
      double sum = 0.0;
      for (float x : chunk) sum += static_cast<double> (x) * x;
      double const mean = sum / static_cast<double> (chunk.size ());
      if (!ch.power_seeded && mean > 0.0)
        {
          ch.power = mean;
          ch.power_seeded = true;
        }
      else if (ch.power_seeded)
        {
          double const a = std::min (1.0, static_cast<double> (chunk.size ())
                                     / (power_time_s * IqReceivePipeline::output_rate_hz));
          ch.power += a * (mean - ch.power);
        }
    }
  double const scale = user_gain_ * (ch.power > 0.0 ? target_rms / std::sqrt (ch.power) : 0.0);
  std::size_t const frames = static_cast<std::size_t> (std::ceil (period_ * IqReceivePipeline::output_rate_hz));

  for (std::size_t i = 0; i < chunk.size (); ++i)
    {
      double const u = ch.pipeline.utcOfOutputIndex (first + static_cast<long long> (i));
      long long const id = static_cast<long long> (std::floor (u / period_));
      if (ch.id < 0)
        {
          ch.id = id;                         // already under way: not a whole period
          ch.whole = false;
        }
      else if (id > ch.id)
        {
          // the sample count of a period follows the time anchor, so it may be a few
          // samples short or long; a period short by more than 0.2 s is dropped
          constexpr std::size_t tolerance = IqReceivePipeline::output_rate_hz / 5;
          if (ch.whole && ch.buffer.size () + tolerance >= frames)
            {
              ch.buffer.resize (frames);
              deliver (ch.id, static_cast<double> (ch.id) * period_, index, std::move (ch.buffer));
            }
          ch.buffer.clear ();
          ch.buffer.reserve (frames);
          ch.id = id;
          ch.whole = true;
        }
      if (ch.whole && ch.buffer.size () < frames)
        {
          double const v = std::round (static_cast<double> (chunk[i]) * scale);
          ch.buffer.push_back (static_cast<short> (std::max (-32767.0, std::min (32767.0, v))));
        }
    }
}

void IqMultiChannelRx::deliver (long long id, double start_utc_s, std::size_t index,
                                std::vector<short>&& audio)
{
  auto it = std::find_if (pending_.begin (), pending_.end (),
                          [id] (Pending const& p) {return p.period.id == id;});
  if (it == pending_.end ())
    {
      Pending p;
      p.period.id = id;
      p.period.start_utc_s = start_utc_s;
      p.period.audio.resize (channels_.size ());
      pending_.push_back (std::move (p));
      it = pending_.end () - 1;
    }
  it->period.audio[index] = std::move (audio);
  ++it->filled;
  if (it->filled >= static_cast<int> (channels_.size ()))
    {
      done_.push_back (std::move (it->period));
      pending_.erase (it);
    }
  // a period that a later one has overtaken will not complete
  for (auto p = pending_.begin (); p != pending_.end ();)
    {
      if (p->period.id + 2 <= id) p = pending_.erase (p); else ++p;
    }
}

std::vector<IqMultiChannelRx::Period> IqMultiChannelRx::takePeriods ()
{
  std::vector<Period> out;
  out.swap (done_);
  return out;
}
