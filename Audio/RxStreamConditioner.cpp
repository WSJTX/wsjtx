#include "Audio/RxStreamConditioner.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QMutexLocker>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

extern "C" {
  void fil4_state_ (qint16 *, qint32 *, qint16 *, qint32 *, float *);
}

namespace
{
  constexpr qint32 fil4DownSampleFactor = 4;
  // fil4_state_ is a 49-tap FIR with 4:1 decimation; 52 zeros flush all taps.
  constexpr quint64 firFlushZeroFrames = 64;

  quint64 nextRxStreamSessionId () noexcept
  {
    static std::atomic<quint64> counter {0};
    return counter.fetch_add (1, std::memory_order_relaxed) + 1;
  }

  QString trStatus (char const * text)
  {
    return QCoreApplication::translate ("Detector", text);
  }
}

RxStreamConditioner::RxStreamConditioner (unsigned frameRate,
                                          unsigned downSampleFactor,
                                          quint32 receiverId)
  : receiverId_ {receiverId}
  , frameRate_ {frameRate}
  , downSampleFactor_ {downSampleFactor}
  , inputBuffer_ (max_block_size * std::max (4u, downSampleFactor), qint16 {0})
{
  (void) frameRate_;
  qRegisterMetaType<AudioInputTimingStatistics> ();
}

bool RxStreamConditioner::estimatedTiming () const noexcept
{
  return forceArrivalAnchor_
    || streamClock_.reference () != AudioStreamClock::Reference::CaptureAnchor;
}

qint64 RxStreamConditioner::peekUnpositionedTimestamp (qint64 wallUtcMs) const noexcept
{
  return streamClock_.timestamp (wallUtcMs);
}

AudioInputTimingStatistics RxStreamConditioner::timingStatistics () const
{
  QMutexLocker lock {&timingMutex_};
  return timingStatistics_;
}

std::size_t RxStreamConditioner::bytesPerFrameForChannel (AudioDevice::Channel channel) noexcept
{
  return sizeof (qint16) * (AudioDevice::Mono == channel ? 1u : 2u);
}

void RxStreamConditioner::deinterleave (char const * source, std::size_t numFrames,
                                        AudioDevice::Channel channel,
                                        qint16 * dest) noexcept
{
  auto const stride = AudioDevice::Mono == channel ? std::size_t {1} : std::size_t {2};
  auto const * begin = reinterpret_cast<qint16 const *> (source);
  auto const * end = begin + numFrames * stride;
  switch (channel)
    {
    case AudioDevice::Mono:
      std::copy (begin, end, dest);
      break;
    case AudioDevice::Right:
      for (auto const * i = begin; i != end; i += 2) *dest++ = *(i + 1);
      break;
    case AudioDevice::Both:
    case AudioDevice::Left:
      for (auto const * i = begin; i != end; i += 2) *dest++ = *i;
      break;
    }
}

RxTimingAnchor RxStreamConditioner::makePositionedAnchor (
  AudioInputBlockTiming const& timing) const noexcept
{
  RxTimingAnchor anchor;
  anchor.utcMs = sessionAnchorUtcMs_;
  anchor.monotonicNs = timing.arrivalMonotonicNs;
  anchor.timingEvidence = forceArrivalAnchor_
    ? AudioStreamDescriptor::TimingEvidence::PositionCountable
    : (streamClock_.reference () == AudioStreamClock::Reference::CaptureAnchor
         ? AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored
         : AudioStreamDescriptor::TimingEvidence::PositionCountable);
  anchor.estimatedTiming = estimatedTiming ();
  anchor.positioned = true;
  anchor.hasSubPeriodArrival = timing.arrivalUtcMs > 0
    || streamClock_.reference () == AudioStreamClock::Reference::CaptureAnchor;
  return anchor;
}

bool RxStreamConditioner::openSession (RxTimingAnchor const& anchor,
                                       RxStreamReason reason,
                                       RxStreamSink& sink)
{
  if (sessionActive_) return false;
  sessionId_ = nextRxStreamSessionId ();
  sessionNextSample_ = 0;
  sessionActive_ = true;
  RxSessionBegin event;
  event.receiverId = receiverId_;
  event.sessionId = sessionId_;
  event.contextToken = contextToken_;
  event.anchor = anchor;
  event.anchor.sampleIndex = 0;
  event.reason = reason;
  sink.onSessionBegin (event);
  return true;
}

void RxStreamConditioner::closeUnpositionedSession (RxStreamReason reason,
                                                    RxStreamSink& sink)
{
  if (!sessionActive_ || positionedStarted_) return;
  RxSessionEnd endEvent;
  endEvent.receiverId = receiverId_;
  endEvent.sessionId = sessionId_;
  endEvent.contextToken = contextToken_;
  endEvent.endSample = sessionNextSample_;
  endEvent.reason = reason;
  sessionActive_ = false;
  sessionNextSample_ = 0;
  sink.onSessionEnd (endEvent);
}

void RxStreamConditioner::discardPartialBuffer (RxStreamSink& sink,
                                                RxStreamReason reason)
{
  if (!inputBufferPos_) return;
  inputBufferPos_ = 0;
  closeUnpositionedSession (reason, sink);
}

void RxStreamConditioner::emitSamples (qint16 const * samples, int count,
                                       qint64 chunkUtcMs, bool positioned,
                                       RxStreamSink& sink)
{
  if (count <= 0) return;
  RxSamplesView view;
  view.receiverId = receiverId_;
  view.sessionId = sessionId_;
  view.contextToken = contextToken_;
  view.firstSample = sessionNextSample_;
  view.samples = samples;
  view.count = count;
  view.chunkUtcMs = chunkUtcMs;
  view.positioned = positioned;
  sessionNextSample_ += count;
  sink.onSamples (view);
}

