#include "Audio/SoundOutputRouter.hpp"
#include "Audio/HamlibAudioOutput.hpp"

#include <QIODevice>
#include <QMetaObject>
#include <QThread>

#include "moc_SoundOutputRouter.cpp"

SoundOutputRouter::SoundOutputRouter (QObject * parent)
  : AudioOutputSink {parent}
  , m_device {new SoundOutput {this}}
  , m_hamlib {new HamlibAudioOutput {this}}
{
  // The children are parented to the router, so MainWindow's moveToThread ()
  // carries them along and every sink stays on the audio thread.
  //
  // Connected ahead of adopt () so a sound-card fault reaches deviceError ()
  // before error (): MainWindow judges a device fault stale against the
  // transmission that is current, and the stop that error () requests ends it.
  connect (m_device, &AudioOutputSink::error, this, &SoundOutputRouter::deviceError);
  adopt (m_device);
  adopt (m_hamlib);
  connect (m_hamlib, &HamlibAudioOutput::networkTxPrepared,
           this, &SoundOutputRouter::networkTxPrepared);
  connect (m_hamlib, &HamlibAudioOutput::networkTxPreparationFailed,
           this, &SoundOutputRouter::networkTxPreparationFailed);
  connect (m_hamlib, &HamlibAudioOutput::networkTxPreparationClosed,
           this, &SoundOutputRouter::networkTxPreparationClosed);
}

void SoundOutputRouter::adopt (AudioOutputSink * child)
{
  // Re-emit only what the running or selected sink says; a stale sink's
  // status must not masquerade as the current one's.
  auto const current = [this, child] {return child == running () && !m_pendingStart;};
  connect (child, &AudioOutputSink::error, this,
           [this, current] (TxEvidence::TxOutputError const& fault) {if (current ()) Q_EMIT error (fault);});
  connect (child, &AudioOutputSink::status, this,
           [this, current] (QString const& message) {if (current ()) Q_EMIT status (message);});
  connect (child, &AudioOutputSink::audioOutputActive, this,
           [this, current] {if (current ()) Q_EMIT audioOutputActive ();});
  connect (child, &AudioOutputSink::audioOutputIdle, this, [this, child] {
    if (child != running ()) return;
    auto const operation = m_operation;
    if (m_pendingStart)
      {
        auto const start = *m_pendingStart;
        // An old sink's unqualified idle must not complete its replacement.
        QMetaObject::invokeMethod (this, [this, start, operation] {
          if (operation != m_operation) return;
          m_pendingStart.reset ();
          m_running.clear ();
          restartSink (start.sink, start.source, start.context, start.period_offset_ms);
        }, Qt::QueuedConnection);
        return;
      }
    Q_EMIT audioOutputIdle ();
    if (operation == m_operation && m_running == child
        && child->completionIsAsynchronous () && child->isIdle ())
      m_running.clear ();
  });
  connect (child, &AudioOutputSink::rawTxPlayoutSnapshot, this,
           [this, current] (TxEvidence::TxRawPlayoutSnapshot const& snapshot) {
             if (current ()) Q_EMIT rawTxPlayoutSnapshot (snapshot);
           });
}

AudioOutputSink * SoundOutputRouter::active () const
{
  if (Sink::Hamlib == m_sink) return m_hamlib;
  return m_device;
}

AudioOutputSink * SoundOutputRouter::running () const
{
  return m_running ? m_running.data () : active ();
}

void SoundOutputRouter::selectSink (Sink sink)
{
  if (QThread::currentThread () != thread ())
    {
      QMetaObject::invokeMethod (this, [this, sink] {selectSink (sink);}, Qt::QueuedConnection);
      return;
    }
  m_sink = sink;
  if (sink != Sink::Hamlib) m_hamlib->cancelPreparation ();
}

void SoundOutputRouter::connectOutputFaults (AudioOutputSink * sink, QObject * receiver,
                                             FaultHandler invalidateDevice, FaultHandler report)
{
  // Connected first: an injected sink's queued calls are posted in connection
  // order. A router emits deviceError () ahead of error () itself.
  if (auto * const router = qobject_cast<SoundOutputRouter *> (sink))
    {
      connect (router, &SoundOutputRouter::deviceError, receiver, std::move (invalidateDevice));
    }
  else
    {
      connect (sink, &AudioOutputSink::error, receiver, std::move (invalidateDevice));
    }
  connect (sink, &AudioOutputSink::error, receiver, std::move (report));
}

