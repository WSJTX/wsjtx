#include "IqSpectrum.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace
{
  constexpr double pi = 3.14159265358979323846;

  bool is_power_of_two (std::size_t n)
  {
    return n && !(n & (n - 1));
  }

  // n a power of two, or three times one
  void fft (std::vector<std::complex<double>>& a)
  {
    std::size_t const n = a.size ();
    if (!is_power_of_two (n))
      {
        // one radix-3 step over three interleaved transforms of length n / 3
        std::size_t const m = n / 3;
        std::vector<std::complex<double>> x0 (m), x1 (m), x2 (m);
        for (std::size_t i = 0; i < m; ++i)
          {
            x0[i] = a[3 * i];
            x1[i] = a[3 * i + 1];
            x2[i] = a[3 * i + 2];
          }
        fft (x0);
        fft (x1);
        fft (x2);
        for (std::size_t k = 0; k < n; ++k)
          {
            double const ang = -2.0 * pi * static_cast<double> (k) / static_cast<double> (n);
            std::complex<double> const w1 {std::cos (ang), std::sin (ang)};
            std::complex<double> const w2 {std::cos (2.0 * ang), std::sin (2.0 * ang)};
            a[k] = x0[k % m] + w1 * x1[k % m] + w2 * x2[k % m];
          }
        return;
      }
    for (std::size_t i = 1, j = 0; i < n; ++i)
      {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
      }
    for (std::size_t len = 2; len <= n; len <<= 1)
      {
        double const ang = -2.0 * pi / static_cast<double> (len);
        std::complex<double> const wl {std::cos (ang), std::sin (ang)};
        for (std::size_t i = 0; i < n; i += len)
          {
            std::complex<double> w {1.0, 0.0};
            for (std::size_t k = 0; k < len / 2; ++k)
              {
                auto const u = a[i + k];
                auto const v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
              }
          }
      }
  }
}

bool IqSpectrum::supportedSize (std::size_t n)
{
  return n >= 4 && (is_power_of_two (n) || (n % 3 == 0 && is_power_of_two (n / 3)));
}

IqSpectrum::IqSpectrum (int sample_rate_hz, std::size_t fft_size, int frames_per_row)
  : n_ {supportedSize (fft_size) ? fft_size : throw std::invalid_argument {"IqSpectrum: unsupported FFT size"}}
  , frames_per_row_ {std::max (1, frames_per_row)}
  , bin_hz_ {static_cast<double> (sample_rate_hz) / static_cast<double> (fft_size)}
  , rows_per_second_inverse_ {static_cast<double> (fft_size) * std::max (1, frames_per_row)
                              / static_cast<double> (sample_rate_hz)}
  , window_ (fft_size)
  , window_sum_ {0.0}
  , frame_ (fft_size)
  , power_ (fft_size, 0.0)
{
  for (std::size_t i = 0; i < n_; ++i)
    {
      window_[i] = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (n_));
      window_sum_ += window_[i];
    }
}

void IqSpectrum::gap ()
{
  fill_ = 0;
  frames_ = 0;
  std::fill (power_.begin (), power_.end (), 0.0);
}

void IqSpectrum::push (std::complex<float> const * iq, std::size_t count)
{
  for (std::size_t i = 0; i < count; ++i)
    {
      frame_[fill_] = {static_cast<double> (iq[i].real ()) * window_[fill_],
                       static_cast<double> (iq[i].imag ()) * window_[fill_]};
      if (++fill_ == n_)
        {
          fill_ = 0;
          transform_frame ();
        }
    }
}

