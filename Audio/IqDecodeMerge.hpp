// -*- Mode: C++ -*-
#ifndef IQ_DECODE_MERGE_HPP__
#define IQ_DECODE_MERGE_HPP__

#include <string>
#include <vector>

// Decodes from the several overlapping channels of one IQ stream, reduced to
// one entry per transmitted signal.
struct IqChannelDecode
{
  int channel {0};
  double rf_offset_hz {0.0};   // signal frequency, from the same reference as the channels' zero offsets
  double dt {0.0};
  int snr {0};
  std::string message;
};

// Frequency of a signal heard at audio_hz in a channel whose audio 0 Hz sits at
// zero_offset_hz (both from the same reference).
inline double iqRfOffsetHz (double zero_offset_hz, double audio_hz)
{
  return zero_offset_hz + audio_hz;
}

// A signal in the overlap of two channels is decoded by both. Two decodes are
// the same signal when their messages are equal (whitespace ignored) and their
// frequencies differ by less than tolerance_hz. The one with the higher SNR is
// kept (the lower channel number on a tie); order of the kept entries follows
// the input. A trailing " OOO" (JT65's inverted-sync mark) is ignored when two
// messages are compared; the merged line carries it when any copy had it.
// Otherwise different messages are never merged, so two stations that happen
// to send the same text on different frequencies both stay.
std::vector<IqChannelDecode> mergeChannelDecodes (std::vector<IqChannelDecode> const&,
                                                  double tolerance_hz = 10.0);

#endif
