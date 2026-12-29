// -*- Mode: C++ -*-
#ifndef IQ_SPECTRUM_HPP__
#define IQ_SPECTRUM_HPP__

#include <complex>
#include <cstddef>
#include <vector>

// One row of a wideband spectrum of an IQ stream.
//
// db[k] is the power at frequency (k - db.size () / 2) * bin_hz relative to
// the IQ center, in dB relative to a unit-amplitude complex tone sitting on a
// bin centre (0 dB).
struct IqSpectrumRow
{
  double centre_hz {0.0};         // RF frequency at baseband DC
  double bin_hz {0.0};
  std::vector<float> db;
};

// Turns an IQ stream into spectrum rows: consecutive frames of fft_size
// samples, Hann windowed, power averaged over frames_per_row frames.
class IqSpectrum
{
public:
  IqSpectrum (int sample_rate_hz = 96000, std::size_t fft_size = 4096,
              int frames_per_row = 6);

  // FFT sizes that can be used: a power of two, or three times one.
  static bool supportedSize (std::size_t n);

  double binHz () const {return bin_hz_;}
  std::size_t fftSize () const {return n_;}
  double rowSeconds () const {return rows_per_second_inverse_;}

  void push (std::complex<float> const * iq, std::size_t count);

  // The stream lost samples: drop the partly filled frame and row.
  void gap ();

  // Rows completed since the last call.
  std::vector<IqSpectrumRow> takeRows ();

private:
  void transform_frame ();

  std::size_t n_;
  int frames_per_row_;
  double bin_hz_;
  double rows_per_second_inverse_;
  std::vector<double> window_;
  double window_sum_;
  std::vector<std::complex<double>> frame_;     // samples collected so far
  std::size_t fill_ {0};
  std::vector<double> power_;                   // sum over frames, fft order
  int frames_ {0};
  std::vector<IqSpectrumRow> rows_;
};

// Spacing in Hz between frequency ticks so that they fall about 0.3 inch apart
// on screen (0.25 to 0.375 inch when a round step allows it): the step is one
// of 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, ... Hz, whichever lies
// nearest to 0.3125 inch.
double iqTickStepHz (double hz_per_pixel, double pixels_per_inch);

// Spacing of the unlabelled minor ticks for a major tick step from
// iqTickStepHz: two to five minor intervals per major one (2000 Hz gives
// 1000 Hz). 0 when the major step is too small to divide (1 Hz).
double iqMinorTickStepHz (double major_step_hz);

// A low percentile of the values (the noise floor of a row that is mostly
// noise): the value that fraction of them lie below. Empty input gives
// floor_db.
float iqNoiseFloorDb (std::vector<float> values, double fraction = 0.2, float floor_db = -150.0f);

// The strongest power in db over the bins whose frequency, relative to the IQ
// centre, lies in [lo_hz, hi_hz]; the nearest bin when none lies inside.
// Frequencies outside the row give the floor value.
float iqSpectrumColumn (IqSpectrumRow const& row, double lo_hz, double hi_hz,
                        float floor_db = -150.0f);

#endif
