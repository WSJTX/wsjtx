#include "Audio/HamlibAudioInput.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include <QAudioDeviceInfo>
#include <QDebug>
#include <QSysInfo>

#include <hamlib/rig.h>

#include "Transceiver/HamlibStreamSession.hpp"
#include "wsjtx_config.h"

#include "moc_HamlibAudioInput.cpp"

namespace
{
  constexpr int detector_sample_rate = 12000;
  constexpr int bytes_per_sample = 2;
  constexpr int maximum_silence_fill_seconds = 2;

  void attenuatePcm (QByteArray& pcm, double gain)
  {
    for (int offset = 0; offset + bytes_per_sample <= pcm.size ();
         offset += bytes_per_sample)
      {
        qint16 sample;
        std::memcpy (&sample, pcm.constData () + offset, sizeof sample);
        sample = static_cast<qint16> (std::lround (sample * gain));
        std::memcpy (pcm.data () + offset, &sample, sizeof sample);
      }
  }
}

HamlibAudioInput::HamlibAudioInput (int attenuationDb, QObject * parent)
  : AudioInputSource {parent}
{
  setAttenuationDb (attenuationDb);
  qRegisterMetaType<std::shared_ptr<HamlibStreamSession>> ();
}

HamlibAudioInput::~HamlibAudioInput ()
{
  stop ();
}

void HamlibAudioInput::setAttenuationDb (int attenuationDb)
{
  auto const attenuation = std::clamp (attenuationDb, 0, 90);
  attenuation_gain_ = std::pow (10., -attenuation / 20.);
}

void HamlibAudioInput::start (QAudioDeviceInfo const&, int framesPerBuffer,
                              AudioDevice * sink, unsigned downSampleFactor,
                              AudioDevice::Channel)
{
  stop ();
  if (!sink)
    {
      handleError (tr ("Hamlib audio input has no detector sink."));
      return;
    }
  if (downSampleFactor != 1 && downSampleFactor != 4)
    {
      handleError (tr ("Hamlib audio input requires a downsample factor of 1 or 4."));
      return;
    }
  if (!sink->initialize (QIODevice::WriteOnly, AudioDevice::Mono))
    {
      handleError (tr ("Unable to initialize the detector for Hamlib audio input."));
      return;
    }

  sink_ = sink;
  sample_rate_ = detector_sample_rate;
  channels_ = 1;
  auto const configured_rate = detector_sample_rate * static_cast<int> (downSampleFactor);
  buffer_duration_ms_ = framesPerBuffer > 0
    ? std::max (100, std::min (2000, framesPerBuffer * 1000 / configured_rate))
    : 1000;
  started_ = true;
  suspended_ = true;
}

void HamlibAudioInput::suspend ()
{
  if (!started_ || suspended_) return;

  suspended_ = true;
  expected_generation_ = 0;
  if (session_) session_->suspendAudioRx ();
}

void HamlibAudioInput::resume ()
{
  if (!started_ || !suspended_) return;

  clearStreamDescriptor ();
  if (sink_) sink_->reset ();
  suspended_ = false;
  if (session_)
    {
      expected_generation_ = session_->requestAudioRx (
        detector_sample_rate, channels_, buffer_duration_ms_,
        4 * detector_sample_rate);
    }
  else
    {
      handleStatus (tr ("Hamlib RX audio is waiting for the CAT session."));
    }
}

void HamlibAudioInput::stop ()
{
  expected_generation_ = 0;
  if (session_) session_->stopAudioRx ();
  sink_.clear ();
  started_ = false;
  suspended_ = true;
  clearStreamDescriptor ();
}

void HamlibAudioInput::reset (bool)
{
}

void HamlibAudioInput::setSession (std::shared_ptr<HamlibStreamSession> session)
{
  if (session_ == session) return;

  expected_generation_ = 0;
  ++session_connection_epoch_;
  if (session_) session_->stopAudioRx ();
  for (auto const& connection: session_connections_) disconnect (connection);
  session_connections_.clear ();
  clearStreamDescriptor ();
  session_ = std::move (session);
  if (!session_)
    {
      if (started_) handleStatus (tr ("Hamlib RX audio has no active CAT session."));
      return;
    }

  auto const connection_epoch = session_connection_epoch_;
  session_connections_ << connect (
    session_.get (), &HamlibStreamSession::audioRxOpened,
    this, [this, connection_epoch] (quint64 generation, int sampleRate,
                                    int channels, int conversions,
                                    QString const& capabilitySummary) {
      if (connection_epoch != session_connection_epoch_) return;
      handleOpened (generation, sampleRate, channels, conversions,
                    capabilitySummary);
    }, Qt::QueuedConnection);
  session_connections_ << connect (
    session_.get (), &HamlibStreamSession::audioRxPcm,
    this, [this, connection_epoch, session = std::weak_ptr<HamlibStreamSession> {session_}]
      (quint64 generation, QByteArray pcm,
                                    quint32 droppedSamples, quint8 dropFlags) {
      if (auto activeSession = session.lock ())
        activeSession->acknowledgeAudioRxPcm (generation);
      if (connection_epoch != session_connection_epoch_) return;
      handlePcm (generation, std::move (pcm), droppedSamples, dropFlags);
    }, Qt::QueuedConnection);
  session_connections_ << connect (
    session_.get (), &HamlibStreamSession::audioRxStatus,
    this, [this, connection_epoch] (quint64 generation,
                                    QString const& message) {
      if (connection_epoch != session_connection_epoch_
          || (generation && generation != expected_generation_)) return;
      handleStatus (message);
    }, Qt::QueuedConnection);
  session_connections_ << connect (
    session_.get (), &HamlibStreamSession::audioRxError,
    this, [this, connection_epoch] (quint64 generation,
                                    QString const& message) {
      if (connection_epoch != session_connection_epoch_
          || (generation && generation != expected_generation_)) return;
      handleError (message);
    }, Qt::QueuedConnection);
  session_connections_ << connect (
    session_.get (), &HamlibStreamSession::audioRxClosed,
    this, [this, connection_epoch] (quint64 generation) {
      if (connection_epoch != session_connection_epoch_
          || generation != expected_generation_) return;
      expected_generation_ = 0;
      clearStreamDescriptor ();
    }, Qt::QueuedConnection);

  if (started_ && !suspended_)
    {
      expected_generation_ = session_->requestAudioRx (
        detector_sample_rate, channels_, buffer_duration_ms_,
        4 * detector_sample_rate);
    }
}

