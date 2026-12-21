#include "Detector.hpp"
#include <algorithm>
#include <QDateTime>
#include <QtAlgorithms>
#include <QDebug>
#include <QMutexLocker>
#include <QVector>
#include <QThread>
#include <QScopeGuard>
#include <cmath>
#include <cstddef>
#include <limits>
#include "commons.h"
#include "DecDataMutex.hpp"

#include "moc_Detector.cpp"

extern "C" {
  void   fil4_state_(qint16*, qint32*, qint16*, qint32*, float*);
}

#include "ReceiveAudio.hpp"

namespace
{
  constexpr qint64 d2Capacity = NTMAX * RX_SAMPLE_RATE;
  static_assert (d2Capacity == static_cast<qint64> (sizeof (dec_data_t::d2)
                                                    / sizeof (dec_data_t::d2[0])),
                 "d2 capacity must match dec_data_t::d2");
  constexpr qint32 fil4DownSampleFactor = 4;
}

Detector::Detector (unsigned frameRate, double periodLengthInSeconds,
                    unsigned downSampleFactor, QObject * parent)
  : AudioDevice (parent)
  , m_frameRate (frameRate)
  , m_period (periodLengthInSeconds)
  , m_downSampleFactor (downSampleFactor)
  , m_inputRateSupported (true)
  , m_samplesPerFFT {max_buffer_size}
  , m_buffer (new short [max_buffer_size * std::max (4u, downSampleFactor)])
  , m_bufferPos (0)
{
  (void)m_frameRate;            // quell compiler warning
  qRegisterMetaType<AudioInputTimingStatistics> ();
  clear ();
}

void Detector::setBlockSize (unsigned n)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, n] { setBlockSize (n); },
                                 Qt::QueuedConnection);
      return;
    }
  if (!n || n > max_buffer_size || n == unsigned (m_samplesPerFFT)) return;
  // Finish partial continuous audio before changing the block's write boundary.
  endContinuousReception (JttyReceiveReason::SourceChanged);
  m_recoveryBoundaryUtcMs = 0;
  if (m_positionedStarted && m_receivePolicy == ReceivePolicy::Timed)
    {
      clear ();
      m_positionedStarted = false;
      m_downsampleState.fill (0);
    }
  m_bufferPos = 0;
  m_samplesPerFFT = n;
}

void Detector::setTRPeriod (double period, PeriodOrigin origin)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, period, origin] { setTRPeriod (period, origin); },
                                 Qt::QueuedConnection);
      return;
    }
  if (m_period != period || m_periodOrigin != origin)
    {
      if (!m_pendingInput.isEmpty ()) endContinuousReception (JttyReceiveReason::SourceChanged);
      discardPendingInput ();
      m_period = period;
      m_periodOrigin = origin;
      if (m_receivePolicy == ReceivePolicy::Timed) m_positionedStarted = false;
      m_recoveryBoundaryUtcMs = 0;
      m_last_period_offset_ms = -1;
      if (m_receivePolicy == ReceivePolicy::Timed) clear ();
    }
}

void Detector::setReceivePolicy (ReceivePolicy policy)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, policy] { setReceivePolicy (policy); },
                                 Qt::QueuedConnection);
      return;
    }
  if (policy == m_receivePolicy) return;
  bool const endingContinuous = m_receivePolicy == ReceivePolicy::ContinuousJtty;
  endContinuousReception (JttyReceiveReason::ModeChanged);
  m_receivePolicy = policy;
  m_positionedStarted = false;
  m_recoveryBoundaryUtcMs = 0;
  m_last_period_offset_ms = -1;
  m_downsampleState.fill (0);
  clear ();
  if (endingContinuous) Q_EMIT continuousReceptionStopped (m_jttyPublisher.mailbox ());
}

void Detector::setReceiveContext (quint64 context)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, context] { setReceiveContext (context); },
                                 Qt::QueuedConnection);
      return;
    }
  if (context == m_receiveContext) return;
  endContinuousReception (JttyReceiveReason::SourceChanged);
  m_recoveryBoundaryUtcMs = 0;
  m_receiveContext = context;
  m_jttyPublisher.setContext (context);
}

void Detector::setInputStopReason (JttyReceiveReason reason)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, reason] { setInputStopReason (reason); },
                                 Qt::QueuedConnection);
      return;
    }
  m_inputStopReason = reason;
}

void Detector::finishInput ()
{
  discardPendingInput (QStringLiteral ("input stopped"));
  bool const wasDisciplined = m_disciplinedInput;
  if (m_disciplinedInput)
    {
      m_positionedWrite = true;
      finishResampledPrefix ();
      m_positionedWrite = false;
    }
  endContinuousReception (m_inputStopReason);
  if (wasDisciplined) m_positionedStarted = false;
  m_inputStopReason = JttyReceiveReason::MonitorStopped;
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
    Q_EMIT continuousReceptionStopped (m_jttyPublisher.mailbox ());
}

void Detector::inputInterrupted ()
{
  endContinuousReception (JttyReceiveReason::InputError);
}

void Detector::requestContinuousReceiveDrain (quint64 requestId)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, requestId] { requestContinuousReceiveDrain (requestId); },
                                 Qt::QueuedConnection);
      return;
    }
  Q_EMIT continuousReceiveDrained (requestId, m_jttyPublisher.mailbox ());
}

