// -*- Mode: C++ -*-
#ifndef AUDIO_SOURCE_ROUTER_HPP__
#define AUDIO_SOURCE_ROUTER_HPP__

#include "Audio/AudioInputSource.hpp"

#include <QPointer>
#include <QString>
#include <memory>

class HamlibAudioInput;
class HamlibStreamSession;

// Selects the local or Hamlib source feeding the detector, preserving the last
// start arguments and Monitor state when a running source changes.
class AudioSourceRouter final
  : public AudioInputSource
{
  Q_OBJECT

public:
  enum class Source
  {
    Device,
    Hamlib,
  };
  Q_ENUM (Source)

  explicit AudioSourceRouter (QObject * parent = nullptr);
  AudioSourceRouter (std::unique_ptr<AudioInputSource> device, QObject * parent);

  Source source () const {return m_source;}
  // The source currently delegated to. Never null.
  AudioInputSource * active () const;

  // Runs on the audio thread, queued when called from another thread. A live
  // switch stops the outgoing source and restarts against the same sink.
  Q_SLOT void selectSource (Source);

  Q_SLOT void setHamlibSession (std::shared_ptr<HamlibStreamSession> session);
  Q_SLOT void setHamlibAttenuationDb (int attenuationDb);

  // Only local device errors may invalidate the saved sound-card selection.
  Q_SIGNAL void deviceError (QString message) const;

  Q_SLOT void start (AudioDeviceInfo const&, int framesPerBuffer,
                     AudioDevice * sink, unsigned downSampleFactor,
                     AudioDevice::Channel = AudioDevice::Mono) override;
  Q_SLOT void suspend () override;
  Q_SLOT void resume () override;
  Q_SLOT void stop () override;
  Q_SLOT void reset (bool reportDroppedFrames) override;

private:
  void adopt (AudioInputSource * child);
  void restartActive ();

  AudioInputSource * m_device;
  HamlibAudioInput * m_hamlib;
  Source m_source {Source::Device};

  // The last start () arguments, so a live source switch can re-issue them.
  // The device is among them: the sound card is the one source that needs
  // it, and a switch back to it with no device to give restarts nothing.
  AudioDeviceInfo m_deviceInfo;
  QPointer<AudioDevice> m_sink;
  int m_framesPerBuffer {0};
  unsigned m_downSampleFactor {1};
  AudioDevice::Channel m_channel {AudioDevice::Mono};
  bool m_started {false};
  enum class DeviceState {Normal, Unavailable, Reopening};
  DeviceState m_deviceState {DeviceState::Normal};
  bool m_suspended {true};
};

#endif
