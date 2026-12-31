// -*- Mode: C++ -*-
#ifndef SOUND_OUTPUT_ROUTER_HPP__
#define SOUND_OUTPUT_ROUTER_HPP__

#include "Audio/AudioOutputSink.hpp"
#include "Audio/AudioSourceRouter.hpp"
#include "Audio/soundout.h"

#include <QPointer>

#include <functional>
#include <memory>

class HamlibAudioOutput;

// Selects local or Hamlib transmit audio while keeping each transmission on
// its original sink until completion. Hamlib faults never redirect to a device.
class SoundOutputRouter final
  : public AudioOutputSink
{
  Q_OBJECT

public:
  // RX and TX use the same route names, selected independently.
  using Sink = AudioSourceRouter::Source;

  explicit SoundOutputRouter (QObject * parent = nullptr);

  Sink sink () const {return m_sink;}

  // The sink currently delegated to. Never null.
  AudioOutputSink * active () const;
  // The sound card's sink -- always present.
  SoundOutput * device () const {return m_device;}
  HamlibAudioOutput * hamlib () const {return m_hamlib;}

  // May be called from any thread; runs on this object's thread. A running
  // transmission keeps the sink it started on until it stops; the next
  // restart () takes the new route.
  void selectSink (Sink);

  // Only local faults invalidate saved device selections, before error ()
  // requests a stop that changes the current transmission's context.
  Q_SIGNAL void deviceError (TxEvidence::TxOutputError error) const;

  // MainWindow's output-fault wiring, for this router or an injected sink.
  // invalidateDevice receives the sound card's faults only -- deviceError ()
  // of a router, every error () of an injected sink -- and each one before
  // report receives it, because the stop report requests ends the
  // transmission invalidateDevice judges staleness against. Both run on
  // receiver's thread.
  using FaultHandler = std::function<void (TxEvidence::TxOutputError const&)>;
  static void connectOutputFaults (AudioOutputSink * sink, QObject * receiver,
                                   FaultHandler invalidateDevice, FaultHandler report);

  Q_SLOT void prepareNetworkTx (qint64 id);
  Q_SLOT void cancelNetworkTx (qint64 id) override;
  bool hasPreparedNetworkTx (qint64 id) const override;
  bool activateNetworkTx (qint64 id, QIODevice *, TxEvidence::TxPlaybackContext) override;
  Q_SIGNAL void networkTxPrepared (qint64 id);
  Q_SIGNAL void networkTxPreparationBusy (qint64 id);
  Q_SIGNAL void networkTxPreparationFailed (qint64 id, QString message);
  Q_SIGNAL void networkTxPreparationClosed (qint64 id);

  bool completionIsAsynchronous () const override;
  bool isIdle () const override;
  int bufferSize () const override;
  int unplayedBufferBytes () const override;

  Q_SLOT void setFormat (AudioDeviceInfo const&, unsigned channels, int frames_buffered = 0) override;
  Q_SLOT void restart (QIODevice *, TxEvidence::TxPlaybackContext,
                       qint64 period_offset_ms = -1) override;
  Q_SLOT void suspend () override;
  Q_SLOT void resume () override;
  Q_SLOT void reset () override;
  Q_SLOT void abortTransmit () override;
  Q_SLOT void stop () override;
  Q_SLOT void setAttenuation (qreal) override;
  Q_SLOT void resetAttenuation () override;

private:
  void adopt (AudioOutputSink * child);
  void reset (bool abortingTx);
  // The sink a call about the running transmission should reach: the one
  // restart () went to while it runs, otherwise the selected one.
  AudioOutputSink * running () const;
  void restartSink (AudioOutputSink *, QIODevice *, TxEvidence::TxPlaybackContext, qint64);

  struct PendingStart
  {
    QPointer<AudioOutputSink> sink;
    QPointer<QIODevice> source;
    TxEvidence::TxPlaybackContext context;
    qint64 period_offset_ms;
  };
  std::unique_ptr<PendingStart> m_pendingStart;
  quint64 m_operation {0};
  SoundOutput * m_device;
  HamlibAudioOutput * m_hamlib;
  QPointer<AudioOutputSink> m_running;
  Sink m_sink {Sink::Device};
};

#endif