void RxStreamConditioner::feedInterleaved (char const * data, std::size_t frames,
                                           AudioDevice::Channel channel,
                                           bool positioned,
                                           bool flushCompleteGroupsImmediately,
                                           qint64 chunkUtcMs,
                                           RxStreamSink& sink)
{
  auto const bytesPerFrame = bytesPerFrameForChannel (channel);
  auto const factor = std::max (1u, downSampleFactor_);
  auto const chunkInputCapacity = std::size_t (blockSize_) * factor;
  std::size_t offset = 0;
  while (offset < frames)
    {
      auto const room = chunkInputCapacity - inputBufferPos_;
      auto const take = std::min (room, frames - offset);
      deinterleave (data + offset * bytesPerFrame, take, channel,
                    inputBuffer_.data () + inputBufferPos_);
      inputBufferPos_ += static_cast<unsigned> (take);
      offset += take;

      if (inputBufferPos_ == chunkInputCapacity)
        {
          if (downSampleFactor_ > 1)
            {
              qint32 inputFrames = static_cast<qint32> (chunkInputCapacity);
              qint32 outputFrames = static_cast<qint32> (blockSize_);
              fil4_state_ (inputBuffer_.data (), &inputFrames,
                           decimatedScratch_.data (), &outputFrames,
                           downsampleState_.data ());
              emitSamples (decimatedScratch_.data (), outputFrames,
                           chunkUtcMs, positioned, sink);
            }
          else
            {
              emitSamples (inputBuffer_.data (), static_cast<int> (blockSize_),
                           chunkUtcMs, positioned, sink);
            }
          inputBufferPos_ = 0;
          if (positioned && !positionedStarted_) return;
        }
    }
  if (flushCompleteGroupsImmediately && inputBufferPos_ >= factor)
    flushDecimatorAligned (positioned, chunkUtcMs, sink);
}

void RxStreamConditioner::feedMono (qint16 const * samples, std::size_t frames,
                                    bool positioned,
                                    bool flushCompleteGroupsImmediately,
                                    qint64 chunkUtcMs, RxStreamSink& sink)
{
  if (!frames) return;
  feedInterleaved (reinterpret_cast<char const *> (samples), frames,
                   AudioDevice::Mono, positioned,
                   flushCompleteGroupsImmediately, chunkUtcMs, sink);
}

void RxStreamConditioner::flushDecimatorAligned (bool positioned,
                                                 qint64 chunkUtcMs,
                                                 RxStreamSink& sink)
{
  if (!inputBufferPos_) return;
  auto const factor = std::max (1u, downSampleFactor_);
  auto const alignedInput = inputBufferPos_ - inputBufferPos_ % factor;
  if (!alignedInput) return;
  auto const remainder = inputBufferPos_ - alignedInput;
  if (downSampleFactor_ > 1)
    {
      qint32 inFrames = static_cast<qint32> (alignedInput);
      qint32 outFrames = static_cast<qint32> (alignedInput / fil4DownSampleFactor);
      fil4_state_ (inputBuffer_.data (), &inFrames, decimatedScratch_.data (),
                   &outFrames, downsampleState_.data ());
      emitSamples (decimatedScratch_.data (), outFrames, chunkUtcMs,
                   positioned, sink);
    }
  else
    {
      emitSamples (inputBuffer_.data (), static_cast<int> (alignedInput),
                   chunkUtcMs, positioned, sink);
    }
  if (positioned && !positionedStarted_) return;
  if (remainder)
    std::memmove (inputBuffer_.data (), inputBuffer_.data () + alignedInput,
                  remainder * sizeof (qint16));
  inputBufferPos_ = remainder;
}

void RxStreamConditioner::flushAligned (bool positioned, qint64 chunkUtcMs,
                                        RxStreamSink& sink)
{
  flushDecimatorAligned (positioned, chunkUtcMs, sink);
  if (positioned && !positionedStarted_) return;
  if (inputBufferPos_)
    {
      inputBufferPos_ = 0;
      closeUnpositionedSession (RxStreamReason::SourceChanged, sink);
    }
}

void RxStreamConditioner::flushPaddedUpTo (qint64 maxOutputFrames,
                                           qint64 chunkUtcMs,
                                           RxStreamSink& sink)
{
  if (maxOutputFrames <= 0 || !inputBufferPos_) return;
  if (downSampleFactor_ <= 1)
    {
      auto const count = static_cast<int> (
        std::min<qint64> (inputBufferPos_, maxOutputFrames));
      bool const truncated = static_cast<qint64> (inputBufferPos_) > count;
      emitSamples (inputBuffer_.data (), count, chunkUtcMs, false, sink);
      inputBufferPos_ = 0;
      if (truncated) closeUnpositionedSession (RxStreamReason::SourceChanged, sink);
      return;
    }
  auto const blockFrames = std::size_t (blockSize_) * downSampleFactor_;
  if (inputBufferPos_ < blockFrames)
    std::fill (inputBuffer_.data () + inputBufferPos_,
               inputBuffer_.data () + blockFrames, qint16 {0});
  qint64 const maxInput = std::min<qint64> (
    static_cast<qint64> (blockFrames),
    maxOutputFrames * std::min<qint64> (downSampleFactor_, fil4DownSampleFactor));
  qint32 framesToProcess = static_cast<qint32> (
    maxInput - maxInput % fil4DownSampleFactor);
  bool const mismatch = framesToProcess != static_cast<qint32> (inputBufferPos_);
  if (framesToProcess > 0)
    {
      qint32 outputFrames = framesToProcess / fil4DownSampleFactor;
      fil4_state_ (inputBuffer_.data (), &framesToProcess,
                   decimatedScratch_.data (), &outputFrames,
                   downsampleState_.data ());
      emitSamples (decimatedScratch_.data (), outputFrames, chunkUtcMs,
                   false, sink);
    }
  inputBufferPos_ = 0;
  if (mismatch) closeUnpositionedSession (RxStreamReason::SourceChanged, sink);
}

