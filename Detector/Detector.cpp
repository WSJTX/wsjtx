#include "Detector.hpp"

#include <QDateTime>
#include <QMutexLocker>
#include <QThread>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "DecDataMutex.hpp"
#include "commons.h"

#include "moc_Detector.cpp"

namespace
{
  constexpr qint64 d2Capacity = NTMAX * RX_SAMPLE_RATE;
  static_assert (d2Capacity == static_cast<qint64> (sizeof (dec_data_t::d2)
                                                    / sizeof (dec_data_t::d2[0])),
                 "d2 capacity must match dec_data_t::d2");

  RxStreamReason toRxReason (JttyReceiveReason reason) noexcept
  {
    switch (reason)
      {
      case JttyReceiveReason::Started: return RxStreamReason::Started;
      case JttyReceiveReason::MonitorStopped: return RxStreamReason::MonitorStopped;
      case JttyReceiveReason::SourceChanged: return RxStreamReason::SourceChanged;
      case JttyReceiveReason::ModeChanged: return RxStreamReason::ModeChanged;
      case JttyReceiveReason::InputError: return RxStreamReason::InputError;
      case JttyReceiveReason::Overrun: return RxStreamReason::Overrun;
      case JttyReceiveReason::Transmission: return RxStreamReason::Transmission;
      case JttyReceiveReason::FrequencyChanged: return RxStreamReason::FrequencyChanged;
      case JttyReceiveReason::Replay: return RxStreamReason::Replay;
      }
    return RxStreamReason::MonitorStopped;
  }

  JttyReceiveReason toJttyReason (RxStreamReason reason) noexcept
  {
    switch (reason)
      {
      case RxStreamReason::Started: return JttyReceiveReason::Started;
      case RxStreamReason::MonitorStopped: return JttyReceiveReason::MonitorStopped;
      case RxStreamReason::SourceChanged: return JttyReceiveReason::SourceChanged;
      case RxStreamReason::ModeChanged: return JttyReceiveReason::ModeChanged;
      case RxStreamReason::InputError: return JttyReceiveReason::InputError;
      case RxStreamReason::Overrun: return JttyReceiveReason::Overrun;
      case RxStreamReason::Transmission: return JttyReceiveReason::Transmission;
      case RxStreamReason::FrequencyChanged: return JttyReceiveReason::FrequencyChanged;
      case RxStreamReason::Replay: return JttyReceiveReason::Replay;
      }
    return JttyReceiveReason::MonitorStopped;
  }
}

class Detector::SinkAdapter final : public RxStreamSink
{
public:
  explicit SinkAdapter (Detector& owner, bool suppressUnpositionedCapture = false)
    : owner_ {owner}
    , suppressUnpositionedCapture_ {suppressUnpositionedCapture}
  {
  }

  void onSessionBegin (RxSessionBegin const& begin) override
  {
    if (owner_.m_receivePolicy == ReceivePolicy::ContinuousJtty)
      {
        continuousNotify_ = owner_.m_jttyPublisher.begin (
          begin.anchor.utcMs, toJttyReason (begin.reason)) || continuousNotify_;
        return;
      }
    if (!begin.anchor.positioned) return;

    auto const periodMs = std::llround (owner_.m_period * 1000);
    if (periodMs <= 0) return;
    auto const offsetMs = owner_.m_periodOrigin == PeriodOrigin::UTC
      ? begin.anchor.utcMs % periodMs : qint64 {0};
    owner_.beginPositionedPeriod (begin.anchor.utcMs - offsetMs,
                                  begin.anchor.estimatedTiming, *this);
    if (begin.anchor.hasSubPeriodArrival && offsetMs > 0)
      {
        auto const frames12k = offsetMs * RX_SAMPLE_RATE / 1000;
        auto const step = qint64 {owner_.m_samplesPerFFT};
        auto const whole = frames12k / step * step;
        if (owner_.m_period >= 120 && whole > 0 && whole <= d2Capacity)
          {
            ReceiveAudio prefix;
            {
              QMutexLocker lock {&dec_data_mutex ()};
              if (dec_data_input_blocked ())
                {
                  owner_.m_conditioner.resetPositionedState ();
                  return;
                }
              owner_.m_positionedFrame12k = whole;
              auto const end = static_cast<int> (whole);
              owner_.m_receiveAudioProducer.setFrames (end);
              prefix = owner_.m_receiveAudioProducer.capture (end, owner_.m_period, true);
            }
            pushAudio (std::move (prefix));
          }
        auto const partial = frames12k - owner_.m_positionedFrame12k;
        if (partial > 0 && !owner_.appendPositionedSilence (partial, *this))
          owner_.m_conditioner.resetPositionedState ();
      }
  }

