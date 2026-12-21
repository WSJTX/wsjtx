#include "soundin.h"

#include <cstdlib>
#include <cmath>
#include <iomanip>
#include <QAudioFormat>
#include <QSysInfo>
#include <QDebug>
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
#include <QMediaDevices>
#include <algorithm>
#endif

#include "Logger.hpp"

#include "moc_soundin.cpp"

void SoundInput::updateStreamInterruption (QAudio::State state, QAudio::Error error)
{
  bool interrupted = state == QAudio::IdleState || state == QAudio::SuspendedState;
#if QT_VERSION >= QT_VERSION_CHECK (5, 10, 0) && QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
  interrupted = interrupted || state == QAudio::InterruptedState;
#endif
  bool const newError = error != QAudio::NoError && error != m_lastStreamError;
  if (interrupted || newError)
    {
      if (!m_interruptionReported && m_sink) m_sink->inputInterrupted ();
      m_interruptionReported = true;
    }
  else if (state == QAudio::ActiveState)
    {
      m_interruptionReported = false;
    }
  // CoreAudio can retain UnderrunError after Active resumes; only a new error or interruption ends reception.
  m_lastStreamError = error;
}

bool SoundInput::checkStream ()
{
  return m_stream && checkStream (m_stream->state (), m_stream->error ());
}

bool SoundInput::checkStream (QAudio::State state, QAudio::Error streamError)
{
  if (m_failurePending) return false;
  updateStreamInterruption (state, streamError);
  QString message;
  switch (streamError)
    {
    case QAudio::NoError:
    case QAudio::UnderrunError:
      return true;
    case QAudio::OpenError:
      message = tr ("An error opening the audio input device has occurred.");
      break;
    case QAudio::IOError:
      message = tr ("An error occurred during read from the audio input device.");
      break;
    case QAudio::FatalError:
      message = tr ("Non-recoverable error, audio input device not usable at this time.");
      break;
    default:
      return false;
    }

  m_failurePending = true;
  if (m_healthTimer) m_healthTimer->stop ();
  if (!m_destroying) clearStreamDescriptor ();
  // The stateChanged sender must survive this callback. A replacement may open before cleanup runs.
  QMetaObject::invokeMethod (this, [this, sequence = m_streamSequence, message] {
    if (sequence == m_streamSequence) reportDeviceUnavailable (message);
  }, Qt::QueuedConnection);
  return false;
}

void SoundInput::publishStreamDescriptor ()
{
  if (!m_stream)
    {
      return;
    }

  auto descriptor = audioStreamDescriptorFromQAudioFormat (m_stream->format ());
  if (descriptor.isValid ())
    {
      descriptor.clock_domain =
        AudioStreamDescriptor::ClockDomain::DeviceClock;
      descriptor.timing_evidence =
        AudioStreamDescriptor::TimingEvidence::PositionCountable;
      descriptor.can_report_discontinuities = false;
      setStreamDescriptor (descriptor);
    }
  else
    {
      LOG_WARN ("Opened input audio stream has an unrecognized format");
    }
}

void SoundInput::start(AudioDeviceInfo const& requestedDevice, int framesPerBuffer, AudioDevice * sink
                       , unsigned downSampleFactor, AudioDevice::Channel channel)
{
  Q_ASSERT (sink);

  stop ();
  m_suspended = false;

  auto device = requestedDevice;
  if (device.isNull ())
    {
      return;
    }
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  auto const devices = QMediaDevices::audioInputs ();
  auto const currentDevice = std::find_if (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& current) {
    return current.id () == device.id ();
  });
  if (currentDevice == devices.cend ())
    {
      reportDeviceUnavailable (tr ("The selected audio input device is not available."));
      return;
    }
  device = *currentDevice;
#endif

  m_sink = sink;

  QAudioFormat format (device.preferredFormat());