bool RxStreamConditioner::advanceAnchorClock (quint64 frames) noexcept
{
  if (inputSampleRate_ <= 0) return false;
  auto const rate = quint64 (inputSampleRate_);
  auto const perMs = rate / 1000ULL;
  if (!perMs) return false;
  auto const seconds = frames / rate;
  auto const fraction = frames % rate + anchorClockRemainder_;
  if (seconds > quint64 (std::numeric_limits<qint64>::max () - sessionAnchorUtcMs_) / 1000ULL)
    return false;
  auto const milliseconds = seconds * 1000ULL + fraction / perMs;
  if (milliseconds > quint64 (std::numeric_limits<qint64>::max () - sessionAnchorUtcMs_))
    return false;
  sessionAnchorUtcMs_ += qint64 (milliseconds);
  anchorClockRemainder_ = static_cast<unsigned> (fraction % perMs);
  return true;
}

void RxStreamConditioner::noteTiming (quint64 omitted, quint64 discarded,
                                      quint64 skipped, bool discontinuity,
                                      bool recovery, RxStreamSink& sink)
{
  AudioInputTimingStatistics snapshot;
  {
    QMutexLocker lock {&timingMutex_};
    auto add = [] (quint64& value, quint64 count) {
      value += std::min (count, std::numeric_limits<quint64>::max () - value);
    };
    add (timingStatistics_.countedOmittedFrames, omitted);
    add (timingStatistics_.discardedFrames, discarded);
    add (timingStatistics_.skippedPeriods, skipped);
    add (timingStatistics_.discontinuities, discontinuity ? 1 : 0);
    add (timingStatistics_.estimatedRecoveries, recovery ? 1 : 0);
    snapshot = timingStatistics_;
  }
  if (omitted || discontinuity || recovery)
    sink.onTimingStatistics (snapshot);
}

void RxStreamConditioner::noteSkippedPeriods (quint64 skipped,
                                              RxStreamSink& sink)
{
  noteTiming (0, 0, skipped, false, false, sink);
}

void RxStreamConditioner::reportTimingStatus (QString const& message,
                                              RxStreamSink& sink)
{
  auto const stats = timingStatistics ();
  qInfo ().noquote () << message << "RX timing statistics:"
    << "omitted=" << stats.countedOmittedFrames
    << "discontinuities=" << stats.discontinuities
    << "discarded=" << stats.discardedFrames
    << "skipped-periods=" << stats.skippedPeriods
    << "estimated-recoveries=" << stats.estimatedRecoveries;
  sink.onTimingStatus (message);
}

void RxStreamConditioner::reportCatchup (QString const& reason, bool recovered,
                                         RxStreamSink& sink)
{
  AudioInputTimingStatistics stats;
  {
    QMutexLocker lock {&timingMutex_};
    auto& outcome = recovered ? timingStatistics_.catchupRecoveries
                              : timingStatistics_.catchupRejected;
    if (outcome != std::numeric_limits<quint64>::max ()) ++outcome;
    timingStatistics_.catchupLastReason = reason;
    timingStatistics_.catchupDurationNs = std::max<qint64> (0, pendingLastNs_ - pendingStartNs_);
    timingStatistics_.catchupResidualNs = qint64 (std::clamp (
      static_cast<long double> (inputClock_.phaseErrorMs ()) * 1.e6L,
      static_cast<long double> (std::numeric_limits<qint64>::min ()),
      static_cast<long double> (std::numeric_limits<qint64>::max ())));
    stats = timingStatistics_;
  }
  qInfo () << "Hamlib RX catch-up:" << reason
           << "observation_ms=" << stats.catchupDurationNs / 1000000
           << "residual_ms=" << stats.catchupResidualNs / 1000000.
           << "held_frames=" << pendingInputFrames_;
  sink.onTimingStatistics (stats);
}

void RxStreamConditioner::discardPendingInput (RxStreamSink& sink,
                                               QString const& reason)
{
  if (pendingInputFrames_) noteTiming (0, quint64 (pendingInputFrames_), 0, false, false, sink);
  if (pendingStartNs_) reportCatchup (reason, false, sink);
  clearPendingInput ();
  inputClock_.cancelCatchup ();
}

void RxStreamConditioner::clearPendingInput () noexcept
{
  pendingInput_.clear ();
  pendingInputFrames_ = 0;
  pendingSourceFrames_ = 0;
  pendingStartNs_ = pendingLastNs_ = 0;
}

void RxStreamConditioner::finishResampledPrefix (RxStreamSink& sink)
{
  if (!disciplinedInput_ || !positionedStarted_) return;
  auto const pending = std::max<long double> (0,
    std::ceil (inputResampler_.mappedEndFrames ()) - inputResampler_.outputFrames ());
  auto tail = inputResampler_.advanceGap (64, inputResampler_.step ());
  auto const count = std::min<quint64> (quint64 (pending), tail.prefix.size ());
  if (count)
    {
      bool const immediateFlush = gapPolicy_ == RxStreamGapPolicy::PreserveTimeline;
      feedMono (tail.prefix.data (), static_cast<std::size_t> (count), true,
                immediateFlush, sessionAnchorUtcMs_, sink);
      if (count <= std::numeric_limits<quint64>::max () - sessionInputFrames_)
        sessionInputFrames_ += count;
    }
  disciplinedInput_ = false;
  inputResampler_.reset ();
}

void RxStreamConditioner::resetPositionedState () noexcept
{
  positionedStarted_ = false;
  sessionActive_ = false;
  sessionNextSample_ = 0;
  sessionInputFrames_ = 0;
  anchorClockRemainder_ = 0;
  disciplinedInput_ = false;
  inputResampler_.reset ();
  recoveryBoundaryUtcMs_ = 0;
  inputBufferPos_ = 0;
  downsampleState_.fill (0);
}