  void onSamples (RxSamplesView const& view) override
  {
    if (owner_.m_receivePolicy == ReceivePolicy::ContinuousJtty)
      {
        continuousNotify_ = owner_.m_jttyPublisher.append (view.samples, view.count)
          || continuousNotify_;
        return;
      }
    if (view.positioned)
      {
        if (!owner_.appendPositionedSamples (view.samples, view.count, *this))
          owner_.m_conditioner.resetPositionedState ();
        return;
      }
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return;
    auto const currentFrames = owner_.m_receiveAudioProducer.frames ();
    qint64 const remainingCapacity = (currentFrames >= 0 && currentFrames < d2Capacity)
      ? d2Capacity - currentFrames : 0;
    auto const copyCount = std::min<qint64> (view.count, remainingCapacity);
    if (copyCount > 0)
      {
        std::copy_n (view.samples, copyCount,
                     &owner_.m_receiveAudioProducer.data ().d2[currentFrames]);
        owner_.m_receiveAudioProducer.setFrames (
          currentFrames + static_cast<int> (copyCount));
      }
    if (!suppressUnpositionedCapture_
        && owner_.m_receiveAudioProducer.frames () > owner_.m_receiveAudioProducer.capturedEnd ())
      {
        pushAudio (owner_.m_receiveAudioProducer.capture (
          owner_.m_receiveAudioProducer.frames (), owner_.m_period));
      }
  }

  void onGap (RxGapEvent const& gap) override
  {
    if (owner_.m_receivePolicy == ReceivePolicy::Timed)
      {
        if (!owner_.appendPositionedGap (gap.omittedSamples12k, *this))
          owner_.m_conditioner.resetPositionedState ();
      }
  }

  void onDiscontinuity (RxDiscontinuityEvent const& disc) override
  {
    if (disc.sealActive && owner_.m_receivePolicy == ReceivePolicy::Timed)
      {
        if (!owner_.sealPositionedPeriod (*this))
          owner_.m_conditioner.resetPositionedState ();
      }
  }

  void onSessionEnd (RxSessionEnd const& end) override
  {
    if (owner_.m_receivePolicy == ReceivePolicy::ContinuousJtty)
      {
        continuousNotify_ = owner_.m_jttyPublisher.end (toJttyReason (end.reason))
          || continuousNotify_;
      }
  }

  void onTimingStatus (QString const& message) override
  {
    statusMessages_.push_back (message);
  }

  void onTimingStatistics (AudioInputTimingStatistics const& stats) override
  {
    statistics_.push_back (stats);
  }

  void pushAudio (ReceiveAudio block)
  {
    if (!block) return;
    frameCounts_.push_back (block->end ());
    audioBlocks_.push_back (std::move (block));
  }

  QVector<qint64> frameCounts_;
  QVector<ReceiveAudio> audioBlocks_;
  QVector<QString> statusMessages_;
  QVector<AudioInputTimingStatistics> statistics_;
  bool continuousNotify_ {false};

private:
  Detector& owner_;
  bool suppressUnpositionedCapture_ {false};
};

Detector::Detector (unsigned frameRate, double periodLengthInSeconds,
                    unsigned downSampleFactor, QObject * parent)
  : AudioDevice (parent)
  , m_conditioner (frameRate, downSampleFactor)
  , m_period (periodLengthInSeconds)
{
  SinkAdapter sink {*this};
  syncConditionerPolicies (false, sink);
  clear ();
}