void HamlibAudioInput::handleOpened (quint64 generation, int sampleRate,
                                     int channels,
                                     int conversions,
                                     QString const& capabilitySummary)
{
  if (!started_ || suspended_ || generation != expected_generation_) return;

  if ((sampleRate != detector_sample_rate && sampleRate != 4 * detector_sample_rate)
      || channels != 1)
    {
      handleError (tr ("Hamlib RX opened an unsupported detector PCM format."));
      return;
    }
  sample_rate_ = sampleRate;
  channels_ = channels;

  AudioStreamDescriptor descriptor;
  descriptor.sample_rate_hz = sampleRate;
  descriptor.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
  descriptor.sample_size_bits = 16;
  descriptor.byte_order = QSysInfo::LittleEndian == QSysInfo::ByteOrder
    ? AudioStreamDescriptor::ByteOrder::LittleEndian
    : AudioStreamDescriptor::ByteOrder::BigEndian;
  descriptor.channel_count = channels;
  descriptor.channel_layout = 1 == channels
    ? AudioStreamDescriptor::ChannelLayout::Mono
    : AudioStreamDescriptor::ChannelLayout::Stereo;
  descriptor.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
  descriptor.timing_evidence = AudioStreamDescriptor::TimingEvidence::PositionCountable;
  descriptor.can_report_discontinuities = true;
  setStreamDescriptor (descriptor);

  handleStatus (capabilitySummary);
  handleStatus (tr ("Hamlib RX audio opened with conversion mask 0x%1.")
                .arg (QString::number (conversions, 16)));
}

void HamlibAudioInput::handlePcm (quint64 generation, QByteArray pcm,
                                  quint32 droppedSamples,
                                  quint8 dropFlags)
{
  if (!started_ || suspended_ || !sink_
      || generation != expected_generation_
      || !streamDescriptor ().isValid ()) return;

#if HAVE_HAMLIB_STREAM_API
  auto const unknown_loss = dropFlags & RIG_STREAM_DROP_UNSIZED;
#else
  Q_UNUSED (dropFlags);
  constexpr bool unknown_loss {false};
#endif
  auto const excessive_loss = droppedSamples
    > static_cast<quint32> (sample_rate_ * maximum_silence_fill_seconds);
  if (unknown_loss || excessive_loss)
    {
      sink_->reset ();
      resetDescriptorEpoch ();
      handleStatus (tr ("Hamlib RX audio reset the detector after an %1 discontinuity.")
                    .arg (unknown_loss ? tr ("unknown-size") : tr ("excessive")));
    }
  else if (droppedSamples)
    {
      QByteArray silence (
        std::min (sample_rate_ / 10, static_cast<int> (droppedSamples))
          * channels_ * bytes_per_sample,
        '\0');
      auto remaining = droppedSamples;
      while (remaining)
        {
          auto const frames = std::min (
            remaining, static_cast<quint32> (silence.size ()
                                              / (channels_ * bytes_per_sample)));
          if (!writePcm (QByteArray {silence.constData (),
                                     static_cast<int> (frames) * channels_
                                       * bytes_per_sample}))
            {
              return;
            }
          remaining -= frames;
        }
    }

  if (QSysInfo::BigEndian == QSysInfo::ByteOrder)
    {
      auto * samples = pcm.data ();
      for (int i = 0; i + 1 < pcm.size (); i += bytes_per_sample)
        {
          std::swap (samples[i], samples[i + 1]);
        }
    }
  attenuatePcm (pcm, attenuation_gain_);
  writePcm (pcm);
}

void HamlibAudioInput::handleStatus (QString const& message)
{
  qInfo ().noquote () << message;
  Q_EMIT status (message);
}

void HamlibAudioInput::handleError (QString const& message)
{
  qWarning ().noquote () << message;
  clearStreamDescriptor ();
  Q_EMIT error (message);
}

bool HamlibAudioInput::writePcm (QByteArray const& pcm)
{
  if (!sink_) return false;
  auto const written = sink_->write (pcm.constData (), pcm.size ());
  if (written != pcm.size ())
    {
      handleError (tr ("Detector accepted %1 of %2 Hamlib PCM bytes.")
                   .arg (written).arg (pcm.size ()));
      return false;
    }
  return true;
}

void HamlibAudioInput::resetDescriptorEpoch ()
{
  auto const descriptor = streamDescriptor ();
  clearStreamDescriptor ();
  if (descriptor.isValid ()) setStreamDescriptor (descriptor);
}