void RxStreamConditioner::setRecoveryPolicy (RxStreamRecoveryPolicy policy,
                                             bool discardPending,
                                             bool inputBlocked,
                                             RxStreamSink& sink)
{
  if (discardPending)
    {
      if (!pendingInput_.isEmpty ())
        endSession (RxStreamReason::SourceChanged, inputBlocked, sink);
      discardPendingInput (sink);
    }
  recoveryPolicy_ = policy;
  recoveryBoundaryUtcMs_ = 0;
}

bool RxStreamConditioner::setBlockSize (unsigned n, bool inputBlocked,
                                       bool resetPositioned,
                                       RxStreamSink& sink)
{
  if (!n || n > max_block_size || n == blockSize_) return false;
  endSession (RxStreamReason::SourceChanged, inputBlocked, sink);
  recoveryBoundaryUtcMs_ = 0;
  bool const restarted = resetPositioned && positionedStarted_;
  if (restarted)
    {
      positionedStarted_ = false;
      sessionActive_ = false;
      sessionNextSample_ = 0;
      sessionInputFrames_ = 0;
      downsampleState_.fill (0);
      inputBufferPos_ = 0;
    }
  else if (!inputBlocked && sessionActive_ && inputBufferPos_)
    {
      // Flush complete buffered groups before changing chunk capacity so
      // mid-period block-size changes keep already-captured audio; at 48 kHz
      // any 0..3 residual samples remain < n * 4 with continuous FIR state.
      flushDecimatorAligned (positionedStarted_,
                             positionedStarted_ ? sessionAnchorUtcMs_ : 0,
                             sink);
    }
  else
    {
      discardPartialBuffer (sink, RxStreamReason::SourceChanged);
    }
  blockSize_ = n;
  return restarted;
}

void RxStreamConditioner::setContextToken (quint64 contextToken,
                                           bool inputBlocked,
                                           RxStreamSink& sink)
{
  if (contextToken == contextToken_) return;
  endSession (RxStreamReason::SourceChanged, inputBlocked, sink);
  recoveryBoundaryUtcMs_ = 0;
  contextToken_ = contextToken;
}

void RxStreamConditioner::setStreamDescriptor (AudioStreamDescriptor descriptor,
                                               bool inputBlocked,
                                               RxStreamSink& sink)
{
  endSession (RxStreamReason::SourceChanged, inputBlocked, sink);
  auto const previousFactor = downSampleFactor_;
  inputRateSupported_ = !descriptor.isValid () || descriptor.sample_rate_hz == 12000
    || descriptor.sample_rate_hz == 48000;
  if (descriptor.isValid ())
    {
      if (descriptor.sample_rate_hz == 12000) downSampleFactor_ = 1;
      else if (descriptor.sample_rate_hz == 48000) downSampleFactor_ = 4;
    }
  if (downSampleFactor_ != previousFactor) downsampleState_.fill (0);
  if (inputBuffer_.size () < max_block_size * std::max (4u, downSampleFactor_))
    inputBuffer_.assign (max_block_size * std::max (4u, downSampleFactor_), qint16 {0});
  streamClock_.setDescriptor (descriptor);
  disciplinedInput_ = false;
  inputResampler_.reset ();
  inputSampleRate_ = descriptor.sample_rate_hz;
  positionedStarted_ = false;
  sessionActive_ = false;
  sessionNextSample_ = 0;
  sessionInputFrames_ = 0;
  anchorClockRemainder_ = 0;
  quarantined_ = false;
  forceArrivalAnchor_ = false;
  recoveryBoundaryUtcMs_ = 0;
  inputBufferPos_ = 0;
  {
    QMutexLocker lock {&timingMutex_};
    timingStatistics_ = {};
  }
}

void RxStreamConditioner::finishInput (RxStreamReason stopReason,
                                       bool inputBlocked,
                                       RxStreamSink& sink)
{
  discardPendingInput (sink, QStringLiteral ("input stopped"));
  bool const wasDisciplined = disciplinedInput_;
  if (disciplinedInput_) finishResampledPrefix (sink);
  endSession (stopReason, inputBlocked, sink);
  if (wasDisciplined)
    {
      positionedStarted_ = false;
      sessionActive_ = false;
      sessionInputFrames_ = 0;
    }
}

void RxStreamConditioner::inputInterrupted (bool inputBlocked,
                                            RxStreamSink& sink)
{
  endSession (RxStreamReason::InputError, inputBlocked, sink);
}

void RxStreamConditioner::endSession (RxStreamReason reason, bool inputBlocked,
                                      RxStreamSink& sink)
{
  bool const hadPending = !pendingInput_.isEmpty ();
  if (hadPending && !inputBlocked)
    {
      finishResampledPrefix (sink);
      if (gapPolicy_ == RxStreamGapPolicy::PreserveTimeline)
        {
          flushDecimatorAligned (true, sessionAnchorUtcMs_, sink);
          RxDiscontinuityEvent disc;
          disc.receiverId = receiverId_;
          disc.sessionId = sessionId_;
          disc.contextToken = contextToken_;
          disc.endSample = sessionNextSample_;
          disc.reason = reason;
          disc.sealActive = true;
          sink.onDiscontinuity (disc);
        }
    }
  discardPendingInput (sink);
  if (gapPolicy_ != RxStreamGapPolicy::BreakSession)
    {
      if (hadPending)
        {
          positionedStarted_ = false;
          sessionActive_ = false;
          sessionNextSample_ = 0;
          sessionInputFrames_ = 0;
          disciplinedInput_ = false;
          inputResampler_.reset ();
          forceArrivalAnchor_ = true;
          inputBufferPos_ = 0;
          downsampleState_.fill (0);
        }
      return;
    }

  bool const wasDisciplined = disciplinedInput_;
  auto const segmentEnd = std::ceil (inputResampler_.mappedEndFrames ());
  if (wasDisciplined && !inputBlocked) finishResampledPrefix (sink);
  bool const wasActive = sessionActive_;
  if (wasActive && inputBufferPos_)
    flushDecimatorAligned (positionedStarted_, sessionAnchorUtcMs_, sink);
  if (wasActive)
    {
      RxSessionEnd endEvent;
      endEvent.receiverId = receiverId_;
      endEvent.sessionId = sessionId_;
      endEvent.contextToken = contextToken_;
      endEvent.endSample = sessionNextSample_;
      endEvent.reason = reason;
      sessionActive_ = false;
      sink.onSessionEnd (endEvent);
    }
  if (wasActive && positionedStarted_ && inputSampleRate_ > 0)
    {
      advanceAnchorClock (sessionInputFrames_);
      sessionInputFrames_ = 0;
    }
  if (wasDisciplined)
    {
      inputClock_.rebase (segmentEnd);
      disciplinedInput_ = !inputBlocked;
      if (!disciplinedInput_) positionedStarted_ = false;
      inputResampler_.reset ();
    }
  inputBufferPos_ = 0;
  downsampleState_.fill (0);
  if (hadPending)
    {
      positionedStarted_ = false;
      sessionActive_ = false;
      sessionNextSample_ = 0;
      sessionInputFrames_ = 0;
      disciplinedInput_ = false;
      inputResampler_.reset ();
      forceArrivalAnchor_ = true;
    }
}

