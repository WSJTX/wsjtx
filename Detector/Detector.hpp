#ifndef DETECTOR_HPP__
#define DETECTOR_HPP__
#include "Audio/AudioDevice.hpp"
#include "Audio/AudioStreamClock.hpp"
#include "Audio/AudioInputClock.hpp"
#include "Audio/AudioInputResampler.hpp"
#include "ReceiveAudio.hpp"
#include "JttyReceiveAudio.hpp"
#include <QScopedArrayPointer>
#include <QMutex>
#include <QByteArray>
#include <QVector>
#include <array>

//
// output device that distributes data in predefined chunks via a signal
//
// the underlying device for this abstraction is just the buffer that
// stores samples throughout a receiving period
//
class Detector : public AudioDevice
{
  Q_OBJECT;

public:
  //
  // if the data buffer were not global storage and fixed size then we
  // might want maximum size passed as constructor arguments
  //
  // we down sample by a factor of 4
  //
  // the samplesPerFFT argument is the number after down sampling
  //
  Detector (unsigned frameRate, double periodLengthInSeconds, unsigned downSampleFactor = 4u,
            QObject * parent = 0);

  enum class PeriodOrigin { UTC, FirstSample };
  void setTRPeriod (double period, PeriodOrigin origin = PeriodOrigin::UTC);
  Q_SLOT void setReceivePolicy (ReceivePolicy);
  Q_SLOT void setReceiveContext (quint64);
  Q_SLOT void setInputStopReason (JttyReceiveReason);
  Q_SLOT void requestContinuousReceiveDrain (quint64 requestId);
  Q_SLOT void endContinuousReception (JttyReceiveReason reason);
  void finishInput () override;
  void inputInterrupted () override;
  bool reset () override;
  qint64 writeInputBlock (char const *, qint64,
                          AudioInputBlockTiming const&) override;
  AudioInputTimingStatistics timingStatistics () const;

  Q_SIGNAL void framesWritten (qint64) const;
  Q_SIGNAL void receiveTimingStatus (QString message) const;
  Q_SIGNAL void receiveTimingStatistics (AudioInputTimingStatistics) const;
  Q_SIGNAL void audioBlock (ReceiveAudio) const;
  Q_SIGNAL void continuousAudioAvailable (JttyReceiveMailboxPtr) const;
  Q_SIGNAL void continuousReceptionStopped (JttyReceiveMailboxPtr) const;
  Q_SIGNAL void continuousReceiveDrained (quint64 requestId, JttyReceiveMailboxPtr) const;
  Q_SLOT void setBlockSize (unsigned);
  Q_SLOT void flushBufferedFrames (qint64 frameLimit);
  Q_SLOT void setStreamDescriptor (AudioStreamDescriptor);

protected:
  qint64 readData (char * /* data */, qint64 /* maxSize */) override
  {
    return -1;			// we don't produce data
  }

  qint64 writeData (char const * data, qint64 maxSize) override;

private:
  void clear ();		// discard buffer contents
  void resetPeriodBuffer ();
  void resetPositionedInput ();
  void beginPositionedPeriod (qint64 utcMs);
  void finishPositionedPeriod ();
  void processBufferedFrames (qint64 frameLimit);
  bool advancePositionedGap (quint64 frames);
  bool writePositionedSilence (qint64 frames);
  void sealPositionedPeriod ();
  void noteTiming (quint64 omitted, quint64 discarded, quint64 skipped,
                   bool discontinuity, bool recovery);
  void reportTimingStatus (QString const&);
  bool advanceContinuousClock (quint64 frames);
  bool writePositionedFrames (char const *, qint64 frames);
  bool writePositionedGap (quint64 frames);
  void finishResampledPrefix ();
  void discardPendingInput (QString const& reason = QStringLiteral ("receive context changed"));
  void clearPendingInput ();
  void reportCatchup (QString const& reason, bool recovered);
  qint64 commitInputBlock (char const *, qint64, AudioInputBlockTiming const&, double);
  struct PendingInput
  {
    QByteArray pcm;
    AudioInputBlockTiming timing;
  };
  QVector<PendingInput> m_pendingInput;
  qint64 m_pendingInputFrames {0};
  long double m_pendingSourceFrames {0};
  qint64 m_pendingStartNs {0};
  qint64 m_pendingLastNs {0};

  unsigned m_frameRate;
  double   m_period;
  PeriodOrigin m_periodOrigin {PeriodOrigin::UTC};
  unsigned m_downSampleFactor;
  bool m_inputRateSupported;
  qint32 m_samplesPerFFT;	// after any down sampling
  AudioStreamClock m_stream_clock;
  ReceiveAudioProducer m_receiveAudioProducer;
  ReceivePolicy m_receivePolicy = ReceivePolicy::Timed;
  quint64 m_receiveContext = 0;
  JttyReceiveReason m_inputStopReason = JttyReceiveReason::MonitorStopped;
  JttyReceivePublisher m_jttyPublisher;
  std::array<short, 7 * 512> m_jttyOutput {};
  std::array<float, 49> m_downsampleState {};
  qint64 m_last_period_offset_ms {-1};
  int m_inputSampleRate {0};
  bool m_positionedWrite {false};
  bool m_positionedStarted {false};
  qint64 m_positionedPeriodUtcMs {0};
  qint64 m_positionedFrame {0};
  unsigned m_continuousClockRemainder {0};
  bool m_quarantined {false};
  bool m_forceArrivalAnchor {false};
  qint64 m_recoveryBoundaryUtcMs {0};
  mutable QMutex m_timingMutex;
  AudioInputTimingStatistics m_timingStatistics;
  AudioInputClock m_inputClock;
  AudioInputResampler m_inputResampler;
  bool m_disciplinedInput {false};
  static size_t const max_buffer_size {7 * 512};
  QScopedArrayPointer<short> m_buffer; // de-interleaved sample buffer
  // big enough for all the
  // samples for one increment of
  // data (a signals worth) at
  // the input sample rate
  unsigned m_bufferPos;
};

#endif
