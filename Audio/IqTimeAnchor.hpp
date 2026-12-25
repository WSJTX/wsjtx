// -*- Mode: C++ -*-
#ifndef IQ_TIME_ANCHOR_HPP__
#define IQ_TIME_ANCHOR_HPP__

#include <deque>

// Maps a gap-free IQ sample timeline to UTC from the (stream time, host time)
// pairs that accompany the stream.
//
// Each read gives the elapsed stream time of its first sample (sample index
// over the sample rate, counting lost samples the stream already reported)
// and the host time it was stamped with. Host stamps are late by the network
// and scheduling delay, never early, so the UTC of stream time zero is the
// smallest (host - elapsed) seen recently.
class IqTimeAnchor
{
public:
  // window_s: how long a reading stays in the minimum.
  // reject_s: readings further than this from the accepted ones are ignored,
  //   unless reseed_after of them in a row agree with each other over at least
  //   reseed_span_s of stream time (a step of the host clock, or a first
  //   reading that was far too late). A backlog that a stalled reader drains
  //   much faster than real time also gives readings that agree within
  //   reject_s, but their offset changes by about a second per stream second,
  //   so they do not span that long. A slow drain (under about 1.7 times real
  //   time) can.
  explicit IqTimeAnchor (double window_s = 40.0, double reject_s = 2.0, int reseed_after = 20,
                         double reseed_span_s = 5.0)
    : window_s_ {window_s}
    , reject_s_ {reject_s}
    , reseed_after_ {reseed_after}
    , reseed_span_s_ {reseed_span_s}
  {
  }

  void reset ();

  // Returns false when the reading was ignored as implausible.
  bool addRead (double elapsed_s, double host_utc_s);

  bool valid () const {return have_first_ && !window_.empty ();}

  // UTC of stream time zero. Only meaningful when valid().
  double utcOfStreamZero () const {return zero_utc_;}

  double utcOfElapsed (double elapsed_s) const {return zero_utc_ + elapsed_s;}
  double elapsedAtUtc (double utc) const {return utc - zero_utc_;}

private:
  struct Reading
  {
    double elapsed;
    double offset;
  };

  double window_s_;
  double reject_s_;
  int reseed_after_;
  double reseed_span_s_;
  int rejected_ {0};                  // readings in a row that were ignored
  double rejected_offset_ {0.0};      // offset of the first of them
  double rejected_elapsed_ {0.0};     // stream time of the first of them
  bool have_first_ {false};
  double first_offset_ {0.0};
  double zero_utc_ {0.0};
  std::deque<Reading> window_;
};

#endif
