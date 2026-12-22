// -*- Mode: C++ -*-
#ifndef IQ_CHANNELIZER_HPP__
#define IQ_CHANNELIZER_HPP__

#include <complex>
#include <cstddef>
#include <deque>
#include <memory>
#include <string>
#include <vector>

// Splits one complex (IQ) stream into several 12 kHz real upper-sideband audio
// streams, one per channel, so the existing audio decoders can run on each.
//
// A channel is defined by the input frequency, relative to the IQ center,
// that becomes audio 0 Hz. The filter bank selects bins on a 12000/2048 Hz
// grid; the remainder of the offset (under half a bin) is removed from the
// audio, so a signal at the channel zero plus f appears at exactly f.
//
// Output sample q of every channel corresponds to input sample q * D
// (D = input rate / 12000); the filter has no delay. Output for input sample
// n is available once n + latencySamples() input samples have been pushed.
class IqChannelizer
{
public:
  static constexpr int output_rate_hz {12000};
  static constexpr int block_bins {2048};          // output FFT length
  static constexpr double edge_taper_hz {100.0};   // raised-cosine edge width

  struct Config
  {
    int input_rate_hz {96000};          // 12000, 24000, 48000, 96000 or 192000
    double flat_lo_hz {200.0};          // flat passband edges, audio Hz
    double flat_hi_hz {5800.0};
    std::vector<double> zero_offsets_hz;
    // Channels must lie within +-usable_fraction of the input rate around the
    // IQ center; real receivers roll off near the band edges.
    double usable_fraction {0.42};
  };

  explicit IqChannelizer (Config const&);

  bool valid () const {return error_.empty ();}
  std::string const& error () const {return error_;}

  int channelCount () const {return static_cast<int> (channels_.size ());}
  double zeroOffsetHz (int channel) const;
  std::size_t latencySamples () const;

  // Whether a channel with this zero offset lies inside the usable input band.
  bool fits (double zero_offset_hz) const;

  // Moves a channel to a new zero offset. Blocks processed after the call
  // use the new offset; audio already produced is unchanged. Returns false
  // and changes nothing when the new offset does not fit.
  bool setZeroOffsetHz (int channel, double zero_offset_hz);

  void push (std::complex<float> const * iq, std::size_t count);

  // Account for samples the source lost: pushes zeros so later samples keep
  // their place on the time axis.
  void insertGap (std::size_t count);

  std::size_t available (int channel) const;
  std::size_t read (int channel, float * out, std::size_t max_count);

  // Zero offsets that cover [span_lo_hz, span_hi_hz] (relative to the IQ
  // centre) so that any signal up to overlap_hz wide lies wholly inside the
  // flat passband of at least one channel. The last channel is moved down so
  // that it ends at span_hi_hz.
  static std::vector<double> planZeroOffsets (double span_lo_hz,
                                              double span_hi_hz,
                                              double flat_lo_hz,
                                              double flat_hi_hz,
                                              double overlap_hz);

private:
  class Fft;
  using cd = std::complex<double>;

  struct Channel
  {
    long bin_offset;
    double requested_hz;                // exact zero offset asked for
    std::vector<double> mask;           // block_bins / 2 + 1 entries
    std::deque<float> out;
  };

  void process_blocks ();

  std::string error_;
  Config config_;
  int decimation_ {0};
  std::size_t block_ {0};               // input samples per FFT block
  std::size_t overlap_ {0};             // input samples discarded per block
  std::size_t hop_ {0};
  std::shared_ptr<Fft> fft_in_;
  std::shared_ptr<Fft> fft_out_;
  std::vector<Channel> channels_;
  std::vector<std::complex<float>> input_;
  long long input_first_ {0};           // absolute index of input_[0]
  long long next_block_ {0};
};

#endif
