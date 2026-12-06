#ifndef AUDIO_INPUT_BLOCK_TIMING_HPP_
#define AUDIO_INPUT_BLOCK_TIMING_HPP_

#include <QMetaType>
#include <QString>

struct AudioInputBlockTiming
{
  bool sourcePositionValid {false};
  quint64 firstFrame {0};
  quint64 omittedFrames {0};
  bool unplaceable {false};
  qint64 arrivalUtcMs {0};
  qint64 arrivalMonotonicNs {0};
  bool deliveryInterrupted {false};
  bool timeValid {false};
  bool sampleReferenced {false};
  qint64 captureUtcMs {0};
  // The readable queue was empty before the read which supplied this block.
  bool locallyDrained {false};
};

Q_DECLARE_METATYPE (AudioInputBlockTiming)

struct AudioInputTimingStatistics
{
  quint64 countedOmittedFrames {0};
  quint64 discontinuities {0};
  quint64 discardedFrames {0};
  quint64 skippedPeriods {0};
  quint64 estimatedRecoveries {0};
  quint64 clockCorrections {0};
  quint64 catchupAttempts {0};
  quint64 catchupRecoveries {0};
  quint64 catchupRejected {0};
  quint64 catchupHighWaterFrames {0};
  QString catchupLastReason;
  qint64 catchupDurationNs {0};
  qint64 catchupResidualNs {0};
  double clockCorrectionPpm {0};
};

Q_DECLARE_METATYPE (AudioInputTimingStatistics)

#endif
