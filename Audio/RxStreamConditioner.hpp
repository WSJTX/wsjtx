// -*- Mode: C++ -*-
#ifndef AUDIO_RX_STREAM_CONDITIONER_HPP__
#define AUDIO_RX_STREAM_CONDITIONER_HPP__

#include <QByteArray>
#include <QMutex>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <array>
#include <cstddef>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Audio/AudioInputBlockTiming.hpp"
#include "Audio/AudioInputClock.hpp"
#include "Audio/AudioInputResampler.hpp"
#include "Audio/AudioStreamClock.hpp"
#include "Audio/AudioStreamDescriptor.hpp"
#include "Audio/RxStreamEvent.hpp"

// Stage 1 of the 3-stage RX pipeline: period-agnostic ingest & conditioning.
//
// Owns channel de-interleaving, stream-descriptor rate selection, arrival-clock
// rate discipline and resampling, bounded catch-up holding, quarantine, and
// 48 -> 12 kHz FIR decimation with continuous filter state. Emits conditioned
// 12 kHz PCM and stream lifecycle events through RxStreamSink without touching
// protocol periods, dec_data_t, or QObject threading.
class RxStreamConditioner
{
public:
  static constexpr std::size_t max_block_size {7 * 512};

  RxStreamConditioner (unsigned frameRate, unsigned downSampleFactor = 4u,
                       quint32 receiverId = 0);

  quint32 receiverId () const noexcept { return receiverId_; }
  unsigned downSampleFactor () const noexcept { return downSampleFactor_; }
  unsigned blockSize () const noexcept { return blockSize_; }
  int inputSampleRate () const noexcept { return inputSampleRate_; }
  bool inputRateSupported () const noexcept { return inputRateSupported_; }
  bool hasPendingCatchup () const noexcept { return !pendingInput_.isEmpty (); }
  bool positionedStarted () const noexcept { return positionedStarted_; }
  bool sessionActive () const noexcept { return sessionActive_; }
  bool quarantined () const noexcept { return quarantined_; }
  bool estimatedTiming () const noexcept;
  AudioStreamClock::Reference clockReference () const noexcept { return streamClock_.reference (); }
  qint64 peekUnpositionedTimestamp (qint64 wallUtcMs) const noexcept;
  AudioInputTimingStatistics timingStatistics () const;

  void setGapPolicy (RxStreamGapPolicy policy) noexcept { gapPolicy_ = policy; }
  void setRecoveryPolicy (RxStreamRecoveryPolicy policy, bool discardPending,
                          bool inputBlocked, RxStreamSink& sink);
  // Returns whether positioned state was reset after ending the outgoing session.
  bool setBlockSize (unsigned n, bool inputBlocked, bool resetPositioned,
                     RxStreamSink& sink);
  void setContextToken (quint64 contextToken, bool inputBlocked,
                        RxStreamSink& sink);
  void setStreamDescriptor (AudioStreamDescriptor descriptor, bool inputBlocked,
                            RxStreamSink& sink);

  void finishInput (RxStreamReason stopReason, bool inputBlocked,
                    RxStreamSink& sink);
  void inputInterrupted (bool inputBlocked, RxStreamSink& sink);
  void endSession (RxStreamReason reason, bool inputBlocked,
                   RxStreamSink& sink);
  void reset (bool inputBlocked, RxStreamSink& sink);
  void resetPositionedState () noexcept;
  void clearPositionedStart () noexcept
  {
    positionedStarted_ = false;
    sessionActive_ = false;
    sessionNextSample_ = 0;
    sessionInputFrames_ = 0;
  }
  void discardPartialBuffer () noexcept { inputBufferPos_ = 0; }
  void discardPartialBuffer (RxStreamSink& sink,
                             RxStreamReason reason = RxStreamReason::SourceChanged);
  void resetDownsampleState () noexcept { downsampleState_.fill (0); }
  void clearRecoveryBoundary () noexcept { recoveryBoundaryUtcMs_ = 0; }

  qint64 processUnpositionedBlock (char const * data, qint64 size,
                                   AudioDevice::Channel channel,
                                   qint64 wallUtcMs, bool inputBlocked,
                                   RxStreamSink& sink);

  qint64 processInputBlock (char const * data, qint64 size,
                            AudioDevice::Channel channel,
                            AudioInputBlockTiming const& timing,
                            qint64 wallUtcMs, bool inputBlocked,
                            RxStreamSink& sink);

  // Flush only captured aligned samples (no synthetic zero padding).
  void flushAligned (bool positioned, qint64 chunkUtcMs, RxStreamSink& sink);