//  qDebug () << "Preferred audio input format:" << format;
  format.setChannelCount (AudioDevice::Mono == channel ? 1 : 2);
  format.setSampleRate (12000 * downSampleFactor);
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  format.setSampleFormat (QAudioFormat::Int16);
#else
  format.setCodec ("audio/pcm");
  format.setSampleType (QAudioFormat::SignedInt);
  format.setSampleSize (16);
  format.setByteOrder (QAudioFormat::Endian (QSysInfo::ByteOrder));
#endif
  if (!format.isValid ())
    {
      Q_EMIT error (tr ("Requested input audio format is not valid."));
      return;
    }
  else if (!device.isFormatSupported (format))
    {
//      qDebug () << "Nearest supported audio format:" << device.nearestFormat (format);
      Q_EMIT error (tr ("Requested input audio format is not supported on device."));
      return;
    }
  // qDebug () << "Selected audio input format:" << format;

  m_stream.reset (new AudioInputBackend {device, format});
  if (!checkStream ())
    {
      return;
    }

  connect (m_stream.data(), &AudioInputBackend::stateChanged, this, &SoundInput::handleStateChanged);
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
  m_healthTimer = new QTimer {m_stream.data ()};
  m_healthTimer->setInterval (1000);
  auto const streamSequence = m_streamSequence;
  connect (m_healthTimer, &QTimer::timeout, this, [this, streamSequence] {
    if (streamSequence == m_streamSequence) checkStream ();
  });
  auto * mediaDevices = new QMediaDevices {m_stream.data ()};
  connect (mediaDevices, &QMediaDevices::audioInputsChanged, this,
           [this, streamSequence, deviceId = device.id ()] {
    if (!m_stream || streamSequence != m_streamSequence) return;
    auto const devices = QMediaDevices::audioInputs ();
    if (std::any_of (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& current) {
      return current.id () == deviceId;
    })) return;
    reportDeviceUnavailable (tr ("The selected audio input device has been disconnected."));
  }, Qt::QueuedConnection);
#else
  connect (m_stream.data(), &AudioInputBackend::notify, this, [this] {checkStream ();});
#endif

  //qDebug () << "SoundIn default buffer size (bytes):" << m_stream->bufferSize () << "period size:" << m_stream->periodSize ();
  // the Windows MME version of QAudioInput uses 1/5 of the buffer
  // size for period size other platforms seem to optimize themselves
  if (framesPerBuffer > 0)
    {
      m_stream->setBufferSize (m_stream->format ().bytesForFrames (framesPerBuffer));
    }
  if (m_sink->initialize (QIODevice::WriteOnly, channel))
    {
      publishStreamDescriptor ();
      m_stream->start (sink);
      auto const stream_ok = checkStream ();
      if (stream_ok && m_healthTimer && m_stream->state () == QAudio::ActiveState)
        m_healthTimer->start ();
      if (!stream_ok)
        {
          clearStreamDescriptor ();
        }
//      LOG_DEBUG ("Selected buffer size (bytes): " << m_stream->bufferSize () << " period size: " << m_stream->periodSize ());
    }
  else
    {
      Q_EMIT error (tr ("Failed to initialize audio sink device"));
    }
}

void SoundInput::suspend ()
{
  // Queued cleanup owns the failed stream and its suspension state.
  if (m_failurePending) return;
  m_suspended = true;
  m_lastInputOffsetUsecs.reset ();
  if (m_healthTimer) m_healthTimer->stop ();
  if (m_stream)
    {
//      m_stream->suspend ();
      m_stream->stop();  // better stop and restart audio (fixes issues on Linux and macOS)
      checkStream ();
    }
  if (m_sink) m_sink->finishInput ();
}

void SoundInput::reportDeviceUnavailable (QString const& message)
{
  auto const suspended = m_suspended;
  stop ();
  Q_EMIT deviceUnavailable ();
  if (!suspended) Q_EMIT error (message);
}