void RxStreamConditioner::reset (bool inputBlocked, RxStreamSink& sink)
{
  endSession (RxStreamReason::SourceChanged, inputBlocked, sink);
  disciplinedInput_ = false;
  inputResampler_.reset ();
  positionedStarted_ = false;
  sessionActive_ = false;
  sessionNextSample_ = 0;
  sessionInputFrames_ = 0;
  anchorClockRemainder_ = 0;
  quarantined_ = false;
  recoveryBoundaryUtcMs_ = 0;
  inputBufferPos_ = 0;
}

bool RxStreamConditioner::emitTimelineGap (quint64 postResamplerFrames,
                                           quint64 sourceOmittedFrames,
                                           RxStreamSink& sink)
{
  if (!postResamplerFrames) return true;
  if (postResamplerFrames > std::numeric_limits<quint64>::max () - sessionInputFrames_)
    return false;

  if (downSampleFactor_ <= 1)
    {
      if (inputBufferPos_)
        {
          flushDecimatorAligned (true, sessionAnchorUtcMs_, sink);
          if (!positionedStarted_) return true;
        }
      sessionInputFrames_ += postResamplerFrames;
      RxGapEvent gap;
      gap.receiverId = receiverId_;
      gap.sessionId = sessionId_;
      gap.contextToken = contextToken_;
      gap.firstSample = sessionNextSample_;
      gap.omittedSamples12k = postResamplerFrames;
      gap.sourceOmittedFrames = sourceOmittedFrames;
      if (inputSampleRate_ > 0)
        {
          auto const rate = quint64 (inputSampleRate_);
          auto const wholeSec = sessionInputFrames_ / rate;
          auto const rem = sessionInputFrames_ % rate;
          if (wholeSec <= quint64 (std::numeric_limits<qint64>::max () - sessionAnchorUtcMs_) / 1000ULL)
            gap.postGapUtcMs = sessionAnchorUtcMs_
              + qint64 (wholeSec * 1000ULL + rem / (rate / 1000ULL));
        }
      sessionNextSample_ += qint64 (std::min<quint64> (
        postResamplerFrames,
        quint64 (std::numeric_limits<qint64>::max () - sessionNextSample_)));
      sink.onGap (gap);
      return true;
    }

  // Downsampled stream (48 -> 12 kHz): first flush any complete 4-sample groups
  // currently buffered, then ring out the 49-tap FIR with up to firFlushZeroFrames
  // zeros so filter state is guaranteed zero before an O(1) silent interior gap.
  flushDecimatorAligned (true, sessionAnchorUtcMs_, sink);
  if (!positionedStarted_) return true;
  quint64 remaining = postResamplerFrames;
  auto const residual = quint64 (inputBufferPos_); // 0..3 input samples
  // Choose an edge length >= 52 zeros such that (residual + edge) % 4 == 0.
  quint64 const targetEdge = firFlushZeroFrames + (fil4DownSampleFactor - residual) % fil4DownSampleFactor;
  quint64 const edgeZeros = std::min (remaining, targetEdge);
  if (edgeZeros)
    {
      std::array<qint16, 128> zeros {};
      feedMono (zeros.data (), static_cast<std::size_t> (edgeZeros), true,
                true, sessionAnchorUtcMs_, sink);
      if (!positionedStarted_) return true;
      remaining -= edgeZeros;
      sessionInputFrames_ += edgeZeros;
    }
  if (remaining)
    {
      // All 49 FIR taps are now identically zero and inputBufferPos_ == 0.
      downsampleState_.fill (0);
      auto const omitted12k = remaining / fil4DownSampleFactor;
      auto const trailingRemainder = static_cast<unsigned> (remaining % fil4DownSampleFactor);
      sessionInputFrames_ += remaining;
      if (omitted12k)
        {
          RxGapEvent gap;
          gap.receiverId = receiverId_;
          gap.sessionId = sessionId_;
          gap.contextToken = contextToken_;
          gap.firstSample = sessionNextSample_;
          gap.omittedSamples12k = omitted12k;
          gap.sourceOmittedFrames = sourceOmittedFrames;
          if (inputSampleRate_ > 0)
            {
              auto const rate = quint64 (inputSampleRate_);
              auto const wholeSec = sessionInputFrames_ / rate;
              auto const rem = sessionInputFrames_ % rate;
              if (wholeSec <= quint64 (std::numeric_limits<qint64>::max () - sessionAnchorUtcMs_) / 1000ULL)
                gap.postGapUtcMs = sessionAnchorUtcMs_
                  + qint64 (wholeSec * 1000ULL + rem / (rate / 1000ULL));
            }
          sessionNextSample_ += qint64 (std::min<quint64> (
            omitted12k,
            quint64 (std::numeric_limits<qint64>::max () - sessionNextSample_)));
          sink.onGap (gap);
          if (!positionedStarted_) return true;
        }
      if (trailingRemainder)
        {
          std::fill_n (inputBuffer_.data (), trailingRemainder, qint16 {0});
          inputBufferPos_ = trailingRemainder;
        }
    }
  return true;
}