void Detector::syncConditionerPolicies (bool discardPending, SinkAdapter& sink)
{
  m_conditioner.setGapPolicy (
    m_receivePolicy == ReceivePolicy::ContinuousJtty
      ? RxStreamGapPolicy::BreakSession
      : RxStreamGapPolicy::PreserveTimeline);
  RxStreamRecoveryPolicy recovery;
  if (m_receivePolicy == ReceivePolicy::Timed
      && m_periodOrigin == PeriodOrigin::UTC)
    {
      recovery.mode = RxStreamRecoveryPolicy::Mode::UtcBoundary;
      recovery.periodMs = std::llround (m_period * 1000);
    }
  else
    {
      recovery.mode = RxStreamRecoveryPolicy::Mode::Immediate;
      recovery.periodMs = 0;
    }
  m_conditioner.setRecoveryPolicy (recovery, discardPending,
                                   dec_data_input_blocked (), sink);
}

void Detector::emitPendingAudio (SinkAdapter& sink)
{
  auto frameCounts = std::move (sink.frameCounts_);
  auto audioBlocks = std::move (sink.audioBlocks_);
  sink.frameCounts_.clear ();
  sink.audioBlocks_.clear ();
  for (auto frames : frameCounts)
    Q_EMIT framesWritten (frames);
  for (auto const& block : audioBlocks)
    Q_EMIT audioBlock (block);
}

void Detector::emitPending (SinkAdapter& sink)
{
  auto stats = std::move (sink.statistics_);
  auto messages = std::move (sink.statusMessages_);
  bool const continuousNotify = sink.continuousNotify_;
  sink.statistics_.clear ();
  sink.statusMessages_.clear ();
  sink.continuousNotify_ = false;
  for (auto const& item : stats)
    Q_EMIT receiveTimingStatistics (item);
  for (auto const& message : messages)
    Q_EMIT receiveTimingStatus (message);
  emitPendingAudio (sink);
  if (continuousNotify)
    Q_EMIT continuousAudioAvailable (m_jttyPublisher.mailbox ());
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
  SinkAdapter sink {*this};
  bool const resetTimedPositioned = m_conditioner.setBlockSize (
    n, dec_data_input_blocked (), m_receivePolicy == ReceivePolicy::Timed, sink);
  emitPendingAudio (sink);
  if (resetTimedPositioned) clear ();
  m_samplesPerFFT = static_cast<qint32> (n);
  emitPending (sink);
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
      SinkAdapter sink {*this};
      if (m_conditioner.hasPendingCatchup ())
        m_conditioner.endSession (RxStreamReason::SourceChanged,
                                  dec_data_input_blocked (), sink);
      emitPendingAudio (sink);
      m_period = period;
      m_periodOrigin = origin;
      syncConditionerPolicies (true, sink);
      if (m_receivePolicy == ReceivePolicy::Timed)
        m_conditioner.clearPositionedStart ();
      m_last_period_offset_ms = -1;
      if (m_receivePolicy == ReceivePolicy::Timed) clear ();
      emitPending (sink);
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
  m_conditioner.clearPositionedStart ();
  m_conditioner.clearRecoveryBoundary ();
  m_conditioner.resetDownsampleState ();
  SinkAdapter sink {*this};
  syncConditionerPolicies (false, sink);
  m_last_period_offset_ms = -1;
  clear ();
  emitPending (sink);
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
  SinkAdapter sink {*this};
  m_conditioner.setContextToken (context, dec_data_input_blocked (), sink);
  m_receiveContext = context;
  m_jttyPublisher.setContext (context);
  emitPending (sink);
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
  SinkAdapter sink {*this};
  m_conditioner.finishInput (toRxReason (m_inputStopReason),
                             dec_data_input_blocked (), sink);
  m_inputStopReason = JttyReceiveReason::MonitorStopped;
  emitPending (sink);
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
    Q_EMIT continuousReceptionStopped (m_jttyPublisher.mailbox ());
}

void Detector::inputInterrupted ()
{
  SinkAdapter sink {*this};
  m_conditioner.inputInterrupted (dec_data_input_blocked (), sink);
  emitPending (sink);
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
  SinkAdapter sink {*this};
  m_conditioner.endSession (toRxReason (reason), dec_data_input_blocked (), sink);
  emitPending (sink);
}

void Detector::setStreamDescriptor (AudioStreamDescriptor descriptor)
{
  SinkAdapter sink {*this};
  m_conditioner.setStreamDescriptor (descriptor, dec_data_input_blocked (), sink);
  emitPendingAudio (sink);
  m_last_period_offset_ms = -1;
  clear ();
  emitPending (sink);
}

