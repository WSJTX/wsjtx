#include "IqReceiveWriter.hpp"

#include <algorithm>
#include <cmath>

namespace
{
  constexpr double target_rms = 3000.0;
  constexpr double power_time_s = 30.0;
}

void IqReceiveWriter::setPeriod (double seconds)
{
  if (seconds <= 0.0 || seconds == period_) return;
  period_ = seconds;
  period_frames_ = static_cast<int> (std::ceil (seconds * RX_SAMPLE_RATE));
  reset ();
}

void IqReceiveWriter::setBlockFrames (int frames)
{
  block_ = std::max (1, frames);
}

void IqReceiveWriter::reset ()
{
  period_id_ = -1;
  frames_ = 0;
  seen_any_ = false;
  last_id_ = -1;
}

void IqReceiveWriter::start_period (long long id)
{
  producer_.reset (period_);
  // The period's own start, from the stream's time base, so that the decoder dates it from the
  // stream and not from the host clock at the moment it decodes.
  producer_.setPeriodTiming (static_cast<qint64> (std::llround (static_cast<double> (id) * period_ * 1000.0)), false);
  period_id_ = id;
  frames_ = 0;
}

void IqReceiveWriter::put (float sample, std::vector<ReceiveAudio>& blocks)
{
  if (period_id_ < 0 || frames_ >= period_frames_) return;
  double const scale = user_gain_ * (power_ > 0.0 ? target_rms / std::sqrt (power_) : 0.0);
  double const v = std::round (static_cast<double> (sample) * scale);
  producer_.data ().d2[frames_] = static_cast<qint16> (std::max (-32767.0, std::min (32767.0, v)));
  ++frames_;
  if (frames_ - producer_.capturedEnd () >= block_)
    {
      producer_.setFrames (frames_);
      blocks.push_back (producer_.capture (frames_, period_));
    }
}

std::vector<ReceiveAudio> IqReceiveWriter::process (IqReceivePipeline& pipe, QMutex& guard)
{
  QMutexLocker lock {&guard};
  return process (pipe);
}

std::vector<ReceiveAudio> IqReceiveWriter::process (IqReceivePipeline& pipe)
{
  std::vector<ReceiveAudio> blocks;
  if (!pipe.available ()) return blocks;
  std::vector<float> chunk (pipe.available ());
  long long first = 0;
  chunk.resize (pipe.take (chunk.data (), chunk.size (), &first));

  if (!pipe.anchorValid ()) return blocks;     // no time yet: nothing can be placed

  // slow level estimate, seeded from the first audio with signal in it
  if (pipe.inRange () && !level_held_)
    {
      double sum = 0.0;
      for (float x : chunk) sum += static_cast<double> (x) * x;
      double const mean = sum / static_cast<double> (chunk.size ());
      if (!power_seeded_ && mean > 0.0)
        {
          power_ = mean;
          power_seeded_ = true;
        }
      else if (power_seeded_)
        {
          double const a = std::min (1.0, static_cast<double> (chunk.size ())
                                     / (power_time_s * RX_SAMPLE_RATE));
          power_ += a * (mean - power_);
        }
    }

  for (std::size_t i = 0; i < chunk.size (); ++i)
    {
      double const u = pipe.utcOfOutputIndex (first + static_cast<long long> (i));
      long long const id = static_cast<long long> (std::floor (u / period_));
      if (!seen_any_)
        {
          seen_any_ = true;
          last_id_ = id;                    // this period is already under way
        }
      else if (id > last_id_)
        {
          last_id_ = id;
          start_period (id);                // first sample at or after the boundary
        }
      put (chunk[i], blocks);
    }
  return blocks;
}