qint64 RxStreamConditioner::processUnpositionedBlock (char const * data,
                                                      qint64 size,
                                                      AudioDevice::Channel channel,
                                                      qint64 wallUtcMs,
                                                      bool inputBlocked,
                                                      RxStreamSink& sink)
{
  if (!inputRateSupported_ || size < 0) return -1;
  auto const bytesPerFrame = static_cast<qint64> (bytesPerFrameForChannel (channel));
  Q_ASSERT (!(size % bytesPerFrame));
  qint64 const framesReceived = size / bytesPerFrame;
  qint64 const nowMs = streamClock_.timestamp (wallUtcMs);
  // Advance capture-anchored clocks even while disk replay blocks live writes.
  streamClock_.advance (framesReceived);

  if (inputBlocked)
    {
      endSession (RxStreamReason::Replay, true, sink);
      closeUnpositionedSession (RxStreamReason::Replay, sink);
      inputBufferPos_ = 0;
      return size;
    }

  if (!sessionActive_)
    {
      RxTimingAnchor anchor;
      anchor.utcMs = nowMs;
      anchor.timingEvidence = streamClock_.reference () == AudioStreamClock::Reference::CaptureAnchor
        ? AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored
        : AudioStreamDescriptor::TimingEvidence::PositionCountable;
      anchor.estimatedTiming = estimatedTiming ();
      anchor.positioned = false;
      anchor.hasSubPeriodArrival =
        streamClock_.reference () == AudioStreamClock::Reference::CaptureAnchor;
      openSession (anchor, RxStreamReason::Started, sink);
    }

  feedInterleaved (data, static_cast<std::size_t> (framesReceived), channel,
                   false, false, nowMs, sink);
  return size;
}

