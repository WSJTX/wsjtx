#include "Audio/AudioSourceRouter.hpp"

#include <QMetaObject>
#include <QThread>

#include "Audio/soundin.h"
#include "Audio/HamlibAudioInput.hpp"

#include "moc_AudioSourceRouter.cpp"

AudioSourceRouter::AudioSourceRouter (QObject * parent)
  : AudioSourceRouter {std::make_unique<SoundInput> (), parent}
{
}

AudioSourceRouter::AudioSourceRouter (std::unique_ptr<AudioInputSource> device,
                                     QObject * parent)
  : AudioInputSource {parent}
  , m_device {device.release ()}
  , m_hamlib {new HamlibAudioInput {0, this}}
{
  Q_ASSERT (m_device);
  m_device->setParent (this);
  adopt (m_device);
  adopt (m_hamlib);
}

void AudioSourceRouter::adopt (AudioInputSource * child)
{
  // The children are parented to the router, so MainWindow's moveToThread ()
  // carries them along and every source stays on the audio thread.
  //
  // Descriptor changes are re-published rather than merely forwarded: routing
  // them through setStreamDescriptor () keeps the router's own snapshot -- the
  // one streamDescriptor () returns -- in step with the active child.
  connect (child, &AudioInputSource::streamDescriptorChanged,
           this, [this, child] (AudioStreamDescriptor const& descriptor) {
             if (child == active ()) setStreamDescriptor (descriptor);
           });
  connect (child, &AudioInputSource::error, this,
           [this, child] (QString const& message) {
             if (child != active ()) return;
             if (child == m_device && m_deviceState == DeviceState::Reopening)
               {
                 m_deviceState = DeviceState::Unavailable;
                 Q_EMIT deviceUnavailable ();
               }
             Q_EMIT error (message);
             if (child == m_device && m_deviceState == DeviceState::Normal) Q_EMIT deviceError (message);
           });
  connect (child, &AudioInputSource::deviceUnavailable, this, [this, child] {
    if (child != active ()) return;
    if (child == m_device) m_deviceState = DeviceState::Unavailable;
    Q_EMIT deviceUnavailable ();
  });
  connect (child, &AudioInputSource::status, this,
           [this, child] (QString const& message) {
             if (child == active ()) Q_EMIT status (message);
           });
}

AudioInputSource * AudioSourceRouter::active () const
{
  if (Source::Hamlib == m_source) return m_hamlib;
  return m_device;
}

void AudioSourceRouter::selectSource (Source source)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, source] {selectSource (source);},
                                 Qt::QueuedConnection);
      return;
    }

  if (source == m_source)
    {
      return;
    }

  auto * previous = active ();
  m_source = source;
  auto * next = active ();
  if (previous == next)
    {
      return;
    }

  if (m_started)
    {
      previous->stop ();
      if (previous == m_hamlib || next == m_hamlib) clearStreamDescriptor ();
      restartActive ();
    }
}

void AudioSourceRouter::restartActive ()
{
  if (!m_started || !m_sink)
    {
      return;
    }
  m_deviceState = m_source == Source::Device && m_deviceState == DeviceState::Unavailable
    ? DeviceState::Reopening : DeviceState::Normal;
  active ()->start (m_deviceInfo, m_framesPerBuffer, m_sink,
                    m_downSampleFactor, m_channel);
  // adopt () republishes only the active child's changes, and the selection
  // moved before the outgoing child was stopped, so its clear was dropped.
  // Take the incoming child's state as it stands -- including no stream at
  // all, if it did not start -- rather than keep the old child's.
  setStreamDescriptor (active ()->streamDescriptor ());
  if (!m_suspended && m_deviceState != DeviceState::Unavailable)
    {
      active ()->resume ();
    }
  if (m_deviceState == DeviceState::Reopening) m_deviceState = DeviceState::Normal;
}

void AudioSourceRouter::start (AudioDeviceInfo const& device, int framesPerBuffer,
                               AudioDevice * sink, unsigned downSampleFactor,
                               AudioDevice::Channel channel)
{
  m_deviceInfo = device;
  m_framesPerBuffer = framesPerBuffer;
  m_sink = sink;
  m_downSampleFactor = downSampleFactor;
  m_channel = channel;
  m_started = true;
  m_suspended = true;
  m_deviceState = DeviceState::Normal;
  active ()->start (device, framesPerBuffer, sink, downSampleFactor, channel);
}

void AudioSourceRouter::suspend ()
{
  m_suspended = true;
  active ()->suspend ();
}

void AudioSourceRouter::resume ()
{
  m_suspended = false;
  if (m_deviceState == DeviceState::Unavailable && m_source == Source::Device)
    restartActive ();
  else
    active ()->resume ();
}

void AudioSourceRouter::stop ()
{
  m_started = false;
  m_deviceState = DeviceState::Normal;
  m_suspended = true;
  m_sink.clear ();
  // Stop every source, not just the active one: a source that was running when
  // the selection changed must not be left holding a device or a socket.
  m_device->stop ();
  m_hamlib->stop ();
  clearStreamDescriptor ();
}

void AudioSourceRouter::reset (bool reportDroppedFrames)
{
  active ()->reset (reportDroppedFrames);
}

void AudioSourceRouter::setHamlibSession (std::shared_ptr<HamlibStreamSession> session)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, session] {setHamlibSession (session);},
                                 Qt::QueuedConnection);
      return;
    }
  m_hamlib->setSession (std::move (session));
}

void AudioSourceRouter::setHamlibAttenuationDb (int attenuationDb)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, attenuationDb] {
        setHamlibAttenuationDb (attenuationDb);
      }, Qt::QueuedConnection);
      return;
    }
  m_hamlib->setAttenuationDb (attenuationDb);
}
