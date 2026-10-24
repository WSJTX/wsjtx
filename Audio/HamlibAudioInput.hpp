#ifndef HAMLIB_AUDIO_INPUT_HPP_
#define HAMLIB_AUDIO_INPUT_HPP_

#include <memory>

#include <QList>
#include <QMetaObject>
#include <QPointer>

#include "Audio/AudioInputSource.hpp"

class HamlibStreamSession;

class HamlibAudioInput final
  : public AudioInputSource
{
  Q_OBJECT

public:
  explicit HamlibAudioInput (int attenuationDb = 0, QObject * parent = nullptr);
  ~HamlibAudioInput () override;

  Q_SLOT void start (QAudioDeviceInfo const&, int framesPerBuffer,
                     AudioDevice * sink, unsigned downSampleFactor,
                     AudioDevice::Channel channel = AudioDevice::Mono) override;
  Q_SLOT void suspend () override;
  Q_SLOT void resume () override;
  Q_SLOT void stop () override;
  Q_SLOT void reset (bool reportDroppedFrames) override;
  Q_SLOT void setSession (std::shared_ptr<HamlibStreamSession> session);
  Q_SLOT void setAttenuationDb (int attenuationDb);

private:
  void handleOpened (quint64 generation, int sampleRate, int channels,
                     int conversions,
                     QString const& capabilitySummary);
  void handlePcm (quint64 generation, QByteArray pcm,
                  quint32 droppedSamples, quint8 dropFlags,
                  AudioInputBlockTiming timing);
  void handleStatus (QString const& message);
  void handleError (QString const& message);
  bool writePcm (QByteArray const& pcm, AudioInputBlockTiming const&);

  std::shared_ptr<HamlibStreamSession> session_;
  QList<QMetaObject::Connection> session_connections_;
  quint64 session_connection_epoch_ {0};
  quint64 expected_generation_ {0};
  QPointer<AudioDevice> sink_;
  int sample_rate_ {12000};
  int channels_ {1};
  int buffer_duration_ms_ {1000};
  double attenuation_gain_ {1.};
  bool started_ {false};
  bool suspended_ {true};
};

#endif