void IqSpectrum::transform_frame ()
{
  fft (frame_);
  for (std::size_t k = 0; k < n_; ++k) power_[k] += std::norm (frame_[k]);
  if (++frames_ < frames_per_row_) return;

  IqSpectrumRow row;
  row.bin_hz = bin_hz_;
  row.db.resize (n_);
  double const norm = static_cast<double> (frames_) * window_sum_ * window_sum_;
  // fft order is 0 .. n/2-1, -n/2 .. -1; the row runs from -n/2 up
  for (std::size_t k = 0; k < n_; ++k)
    {
      std::size_t const src = (k + n_ / 2) % n_;
      row.db[k] = static_cast<float> (10.0 * std::log10 (std::max (power_[src] / norm, 1e-30)));
    }
  rows_.push_back (std::move (row));
  frames_ = 0;
  std::fill (power_.begin (), power_.end (), 0.0);
}

std::vector<IqSpectrumRow> IqSpectrum::takeRows ()
{
  std::vector<IqSpectrumRow> out;
  out.swap (rows_);
  return out;
}

double iqTickStepHz (double hz_per_pixel, double pixels_per_inch)
{
  if (hz_per_pixel <= 0.0 || pixels_per_inch <= 0.0) return 1000.0;
  double const target_hz = 0.3125 * pixels_per_inch * hz_per_pixel;
  static double const mantissas[] = {1.0, 2.0, 2.5, 5.0};
  double best = 1.0, best_error = 1e300;
  for (double decade = 1.0; decade <= 1e9; decade *= 10.0)
    {
      for (double m : mantissas)
        {
          double const step = m * decade;
          if (step < 1.0) continue;                 // never finer than 1 Hz
          if (m == 2.5 && decade < 10.0) continue;  // 2.5 Hz is not a round step
          double const error = std::abs (std::log (step / target_hz));
          if (error < best_error)
            {
              best_error = error;
              best = step;
            }
        }
    }
  return best;
}

float iqNoiseFloorDb (std::vector<float> values, double fraction, float floor_db)
{
  if (values.empty ()) return floor_db;
  fraction = std::max (0.0, std::min (1.0, fraction));
  std::size_t const k = std::min (values.size () - 1, static_cast<std::size_t> (fraction * static_cast<double> (values.size ())));
  std::nth_element (values.begin (), values.begin () + static_cast<std::ptrdiff_t> (k), values.end ());
  return values[k];
}

double iqMinorTickStepHz (double major_step_hz)
{
  // major -> minor; every entry divides the major step into 2 to 5 parts
  static struct {double major, minor;} const table[] = {
    {2, 1}, {5, 1}, {10, 2}, {20, 10}, {25, 5}, {50, 10}, {100, 20}, {200, 100}, {250, 50},
    {500, 100}, {1000, 250}, {2000, 1000}, {2500, 500}, {5000, 1000}, {10000, 2000},
    {20000, 5000}, {25000, 5000}, {50000, 10000}, {100000, 20000}};
  for (auto const& e : table)
    if (e.major == major_step_hz) return e.minor;
  return 0.0;
}

float iqSpectrumColumn (IqSpectrumRow const& row, double lo_hz, double hi_hz, float floor_db)
{
  if (row.db.empty () || row.bin_hz <= 0.0) return floor_db;
  if (hi_hz < lo_hz) std::swap (lo_hz, hi_hz);
  double const half = static_cast<double> (row.db.size () / 2);
  double const first = std::ceil (lo_hz / row.bin_hz) + half;
  double const last = std::floor (hi_hz / row.bin_hz) + half;
  long const n = static_cast<long> (row.db.size ());
  auto inside = [n] (double k) {return k >= 0.0 && k < static_cast<double> (n);};

  if (first <= last)
    {
      double const a = std::max (first, 0.0), b = std::min (last, static_cast<double> (n - 1));
      if (a > b) return floor_db;
      float best = row.db[static_cast<std::size_t> (a)];
      for (long k = static_cast<long> (a) + 1; k <= static_cast<long> (b); ++k)
        best = std::max (best, row.db[static_cast<std::size_t> (k)]);
      return best;
    }
  // no bin centre inside the interval: the nearest bin
  double const k = std::round (0.5 * (lo_hz + hi_hz) / row.bin_hz + half);
  return inside (k) ? row.db[static_cast<std::size_t> (k)] : floor_db;
}
