#ifndef DETECTOR_HPP__
#define DETECTOR_HPP__

#include "Audio/AudioDevice.hpp"
#include "Audio/AudioInputBlockTiming.hpp"
#include "Audio/AudioStreamDescriptor.hpp"
#include "Audio/RxStreamConditioner.hpp"
#include "JttyReceiveAudio.hpp"
#include "ReceiveAudio.hpp"

//
// output device that distributes data in predefined chunks via a signal
//
// Stage 1 ingest/conditioning (de-interleaving, rate discipline, resampling,
// catch-up holding, quarantine, and 48 -> 12 kHz FIR decimation) is owned by
// RxStreamConditioner; Detector retains the Qt AudioDevice facade, Timed
// period framing into ReceiveAudioProducer, and ContinuousJtty publication.
//
class Detector : public AudioDevice
{
  Q_OBJECT;

public:
  Detector (unsigned frameRate, double periodLengthInSeconds,
            unsigned downSampleFactor = 4u, QObject * parent = 0);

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
  class SinkAdapter;

  void clear ();		// discard buffer contents
  void resetPeriodBuffer ();
  void syncConditionerPolicies (bool discardPending, SinkAdapter& sink);
  void beginPositionedPeriod (qint64 utcMs, bool estimatedTiming,
                              SinkAdapter& sink);
  void emitPendingAudio (SinkAdapter& sink);
  bool sealPositionedPeriod (SinkAdapter& sink);
  bool appendPositionedSamples (qint16 const * samples, qint64 count,
                                SinkAdapter& sink);
  bool appendPositionedSilence (qint64 count, SinkAdapter& sink);
  bool appendPositionedGap (quint64 omittedSamples12k, SinkAdapter& sink);
  void emitPending (SinkAdapter& sink);

  static constexpr size_t max_buffer_size {RxStreamConditioner::max_block_size};

  RxStreamConditioner m_conditioner;
  double m_period;
  PeriodOrigin m_periodOrigin {PeriodOrigin::UTC};
  qint32 m_samplesPerFFT {static_cast<qint32> (max_buffer_size)};
  ReceiveAudioProducer m_receiveAudioProducer;
  ReceivePolicy m_receivePolicy = ReceivePolicy::Timed;
  quint64 m_receiveContext = 0;
  JttyReceiveReason m_inputStopReason = JttyReceiveReason::MonitorStopped;
  JttyReceivePublisher m_jttyPublisher;
  qint64 m_last_period_offset_ms {-1};
  qint64 m_positionedPeriodUtcMs {0};
  qint64 m_positionedFrame12k {0};
  qint64 m_positionedBlockPhase {0};
  bool m_positionedEstimatedTiming {false};
};

#endif