void Detector::endContinuousReception (JttyReceiveReason reason)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, reason] { endContinuousReception (reason); },
                                 Qt::QueuedConnection);
      return;
    }
  bool const hadPending = !m_pendingInput.isEmpty ();
  if (hadPending && !dec_data_input_blocked ())
    {
      auto const positioned = m_positionedWrite;
      m_positionedWrite = true;
      finishResampledPrefix ();
      if (m_receivePolicy == ReceivePolicy::Timed) sealPositionedPeriod ();
      m_positionedWrite = positioned;
    }
  discardPendingInput ();
  if (m_receivePolicy != ReceivePolicy::ContinuousJtty)
    {
      if (hadPending)
        {
          m_positionedStarted = false;
          m_disciplinedInput = false;
          m_inputResampler.reset ();
          m_forceArrivalAnchor = true;
        }
      return;
    }
  bool const wasDisciplined = m_disciplinedInput;
  auto const segmentEnd = std::ceil (m_inputResampler.mappedEndFrames ());
  if (wasDisciplined && !dec_data_input_blocked ())
    {
      auto const positioned = m_positionedWrite;
      m_positionedWrite = true;
      finishResampledPrefix ();
      m_positionedWrite = positioned;
    }
  bool const wasActive = m_jttyPublisher.active ();
  bool notify = false;
  if (m_jttyPublisher.active () && m_bufferPos)
    {
      qint32 inputFrames = m_bufferPos - m_bufferPos % m_downSampleFactor;
      qint32 outputFrames = inputFrames / m_downSampleFactor;
      if (m_downSampleFactor > 1 && inputFrames)
        fil4_state_ (m_buffer.data (), &inputFrames, m_jttyOutput.data (),
                     &outputFrames, m_downsampleState.data ());
      notify = m_jttyPublisher.append (m_jttyOutput.data (), outputFrames);
    }
  notify = m_jttyPublisher.end (reason) || notify;
  if (wasActive && m_positionedStarted && m_inputSampleRate > 0)
    {
      advanceContinuousClock (m_positionedFrame);
      m_positionedFrame = 0;
    }
  if (wasDisciplined)
    {
      m_inputClock.rebase (segmentEnd);
      m_disciplinedInput = !dec_data_input_blocked ();
      if (!m_disciplinedInput) m_positionedStarted = false;
      m_inputResampler.reset ();
    }
  m_bufferPos = 0;
  m_downsampleState.fill (0);
  if (hadPending)
    {
      m_positionedStarted = false;
      m_disciplinedInput = false;
      m_inputResampler.reset ();
      m_forceArrivalAnchor = true;
    }
  if (notify) Q_EMIT continuousAudioAvailable (m_jttyPublisher.mailbox ());
}

void Detector::setStreamDescriptor (AudioStreamDescriptor descriptor)
{
  endContinuousReception (JttyReceiveReason::SourceChanged);
  auto const previousFactor = m_downSampleFactor;
  m_inputRateSupported = !descriptor.isValid () || descriptor.sample_rate_hz == 12000
    || descriptor.sample_rate_hz == 48000;
  if (descriptor.isValid ())
    {
      if (descriptor.sample_rate_hz == 12000) m_downSampleFactor = 1;
      else if (descriptor.sample_rate_hz == 48000) m_downSampleFactor = 4;
    }
  if (m_downSampleFactor != previousFactor) m_downsampleState.fill (0);
  m_stream_clock.setDescriptor (descriptor);
  m_disciplinedInput = false;
  m_inputResampler.reset ();
  m_inputSampleRate = descriptor.sample_rate_hz;
  m_positionedStarted = false;
  m_quarantined = false;
  m_forceArrivalAnchor = false;
  m_recoveryBoundaryUtcMs = 0;
  {
    QMutexLocker lock {&m_timingMutex};
    m_timingStatistics = {};
  }
  m_last_period_offset_ms = -1;
  clear ();
}

void Detector::flushBufferedFrames (qint64 frameLimit)
{
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
    {
      endContinuousReception (JttyReceiveReason::MonitorStopped);
      return;
    }
  qint64 framesWritten {0};
  ReceiveAudio audio;
  {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return;
    auto const limit = std::clamp<qint64> (frameLimit, 0, d2Capacity);
    processBufferedFrames (limit);
    framesWritten = std::min<qint64> (limit, m_receiveAudioProducer.frames ());
    if (framesWritten <= m_receiveAudioProducer.capturedEnd ()) return;
    audio = m_receiveAudioProducer.capture (framesWritten, m_period);
    m_bufferPos = 0;
  }
  Q_EMIT this->framesWritten (framesWritten);
  Q_EMIT audioBlock (audio);
}

void Detector::processBufferedFrames (qint64 frameLimit)
{
  auto const currentFrames = m_receiveAudioProducer.frames ();
  auto const limit = std::min<qint64> (frameLimit, d2Capacity);
  if (m_downSampleFactor <= 1 || !m_bufferPos
      || currentFrames < 0 || currentFrames >= limit) return;
  auto const blockFrames = m_samplesPerFFT * m_downSampleFactor;
  if (!m_positionedWrite && m_bufferPos < blockFrames)
    std::fill (m_buffer.data () + m_bufferPos, m_buffer.data () + blockFrames, 0);
  qint32 framesToProcess = m_positionedWrite
    ? m_bufferPos - m_bufferPos % m_downSampleFactor : blockFrames;
  qint64 const remainingCapacity = limit - currentFrames;
  qint32 const maxInputFrames = static_cast<qint32> (std::min<qint64> (
    framesToProcess,
    remainingCapacity * std::min<qint64> (m_downSampleFactor, fil4DownSampleFactor)));
  framesToProcess = maxInputFrames - maxInputFrames % fil4DownSampleFactor;
  if (framesToProcess <= 0) return;
  qint32 framesAfterDownSample = framesToProcess / fil4DownSampleFactor;
  fil4_state_ (m_buffer.data (), &framesToProcess,
               &m_receiveAudioProducer.data ().d2[currentFrames],
               &framesAfterDownSample, m_downsampleState.data ());
  m_receiveAudioProducer.setFrames (static_cast<int> (std::min<qint64> (
    limit, currentFrames + framesAfterDownSample)));
}