void Detector::flushBufferedFrames (qint64 frameLimit)
{
  if (m_receivePolicy == ReceivePolicy::ContinuousJtty)
    {
      endContinuousReception (JttyReceiveReason::MonitorStopped);
      return;
    }
  qint64 const limit = std::clamp<qint64> (frameLimit, 0, d2Capacity);
  qint64 remaining {0};
  {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return;
    auto const currentFrames = m_receiveAudioProducer.frames ();
    if (currentFrames >= 0 && currentFrames < limit)
      remaining = limit - currentFrames;
  }

  SinkAdapter flushSink {*this, /*suppressUnpositionedCapture=*/true};
  if (remaining > 0)
    m_conditioner.flushPaddedUpTo (remaining, 0, flushSink);

  qint64 framesWritten {0};
  ReceiveAudio audio;
  {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return;
    framesWritten = std::min<qint64> (limit, m_receiveAudioProducer.frames ());
    if (framesWritten <= m_receiveAudioProducer.capturedEnd ()) return;
    audio = m_receiveAudioProducer.capture (static_cast<int> (framesWritten), m_period);
  }
  Q_EMIT this->framesWritten (framesWritten);
  Q_EMIT audioBlock (audio);
}

bool Detector::reset ()
{
  SinkAdapter sink {*this};
  m_conditioner.reset (dec_data_input_blocked (), sink);
  emitPendingAudio (sink);
  clear ();
  emitPending (sink);
  // don't call base class reset because it calls seek(0) which causes
  // a warning
  return isOpen ();
}

void Detector::clear ()
{
  QMutexLocker lock {&dec_data_mutex ()};
  m_conditioner.discardPartialBuffer ();
  if (dec_data_input_blocked ()) return;
  resetPeriodBuffer ();
}

void Detector::resetPeriodBuffer ()
{
  m_receiveAudioProducer.reset (m_period);
  m_conditioner.discardPartialBuffer ();
}

void Detector::beginPositionedPeriod (qint64 utcMs, bool estimatedTiming,
                                      SinkAdapter& sink)
{
  // Deliver all blocks belonging to the outgoing period before resetting the
  // producer epoch; ReceiveAudioConsumer rejects blocks whose epoch no longer
  // matches source->epoch.
  emitPendingAudio (sink);
  QMutexLocker lock {&dec_data_mutex ()};
  m_receiveAudioProducer.reset (m_period);
  m_positionedPeriodUtcMs = utcMs;
  m_positionedFrame12k = 0;
  m_positionedBlockPhase = 0;
  m_positionedEstimatedTiming = estimatedTiming;
  m_receiveAudioProducer.setPeriodTiming (utcMs, estimatedTiming);
}

AudioInputTimingStatistics Detector::timingStatistics () const
{
  return m_conditioner.timingStatistics ();
}

bool Detector::sealPositionedPeriod (SinkAdapter& sink)
{
  if (!m_conditioner.positionedStarted ()) return true;
  auto const periodFrames = std::min<qint64> (
    d2Capacity, std::llround (m_period * RX_SAMPLE_RATE));
  {
    QMutexLocker lock {&dec_data_mutex ()};
    if (dec_data_input_blocked ()) return false;
    auto& producer = m_receiveAudioProducer;
    if (producer.frames () < 0) return true;
    if (producer.frames () < periodFrames)
      {
        std::fill (producer.data ().d2 + producer.frames (),
                   producer.data ().d2 + periodFrames, short {0});
        producer.setFrames (static_cast<int> (periodFrames));
      }
    if (producer.capturedEnd () >= periodFrames) return true;
    // Periodic DSP advances one analysis step per notification.
    while (producer.capturedEnd () < periodFrames)
      {
        auto const end = std::min<qint64> (periodFrames,
          (producer.capturedEnd () / m_samplesPerFFT + 1) * m_samplesPerFFT);
        sink.pushAudio (producer.capture (static_cast<int> (end), m_period));
      }
  }
  m_positionedFrame12k = std::llround (m_period * RX_SAMPLE_RATE);
  m_positionedBlockPhase = 0;
  return true;
}