void SoundInput::resume ()
{
  // Reopening calls resume immediately after start, before queued cleanup.
  if (m_failurePending) return;
  m_suspended = false;
//  qDebug() << "Resume" << fmod(0.001*QDateTime::currentMSecsSinceEpoch(),6.0);
  if (m_sink)
    {
      m_sink->reset ();
    }

  if (m_stream)
    {
      m_lastInputOffsetUsecs.reset ();
      m_stream->start (m_sink);  // better stop and restart audio (fixes issues on Linux and macOS)
      if (checkStream ())
        {
          if (m_healthTimer && m_stream->state () == QAudio::ActiveState)
            m_healthTimer->start ();
          publishStreamDescriptor ();
        }
    }
}

void SoundInput::handleStateChanged (QAudio::State newState)
{
  if (m_healthTimer && newState != QAudio::ActiveState) m_healthTimer->stop ();
  if (m_stream && !checkStream (newState, m_stream->error ()))
    {
      Q_EMIT status (tr ("Error"));
      return;
    }
  switch (newState)
    {
    case QAudio::IdleState:
      Q_EMIT status (tr ("Idle"));
      break;

    case QAudio::ActiveState:
      if (m_healthTimer && m_stream
          && (m_stream->error () == QAudio::NoError || m_stream->error () == QAudio::UnderrunError))
        m_healthTimer->start ();
      reset (false);
      Q_EMIT status (tr ("Receiving"));
      break;

    case QAudio::SuspendedState:
      Q_EMIT status (tr ("Suspended"));
      break;

#if QT_VERSION >= QT_VERSION_CHECK (5, 10, 0) && QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    case QAudio::InterruptedState:
      Q_EMIT status (tr ("Interrupted"));
      break;
#endif

    case QAudio::StoppedState:
      m_lastInputOffsetUsecs.reset ();
      Q_EMIT status (tr ("Stopped"));
      break;
    }
}

qint64 SoundInput::updateInputTiming (qint64 elapsed, qint64 processed)
{
  // Qt 6.12.1 can report zero after 2^31 captured frames. The audio thread
  // must keep draining the device even when the timing counters disagree.
  if (elapsed < 0 || processed <= 0)
    {
      m_lastInputOffsetUsecs.reset ();
      return 0;
    }

  constexpr qint64 day = 86'400'000'000LL;
  auto offset = elapsed - processed;
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
  // Some QAudioInput backends wrap elapsed time every 24 hours.
  if (offset < -day / 2)
    {
      offset %= day;
      if (offset < -day / 2) offset += day;
    }
#endif
  if (std::abs (offset) > day / 2)
    {
      m_lastInputOffsetUsecs.reset ();
      return 0;
    }

  auto const change = offset - m_lastInputOffsetUsecs.value_or (offset);
  m_lastInputOffsetUsecs = offset;
  return change;
}

void SoundInput::reset (bool report_dropped_frames)
{
  if (!m_stream || m_suspended || m_stream->state () == QAudio::StoppedState) return;

  auto const elapsed = m_stream->elapsedUSecs ();
  auto const processed = m_stream->processedUSecs ();
  auto const lost_usec = updateInputTiming (elapsed, processed);
  if (report_dropped_frames && std::abs (lost_usec) > 240'000)
    {
      auto const frames = lost_usec * m_stream->format ().sampleRate () / 1'000'000;
      LOG_ERROR ("Detected excessive dropped audio source samples: "
                 << frames << " (" << std::setprecision (4) << lost_usec / 1.e6 << " S)");
    }
}

void SoundInput::stop()
{
  ++m_streamSequence;
  m_failurePending = false;
  m_lastInputOffsetUsecs.reset ();
  if (m_healthTimer) m_healthTimer->stop ();
  if (m_stream)
    {
      disconnect (m_stream.data (), nullptr, this, nullptr);
      m_stream->stop ();
    }
  if (m_sink) m_sink->finishInput ();
  m_stream.reset ();
  m_lastStreamError = QAudio::NoError;
  m_interruptionReported = false;
  if (!m_destroying) clearStreamDescriptor ();
}

SoundInput::~SoundInput ()
{
  m_destroying = true;
  stop ();
}