bool Detector::reset ()
{
  endContinuousReception (JttyReceiveReason::SourceChanged);
  m_disciplinedInput = false;
  m_inputResampler.reset ();
  m_positionedStarted = false;
  m_quarantined = false;
  m_recoveryBoundaryUtcMs = 0;
  clear ();
  // don't call base class reset because it calls seek(0) which causes
  // a warning
  return isOpen ();
}

void Detector::clear ()
{
  QMutexLocker lock {&dec_data_mutex ()};
  m_bufferPos = 0;
  if (dec_data_input_blocked ()) return;

  resetPeriodBuffer ();
}

void Detector::resetPeriodBuffer ()
{
  m_receiveAudioProducer.reset (m_period);
  m_bufferPos = 0;
}

void Detector::resetPositionedInput ()
{
  m_positionedStarted = false;
  m_disciplinedInput = false;
  m_inputResampler.reset ();
  m_recoveryBoundaryUtcMs = 0;
  m_bufferPos = 0;
  m_downsampleState.fill (0);
}

void Detector::beginPositionedPeriod (qint64 utcMs)
{
  QMutexLocker lock {&dec_data_mutex ()};
  resetPeriodBuffer ();
  if (!m_positionedStarted) m_downsampleState.fill (0);
  m_positionedPeriodUtcMs = utcMs;
  m_positionedFrame = 0;
  m_receiveAudioProducer.setPeriodTiming (utcMs,
    m_forceArrivalAnchor
    || m_stream_clock.reference () != AudioStreamClock::Reference::CaptureAnchor);
}

void Detector::finishPositionedPeriod ()
{
  flushBufferedFrames (std::min<qint64> (NTMAX * RX_SAMPLE_RATE,
                                       std::llround (m_period * RX_SAMPLE_RATE)));
}

AudioInputTimingStatistics Detector::timingStatistics () const
{
  QMutexLocker lock {&m_timingMutex};
  return m_timingStatistics;
}

void Detector::noteTiming (quint64 omitted, quint64 discarded, quint64 skipped,
                           bool discontinuity, bool recovery)
{
  AudioInputTimingStatistics snapshot;
  {
    QMutexLocker lock {&m_timingMutex};
    auto add = [] (quint64& value, quint64 count) {
      value += std::min (count, std::numeric_limits<quint64>::max () - value);
    };
    add (m_timingStatistics.countedOmittedFrames, omitted);
    add (m_timingStatistics.discardedFrames, discarded);
    add (m_timingStatistics.skippedPeriods, skipped);
    add (m_timingStatistics.discontinuities, discontinuity ? 1 : 0);
    add (m_timingStatistics.estimatedRecoveries, recovery ? 1 : 0);
    snapshot = m_timingStatistics;
  }
  if (omitted || discontinuity || recovery)
    Q_EMIT receiveTimingStatistics (snapshot);
}

void Detector::reportTimingStatus (QString const& message)
{
  auto const stats = timingStatistics ();
  qInfo ().noquote () << message << "RX timing statistics:"
    << "omitted=" << stats.countedOmittedFrames
    << "discontinuities=" << stats.discontinuities
    << "discarded=" << stats.discardedFrames
    << "skipped-periods=" << stats.skippedPeriods
    << "estimated-recoveries=" << stats.estimatedRecoveries;
  Q_EMIT receiveTimingStatus (message);
}

bool Detector::advanceContinuousClock (quint64 frames)
{
  auto const seconds = frames / m_inputSampleRate;
  auto const fraction = frames % m_inputSampleRate + m_continuousClockRemainder;
  auto const milliseconds = seconds * 1000 + fraction / (m_inputSampleRate / 1000);
  if (milliseconds > quint64 (std::numeric_limits<qint64>::max ()
                              - m_positionedPeriodUtcMs)) return false;
  m_positionedPeriodUtcMs += qint64 (milliseconds);
  m_continuousClockRemainder = fraction % (m_inputSampleRate / 1000);
  return true;
}

void Detector::sealPositionedPeriod ()
{
  if (!m_positionedStarted) return;
  auto const prefixFrames = m_positionedFrame / m_downSampleFactor;
  auto const periodFrames = std::min<qint64> (
    NTMAX * RX_SAMPLE_RATE, std::llround (m_period * RX_SAMPLE_RATE));
  QVector<ReceiveAudio> audio;
  {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return;
    processBufferedFrames (std::min (prefixFrames, periodFrames));
    auto& producer = m_receiveAudioProducer;
    if (producer.frames () < 0) return;
    if (producer.frames () < periodFrames)
      {
        std::fill (producer.data ().d2 + producer.frames (),
                   producer.data ().d2 + periodFrames, short {0});
        producer.setFrames (static_cast<int> (periodFrames));
      }
    if (producer.capturedEnd () >= periodFrames) return;
    // Periodic DSP advances one analysis step per notification.
    while (producer.capturedEnd () < periodFrames)
      {
        auto const end = std::min<qint64> (periodFrames,
          (producer.capturedEnd () / m_samplesPerFFT + 1) * m_samplesPerFFT);
        audio << producer.capture (end, m_period);
      }
    m_bufferPos = 0;
    m_downsampleState.fill (0);
  }
  m_positionedFrame = std::llround (m_period * m_inputSampleRate);
  for (auto const& block : audio)
    {
      Q_EMIT framesWritten (block->end ());
      Q_EMIT audioBlock (block);
    }
}