  // Legacy unpositioned flush compatibility: when downsampling and partial
  // input is buffered, zero-pad up to min(blockSize_, maxOutputFrames) before
  // decimating so legacy 48 kHz callers reach their frame limit cleanly.
  void flushPaddedUpTo (qint64 maxOutputFrames, qint64 chunkUtcMs,
                        RxStreamSink& sink);

  void noteSkippedPeriods (quint64 skipped, RxStreamSink& sink);

private:
  struct PendingInput
  {
    QByteArray pcm;
    AudioInputBlockTiming timing;
    AudioDevice::Channel channel {AudioDevice::Mono};
  };

  static std::size_t bytesPerFrameForChannel (AudioDevice::Channel channel) noexcept;
  static void deinterleave (char const * source, std::size_t numFrames,
                            AudioDevice::Channel channel, qint16 * dest) noexcept;

  bool openSession (RxTimingAnchor const& anchor, RxStreamReason reason,
                    RxStreamSink& sink);
  void closeUnpositionedSession (RxStreamReason reason, RxStreamSink& sink);
  RxTimingAnchor makePositionedAnchor (AudioInputBlockTiming const& timing) const noexcept;
  void emitSamples (qint16 const * samples, int count, qint64 chunkUtcMs,
                    bool positioned, RxStreamSink& sink);
  void feedInterleaved (char const * data, std::size_t frames,
                        AudioDevice::Channel channel, bool positioned,
                        bool flushCompleteGroupsImmediately, qint64 chunkUtcMs,
                        RxStreamSink& sink);
  void feedMono (qint16 const * samples, std::size_t frames, bool positioned,
                 bool flushCompleteGroupsImmediately, qint64 chunkUtcMs,
                 RxStreamSink& sink);
  void flushDecimatorAligned (bool positioned, qint64 chunkUtcMs,
                              RxStreamSink& sink);
  bool advanceAnchorClock (quint64 frames) noexcept;
  bool emitTimelineGap (quint64 postResamplerFrames, quint64 sourceOmittedFrames,
                        RxStreamSink& sink);
  void finishResampledPrefix (RxStreamSink& sink);
  void discardPendingInput (RxStreamSink& sink,
                            QString const& reason = QStringLiteral ("receive context changed"));
  void clearPendingInput () noexcept;
  void reportCatchup (QString const& reason, bool recovered, RxStreamSink& sink);
  void noteTiming (quint64 omitted, quint64 discarded, quint64 skipped,
                   bool discontinuity, bool recovery, RxStreamSink& sink);
  void reportTimingStatus (QString const& message, RxStreamSink& sink);
  qint64 commitInputBlock (char const * data, qint64 size,
                           AudioDevice::Channel channel,
                           AudioInputBlockTiming const& timing,
                           qint64 wallUtcMs, double inputStep,
                           RxStreamSink& sink);

  quint32 receiverId_ {0};
  quint64 contextToken_ {0};
  unsigned frameRate_ {12000};
  unsigned downSampleFactor_ {4};
  bool inputRateSupported_ {true};
  int inputSampleRate_ {0};
  unsigned blockSize_ {static_cast<unsigned> (max_block_size)};
  RxStreamGapPolicy gapPolicy_ {RxStreamGapPolicy::PreserveTimeline};
  RxStreamRecoveryPolicy recoveryPolicy_ {};

  quint64 sessionId_ {0};
  bool sessionActive_ {false};
  qint64 sessionNextSample_ {0};
  bool positionedStarted_ {false};
  qint64 sessionAnchorUtcMs_ {0};
  quint64 sessionInputFrames_ {0};
  unsigned anchorClockRemainder_ {0};

  AudioStreamClock streamClock_;
  AudioInputClock inputClock_;
  AudioInputResampler inputResampler_;
  bool disciplinedInput_ {false};
  bool quarantined_ {false};
  bool forceArrivalAnchor_ {false};
  qint64 recoveryBoundaryUtcMs_ {0};

  QVector<PendingInput> pendingInput_;
  qint64 pendingInputFrames_ {0};
  long double pendingSourceFrames_ {0};
  qint64 pendingStartNs_ {0};
  qint64 pendingLastNs_ {0};

  mutable QMutex timingMutex_;
  AudioInputTimingStatistics timingStatistics_;

  std::array<float, 49> downsampleState_ {};
  std::vector<qint16> inputBuffer_;
  unsigned inputBufferPos_ {0};
  std::array<qint16, max_block_size> decimatedScratch_ {};
};

#endif
