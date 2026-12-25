#include "Audio/IqChannelizer.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace
{
  constexpr double pi = 3.14159265358979323846;

}

// Plain radix-2 FFT; unnormalised forward, 1/n on the inverse.
class IqChannelizer::Fft
{
  public:
    explicit Fft (std::size_t n)
      : n_ {n}, twiddle_ (n / 2), reverse_ (n)
    {
      for (std::size_t k = 0; k < n / 2; ++k)
        {
          twiddle_[k] = std::polar (1.0, -2.0 * pi * static_cast<double> (k)
                                    / static_cast<double> (n));
        }
      std::size_t bits = 0;
      while ((std::size_t {1} << bits) < n) ++bits;
      for (std::size_t i = 0; i < n; ++i)
        {
          std::size_t r = 0;
          for (std::size_t b = 0; b < bits; ++b)
            {
              if (i & (std::size_t {1} << b)) r |= std::size_t {1} << (bits - 1 - b);
            }
          reverse_[i] = r;
        }
    }

    void transform (std::vector<cd>& a, bool inverse) const
    {
      for (std::size_t i = 0; i < n_; ++i)
        {
          if (i < reverse_[i]) std::swap (a[i], a[reverse_[i]]);
        }
      for (std::size_t len = 2; len <= n_; len <<= 1)
        {
          std::size_t const half = len / 2;
          std::size_t const stride = n_ / len;
          for (std::size_t i = 0; i < n_; i += len)
            {
              for (std::size_t k = 0; k < half; ++k)
                {
                  cd w = twiddle_[k * stride];
                  if (inverse) w = std::conj (w);
                  cd const u = a[i + k];
                  cd const v = a[i + k + half] * w;
                  a[i + k] = u + v;
                  a[i + k + half] = u - v;
                }
            }
        }
      if (inverse)
        {
          double const s = 1.0 / static_cast<double> (n_);
          for (auto& x : a) x *= s;
        }
    }

  private:
    std::size_t n_;
    std::vector<cd> twiddle_;
    std::vector<std::size_t> reverse_;
};

namespace
{
  double bin_hz ()
  {
    return static_cast<double> (IqChannelizer::output_rate_hz)
      / static_cast<double> (IqChannelizer::block_bins);
  }
}

IqChannelizer::IqChannelizer (Config const& config)
  : config_ {config}
{
  int const rate = config.input_rate_hz;
  if (rate < output_rate_hz || rate % output_rate_hz)
    {
      error_ = "input rate must be a multiple of 12000 Hz";
      return;
    }
  decimation_ = rate / output_rate_hz;
  if (decimation_ & (decimation_ - 1))
    {
      error_ = "input rate / 12000 must be a power of two";
      return;
    }
  if (config.flat_lo_hz < edge_taper_hz
      || config.flat_hi_hz + edge_taper_hz > output_rate_hz / 2.0
      || config.flat_hi_hz <= config.flat_lo_hz)
    {
      error_ = "invalid passband";
      return;
    }
  block_ = static_cast<std::size_t> (block_bins) * decimation_;
  overlap_ = block_ / 4;
  hop_ = block_ - overlap_;
  fft_in_ = std::make_shared<Fft> (block_);
  fft_out_ = std::make_shared<Fft> (static_cast<std::size_t> (block_bins));

  for (double z : config.zero_offsets_hz)
    {
      Channel c;
      if (!fits (z))
        {
          error_ = "channel extends beyond the usable input bandwidth";
          return;
        }
      c.bin_offset = std::lround (z / bin_hz ());
      c.requested_hz = z;
      c.mask.assign (block_bins / 2 + 1, 0.0);
      for (int m = 0; m <= block_bins / 2; ++m)
        {
          double const f = m * bin_hz ();
          double w = 0.0;
          if (f >= config.flat_lo_hz && f <= config.flat_hi_hz)
            {
              w = 1.0;
            }
          else if (f > config.flat_lo_hz - edge_taper_hz && f < config.flat_lo_hz)
            {
              double const t = (f - (config.flat_lo_hz - edge_taper_hz)) / edge_taper_hz;
              w = 0.5 - 0.5 * std::cos (pi * t);
            }
          else if (f > config.flat_hi_hz && f < config.flat_hi_hz + edge_taper_hz)
            {
              double const t = (f - config.flat_hi_hz) / edge_taper_hz;
              w = 0.5 + 0.5 * std::cos (pi * t);
            }
          c.mask[m] = w;
        }
      channels_.push_back (std::move (c));
    }
  // samples before index 0 are treated as zeros
  input_.assign (overlap_ / 2, std::complex<float> {});
  input_first_ = -static_cast<long long> (overlap_ / 2);
}

bool IqChannelizer::fits (double zero_offset_hz) const
{
  double const usable = config_.usable_fraction * config_.input_rate_hz;
  double const actual = std::lround (zero_offset_hz / bin_hz ()) * bin_hz ();
  return actual + config_.flat_lo_hz - edge_taper_hz >= -usable
    && actual + config_.flat_hi_hz + edge_taper_hz <= usable;
}

bool IqChannelizer::setZeroOffsetHz (int channel, double zero_offset_hz)
{
  if (!valid () || !fits (zero_offset_hz)) return false;
  auto& c = channels_.at (static_cast<std::size_t> (channel));
  c.bin_offset = std::lround (zero_offset_hz / bin_hz ());
  c.requested_hz = zero_offset_hz;
  return true;
}