bool Detector::writePositionedSilence (qint64 frames)
{
  std::array<qint16, max_buffer_size * 4> silence {};
  while (frames > 0)
    {
      auto const count = std::min<qint64> (frames,
        silence.size () * sizeof (qint16) / bytesPerFrame ());
      qint64 const bytes = count * qint64 (bytesPerFrame ());
      if (writeData (reinterpret_cast<char const *> (silence.data ()), bytes) != bytes)
        return false;
      m_positionedFrame += count;
      frames -= count;
    }
  return true;
}

bool Detector::advancePositionedGap (quint64 frames)
{
  auto const periodFrames = std::llround (m_period * m_inputSampleRate);
  auto const periodMs = std::llround (m_period * 1000);
  auto const wholePeriods = frames / periodFrames + 2;
  if (wholePeriods > quint64 ((std::numeric_limits<qint64>::max ()
                              - m_positionedPeriodUtcMs) / periodMs)) return false;
  if (m_positionedFrame == periodFrames)
    beginPositionedPeriod (m_positionedPeriodUtcMs + periodMs);
  if (frames >= quint64 (periodFrames - m_positionedFrame))
    {
      auto const remaining = periodFrames - m_positionedFrame;
      if (!writePositionedSilence (remaining)) return false;
      finishPositionedPeriod ();
      frames -= remaining;
      // Entire missing periods have no captured audio to publish.
      auto const skipped = frames / periodFrames;
      if (skipped) m_downsampleState.fill (0);
      noteTiming (0, 0, skipped, false, false);
      beginPositionedPeriod (m_positionedPeriodUtcMs + (skipped + 1) * periodMs);
      frames %= periodFrames;
    }
  return writePositionedSilence (qint64 (frames));
}

bool Detector::writePositionedFrames (char const * data, qint64 frames)
{
  if (!frames) return true;
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
    {
      qint64 const bytes = frames * qint64 (bytesPerFrame ());
      if (writeData (data, bytes) != bytes) return false;
      m_positionedFrame += frames;
      return true;
    }
  auto const periodFrames = std::llround (m_period * m_inputSampleRate);
  auto const periodMs = std::llround (m_period * 1000);
  while (frames)
    {
      if (m_positionedFrame == periodFrames)
        beginPositionedPeriod (m_positionedPeriodUtcMs + periodMs);
      auto const count = std::min (frames, periodFrames - m_positionedFrame);
      qint64 const bytes = count * qint64 (bytesPerFrame ());
      if (writeData (data, bytes) != bytes) return false;
      data += bytes;
      frames -= count;
      m_positionedFrame += count;
      if (m_positionedFrame == periodFrames) finishPositionedPeriod ();
    }
  return true;
}

bool Detector::writePositionedGap (quint64 frames)
{
  if (m_receivePolicy != ReceivePolicy::ContinuousJtty) return advancePositionedGap (frames);
  if (frames)
    {
      auto const disciplined = m_disciplinedInput;
      m_disciplinedInput = false;
      endContinuousReception (JttyReceiveReason::Overrun);
      m_disciplinedInput = disciplined;
      if (!advanceContinuousClock (frames)) return false;
      m_positionedFrame = 0;
    }
  return true;
}

void Detector::reportCatchup (QString const& reason, bool recovered)
{
  AudioInputTimingStatistics stats;
  {
    QMutexLocker lock {&m_timingMutex};
    auto& outcome = recovered ? m_timingStatistics.catchupRecoveries
                              : m_timingStatistics.catchupRejected;
    if (outcome != std::numeric_limits<quint64>::max ()) ++outcome;
    m_timingStatistics.catchupLastReason = reason;
    m_timingStatistics.catchupDurationNs = std::max<qint64> (0, m_pendingLastNs - m_pendingStartNs);
    m_timingStatistics.catchupResidualNs = qint64 (std::clamp (
      static_cast<long double> (m_inputClock.phaseErrorMs ()) * 1.e6L,
      static_cast<long double> (std::numeric_limits<qint64>::min ()),
      static_cast<long double> (std::numeric_limits<qint64>::max ())));
    stats = m_timingStatistics;
  }
  qInfo () << "Hamlib RX catch-up:" << reason
           << "observation_ms=" << stats.catchupDurationNs / 1000000
           << "residual_ms=" << stats.catchupResidualNs / 1000000.
           << "held_frames=" << m_pendingInputFrames;
  Q_EMIT receiveTimingStatistics (stats);
}

void Detector::discardPendingInput (QString const& reason)
{
  if (m_pendingInputFrames) noteTiming (0, m_pendingInputFrames, 0, false, false);
  if (m_pendingStartNs) reportCatchup (reason, false);
  clearPendingInput ();
  m_inputClock.cancelCatchup ();
}

