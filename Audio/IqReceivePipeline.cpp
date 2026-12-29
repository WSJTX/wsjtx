#include "IqReceivePipeline.hpp"

#include <algorithm>
#include <vector>

IqReceivePipeline::IqReceivePipeline (int input_rate_hz, double usable_fraction, double flat_hi_hz)
  : rate_ {input_rate_hz}
{
  IqChannelizer::Config cfg;
  cfg.input_rate_hz = input_rate_hz;
  cfg.usable_fraction = usable_fraction;
  cfg.flat_hi_hz = flat_hi_hz;
  cfg.zero_offsets_hz = {0.0};
  chan_.reset (new IqChannelizer {cfg});
  valid_ = chan_->valid ();
}

void IqReceivePipeline::setDialHz (double dial_hz)
{
  dial_hz_ = dial_hz;
  if (started_) apply_offset ();
}

void IqReceivePipeline::apply_offset ()
{
  double const zero = dial_hz_ - centre_hz_;
  in_range_ = chan_->setZeroOffsetHz (0, zero);
}

void IqReceivePipeline::push (std::complex<float> const * iq, std::size_t count,
                              Read const& read)
{
  if (!valid_ || !count) return;

  if (!started_)
    {
      started_ = true;
      first_index_ = read.sample_index;
      expected_ = read.sample_index;
    }
  centre_hz_ = read.centre_hz;
  apply_offset ();

  // anything the stream already delivered is dropped; a jump forward is loss
  if (read.sample_index < expected_)
    {
      std::uint64_t const dup = expected_ - read.sample_index;
      if (dup >= count) return;
      iq += dup;
      count -= static_cast<std::size_t> (dup);
    }
  else if (read.sample_index > expected_)
    {
      std::uint64_t const hole = read.sample_index - expected_;
      chan_->insertGap (static_cast<std::size_t> (hole));
      lost_ += hole;
      expected_ = read.sample_index;
    }

  if (read.time_valid)
    {
      // the stamp belongs to the first sample of this read, trimmed or not
      double const elapsed = static_cast<double> (read.sample_index - first_index_) / rate_;
      anchor_.addRead (elapsed, read.host_utc_s);
    }

  chan_->push (iq, count);
  expected_ += count;

  std::vector<float> tmp (chan_->available (0));
  tmp.resize (chan_->read (0, tmp.data (), tmp.size ()));
  // The channel output lags its input by the filter latency; silence applies
  // to what is drained now, which is within a fraction of a second of the
  // read that put the dial out of range.
  if (!in_range_) std::fill (tmp.begin (), tmp.end (), 0.0f);
  out_.insert (out_.end (), tmp.begin (), tmp.end ());
}

std::size_t IqReceivePipeline::take (float * out, std::size_t max, long long * first_index)
{
  std::size_t const n = std::min (max, out_.size ());
  if (first_index) *first_index = out_first_;
  std::copy_n (out_.begin (), n, out);
  out_.erase (out_.begin (), out_.begin () + static_cast<std::ptrdiff_t> (n));
  out_first_ += static_cast<long long> (n);
  return n;
}