double IqChannelizer::zeroOffsetHz (int channel) const
{
  return channels_.at (static_cast<std::size_t> (channel)).requested_hz;
}

std::size_t IqChannelizer::latencySamples () const
{
  return hop_ + overlap_ / 2;
}

void IqChannelizer::push (std::complex<float> const * iq, std::size_t count)
{
  if (!valid ()) return;
  input_.insert (input_.end (), iq, iq + count);
  process_blocks ();
}

void IqChannelizer::insertGap (std::size_t count)
{
  if (!valid ()) return;
  std::vector<std::complex<float>> zeros (std::min<std::size_t> (count, 65536));
  while (count)
    {
      std::size_t const n = std::min (count, zeros.size ());
      push (zeros.data (), n);
      count -= n;
    }
}

void IqChannelizer::process_blocks ()
{
  Fft const& fft_in = *fft_in_;
  Fft const& fft_out = *fft_out_;
  std::vector<cd> spectrum (block_);
  std::vector<cd> y (block_bins);
  double const scale = static_cast<double> (block_bins) / static_cast<double> (block_);
  std::size_t const skip = static_cast<std::size_t> (block_bins) / 8;
  std::size_t const keep = hop_ / static_cast<std::size_t> (decimation_);

  while (true)
    {
      long long const start = next_block_ * static_cast<long long> (hop_)
        - static_cast<long long> (overlap_ / 2);
      long long const offset = start - input_first_;
      if (offset < 0
          || static_cast<std::size_t> (offset) + block_ > input_.size ())
        {
          break;
        }
      for (std::size_t i = 0; i < block_; ++i)
        {
          auto const s = input_[static_cast<std::size_t> (offset) + i];
          spectrum[i] = cd {s.real (), s.imag ()};
        }
      fft_in.transform (spectrum, false);
      for (auto& c : channels_)
        {
          std::fill (y.begin (), y.end (), cd {});
          for (int m = 0; m <= block_bins / 2; ++m)
            {
              double const w = c.mask[static_cast<std::size_t> (m)];
              if (w == 0.0) continue;
              long long k = (c.bin_offset + m) % static_cast<long long> (block_);
              if (k < 0) k += static_cast<long long> (block_);
              y[static_cast<std::size_t> (m)] = spectrum[static_cast<std::size_t> (k)] * (scale * w);
            }
          fft_out.transform (y, true);
          // Bin selection mixes relative to this block's first sample; put
          // the channel's oscillator back on the stream's absolute time axis.
          long long turns = (c.bin_offset * start) % static_cast<long long> (block_);
          if (turns < 0) turns += static_cast<long long> (block_);
          cd const rotate = std::polar (1.0, -2.0 * pi * static_cast<double> (turns)
                                        / static_cast<double> (block_));
          // Bin selection can only put audio 0 Hz on the bin grid; the
          // remainder (under half a bin) is removed per output sample.
          double const residual = c.requested_hz - static_cast<double> (c.bin_offset) * bin_hz ();
          long long const first_out = (next_block_ - 0) * static_cast<long long> (keep);
          for (std::size_t j = 0; j < keep; ++j)
            {
              cd v = y[skip + j] * rotate;
              if (residual != 0.0)
                {
                  double const q = static_cast<double> (first_out + static_cast<long long> (j));
                  v *= std::polar (1.0, -2.0 * pi * std::fmod (residual * q / output_rate_hz, 1.0));
                }
              c.out.push_back (static_cast<float> (v.real ()));
            }
        }
      ++next_block_;
      // drop input no later block needs
      long long const next_start = next_block_ * static_cast<long long> (hop_)
        - static_cast<long long> (overlap_ / 2);
      long long const drop = next_start - input_first_;
      if (drop > 0)
        {
          input_.erase (input_.begin (), input_.begin () + static_cast<std::ptrdiff_t> (drop));
          input_first_ += drop;
        }
    }
}

std::size_t IqChannelizer::available (int channel) const
{
  return channels_.at (static_cast<std::size_t> (channel)).out.size ();
}

std::size_t IqChannelizer::read (int channel, float * out, std::size_t max_count)
{
  auto& q = channels_.at (static_cast<std::size_t> (channel)).out;
  std::size_t const n = std::min (max_count, q.size ());
  std::copy_n (q.begin (), n, out);
  q.erase (q.begin (), q.begin () + static_cast<std::ptrdiff_t> (n));
  return n;
}

std::vector<double> IqChannelizer::planZeroOffsets (double span_lo_hz,
                                                    double span_hi_hz,
                                                    double flat_lo_hz,
                                                    double flat_hi_hz,
                                                    double overlap_hz)
{
  std::vector<double> zeros;
  double const step = (flat_hi_hz - flat_lo_hz) - overlap_hz;
  if (step <= 0.0 || span_hi_hz <= span_lo_hz) return zeros;
  double const last = span_hi_hz - flat_hi_hz;
  for (double z = span_lo_hz - flat_lo_hz; ; z += step)
    {
      if (z + flat_hi_hz >= span_hi_hz)
        {
          zeros.push_back (std::min (z, last));
          break;
        }
      zeros.push_back (z);
    }
  return zeros;
}