void Detector::clearPendingInput ()
{
  m_pendingInput.clear ();
  m_pendingInputFrames = 0;
  m_pendingSourceFrames = 0;
  m_pendingStartNs = m_pendingLastNs = 0;
}

void Detector::finishResampledPrefix ()
{
  if (!m_disciplinedInput || !m_positionedStarted) return;
  auto const pending = std::max<long double> (0,
    std::ceil (m_inputResampler.mappedEndFrames ()) - m_inputResampler.outputFrames ());
  auto tail = m_inputResampler.advanceGap (64, m_inputResampler.step ());
  auto const count = std::min<quint64> (quint64 (pending), tail.prefix.size ());
  writePositionedFrames (reinterpret_cast<char const *> (tail.prefix.data ()), count);
  m_disciplinedInput = false;
  m_inputResampler.reset ();
}

qint64 Detector::writeInputBlock (char const * data, qint64 size,
                                  AudioInputBlockTiming const& timing)
{
  if (!m_inputRateSupported || m_inputSampleRate <= 0 || size < 0
      || size % bytesPerFrame ()) return -1;
  if (dec_data_input_blocked ())
    {
      discardPendingInput (QStringLiteral ("disk replay"));
      endContinuousReception (JttyReceiveReason::Replay);
      resetPositionedInput ();
      if (!timing.unplaceable) return size;
    }
  auto const periodMs = std::llround (m_period * 1000);
  auto const periodFrames = std::llround (m_period * m_inputSampleRate);
  if (periodMs <= 0 || periodFrames <= 0) return -1;
  m_positionedWrite = true;
  auto restore = qScopeGuard ([&] { m_positionedWrite = false; });
  auto const arrival = timing.arrivalUtcMs > 0 ? timing.arrivalUtcMs
    : QDateTime::currentMSecsSinceEpoch ();
  qint64 const inputFrames = size / qint64 (bytesPerFrame ());
  bool const discipline = timing.arrivalMonotonicNs > 0
    && (m_forceArrivalAnchor || m_stream_clock.reference () != AudioStreamClock::Reference::CaptureAnchor);
  if (discipline && bytesPerFrame () != sizeof (qint16)) return -1;
  auto const firstArrival = arrival - (discipline ? inputFrames * 1000 / m_inputSampleRate : 0);
  auto const inputStep = m_inputClock.step ();
  bool unplaceable = timing.unplaceable;
  QString rejectionReason = QStringLiteral ("invalid timing metadata");
  if (m_pendingStartNs)
    m_pendingLastNs = std::max (m_pendingLastNs, timing.arrivalMonotonicNs);
  if (!unplaceable && m_positionedStarted && !m_quarantined
      && m_receivePolicy == ReceivePolicy::Timed)
    {
      auto const extraPeriods = timing.omittedFrames / periodFrames
        + (timing.omittedFrames % periodFrames + m_positionedFrame) / periodFrames;
      auto const limit = (std::numeric_limits<qint64>::max ()
                          - m_positionedPeriodUtcMs - periodMs) / periodMs;
      unplaceable = extraPeriods > quint64 (limit);
      if (!unplaceable && timing.arrivalUtcMs > 0 && timing.omittedFrames)
        {
          qint64 const offset = (timing.omittedFrames % periodFrames
                                  + m_positionedFrame) % periodFrames;
          auto const firstUtc = m_positionedPeriodUtcMs
            + qint64 (extraPeriods) * periodMs + offset * 1000 / m_inputSampleRate;
          long double aheadMs = static_cast<long double> (firstUtc) - arrival;
          if (m_disciplinedInput)
            aheadMs += (m_inputResampler.mappedEndFrames () - m_inputResampler.outputFrames ()
              + static_cast<long double> (timing.omittedFrames) * (1.L / inputStep - 1.L))
              * 1000 / m_inputSampleRate;
          // Reject impossible counted jumps without imposing a packet-size jitter limit.
          unplaceable = aheadMs > AudioInputClock::maximumPhaseErrorNs / 1000000;
        }
    }
  if (!unplaceable && m_positionedStarted && !m_quarantined && m_disciplinedInput)
    {
      auto const end = m_inputResampler.mappedEndFrames ()
        + (m_pendingSourceFrames + timing.omittedFrames + inputFrames) / inputStep;
      unplaceable = !discipline || !m_inputClock.observe (timing.arrivalMonotonicNs, end,
        timing.locallyDrained, timing.omittedFrames != 0, timing.deliveryInterrupted);
      if (unplaceable)
        {
          if (m_inputClock.catchupElapsedMs () >= AudioInputClock::maximumCatchupNs / 1000000)
            rejectionReason = QStringLiteral ("timing unresolved within observation budget");
          qWarning () << "Hamlib RX timing rejected: phase_error_ms=" << m_inputClock.phaseErrorMs ()
                    << "catchup_elapsed_ms=" << m_inputClock.catchupElapsedMs ()
                    << "held_frames=" << m_pendingInputFrames;
        }
      if (!unplaceable && m_inputClock.step () != inputStep)
        {
          AudioInputTimingStatistics stats;
          {
            QMutexLocker lock {&m_timingMutex};
            if (m_timingStatistics.clockCorrections != std::numeric_limits<quint64>::max ())
              ++m_timingStatistics.clockCorrections;
            m_timingStatistics.clockCorrectionPpm = (m_inputClock.step () - 1.) * 1.e6;
            stats = m_timingStatistics;
          }
          Q_EMIT receiveTimingStatistics (stats);
        }
    }
  if (!unplaceable && !m_positionedStarted && !m_quarantined
      && discipline && !timing.locallyDrained)
    {
      noteTiming (0, inputFrames, 0, false, false);
      return size;
    }
  if (!unplaceable && m_inputClock.catchingUp () && m_disciplinedInput && !m_quarantined)
    {
      if (!m_pendingStartNs)
        {
          m_pendingStartNs = m_pendingLastNs = timing.arrivalMonotonicNs;
          QMutexLocker lock {&m_timingMutex};
          if (m_timingStatistics.catchupAttempts != std::numeric_limits<quint64>::max ())
            ++m_timingStatistics.catchupAttempts;
        }
      auto const maximumFrames = m_inputSampleRate * (AudioInputClock::maximumCatchupNs / 1000000000);
      if (inputFrames > maximumFrames - m_pendingInputFrames || m_pendingInput.size () >= 1024)
        {
          qWarning () << "Hamlib RX catch-up buffer exhausted: held_frames=" << m_pendingInputFrames
                      << "incoming_frames=" << inputFrames
                      << "catchup_elapsed_ms=" << m_inputClock.catchupElapsedMs ();
          unplaceable = true;
          rejectionReason = QStringLiteral ("holding capacity exhausted");
        }
      else
        {
          if (m_pendingInput.isEmpty ())
            reportTimingStatus (tr ("Receive delayed; waiting for audio to catch up."));
          m_pendingInput.append ({QByteArray {data, int (size)}, timing});
          m_pendingInputFrames += inputFrames;
          m_pendingSourceFrames += static_cast<long double> (timing.omittedFrames) + inputFrames;
          {
            QMutexLocker lock {&m_timingMutex};
            m_timingStatistics.catchupHighWaterFrames = std::max (
              m_timingStatistics.catchupHighWaterFrames, quint64 (m_pendingInputFrames));
          }
          return size;
        }
    }
  if (unplaceable)
    {
      discardPendingInput (rejectionReason);
      if (!m_quarantined)
        {
          finishResampledPrefix ();
          if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
            endContinuousReception (JttyReceiveReason::InputError);
          else sealPositionedPeriod ();
        }
      m_disciplinedInput = false;
      m_inputResampler.reset ();
      m_quarantined = true;
      m_recoveryBoundaryUtcMs = 0;
      {
        QMutexLocker lock {&m_timingMutex};
        m_timingStatistics.clockCorrectionPpm = 0;
      }
      noteTiming (0, size / bytesPerFrame (), 0, true, false);
      reportTimingStatus (tr ("Receive interrupted; resynchronizing."));
      return size;
    }
  if (m_quarantined)
    {
      if (timing.omittedFrames)
        m_recoveryBoundaryUtcMs = 0;
      else if (timing.locallyDrained && !m_recoveryBoundaryUtcMs)
        m_recoveryBoundaryUtcMs = firstArrival - firstArrival % periodMs + periodMs;
      bool const immediateReady =
        (m_receivePolicy == ReceivePolicy::ContinuousJtty
         || m_periodOrigin == PeriodOrigin::FirstSample)
        && timing.locallyDrained && !timing.omittedFrames;
      auto const blockMs = size / qint64 (bytesPerFrame ()) * 1000 / m_inputSampleRate + 1;
      if (!immediateReady && m_recoveryBoundaryUtcMs && firstArrival >= m_recoveryBoundaryUtcMs
          && firstArrival % periodMs > blockMs)
        m_recoveryBoundaryUtcMs = firstArrival - firstArrival % periodMs + periodMs;
      if (!immediateReady
          && (!m_recoveryBoundaryUtcMs || firstArrival < m_recoveryBoundaryUtcMs
              || !timing.locallyDrained))
        {
          noteTiming (0, size / bytesPerFrame (), 0, false, false);
          return size;
        }
      m_quarantined = false;
      m_recoveryBoundaryUtcMs = 0;
      m_positionedStarted = false;
      m_forceArrivalAnchor = true;
      noteTiming (0, 0, 0, false, true);
      reportTimingStatus (tr ("Receive resumed with estimated timing."));
    }
  if (!m_pendingInput.isEmpty ())
    {
      reportCatchup (QStringLiteral ("counted timeline caught up"), true);
      auto pending = std::move (m_pendingInput);
      clearPendingInput ();
      for (auto const& block : pending)
        if (commitInputBlock (block.pcm.constData (), block.pcm.size (), block.timing, inputStep) < 0)
          return -1;
      reportTimingStatus (tr ("Receive caught up."));
    }
  return commitInputBlock (data, size, timing, inputStep);
}

