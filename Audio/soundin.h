// -*- Mode: C++ -*-
#ifndef SOUNDIN_H__
#define SOUNDIN_H__

#include <optional>
#include <QString>
#include <QDateTime>
#include <QScopedPointer>
#include <QPointer>
#include <QTimer>

#include "Audio/AudioInputSource.hpp"

#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
#include <QAudioSource>
using AudioInputBackend = QAudioSource;
#else
#include <QAudioInput>
using AudioInputBackend = QAudioInput;
#endif

// Gets audio data from sound sample source and passes it to a sink device
class SoundInput
  final : public AudioInputSource
{
  Q_OBJECT;

public:
  SoundInput (QObject * parent = nullptr)
    : AudioInputSource {parent}
  {
  }

  ~SoundInput () override;

  // sink must exist from the start call until the next start call or
  // stop call
  Q_SLOT void start(AudioDeviceInfo const&, int framesPerBuffer, AudioDevice * sink, unsigned downSampleFactor, AudioDevice::Channel = AudioDevice::Mono) override;
  Q_SLOT void suspend () override;
  Q_SLOT void resume () override;
  Q_SLOT void stop () override;
  Q_SLOT void reset (bool report_dropped_frames) override;

private:
  friend class TestSoundInput;

  // used internally
  Q_SLOT void handleStateChanged (QAudio::State);

  bool checkStream ();
  bool checkStream (QAudio::State, QAudio::Error);
  qint64 updateInputTiming (qint64 elapsed, qint64 processed);
  void updateStreamInterruption (QAudio::State, QAudio::Error);
  void publishStreamDescriptor ();
  void reportDeviceUnavailable (QString const& message);

  QScopedPointer<AudioInputBackend> m_stream;
  QPointer<QTimer> m_healthTimer;
  quint64 m_streamSequence {0};
  bool m_failurePending {false};
  QPointer<AudioDevice> m_sink;
  std::optional<qint64> m_lastInputOffsetUsecs;
  QAudio::Error m_lastStreamError {QAudio::NoError};
  bool m_interruptionReported {false};
  bool m_suspended {false};
  bool m_destroying {false};
};

#endif