bool Detector::appendPositionedSamples (qint16 const * samples, qint64 count,
                                        SinkAdapter& sink)
{
  auto const periodFrames12k = std::llround (m_period * RX_SAMPLE_RATE);
  auto const periodMs = std::llround (m_period * 1000);
  if (periodFrames12k <= 0 || periodMs <= 0
      || m_positionedFrame12k < 0 || m_positionedFrame12k > periodFrames12k) return true;
  qint64 offset = 0;
  while (offset < count)
    {
      if (m_positionedFrame12k == periodFrames12k)
        beginPositionedPeriod (m_positionedPeriodUtcMs + periodMs,
                               m_positionedEstimatedTiming, sink);
      auto const take = std::min (count - offset, periodFrames12k - m_positionedFrame12k);
      {
        QMutexLocker lock {&dec_data_mutex ()};
        if (dec_data_input_blocked ()) return false;
        auto const currentFrames = m_receiveAudioProducer.frames ();
        qint64 const remainingCapacity = (currentFrames >= 0 && currentFrames < d2Capacity)
          ? d2Capacity - currentFrames : 0;
        auto const storable = std::min (take, remainingCapacity);
        if (storable > 0)
          {
            std::copy_n (samples + offset, storable,
                         &m_receiveAudioProducer.data ().d2[currentFrames]);
            m_receiveAudioProducer.setFrames (
              currentFrames + static_cast<int> (storable));
          }
        m_positionedFrame12k += take;
        m_positionedBlockPhase += take;
        while (m_positionedBlockPhase >= m_samplesPerFFT)
          {
            m_positionedBlockPhase -= m_samplesPerFFT;
            auto const targetEnd = std::min<qint64> (
              m_receiveAudioProducer.frames (),
              m_positionedFrame12k - m_positionedBlockPhase);
            if (targetEnd > m_receiveAudioProducer.capturedEnd ())
              sink.pushAudio (m_receiveAudioProducer.capture (
                static_cast<int> (targetEnd), m_period));
          }
        if (m_positionedFrame12k == periodFrames12k)
          {
            auto const targetEnd = std::min<qint64> (
              m_receiveAudioProducer.frames (),
              std::min<qint64> (d2Capacity, periodFrames12k));
            if (targetEnd > m_receiveAudioProducer.capturedEnd ())
              sink.pushAudio (m_receiveAudioProducer.capture (
                static_cast<int> (targetEnd), m_period));
            m_positionedBlockPhase = 0;
          }
      }
      offset += take;
    }
  return true;
}

bool Detector::appendPositionedSilence (qint64 count, SinkAdapter& sink)
{
  auto const periodFrames12k = std::llround (m_period * RX_SAMPLE_RATE);
  auto const periodMs = std::llround (m_period * 1000);
  if (periodFrames12k <= 0 || periodMs <= 0
      || m_positionedFrame12k < 0 || m_positionedFrame12k > periodFrames12k) return true;
  while (count > 0)
    {
      if (m_positionedFrame12k == periodFrames12k)
        beginPositionedPeriod (m_positionedPeriodUtcMs + periodMs,
                               m_positionedEstimatedTiming, sink);
      auto const take = std::min (count, periodFrames12k - m_positionedFrame12k);
      {
        QMutexLocker lock {&dec_data_mutex ()};
        if (dec_data_input_blocked ()) return false;
        auto const currentFrames = m_receiveAudioProducer.frames ();
        qint64 const remainingCapacity = (currentFrames >= 0 && currentFrames < d2Capacity)
          ? d2Capacity - currentFrames : 0;
        auto const storable = std::min (take, remainingCapacity);
        if (storable > 0)
          {
            std::fill_n (&m_receiveAudioProducer.data ().d2[currentFrames],
                         storable, qint16 {0});
            m_receiveAudioProducer.setFrames (
              currentFrames + static_cast<int> (storable));
          }
        m_positionedFrame12k += take;
        m_positionedBlockPhase += take;
        while (m_positionedBlockPhase >= m_samplesPerFFT)
          {
            m_positionedBlockPhase -= m_samplesPerFFT;
            auto const targetEnd = std::min<qint64> (
              m_receiveAudioProducer.frames (),
              m_positionedFrame12k - m_positionedBlockPhase);
            if (targetEnd > m_receiveAudioProducer.capturedEnd ())
              sink.pushAudio (m_receiveAudioProducer.capture (
                static_cast<int> (targetEnd), m_period));
          }
        if (m_positionedFrame12k == periodFrames12k)
          {
            auto const targetEnd = std::min<qint64> (
              m_receiveAudioProducer.frames (),
              std::min<qint64> (d2Capacity, periodFrames12k));
            if (targetEnd > m_receiveAudioProducer.capturedEnd ())
              sink.pushAudio (m_receiveAudioProducer.capture (
                static_cast<int> (targetEnd), m_period));
            m_positionedBlockPhase = 0;
          }
      }
      count -= take;
    }
  return true;
}