qint64 RxStreamConditioner::processInputBlock (char const * data, qint64 size,
                                               AudioDevice::Channel channel,
                                               AudioInputBlockTiming const& timing,
                                               qint64 wallUtcMs,
                                               bool inputBlocked,
                                               RxStreamSink& sink)
{
  auto const bytesPerFrame = static_cast<qint64> (bytesPerFrameForChannel (channel));
  if (!inputRateSupported_ || inputSampleRate_ <= 0 || size < 0
      || size % bytesPerFrame) return -1;
  if (inputBlocked)
    {
      discardPendingInput (sink, QStringLiteral ("disk replay"));
      endSession (RxStreamReason::Replay, true, sink);
      resetPositionedState ();
      if (!timing.unplaceable) return size;
    }
  if (recoveryPolicy_.mode == RxStreamRecoveryPolicy::Mode::UtcBoundary
      && recoveryPolicy_.periodMs <= 0)
    return -1;

  auto const arrival = timing.arrivalUtcMs > 0 ? timing.arrivalUtcMs : wallUtcMs;
  qint64 const inputFrames = size / bytesPerFrame;
  bool const discipline = timing.arrivalMonotonicNs > 0 && estimatedTiming ();
  if (discipline && bytesPerFrame != static_cast<qint64> (sizeof (qint16)))
    return -1;
  auto const firstArrival = arrival - (discipline ? inputFrames * 1000 / inputSampleRate_ : 0);
  auto const inputStep = inputClock_.step ();
  bool unplaceable = timing.unplaceable;
  QString rejectionReason = QStringLiteral ("invalid timing metadata");
  if (pendingStartNs_)
    pendingLastNs_ = std::max (pendingLastNs_, timing.arrivalMonotonicNs);

  // Period-free impossible counted jump check on the continuous session timeline.
  if (!unplaceable && positionedStarted_ && !quarantined_
      && gapPolicy_ == RxStreamGapPolicy::PreserveTimeline)
    {
      auto const rate = quint64 (inputSampleRate_);
      auto const perMs = rate / 1000ULL;
      if (!perMs || timing.omittedFrames > std::numeric_limits<quint64>::max () - sessionInputFrames_)
        unplaceable = true;
      else
        {
          auto const totalFrames = sessionInputFrames_ + timing.omittedFrames;
          auto const wholeSec = totalFrames / rate;
          auto const remFrames = totalFrames % rate;
          auto const maxSec = quint64 (std::numeric_limits<qint64>::max () - sessionAnchorUtcMs_) / 1000ULL;
          if (wholeSec > maxSec)
            unplaceable = true;
          else
            {
              auto const deltaMs = wholeSec * 1000ULL + (remFrames + anchorClockRemainder_) / perMs;
              if (deltaMs > quint64 (std::numeric_limits<qint64>::max () - sessionAnchorUtcMs_))
                unplaceable = true;
              else if (timing.arrivalUtcMs > 0 && timing.omittedFrames)
                {
                  auto const firstUtc = sessionAnchorUtcMs_ + qint64 (deltaMs);
                  long double aheadMs = static_cast<long double> (firstUtc) - arrival;
                  if (disciplinedInput_)
                    aheadMs += (inputResampler_.mappedEndFrames () - inputResampler_.outputFrames ()
                      + static_cast<long double> (timing.omittedFrames) * (1.L / inputStep - 1.L))
                      * 1000 / inputSampleRate_;
                  // Reject impossible counted jumps without imposing a packet-size jitter limit.
                  unplaceable = aheadMs > AudioInputClock::maximumPhaseErrorNs / 1000000;
                }
            }
        }
    }

  if (!unplaceable && positionedStarted_ && !quarantined_ && disciplinedInput_)
    {
      auto const end = inputResampler_.mappedEndFrames ()
        + (pendingSourceFrames_ + timing.omittedFrames + inputFrames) / inputStep;
      unplaceable = !discipline || !inputClock_.observe (timing.arrivalMonotonicNs, end,
        timing.locallyDrained, timing.omittedFrames != 0, timing.deliveryInterrupted);
      if (unplaceable)
        {
          if (inputClock_.catchupElapsedMs () >= AudioInputClock::maximumCatchupNs / 1000000)
            rejectionReason = QStringLiteral ("timing unresolved within observation budget");
          qWarning () << "Hamlib RX timing rejected: phase_error_ms=" << inputClock_.phaseErrorMs ()
                      << "catchup_elapsed_ms=" << inputClock_.catchupElapsedMs ()
                      << "held_frames=" << pendingInputFrames_;
        }
      if (!unplaceable && inputClock_.step () != inputStep)
        {
          AudioInputTimingStatistics stats;
          {
            QMutexLocker lock {&timingMutex_};
            if (timingStatistics_.clockCorrections != std::numeric_limits<quint64>::max ())
              ++timingStatistics_.clockCorrections;
            timingStatistics_.clockCorrectionPpm = (inputClock_.step () - 1.) * 1.e6;
            stats = timingStatistics_;
          }
          sink.onTimingStatistics (stats);
        }
    }

  if (!unplaceable && !positionedStarted_ && !quarantined_
      && discipline && !timing.locallyDrained)
    {
      noteTiming (0, quint64 (inputFrames), 0, false, false, sink);
      return size;
    }

  if (!unplaceable && inputClock_.catchingUp () && disciplinedInput_ && !quarantined_)
    {
      if (!pendingStartNs_)
        {
          pendingStartNs_ = pendingLastNs_ = timing.arrivalMonotonicNs;
          QMutexLocker lock {&timingMutex_};
          if (timingStatistics_.catchupAttempts != std::numeric_limits<quint64>::max ())
            ++timingStatistics_.catchupAttempts;
        }
      auto const maximumFrames = qint64 (inputSampleRate_)
        * (AudioInputClock::maximumCatchupNs / 1000000000);
      if (inputFrames > maximumFrames - pendingInputFrames_ || pendingInput_.size () >= 1024)
        {
          qWarning () << "Hamlib RX catch-up buffer exhausted: held_frames=" << pendingInputFrames_
                      << "incoming_frames=" << inputFrames
                      << "catchup_elapsed_ms=" << inputClock_.catchupElapsedMs ();
          unplaceable = true;
          rejectionReason = QStringLiteral ("holding capacity exhausted");
        }
      else
        {
          if (pendingInput_.isEmpty ())
            reportTimingStatus (trStatus ("Receive delayed; waiting for audio to catch up."), sink);
          pendingInput_.append ({QByteArray {data, int (size)}, timing, channel});
          pendingInputFrames_ += inputFrames;
          pendingSourceFrames_ += static_cast<long double> (timing.omittedFrames) + inputFrames;
          {
            QMutexLocker lock {&timingMutex_};
            timingStatistics_.catchupHighWaterFrames = std::max (
              timingStatistics_.catchupHighWaterFrames, quint64 (pendingInputFrames_));
          }
          return size;
        }
    }

  if (unplaceable)
    {
      discardPendingInput (sink, rejectionReason);
      if (!quarantined_)
        {
          finishResampledPrefix (sink);
          if (gapPolicy_ == RxStreamGapPolicy::BreakSession)
            endSession (RxStreamReason::InputError, inputBlocked, sink);
          else
            {
              flushDecimatorAligned (true, sessionAnchorUtcMs_, sink);
              RxDiscontinuityEvent disc;
              disc.receiverId = receiverId_;
              disc.sessionId = sessionId_;
              disc.contextToken = contextToken_;
              disc.endSample = sessionNextSample_;
              disc.reason = RxStreamReason::InputError;
              disc.sealActive = true;
              sink.onDiscontinuity (disc);
              inputBufferPos_ = 0;
              downsampleState_.fill (0);
            }
        }
      disciplinedInput_ = false;
      inputResampler_.reset ();
      quarantined_ = true;
      recoveryBoundaryUtcMs_ = 0;
      {
        QMutexLocker lock {&timingMutex_};
        timingStatistics_.clockCorrectionPpm = 0;
      }
      noteTiming (0, quint64 (inputFrames), 0, true, false, sink);
      reportTimingStatus (trStatus ("Receive interrupted; resynchronizing."), sink);
      return size;
    }

  if (quarantined_)
    {
      bool const immediateMode =
        recoveryPolicy_.mode == RxStreamRecoveryPolicy::Mode::Immediate;
      bool const immediateReady =
        immediateMode && timing.locallyDrained && !timing.omittedFrames;
      if (!immediateMode)
        {
          auto const periodMs = recoveryPolicy_.periodMs;
          if (timing.omittedFrames)
            recoveryBoundaryUtcMs_ = 0;
          else if (timing.locallyDrained && !recoveryBoundaryUtcMs_)
            recoveryBoundaryUtcMs_ = firstArrival - firstArrival % periodMs + periodMs;
          auto const blockMs = inputFrames * 1000 / inputSampleRate_ + 1;
          if (recoveryBoundaryUtcMs_ && firstArrival >= recoveryBoundaryUtcMs_
              && firstArrival % periodMs > blockMs)
            recoveryBoundaryUtcMs_ = firstArrival - firstArrival % periodMs + periodMs;
          if (!recoveryBoundaryUtcMs_ || firstArrival < recoveryBoundaryUtcMs_
              || !timing.locallyDrained)
            {
              noteTiming (0, quint64 (inputFrames), 0, false, false, sink);
              return size;
            }
        }
      else if (!immediateReady)
        {
          noteTiming (0, quint64 (inputFrames), 0, false, false, sink);
          return size;
        }
      quarantined_ = false;
      recoveryBoundaryUtcMs_ = 0;
      positionedStarted_ = false;
      sessionActive_ = false;
      sessionNextSample_ = 0;
      sessionInputFrames_ = 0;
      anchorClockRemainder_ = 0;
      forceArrivalAnchor_ = true;
      noteTiming (0, 0, 0, false, true, sink);
      reportTimingStatus (trStatus ("Receive resumed with estimated timing."), sink);
    }

  if (!pendingInput_.isEmpty ())
    {
      reportCatchup (QStringLiteral ("counted timeline caught up"), true, sink);
      auto pending = std::move (pendingInput_);
      clearPendingInput ();
      for (auto const& block : pending)
        {
          if (commitInputBlock (block.pcm.constData (), block.pcm.size (),
                                block.channel, block.timing, wallUtcMs,
                                inputStep, sink) < 0)
            return -1;
          if (!positionedStarted_) return size;
        }
      reportTimingStatus (trStatus ("Receive caught up."), sink);
    }

  return commitInputBlock (data, size, channel, timing, wallUtcMs, inputStep, sink);
}

