// -*- Mode: C++ -*-
#ifndef AUDIO_AUDIOOUTPUTSINK_HPP_
#define AUDIO_AUDIOOUTPUTSINK_HPP_

#include <QObject>
#include <QString>
#include <QtGlobal>

#include "Audio/TxPlaybackEvidence.hpp"
#include "Audio/AudioDeviceInfo.hpp"

class QIODevice;

class AudioOutputSink
  : public QObject
{
  Q_OBJECT

public:
  explicit AudioOutputSink (QObject * parent = nullptr)
    : QObject {parent}
  {
  }

  ~AudioOutputSink () override = default;

  Q_SLOT virtual void setFormat (AudioDeviceInfo const&, unsigned channels,
                                  int frames_buffered = 0) = 0;
  Q_SLOT virtual void restart (QIODevice *, TxEvidence::TxPlaybackContext,
                              qint64 period_offset_ms = -1) = 0;
  Q_SLOT virtual void suspend () = 0;
  Q_SLOT virtual void resume () = 0;
  Q_SLOT virtual void reset () = 0;
  Q_SLOT virtual void abortTransmit () {reset ();}
  Q_SLOT virtual void stop () = 0;
  Q_SLOT virtual void setAttenuation (qreal) = 0;
  Q_SLOT virtual void resetAttenuation () = 0;

  // A prepared transmission must never fall back to an ordinary restart.
  virtual bool hasPreparedNetworkTx (qint64) const {return false;}
  virtual bool activateNetworkTx (qint64, QIODevice *, TxEvidence::TxPlaybackContext) {return false;}
  virtual void cancelNetworkTx (qint64) {}

  virtual int bufferSize () const = 0;

  // Bytes buffered for output but not yet played, estimated from device
  // capacity when the sink cannot report a more accurate value.
  virtual int unplayedBufferBytes () const { return bufferSize (); }
  // Asynchronous sinks acknowledge normal completion through audioOutputIdle.
  virtual bool completionIsAsynchronous () const { return false; }
  // Output is terminal only after any asynchronous backend close completes.
  virtual bool isIdle () const
  { return !completionIsAsynchronous () && unplayedBufferBytes () == 0; }

  Q_SIGNAL void error (TxEvidence::TxOutputError error) const;
  Q_SIGNAL void status (QString message) const;
  Q_SIGNAL void audioOutputActive () const;
  Q_SIGNAL void audioOutputIdle () const;
  Q_SIGNAL void rawTxPlayoutSnapshot (
    TxEvidence::TxRawPlayoutSnapshot snapshot) const;
};

#endif
