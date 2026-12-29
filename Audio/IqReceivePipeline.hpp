// -*- Mode: C++ -*-
#ifndef IQ_RECEIVE_PIPELINE_HPP__
#define IQ_RECEIVE_PIPELINE_HPP__

#include <complex>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>

#include "Audio/IqChannelizer.hpp"
#include "Audio/IqTimeAnchor.hpp"

// Turns the reads of one IQ stream into the 12 kHz mono audio a decoder
// expects, with every output sample tied to UTC.
//
// The audio is the dial frequency down-converted to 0 Hz, upper sideband
// (a signal at dial + f appears at f). The IQ center comes with each read and
// may move; the channel follows it. When the dial lies too far from the
// centre for the channel to fit, the output is silence until it fits again.
//
// Output sample q is the audio at stream time q / 12000 s. Samples the
// source lost are filled with zeros so that stays true.
class IqReceivePipeline
{
public:
  static constexpr int output_rate_hz {IqChannelizer::output_rate_hz};

  struct Read
  {
    std::uint64_t sample_index {0};   // stream index of the first sample
    bool time_valid {false};
    double host_utc_s {0.0};          // stamp of the first sample
    double centre_hz {0.0};           // RF frequency at baseband DC
    bool own_tx {false};              // taken during, or just after, a transmission of ours
  };

  // usable_fraction and flat_hi_hz are those of IqChannelizer::Config.
  explicit IqReceivePipeline (int input_rate_hz = 96000, double usable_fraction = 0.42,
                              double flat_hi_hz = 5800.0);

  bool valid () const {return valid_;}

  // Dial frequency (RF Hz). May change at any time.
  void setDialHz (double dial_hz);

  void push (std::complex<float> const * iq, std::size_t count, Read const&);

  // Output audio not yet taken.
  std::size_t available () const {return out_.size ();}

  // Removes up to max samples; *first_index receives the output index of
  // out[0] (counted from the first stream sample).
  std::size_t take (float * out, std::size_t max, long long * first_index);

  // False while the dial is outside what the stream covers; the audio is
  // silent then.
  bool inRange () const {return in_range_;}

  bool anchorValid () const {return anchor_.valid ();}
  // UTC of a stream sample index, from the anchor; only meaningful when anchorValid ().
  double utcOfSampleIndex (std::uint64_t sample_index) const
  {
    return anchor_.utcOfElapsed (static_cast<double> (sample_index - first_index_) / rate_);
  }
  double utcOfOutputIndex (long long q) const
  {
    return anchor_.utcOfElapsed (static_cast<double> (q) / output_rate_hz);
  }

  // Samples that were filled with zeros for source loss (stream samples).
  std::uint64_t lostInputSamples () const {return lost_;}

  // IQ center of the last read, 0 before the first.
  double centreHz () const {return centre_hz_;}

private:
  void apply_offset ();

  int rate_;
  bool valid_ {false};
  double dial_hz_ {0.0};
  double centre_hz_ {0.0};
  bool started_ {false};
  bool in_range_ {true};
  std::uint64_t first_index_ {0};
  std::uint64_t expected_ {0};
  std::uint64_t lost_ {0};
  long long out_first_ {0};             // output index of out_.front ()
  std::unique_ptr<IqChannelizer> chan_;
  IqTimeAnchor anchor_;
  std::deque<float> out_;
};

#endif