qint64 Detector::commitInputBlock (char const * data, qint64 size,
                                  AudioInputBlockTiming const& timing, double inputStep)
{
  auto const inputFrames = size / bytesPerFrame ();
  auto const discipline = timing.arrivalMonotonicNs > 0
    && (m_forceArrivalAnchor || m_stream_clock.reference () != AudioStreamClock::Reference::CaptureAnchor);
  auto const arrival = timing.arrivalUtcMs > 0 ? timing.arrivalUtcMs
    : QDateTime::currentMSecsSinceEpoch ();
  auto const firstArrival = arrival - (discipline ? inputFrames * 1000 / m_inputSampleRate : 0);
  auto const periodMs = std::llround (m_period * 1000);
  bool const continuing = m_positionedStarted;
  if (!continuing)
    {
      m_disciplinedInput = discipline;
      m_inputResampler.reset ();
      m_inputClock.reset (timing.arrivalMonotonicNs, inputFrames, m_inputSampleRate);
      QMutexLocker lock {&m_timingMutex};
      m_timingStatistics.clockCorrectionPpm = 0;
    }
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
    {
      if (!m_positionedStarted)
        {
          m_positionedPeriodUtcMs = m_forceArrivalAnchor ? firstArrival
            : m_stream_clock.timestamp (firstArrival);
          m_positionedFrame = 0;
          m_continuousClockRemainder = 0;
          m_positionedStarted = true;
        }
    }
  else if (!m_positionedStarted)
    {
      auto const now = m_forceArrivalAnchor ? firstArrival : m_stream_clock.timestamp (firstArrival);
      auto const offset = m_periodOrigin == PeriodOrigin::UTC ? now % periodMs : 0;
      beginPositionedPeriod (now - offset);
      m_positionedStarted = true;
      // A read observation supplies the sub-period arrival estimate.
      if (timing.arrivalUtcMs > 0
          || m_stream_clock.reference () == AudioStreamClock::Reference::CaptureAnchor)
        {
          auto const frames = offset * m_inputSampleRate / 1000;
          // Both period buffers and the FIR history start at zero. Publish
          // whole silent steps together and keep the partial step for live PCM.
          auto const step = m_samplesPerFFT * m_downSampleFactor;
          auto const whole = frames / step * step;
          if (m_period >= 120 && whole > 0 && whole / m_downSampleFactor <= d2Capacity)
            {
              ReceiveAudio prefix;
              {
                QMutexLocker lock {&dec_data_mutex ()};
                if (dec_data_input_blocked ())
                  {
                    resetPositionedInput ();
                    return size;
                  }
                m_positionedFrame = whole;
                auto const end = int (whole / m_downSampleFactor);
                m_receiveAudioProducer.setFrames (end);
                prefix = m_receiveAudioProducer.capture (end, m_period, true);
              }
              Q_EMIT framesWritten (prefix->end ());
              Q_EMIT audioBlock (prefix);
            }
          if (!writePositionedSilence (frames - m_positionedFrame)) return -1;
        }
    }
  if (continuing && timing.omittedFrames)
    {
      auto frames = timing.omittedFrames;
      if (m_disciplinedInput && m_receivePolicy == ReceivePolicy::ContinuousJtty)
        {
          auto const end = m_inputResampler.mappedEndFrames ();
          auto const next = std::ceil (end + static_cast<long double> (frames) / inputStep);
          if (next >= static_cast<long double> (std::numeric_limits<quint64>::max ())) return -1;
          frames = quint64 (next - std::ceil (end));
          finishResampledPrefix ();
          endContinuousReception (JttyReceiveReason::Overrun);
          m_inputClock.rebase (next);
          m_disciplinedInput = true;
        }
      else if (m_disciplinedInput)
        {
          auto gap = m_inputResampler.advanceGap (frames, inputStep);
          if (!gap.valid || !writePositionedFrames (
                reinterpret_cast<char const *> (gap.prefix.data ()), gap.prefix.size ())) return -1;
          frames = gap.omittedFrames;
        }
      if (!writePositionedGap (frames)) return -1;
      noteTiming (timing.omittedFrames, 0, 0, false, false);
    }
  if (m_disciplinedInput)
    {
      auto pcm = m_inputResampler.process (reinterpret_cast<qint16 const *> (data), inputFrames,
                                         continuing ? inputStep : 1.);
      if (!m_inputResampler.valid () || !writePositionedFrames (
            reinterpret_cast<char const *> (pcm.data ()), pcm.size ())) return -1;
    }
  else if (!writePositionedFrames (data, inputFrames)) return -1;
  return size;
}

