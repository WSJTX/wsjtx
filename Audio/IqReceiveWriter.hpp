// -*- Mode: C++ -*-
#ifndef IQ_RECEIVE_WRITER_HPP__
#define IQ_RECEIVE_WRITER_HPP__

#include <cmath>
#include <vector>

#include <QMutex>

#include "Audio/IqReceivePipeline.hpp"
#include "ReceiveAudio.hpp"

// Cuts the audio of an IqReceivePipeline into T-second periods that begin
// exactly on UTC multiples of T, and hands them to the decoder side as
// ReceiveAudio blocks: contiguous, starting at frame 0 of each period, with a
// new epoch per period, as ReceiveAudioConsumer requires.
//
// Audio from a period that was already under way when output began is
// skipped; the first period delivered starts on its boundary. Output is
// scaled to a steady level by a slow gain control, because decoders expect
// audio-level samples and the stream is floating point.
//
// The producer's state is shared with the consumer on the decoder side, which reads it under
// dec_data_mutex(). A caller on another thread passes that mutex to process() so the state
// is written under it, as the TCI path does.
class IqReceiveWriter
{
public:
  IqReceiveWriter () = default;

  void setPeriod (double seconds);
  void setBlockFrames (int frames);
  void setGainDb (double db) {user_gain_ = std::pow (10.0, db / 20.0);}
  // Keeps the level estimate as it is: our own transmission is in the stream and would pull it down.
  void setLevelHeld (bool held) {level_held_ = held;}

  // Forget the period in progress. Output resumes at the next boundary.
  void reset ();

  // Takes everything the pipeline has ready and returns the blocks it
  // completes, in order.
  std::vector<ReceiveAudio> process (IqReceivePipeline&);

  // The same, with `guard` held while the blocks are made and released before they are returned.
  std::vector<ReceiveAudio> process (IqReceivePipeline&, QMutex& guard);

  bool inPeriod () const {return period_id_ >= 0 && frames_ < period_frames_;}

private:
  void start_period (long long id);
  void put (float sample, std::vector<ReceiveAudio>& blocks);

  ReceiveAudioProducer producer_;
  double period_ {15.0};
  int period_frames_ {15 * RX_SAMPLE_RATE};
  int block_ {3456};
  long long last_id_ {-1};              // period id of the previous sample
  long long period_id_ {-1};            // period being written, -1 for none
  int frames_ {0};
  bool seen_any_ {false};

  double user_gain_ {1.0};
  bool level_held_ {false};
  double power_ {0.0};                  // slow mean square of the input
  bool power_seeded_ {false};
};

#endif
