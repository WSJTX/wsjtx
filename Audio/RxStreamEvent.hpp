// -*- Mode: C++ -*-
#ifndef AUDIO_RX_STREAM_EVENT_HPP__
#define AUDIO_RX_STREAM_EVENT_HPP__

#include <QString>
#include <QtGlobal>

#include "Audio/AudioInputBlockTiming.hpp"
#include "Audio/AudioStreamDescriptor.hpp"

enum class RxStreamReason
{
  Started,
  MonitorStopped,
  SourceChanged,
  ModeChanged,
  InputError,
  Overrun,
  Transmission,
  FrequencyChanged,
  Replay
};

enum class RxStreamGapPolicy
{
  // Keep one continuous sample timeline across counted gaps (resampler
  // advanceGap, FIR ring-out, and an explicit O(1) RxGapEvent).
  PreserveTimeline,
  // Flush pending resampler/FIR lookahead into the active session, end it
  // with Overrun, rebase arrival clock discipline, and reset FIR state.
  BreakSession
};

struct RxStreamRecoveryPolicy
{
  enum class Mode
  {
    // Period-agnostic default: resume on the first locally-drained clean block.
    Immediate,
    // Transitional Stage 1 policy for legacy timed UTC framing before Stage 2
    // RxSampleRing decouples live period rollover from ingest quarantine.
    UtcBoundary
  };

  Mode mode {Mode::Immediate};
  qint64 periodMs {0};
};

struct RxTimingAnchor
{
  qint64 sampleIndex {0};
  qint64 utcMs {0};
  qint64 monotonicNs {0};
  AudioStreamDescriptor::TimingEvidence timingEvidence {
    AudioStreamDescriptor::TimingEvidence::Unavailable};
  bool estimatedTiming {false};
  bool positioned {false};
  // True when arrivalUtcMs > 0 or the stream descriptor is CaptureTimeAnchored.
  bool hasSubPeriodArrival {false};
  // Reserved for StationProfile / AudioStreamDescriptor endpoint RX latency.
  qint32 rxLatencyMs {0};
};

struct RxSessionBegin
{
  quint32 receiverId {0};
  quint64 sessionId {0};
  quint64 contextToken {0};
  RxTimingAnchor anchor;
  RxStreamReason reason {RxStreamReason::Started};
};

struct RxSamplesView
{
  quint32 receiverId {0};
  quint64 sessionId {0};
  quint64 contextToken {0};
  qint64 firstSample {0};
  qint16 const * samples {nullptr};
  int count {0};
  qint64 chunkUtcMs {0};
  bool positioned {false};
};

struct RxGapEvent
{
  quint32 receiverId {0};
  quint64 sessionId {0};
  quint64 contextToken {0};
  qint64 firstSample {0};
  quint64 omittedSamples12k {0};
  quint64 sourceOmittedFrames {0};
  qint64 postGapUtcMs {0};
};

struct RxDiscontinuityEvent
{
  quint32 receiverId {0};
  quint64 sessionId {0};
  quint64 contextToken {0};
  qint64 endSample {0};
  RxStreamReason reason {RxStreamReason::InputError};
  bool sealActive {false};
};

struct RxSessionEnd
{
  quint32 receiverId {0};
  quint64 sessionId {0};
  quint64 contextToken {0};
  qint64 endSample {0};
  RxStreamReason reason {RxStreamReason::MonitorStopped};
};

class RxStreamSink
{
public:
  virtual ~RxStreamSink () = default;
  virtual void onSessionBegin (RxSessionBegin const&) {}
  virtual void onSamples (RxSamplesView const&) {}
  virtual void onGap (RxGapEvent const&) {}
  virtual void onDiscontinuity (RxDiscontinuityEvent const&) {}
  virtual void onSessionEnd (RxSessionEnd const&) {}
  virtual void onTimingStatus (QString const&) {}
  virtual void onTimingStatistics (AudioInputTimingStatistics const&) {}
};

#endif