qint64 Detector::writeData (char const * data, qint64 maxSize)
{
  if (!m_inputRateSupported || maxSize < 0) return -1;
  auto const bytes_per_frame = static_cast<qint64> (bytesPerFrame ());
  Q_ASSERT (!(maxSize % bytes_per_frame));
  qint64 const frames_received = maxSize / bytes_per_frame;
  QVector<qint64> frame_counts;
  QVector<ReceiveAudio> audio;
  bool continuousNotify = false;
  bool const continuous = m_receivePolicy == ReceivePolicy::ContinuousJtty;
  qint64 const now_ms = m_positionedWrite ? m_positionedPeriodUtcMs : m_stream_clock.timestamp (
    QDateTime::currentMSecsSinceEpoch ());
  if (!m_positionedWrite) m_stream_clock.advance (frames_received);
  qint64 const period_ms = static_cast<qint64> (1000.0 * m_period);
  qint64 const day_ms = now_ms % 86400000;
  qint64 const mstr = continuous ? 0 : day_ms % period_ms;

  if (dec_data_input_blocked ())
    {
      endContinuousReception (JttyReceiveReason::Replay);
      return maxSize;
    }

  {
    QMutexLocker lock {&dec_data_mutex ()};
    auto& producer = m_receiveAudioProducer.data ();
    if (dec_data_input_blocked ())
      {
        endContinuousReception (JttyReceiveReason::Replay);
        return maxSize;
      }
    if(!m_positionedWrite && !continuous && m_last_period_offset_ms >= 0 && mstr < m_last_period_offset_ms) {
      resetPeriodBuffer ();
    }
    if (!m_positionedWrite && !continuous && !m_receiveAudioProducer.frames ())
      m_receiveAudioProducer.setLocalPeriodStart (now_ms - mstr);
    m_last_period_offset_ms = mstr;
    if (continuous) continuousNotify = m_jttyPublisher.begin (now_ms);

    // these are in terms of input frames (not down sampled)
    auto const initialFrames = m_receiveAudioProducer.frames ();
    qint64 const remainingD2Frames = (initialFrames >= 0 && initialFrames < d2Capacity)
      ? d2Capacity - initialFrames : 0;
    size_t const framesAcceptable (continuous
      ? static_cast<size_t> (frames_received)
      : static_cast<size_t> (remainingD2Frames) * m_downSampleFactor);
    size_t const framesAccepted (qMin (static_cast<size_t> (frames_received), framesAcceptable));

    if (framesAccepted < static_cast<size_t> (frames_received)) {
      auto const frames_dropped = frames_received
        - static_cast<qint64> (framesAccepted);
      qDebug () << "dropped " << frames_dropped
                  << " frames of data on the floor!"
                  << m_receiveAudioProducer.frames () << mstr;
    }

    for (size_t remaining = framesAccepted; remaining; ) {
      if (!continuous
          && (m_receiveAudioProducer.frames () < 0
              || m_receiveAudioProducer.frames () >= d2Capacity)) {
        break;
      }
      size_t const numFramesProcessed (qMin (
        static_cast<size_t> (m_samplesPerFFT) * m_downSampleFactor - m_bufferPos, remaining));

      if(m_downSampleFactor > 1) {
        store (&data[(framesAccepted - remaining) * bytesPerFrame ()],
               numFramesProcessed, &m_buffer[m_bufferPos]);
        m_bufferPos += numFramesProcessed;

        if(m_bufferPos == static_cast<unsigned> (m_samplesPerFFT) * m_downSampleFactor) {
          qint32 framesToProcess (m_samplesPerFFT * m_downSampleFactor);
          qint32 framesAfterDownSample (m_samplesPerFFT);
          if (continuous) {
            fil4_state_ (m_buffer.data (), &framesToProcess, m_jttyOutput.data (),
                         &framesAfterDownSample, m_downsampleState.data ());
            continuousNotify = m_jttyPublisher.append (m_jttyOutput.data (), framesAfterDownSample)
              || continuousNotify;
          } else {
            auto const currentFrames = m_receiveAudioProducer.frames ();
            qint64 const remainingCapacity = (currentFrames >= 0 && currentFrames < d2Capacity)
              ? d2Capacity - currentFrames : 0;
            qint32 const maxInputFrames = static_cast<qint32> (std::min<qint64> (
              framesToProcess,
              remainingCapacity * std::min<qint64> (m_downSampleFactor, fil4DownSampleFactor)));
            framesToProcess = maxInputFrames - maxInputFrames % fil4DownSampleFactor;
            if (framesToProcess > 0) {
              framesAfterDownSample = framesToProcess / fil4DownSampleFactor;
              fil4_state_(&m_buffer[0], &framesToProcess,
                  &producer.d2[currentFrames],
                  &framesAfterDownSample, m_downsampleState.data ());
              m_receiveAudioProducer.setFrames (currentFrames + framesAfterDownSample);
            }
          }
          if (!continuous
              && m_receiveAudioProducer.frames () > m_receiveAudioProducer.capturedEnd ()) {
            frame_counts << m_receiveAudioProducer.frames ();
            audio << m_receiveAudioProducer.capture (m_receiveAudioProducer.frames (), m_period);
          }
          m_bufferPos = 0;
        }

      } else if (continuous) {
        store (&data[(framesAccepted - remaining) * bytesPerFrame ()],
               numFramesProcessed, m_jttyOutput.data () + m_bufferPos);
        m_bufferPos += numFramesProcessed;
        if (m_bufferPos == static_cast<unsigned> (m_samplesPerFFT)) {
          continuousNotify = m_jttyPublisher.append (m_jttyOutput.data (), m_bufferPos)
            || continuousNotify;
          m_bufferPos = 0;
        }
      } else {
        auto const currentFrames = m_receiveAudioProducer.frames ();
        size_t const availableFrames = (currentFrames >= 0 && currentFrames < d2Capacity)
          ? static_cast<size_t> (d2Capacity - currentFrames) : size_t {0};
        size_t const framesToStore = std::min (numFramesProcessed, availableFrames);
        if (framesToStore > 0) {
          store (&data[(framesAccepted - remaining) * bytesPerFrame ()],
                 framesToStore, &producer.d2[currentFrames]);
          m_receiveAudioProducer.setFrames (currentFrames + static_cast<int> (framesToStore));
          m_bufferPos += framesToStore;
          if (m_bufferPos == static_cast<unsigned> (m_samplesPerFFT)) {
            if (m_receiveAudioProducer.frames () > m_receiveAudioProducer.capturedEnd ()) {
              frame_counts << m_receiveAudioProducer.frames ();
              audio << m_receiveAudioProducer.capture (m_receiveAudioProducer.frames (), m_period);
            }
            m_bufferPos = 0;
          }
        }
      }
      remaining -= numFramesProcessed;
    }
  }

  for (auto frames : frame_counts) {
    Q_EMIT framesWritten (frames);
  }
  for (auto const& block : audio) Q_EMIT audioBlock (block);
  if (continuousNotify) Q_EMIT continuousAudioAvailable (m_jttyPublisher.mailbox ());

    // we drop any data past the end of the buffer on the floor until
    // the next period starts
    return maxSize;
}
