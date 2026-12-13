#ifndef MODULATOR_HPP__
#define MODULATOR_HPP__

#include <atomic>
#include <QAudio>
#include <QPointer>
#include <QVector>

#include "Audio/AudioDevice.hpp"
#include "Audio/TxRequest.hpp"
#include "Audio/TxPlaybackEvidence.hpp"

class AudioOutputSink;

//
// Input device that generates PCM audio frames that encode a message
// and an optional CW ID.
//
// Output can be muted while underway, preserving waveform timing when
// transmission is resumed.
//
class Modulator
  : public AudioDevice
{
  Q_OBJECT;

public:
  enum ModulatorState {Synchronizing, Active, Idle};

  Modulator (unsigned frameRate, double periodLengthInSeconds, QObject * parent = nullptr);

  void close () override;
  qint64 bytesAvailable () const override
  {
    return AudioDevice::bytesAvailable () + (Idle == m_state.load (std::memory_order_acquire) ? 0 : (1 << 16));
  }

  bool isTuning () const {return m_tuning;}
  double frequency () const {return m_frequency;}
  bool isActive () const {return m_state.load (std::memory_order_acquire) != Idle;}
  void setSpread(double s) {m_fSpread=s;}
  void setTRPeriod(double p) {m_period=p;}
  void set_nsym(int n) {m_symbolsLength=n;}
  void set_ms0(qint64 ms) {m_ms0=ms;}

  Q_SLOT void start (TxEvidence::TxRequest request, AudioOutputSink *);
  Q_SLOT void stop (bool quick = false);
  Q_SLOT void tune (bool newState = true);
  Q_SLOT void setFrequency (double newFrequency) {m_frequency = newFrequency;}
  Q_SIGNAL void stateChanged (ModulatorState) const;
  Q_SIGNAL void txSourceCommitted (TxEvidence::TxStartSnapshot snapshot) const;
  Q_SIGNAL void startFailed (qint64 sessionId, qint64 generation, QString const& reason) const;
  Q_SIGNAL void startDeferred (qint64 sessionId, qint64 generation) const;
  Q_SIGNAL void constrainedStartDecided (qint64 sessionId, qint64 generation,
                                         qint64 windowOpenMs, bool accepted,
                                         qint64 actualStartMs) const;

protected:
  qint64 readData (char * data, qint64 maxSize) override;
  qint64 writeData (char const * /* data */, qint64 /* maxSize */) override
  {
    return -1;			// we don't consume data
  }

private:
  void setState (ModulatorState state);
  void sourceFinished ();
  void rejectScheduledStart (TxEvidence::TxRequest const&);
  friend class TestModulator;

  void startAt (TxEvidence::TxRequest request, AudioOutputSink *, qint64 actualStartMs);
  qint64 readDataAt (char * data, qint64 maxSize, qint64 utcMs);
  qint16 postProcessSample (qint16 sample) const;

  QPointer<AudioOutputSink> m_stream;
  QMetaObject::Connection m_playbackComplete;
  QMetaObject::Connection m_playbackReady;
  bool m_sourceExhausted {false};
  quint64 m_startAttempt {0};
  bool m_quickClose;

  unsigned m_symbolsLength;

  static double constexpr m_twoPi = 2.0 * 3.141592653589793238462;
  unsigned m_nspd = 2048 + 512; // CW ID WPM factor = 22.5 WPM

  double m_phi;
  double m_dphi;
  double m_amp;
  double m_nsps;
  double m_frequency;
  double m_frequency0;
  double m_snr;
  double m_fac;
  double m_toneSpacing;
  double m_fSpread;
  double m_TRperiod;
  double m_period;

  qint64 m_silentFrames;
  qint64 m_ms0;
  qint16 m_ramp;


  unsigned m_frameRate;
  std::atomic<ModulatorState> m_state;
  QString m_mode;

  bool m_tuning;
  bool m_silent {false};
  bool m_addNoise;
  bool m_bFastMode;

  bool m_cwLevel;
  bool m_fastCwActive {false};
  QVector<int> m_cwId;
  unsigned m_ic;
  unsigned m_icmin;
  unsigned m_icmax;
  unsigned m_isym0;
  int m_j0;
  double m_toneFrequency0;
};

#endif