bool SoundOutputRouter::completionIsAsynchronous () const
{
  return running ()->completionIsAsynchronous ();
}

bool SoundOutputRouter::isIdle () const
{
  return !m_pendingStart && running ()->isIdle ();
}

int SoundOutputRouter::bufferSize () const
{
  return running ()->bufferSize ();
}

int SoundOutputRouter::unplayedBufferBytes () const
{
  return running ()->unplayedBufferBytes ();
}

void SoundOutputRouter::setFormat (AudioDeviceInfo const& device, unsigned channels, int frames_buffered)
{
  // Recording only: neither sink opens anything here. The device keeps its
  // format for the next time it is selected; Hamlib needs the channel count.
  m_device->setFormat (device, channels, frames_buffered);
  m_hamlib->setFormat (device, channels, frames_buffered);
}

void SoundOutputRouter::prepareNetworkTx (qint64 id)
{
  if (m_sink != Sink::Hamlib || !isIdle ())
    {
      if (m_sink == Sink::Hamlib)
        Q_EMIT networkTxPreparationBusy (id);
      else
        Q_EMIT networkTxPreparationFailed (id, tr ("Hamlib TX output is unavailable."));
      Q_EMIT networkTxPreparationClosed (id);
      return;
    }
  m_running.clear ();
  m_hamlib->prepareNetworkTx (id);
}

void SoundOutputRouter::cancelNetworkTx (qint64 id)
{
  m_hamlib->cancelNetworkTx (id);
}

bool SoundOutputRouter::hasPreparedNetworkTx (qint64 id) const
{
  return m_sink == Sink::Hamlib && !m_pendingStart && m_hamlib->hasPreparedNetworkTx (id);
}

bool SoundOutputRouter::activateNetworkTx (
  qint64 id, QIODevice * source, TxEvidence::TxPlaybackContext context)
{
  if (!hasPreparedNetworkTx (id)) return false;
  ++m_operation;
  m_running = m_hamlib;
  return m_hamlib->activateNetworkTx (id, source, context);
}

void SoundOutputRouter::restart (QIODevice * source, TxEvidence::TxPlaybackContext context,
                                 qint64 period_offset_ms)
{
  restartSink (active (), source, context, period_offset_ms);
}

void SoundOutputRouter::restartSink (AudioOutputSink * sink, QIODevice * source,
                                      TxEvidence::TxPlaybackContext context, qint64 period_offset_ms)
{
  auto const operation = ++m_operation;
  m_pendingStart.reset ();
  if (m_running && m_running != sink)
    {
      if (m_running->completionIsAsynchronous () && !m_running->isIdle ())
        {
          m_pendingStart.reset (new PendingStart {sink, source, context, period_offset_ms});
          m_running->reset ();
          return;
        }
      m_running->stop ();
      if (operation != m_operation) return;
    }
  m_running = sink;
  m_running->restart (source, context, period_offset_ms);
}

void SoundOutputRouter::suspend ()
{
  running ()->suspend ();
}

void SoundOutputRouter::resume ()
{
  running ()->resume ();
}

void SoundOutputRouter::reset () {reset (false);}

void SoundOutputRouter::abortTransmit () {reset (true);}

void SoundOutputRouter::reset (bool abortingTx)
{
  auto const operation = ++m_operation;
  m_pendingStart.reset ();
  auto * sink = running ();
  if (abortingTx) sink->abortTransmit ();
  else sink->reset ();
  if (operation == m_operation && m_running == sink
      && (!sink->completionIsAsynchronous () || sink->isIdle ())) m_running.clear ();
}

void SoundOutputRouter::stop ()
{
  auto const operation = ++m_operation;
  m_pendingStart.reset ();
  auto * sink = running ();
  sink->stop ();
  if (operation == m_operation && m_running == sink
      && (!sink->completionIsAsynchronous () || sink->isIdle ())) m_running.clear ();
}

void SoundOutputRouter::setAttenuation (qreal a)
{
  m_device->setAttenuation (a);
  m_hamlib->setAttenuation (a);
}

void SoundOutputRouter::resetAttenuation ()
{
  m_device->resetAttenuation ();
  m_hamlib->resetAttenuation ();
}