qint64 RxStreamConditioner::commitInputBlock (char const * data, qint64 size,
                                              AudioDevice::Channel channel,
                                              AudioInputBlockTiming const& timing,
                                              qint64 wallUtcMs, double inputStep,
                                              RxStreamSink& sink)
{
  auto const bytesPerFrame = static_cast<qint64> (bytesPerFrameForChannel (channel));
  auto const inputFrames = size / bytesPerFrame;
  bool const discipline = timing.arrivalMonotonicNs > 0 && estimatedTiming ();
  auto const arrival = timing.arrivalUtcMs > 0 ? timing.arrivalUtcMs : wallUtcMs;
  auto const firstArrival = arrival - (discipline ? inputFrames * 1000 / inputSampleRate_ : 0);
  bool const continuing = positionedStarted_;

  if (!continuing)
    {
      disciplinedInput_ = discipline;
      inputResampler_.reset ();
      inputClock_.reset (timing.arrivalMonotonicNs, inputFrames, inputSampleRate_);
      QMutexLocker lock {&timingMutex_};
      timingStatistics_.clockCorrectionPpm = 0;
    }

  if (!positionedStarted_)
    {
      downsampleState_.fill (0);
      inputBufferPos_ = 0;
      sessionAnchorUtcMs_ = forceArrivalAnchor_ ? firstArrival
        : streamClock_.timestamp (firstArrival);
      sessionInputFrames_ = 0;
      anchorClockRemainder_ = 0;
      positionedStarted_ = true;
      sessionActive_ = false;
      openSession (makePositionedAnchor (timing), RxStreamReason::Started, sink);
      // Consumer (e.g. late-start blocked check) may have reset positioning.
      if (!positionedStarted_) return size;
    }

  if (continuing && timing.omittedFrames)
    {
      auto frames = timing.omittedFrames;
      if (gapPolicy_ == RxStreamGapPolicy::BreakSession)
        {
          if (disciplinedInput_)
            {
              auto const end = inputResampler_.mappedEndFrames ();
              auto const next = std::ceil (end + static_cast<long double> (frames) / inputStep);
              if (next >= static_cast<long double> (std::numeric_limits<quint64>::max ()))
                return -1;
              frames = quint64 (next - std::ceil (end));
              finishResampledPrefix (sink);
              endSession (RxStreamReason::Overrun, false, sink);
              inputClock_.rebase (next);
              disciplinedInput_ = true;
            }
          else
            {
              endSession (RxStreamReason::Overrun, false, sink);
            }
          if (!advanceAnchorClock (frames)) return -1;
          sessionInputFrames_ = 0;
        }
      else
        {
          if (!sessionActive_)
            openSession (makePositionedAnchor (timing), RxStreamReason::Started, sink);
          if (disciplinedInput_)
            {
              auto gap = inputResampler_.advanceGap (frames, inputStep);
              if (!gap.valid) return -1;
              if (!gap.prefix.empty ())
                {
                  feedMono (gap.prefix.data (), gap.prefix.size (), true, true,
                            sessionAnchorUtcMs_, sink);
                  if (!positionedStarted_) return size;
                  if (gap.prefix.size () > std::numeric_limits<quint64>::max () - sessionInputFrames_)
                    return -1;
                  sessionInputFrames_ += gap.prefix.size ();
                }
              frames = gap.omittedFrames;
            }
          if (!emitTimelineGap (frames, timing.omittedFrames, sink)) return -1;
          if (!positionedStarted_) return size;
        }
      noteTiming (timing.omittedFrames, 0, 0, false, false, sink);
    }

  if (!sessionActive_)
    {
      // Open on the preserved sample-counted sessionAnchorUtcMs_ after a
      // BreakSession boundary (context change, block size change, or gap).
      openSession (makePositionedAnchor (timing), RxStreamReason::Started, sink);
      if (!positionedStarted_) return size;
    }

  bool const immediateFlush = gapPolicy_ == RxStreamGapPolicy::PreserveTimeline;
  if (disciplinedInput_)
    {
      auto pcm = inputResampler_.process (reinterpret_cast<qint16 const *> (data),
                                          static_cast<std::size_t> (inputFrames),
                                          continuing ? inputStep : 1.);
      if (!inputResampler_.valid ()) return -1;
      if (!pcm.empty ())
        {
          feedMono (pcm.data (), pcm.size (), true, immediateFlush,
                    sessionAnchorUtcMs_, sink);
          if (!positionedStarted_) return size;
          if (pcm.size () > std::numeric_limits<quint64>::max () - sessionInputFrames_)
            return -1;
          sessionInputFrames_ += pcm.size ();
        }
    }
  else if (inputFrames > 0)
    {
      feedInterleaved (data, static_cast<std::size_t> (inputFrames), channel,
                       true, immediateFlush, sessionAnchorUtcMs_, sink);
      if (!positionedStarted_) return size;
      if (quint64 (inputFrames) > std::numeric_limits<quint64>::max () - sessionInputFrames_)
        return -1;
      sessionInputFrames_ += quint64 (inputFrames);
    }
  return size;
}