bool Detector::appendPositionedGap (quint64 omittedSamples12k, SinkAdapter& sink)
{
  auto const periodFrames12k = std::llround (m_period * RX_SAMPLE_RATE);
  auto const periodMs = std::llround (m_period * 1000);
  if (periodFrames12k <= 0 || periodMs <= 0
      || m_positionedFrame12k < 0 || m_positionedFrame12k > periodFrames12k) return true;
  auto const wholePeriods = omittedSamples12k / quint64 (periodFrames12k) + 2;
  if (wholePeriods > quint64 ((std::numeric_limits<qint64>::max ()
                               - m_positionedPeriodUtcMs) / periodMs))
    return true;
  if (m_positionedFrame12k == periodFrames12k)
    beginPositionedPeriod (m_positionedPeriodUtcMs + periodMs,
                           m_positionedEstimatedTiming, sink);
  if (omittedSamples12k >= quint64 (periodFrames12k - m_positionedFrame12k))
    {
      auto const remainingInPeriod = periodFrames12k - m_positionedFrame12k;
      if (!appendPositionedSilence (remainingInPeriod, sink)) return false;
      omittedSamples12k -= quint64 (remainingInPeriod);
      auto const skipped = omittedSamples12k / quint64 (periodFrames12k);
      if (skipped) m_conditioner.noteSkippedPeriods (skipped, sink);
      beginPositionedPeriod (m_positionedPeriodUtcMs + qint64 (skipped + 1) * periodMs,
                             m_positionedEstimatedTiming, sink);
      omittedSamples12k %= quint64 (periodFrames12k);
    }
  if (omittedSamples12k)
    return appendPositionedSilence (static_cast<qint64> (omittedSamples12k), sink);
  return true;
}

qint64 Detector::writeInputBlock (char const * data, qint64 size,
                                  AudioInputBlockTiming const& timing)
{
  auto const rate = m_conditioner.inputSampleRate ();
  auto const periodMs = std::llround (m_period * 1000);
  auto const periodFrames = std::llround (m_period * rate);
  if (!m_conditioner.inputRateSupported () || rate <= 0 || size < 0
      || size % qint64 (bytesPerFrame ()) || periodMs <= 0 || periodFrames <= 0)
    return -1;
  SinkAdapter sink {*this};
  auto const written = m_conditioner.processInputBlock (
    data, size, channel (), timing, QDateTime::currentMSecsSinceEpoch (),
    dec_data_input_blocked (), sink);
  emitPending (sink);
  return written;
}

qint64 Detector::writeData (char const * data, qint64 maxSize)
{
  if (!m_conditioner.inputRateSupported () || maxSize < 0) return -1;
  auto const wallMs = QDateTime::currentMSecsSinceEpoch ();
  bool const continuous = m_receivePolicy == ReceivePolicy::ContinuousJtty;
  if (!continuous)
    {
      qint64 const now_ms = m_conditioner.peekUnpositionedTimestamp (wallMs);
      qint64 const period_ms = static_cast<qint64> (1000.0 * m_period);
      qint64 const day_ms = now_ms % 86400000;
      qint64 const mstr = day_ms % period_ms;
      QMutexLocker lock {&dec_data_mutex ()};
      if (!dec_data_input_blocked ())
        {
          if (m_last_period_offset_ms >= 0 && mstr < m_last_period_offset_ms)
            resetPeriodBuffer ();
          if (!m_receiveAudioProducer.frames ())
            m_receiveAudioProducer.setLocalPeriodStart (now_ms - mstr);
          m_last_period_offset_ms = mstr;
        }
    }
  SinkAdapter sink {*this};
  auto const written = m_conditioner.processUnpositionedBlock (
    data, maxSize, channel (), wallMs, dec_data_input_blocked (), sink);
  emitPending (sink);
  return written;
}
