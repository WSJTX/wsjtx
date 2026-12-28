// -*- Mode: C++ -*-
#ifndef HAMLIB_IQ_RECEIVER_HPP__
#define HAMLIB_IQ_RECEIVER_HPP__

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "Audio/IqSpectrum.hpp"
#include "ReceiveAudio.hpp"
#include "wsjtx_config.h"

// Receives the IQ stream of a rig opened through Hamlib and turns it into
// UTC-aligned receive-audio blocks (see IqReceivePipeline, IqReceiveWriter).
//
// start() and stop() are called from the thread that owns the rig. A reader
// thread started by start() reads the stream; the Hamlib stream calls are
// safe to make from it while the owner uses the rig. Sinks are called on the
// reader thread.
//
// Without Hamlib stream support at build time (HAVE_HAMLIB_IQ_API) the class
// is still present and start() reports that.
class HamlibIqReceiver
{
public:
  enum class Event
  {
    OutOfRange,       // the dial lies outside the stream; the audio is silent
    NoUtcTime,        // the stream has no usable UTC stamps; no periods can be cut
    StreamStopped,    // reading failed; detail names the reason
    NoData,           // the stream is open but nothing arrives; detail is for how long, e.g. "5 s"
    DataResumed,      // it arrives again after NoData
    SamplesLost       // the stream had a hole; detail is its length, e.g. "850 ms"
  };

  using BlockSink = std::function<void (std::vector<ReceiveAudio>)>;

  // Wideband spectrum rows of the whole stream at three resolutions (5.9,
  // 2.9 and 0.49 Hz bins; see IqWaterfall); called on the reader thread.
  using SpectrumSink = std::function<void (IqSpectrumRow)>;

  // Called when a condition begins and again every 30 s while it lasts.
  using EventSink = std::function<void (Event, std::string const& detail)>;

  struct Status
  {
    bool running {false};
    bool in_range {true};
    bool time_ok {false};
    std::uint64_t lost_samples {0};
    double centre_hz {0.0};
  };

  HamlibIqReceiver (BlockSink blocks, EventSink events);
  ~HamlibIqReceiver ();

  HamlibIqReceiver (HamlibIqReceiver const&) = delete;
  HamlibIqReceiver& operator= (HamlibIqReceiver const&) = delete;

  static bool supported ();

  // Before start (). How long nothing may arrive before NoData is reported.
  void setNoDataLimit (double seconds) {no_data_limit_s_ = seconds;}

  // Before start ().
  void setSpectrumSink (SpectrumSink sink) {spectrum_ = std::move (sink);}

  // rig is a Hamlib RIG *. Returns false and sets error when the stream
  // cannot be opened.
  bool start (void * rig, int sample_rate_hz, std::string * error);
  void stop ();
  bool running () const {return running_;}
  int rateHz () const {return rate_;}

  // Any thread.
  void setDialHz (double dial_hz) {dial_hz_ = dial_hz;}
  double dialHz () const {return dial_hz_;}
  void setPeriod (double seconds) {period_s_ = seconds;}
  void setBlockFrames (int frames) {block_frames_ = frames;}
  void setGainDb (double db) {gain_db_ = db;}
  void restartPeriod () {restart_ = true;}
  // While we transmit a silent stream is not reported and the receive level is not adjusted.
  void setKeyed (bool keyed) {keyed_ = keyed;}

  Status status () const;

private:
  void run ();

  BlockSink blocks_;
  EventSink events_;
  SpectrumSink spectrum_;
#if HAVE_HAMLIB_IQ_API
  void * rig_ {nullptr};
  void * stream_ {nullptr};
#endif
  int rate_ {96000};
  std::thread thread_;
  std::atomic<bool> running_ {false};
  std::atomic<bool> stop_ {false};
  std::atomic<double> dial_hz_ {0.0};
  std::atomic<double> period_s_ {15.0};
  std::atomic<int> block_frames_ {3456};
  std::atomic<double> gain_db_ {0.0};
  std::atomic<bool> restart_ {false};
  std::atomic<bool> keyed_ {false};
  double no_data_limit_s_ {5.0};
  std::atomic<bool> in_range_ {true};
  std::atomic<bool> time_ok_ {false};
  std::atomic<std::uint64_t> lost_ {0};
  std::atomic<double> centre_hz_ {0.0};
};

#endif
