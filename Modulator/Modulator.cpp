#include "Modulator.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <qmath.h>
#include <QDateTime>
#include <QElapsedTimer>
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
#include <QRandomGenerator>
#endif
#include <QDebug>
#include "widgets/itoneAndicw.h"  //w3sz tci
//#include "widgets/mainwindow.h" // TODO: G4WJS - break this dependency //w3sz tci
#include "Audio/AudioOutputSink.hpp"
#include "commons.h"
#include "lib/waveform_kernels.h"

#include "moc_Modulator.cpp"

extern float gran();		// Noise generator (for tests only)

#define RAMP_INCREMENT 64  // MUST be an integral factor of 2^16

#if defined (WSJT_SOFT_KEYING)
# define SOFT_KEYING WSJT_SOFT_KEYING
#else
# define SOFT_KEYING 1
#endif

double constexpr Modulator::m_twoPi;

namespace
{
  TxEvidence::TxStartSnapshot txStartSnapshot (TxEvidence::TxSessionId sessionId,
                                                TxEvidence::TxGeneration generation,
                                                QString const& mode, int sampleRateHz,
                                                qint64 silentFrames, unsigned initialSample,
                                                bool tuning, bool fastMode,
                                                bool hasCwId,
                                                unsigned symbolsLength,
                                                double framesPerSymbol,
                                                double trPeriod)
  {
    TxEvidence::TxStartSnapshot snapshot;
    snapshot.session_id = sessionId;
    snapshot.generation = generation;
    snapshot.mode = mode;
    snapshot.sample_rate_hz = sampleRateHz;
    if (mode == QStringLiteral ("JTTY"))
      {
        snapshot.diagnostic = QStringLiteral ("JTTY source commits its own target.");
        return snapshot;
      }
    if (tuning)
      {
        snapshot.diagnostic = QStringLiteral ("Tune transmission has no bounded target.");
        return snapshot;
      }
    if (hasCwId)
      {
        snapshot.diagnostic = QStringLiteral ("CW ID can extend the generated target.");
        return snapshot;
      }
    if (symbolsLength == 0 || framesPerSymbol <= 0.0)
      {
        snapshot.diagnostic = QStringLiteral ("Generated target inputs are invalid.");
        return snapshot;
      }

    double const end = fastMode ? trPeriod * 48000.0 - 24000.0
                                : symbolsLength * 4.0 * framesPerSymbol;
    if (end < 0.0 || end > std::numeric_limits<unsigned>::max ())
      {
        snapshot.diagnostic = QStringLiteral ("Generated target end is invalid.");
        return snapshot;
      }
    unsigned const i1 {static_cast<unsigned> (end)};
    if (initialSample > i1)
      {
        snapshot.diagnostic = QStringLiteral ("Late start skipped the generated target.");
        return snapshot;
      }

    snapshot.target_known = true;
    snapshot.committed_end_sample = TxEvidence::boundedCommittedEndSample (
      silentFrames, initialSample, i1);
    snapshot.diagnostic = QStringLiteral ("Generated target committed.");
    return snapshot;
  }
}

//    float wpm=20.0;
//    unsigned m_nspd=1.2*48000.0/wpm;
//    m_nspd=3072;                           //18.75 WPM

Modulator::Modulator (unsigned frameRate, double periodLengthInSeconds,
                      QObject * parent)
  : AudioDevice {parent}
  , m_quickClose {false}
  , m_phi {0.0}
  , m_toneSpacing {0.0}
  , m_fSpread {0.0}
  , m_period {periodLengthInSeconds}
  , m_ramp {0}
  , m_frameRate {frameRate}
  , m_state {Idle}
  , m_tuning {false}
  , m_cwLevel {false}
  , m_j0 {-1}
  , m_toneFrequency0 {1500.0}
{
}

void Modulator::start (TxEvidence::TxRequest request, AudioOutputSink * stream)
{
  startAt (request, stream, QDateTime::currentMSecsSinceEpoch ());
}

void Modulator::startAt (TxEvidence::TxRequest request, AudioOutputSink * stream,
                         qint64 actualStartMs)
{
//  qDebug () << request.mode << request.symbols_length << request.frames_per_symbol
//            << request.frequency_hz << request.tone_spacing << request.channel
//            << request.synchronize << request.fast_mode << request.snr_db
//            << request.tr_period_s;
  Q_ASSERT (stream);
  bool const scheduled = !request.tuning && request.scheduled_audio_start_ms >= 0;
  auto const preparation = request.network_preparation_id;
  if (preparation && (!scheduled || isActive () || !stream->hasPreparedNetworkTx (preparation)))
    {
      // Queued activation must not reset a newer stream or restart on a new route.
      stream->cancelNetworkTx (preparation);
      Q_EMIT startFailed (request.session_id.value (), request.generation.value (),
                          tr ("The prepared Hamlib TX stream is no longer available."));
      return;
    }
  bool const lateStartAllowed = scheduled
    && request.scheduled_latest_start_ms > request.scheduled_audio_start_ms;
  auto const missedDeadline = [request, scheduled, lateStartAllowed] (qint64 now) {
    return scheduled && (lateStartAllowed
      ? now >= request.scheduled_latest_start_ms : now > request.scheduled_audio_start_ms);
  };
  bool const missedSchedule = missedDeadline (actualStartMs);
  QElapsedTimer preparationClock;
  preparationClock.start ();
  qint64 ms0 = actualStartMs % 86400000;
  unsigned mstr = ms0 % int(1000.0*m_period); // ms into the nominal Tx start time

  bool const constrained = request.start_window_open_ms >= 0
    && request.start_window_close_ms >= request.start_window_open_ms;
  if (!missedSchedule && constrained
      && (actualStartMs < request.start_window_open_ms
          || actualStartMs > request.start_window_close_ms))
    {
      if (preparation) stream->cancelNetworkTx (preparation);
      Q_EMIT constrainedStartDecided (request.session_id.value (),
                                      request.generation.value (),
                                      request.start_window_open_ms, false,
                                      actualStartMs);
      return;
    }

  if (m_state.load (std::memory_order_relaxed) != Idle) stop (scheduled);
  auto const attempt = ++m_startAttempt;
  if (missedSchedule)
    {
      if (preparation)
        {
          stream->cancelNetworkTx (preparation);
          m_stream.clear ();
        }
      rejectScheduledStart (request);
      return;
    }
  disconnect (m_playbackComplete);
  disconnect (m_playbackReady);
  m_sourceExhausted = false;
  m_mode = request.mode;
  m_quickClose = false;
  m_symbolsLength = request.symbols_length;
  m_isym0 = std::numeric_limits<unsigned>::max (); // big number
  m_frequency0 = 0.;
  m_phi = 0.;
  m_addNoise = request.snr_db < 0.;
  m_nsps = request.frames_per_symbol;
  m_frequency = request.frequency_hz;
  m_amp = std::numeric_limits<qint16>::max ();
  m_toneSpacing = request.tone_spacing;
  m_bFastMode=request.fast_mode;
  m_TRperiod=request.tr_period_s;
  m_tuning=request.tuning;
  m_silent=request.silent;
  m_cwId=request.cw_id;
  m_cwLevel = false;
  m_fastCwActive = false;
  m_ramp = 0;
  m_icmin=4294967295;
  m_icmax=0;
  unsigned delay_ms=1000;
  if((request.mode=="FT8" and m_nsps==1920) or (request.mode=="FST4" and m_nsps==720)) delay_ms=500;  //FT8, FST4-15
  if((request.mode=="FT8" and m_nsps==1024)) delay_ms=400;            //SuperFox Qary Polar Code transmission
  if(request.mode=="Q65" and m_nsps<=3600) delay_ms=500;              //Q65-15 and Q65-30
  if(request.mode=="FT4") delay_ms=300;                               //FT4
  if(request.mode=="JTTY")delay_ms=0;

// noise generator parameters
  if (m_addNoise) {
    m_snr = qPow (10.0, 0.05 * (request.snr_db - 6.0));
    m_fac = 3000.0;
    if (m_snr > 1.0) m_fac = 3000.0 / m_snr;
  }

  m_silentFrames = 0;
  m_ic=0;
  if (scheduled)
    {
      auto const offset = actualStartMs - request.scheduled_audio_start_ms;
      m_silentFrames = qMax<qint64> (0, -offset) * m_frameRate / 1000;
      m_ic = static_cast<unsigned> (qMin<quint64> (
        std::numeric_limits<unsigned>::max (),
        quint64 (qMax<qint64> (0, offset)) * m_frameRate / 1000));
    }
  else if (!m_tuning && !m_bFastMode)
    {
      // calculate number of silent frames to send, so that audio will
      // start at the nominal time "delay_ms" into the Tx sequence.
      if (request.synchronize)
        {
          if(delay_ms > mstr) {
            m_silentFrames =
              std::uint64_t {delay_ms - mstr} * m_frameRate / 1000;
          }
        }
 
      // adjust for late starts
      if(!m_silentFrames && mstr >= delay_ms)
        {
          auto const initialFrame =
            std::uint64_t {mstr - delay_ms} * m_frameRate / 1000;
          Q_ASSERT (initialFrame <= std::numeric_limits<unsigned>::max ());
          m_ic = static_cast<unsigned> (initialFrame);
        }
    }
  if(request.mode=="Echo" or request.mode=="JTTY") m_ic=0;

  initialize (QIODevice::ReadOnly, request.channel);
  setState (((scheduled || request.synchronize) && m_silentFrames) ?
            Synchronizing : Active);
  if (attempt != m_startAttempt) return;
//  qDebug() << "delay_ms:" << delay_ms << "mstr:" << mstr << "m_silentFrames:"
//           << m_silentFrames << "m_ic:" << m_ic << "m_state:" << m_state << synchronize;

  auto const committedStart = txStartSnapshot (request.session_id, request.generation,
                                               m_mode, m_frameRate,
                                               m_silentFrames, m_ic, m_tuning, m_bFastMode,
                                               !m_cwId.isEmpty (),
                                               m_symbolsLength, m_nsps, m_TRperiod);
  m_stream = stream;
  if (m_stream)
    {
      if (m_stream->completionIsAsynchronous ())
        {
          if (!preparation) m_stream->reset ();
          if (attempt != m_startAttempt) return;
          m_playbackComplete = connect (m_stream, &AudioOutputSink::audioOutputIdle,
            this, [this, attempt] {
              if (attempt != m_startAttempt) return;
              if (m_state.load (std::memory_order_relaxed) != Idle) setState (Idle);
              if (attempt == m_startAttempt) AudioDevice::close ();
            });
          m_playbackReady = connect (m_stream, &AudioOutputSink::audioOutputActive,
            this, [this, request, preparationClock, constrained, scheduled, missedDeadline, attempt] {
              if (attempt != m_startAttempt) return;
              disconnect (m_playbackReady);
              auto const readyMs = QDateTime::currentMSecsSinceEpoch ();
              if (missedDeadline (readyMs))
                {
                  rejectScheduledStart (request);
                  return;
                }
              if (constrained && readyMs > request.start_window_close_ms)
                {
                  Q_EMIT constrainedStartDecided (request.session_id.value (),
                    request.generation.value (), request.start_window_open_ms, false, readyMs);
                  if (attempt == m_startAttempt) stop (true);
                  return;
                }
              if (scheduled)
                {
                  auto const offset = readyMs - request.scheduled_audio_start_ms;
                  m_silentFrames = qMax<qint64> (0, -offset) * m_frameRate / 1000;
                  m_ic = static_cast<unsigned> (qMin<quint64> (
                    std::numeric_limits<unsigned>::max (),
                    quint64 (qMax<qint64> (0, offset)) * m_frameRate / 1000));
                  if (!m_silentFrames && m_state.load (std::memory_order_relaxed) == Synchronizing)
                    setState (Active);
                }
              else if (!m_tuning && m_mode != "JTTY" && m_mode != "Echo")
                {
                  // Network preparation must not shift a scheduled waveform.
                  auto const elapsedFrames = preparationClock.nsecsElapsed ()
                    * m_frameRate / 1000000000;
                  auto const silentFrames = qMin (m_silentFrames, elapsedFrames);
                  m_silentFrames -= silentFrames;
                  m_ic = static_cast<unsigned> (qMin<quint64> (
                    std::numeric_limits<unsigned>::max (),
                    quint64 (m_ic) + elapsedFrames - silentFrames));
                  if (!m_silentFrames && m_state.load (std::memory_order_relaxed) == Synchronizing)
                    setState (Active);
                }
              if (attempt != m_startAttempt) return;
              if (request.network_preparation_id)
                qInfo () << "Prepared Hamlib TX playback" << "attempt" << request.network_preparation_id
                         << "session" << request.session_id.value () << "generation" << request.generation.value ()
                         << "target_ms" << request.scheduled_audio_start_ms << "ready_ms" << readyMs
                         << "skipped_frames" << m_ic << "leading_silence_frames" << m_silentFrames;
              Q_EMIT txSourceCommitted (txStartSnapshot (request.session_id, request.generation,
                m_mode, m_frameRate, m_silentFrames, m_ic, m_tuning, m_bFastMode,
                !m_cwId.isEmpty (), m_symbolsLength, m_nsps, m_TRperiod));
              if (attempt == m_startAttempt && constrained)
                Q_EMIT constrainedStartDecided (request.session_id.value (),
                  request.generation.value (), request.start_window_open_ms, true, readyMs);
            });
        }
      TxEvidence::TxPlaybackContext const context {request.session_id, request.generation};
      if (!preparation) m_stream->restart (this, context, mstr);
      else if (!m_stream->activateNetworkTx (preparation, this, context))
        {
          m_stream.clear ();
          stream->cancelNetworkTx (preparation);
          stop (true);
          Q_EMIT startFailed (request.session_id.value (), request.generation.value (),
                              tr ("Hamlib TX could not activate the prepared stream."));
          return;
        }
      if (attempt != m_startAttempt) return;
    }
  else
    {
      qDebug () << "Modulator::start: no audio output stream assigned";
    }
  if (!m_stream || !m_stream->completionIsAsynchronous ())
    Q_EMIT txSourceCommitted (committedStart);
  if (attempt == m_startAttempt && constrained
      && (!m_stream || !m_stream->completionIsAsynchronous ()))
    {
      Q_EMIT constrainedStartDecided (request.session_id.value (),
                                      request.generation.value (),
                                      request.start_window_open_ms, true,
                                      actualStartMs);
    }
}

void Modulator::tune (bool newState)
{
  m_tuning = newState;
  if (!m_tuning) stop (true);
}

void Modulator::stop (bool quick)
{
  m_quickClose = quick;
  close ();
}

void Modulator::close ()
{
  if (m_stream && m_stream->completionIsAsynchronous () && !m_quickClose
      && m_state.load (std::memory_order_relaxed) != Idle)
    {
      m_stream->stop ();
      return;
    }
  auto const attempt = ++m_startAttempt;
  disconnect (m_playbackComplete);
  disconnect (m_playbackReady);
  if (m_stream)
    {
      if (m_quickClose)
        {
          m_stream->reset ();
        }
      else
        {
          m_stream->stop ();
        }
    }
  if (attempt != m_startAttempt) return;
  if (m_state.load (std::memory_order_relaxed) != Idle)
    {
      setState (Idle);
    }
  if (attempt == m_startAttempt) AudioDevice::close ();
//  qDebug() << "zz" << m_icmin << m_icmax << m_icmax/48000.0;
}

void Modulator::rejectScheduledStart (TxEvidence::TxRequest const& request)
{
  m_sourceExhausted = true;
  auto const attempt = m_startAttempt;
  QPointer<Modulator> alive {this};
  if (request.scheduled_latest_start_ms > request.scheduled_audio_start_ms)
    Q_EMIT startDeferred (request.session_id.value (), request.generation.value ());
  else
    Q_EMIT startFailed (request.session_id.value (), request.generation.value (),
      tr ("Scheduled audio start missed its deadline; no partial waveform was transmitted."));
  if (alive && attempt == m_startAttempt) stop (true);
}

void Modulator::setState (ModulatorState state)
{
  m_state.store (state, std::memory_order_release);
  Q_EMIT stateChanged (state);
}

void Modulator::sourceFinished ()
{
  m_sourceExhausted = true;
  if (!m_stream || !m_stream->completionIsAsynchronous ())
    setState (Idle);
}

qint64 Modulator::readData (char * data, qint64 maxSize)
{
  return readDataAt (data, maxSize, QDateTime::currentMSecsSinceEpoch ());
}

qint64 Modulator::readDataAt (char * data, qint64 maxSize, qint64 utcMs)
{
  if (m_sourceExhausted) return 0;
  double toneFrequency=1500.0;
  if(m_nsps==6) {
    toneFrequency=1000.0;
    m_frequency=1000.0;
    m_frequency0=1000.0;
  }
  if(maxSize==0) return 0;
  Q_ASSERT (!(maxSize % qint64 (bytesPerFrame ()))); // no torn frames
  Q_ASSERT (isOpen ());

  qint64 numFrames (maxSize / bytesPerFrame ());
  qint16 * samples (reinterpret_cast<qint16 *> (data));
  qint16 * end (samples + numFrames * (bytesPerFrame () / sizeof (qint16)));
  qint64 framesGenerated (0);

//  if(m_ic==0) qDebug() << "aa" << 0.001*(QDateTime::currentMSecsSinceEpoch() % qint64(1000*m_TRperiod))
//                       << m_state << m_TRperiod << m_silentFrames << m_ic << foxcom_.wave[m_ic];

  switch (m_state.load (std::memory_order_relaxed))
    {
    case Synchronizing:
      {
        if (m_silentFrames)	{  // send silence up to end of start delay
          framesGenerated = qMin (m_silentFrames, numFrames);
          do
            {
              samples = load (0, samples); // silence
            } while (--m_silentFrames && samples != end);
          if (!m_silentFrames)
            {
              setState (Active);
            }
        }

      }
      // fall through

    case Active:
      {
        unsigned int isym=0;

        if(!m_tuning) isym=m_ic/(4.0*m_nsps);            // Actual fsample=48000
        bool slowCwId=((isym >= m_symbolsLength) && !m_cwId.isEmpty ()) && (!m_bFastMode);
        if(m_TRperiod==3.0) slowCwId=false;
        bool fastCwId=false;
        float tsec=0.001*(utcMs % int(1000*m_TRperiod));
        if(m_bFastMode and !m_cwId.isEmpty () and (tsec > (m_TRperiod-5.0))) fastCwId=true;
        if(!m_bFastMode) m_nspd=2560;                 // 22.5 WPM


        if(slowCwId or fastCwId) {     // Transmit CW ID?
          m_dphi = m_twoPi*m_frequency/m_frameRate;
          if(m_bFastMode and !m_fastCwActive) {
            m_frequency=1500;          // Set params for CW ID
            m_dphi = m_twoPi*m_frequency/m_frameRate;
            m_symbolsLength=126;
            m_nsps=4096.0*12000.0/11025.0;
            m_ic=2246949;
            m_nspd=2560;               // 22.5 WPM
            if(m_cwId.size ()*m_nspd/48000.0 > 4.0) m_nspd=4.0*48000.0/m_cwId.size ();  //Faster CW for long calls
          }
          m_fastCwActive=m_bFastMode;
          unsigned ic0 = m_symbolsLength * 4 * m_nsps;
          unsigned j(0);

          while (samples != end) {
            j = (m_ic - ic0)/m_nspd + 1; // symbol of this sample
            if (j == 0 || j > static_cast<unsigned> (m_cwId.size ()))
              {
                sourceFinished ();
                return framesGenerated * bytesPerFrame ();
              }
            bool level {bool (m_cwId.at (j - 1))};
            m_phi += m_dphi;
            if (m_phi > m_twoPi) m_phi -= m_twoPi;
            qint16 sample=0;
            float amp=32767.0;
            float x=0;
            if(m_ramp!=0) {
              x = std::sin (double (float (m_phi)));
              if(SOFT_KEYING) {
                amp=qAbs(qint32(m_ramp));
                if(amp>32767.0) amp=32767.0;
              }
              sample=round(amp*x);
            }
            if(m_bFastMode) {
              sample=0;
              if(level) sample=32767.0*x;
            }
            samples = load (postProcessSample (sample), samples);
            ++framesGenerated;
            ++m_ic;

            // adjust ramp
            if ((m_ramp != 0 && m_ramp != std::numeric_limits<qint16>::min ()) || level != m_cwLevel) {
              // either ramp has terminated at max/min or direction has changed
              m_ramp += RAMP_INCREMENT; // ramp
            }
            m_cwLevel = level;
          }
          return framesGenerated * bytesPerFrame ();
        } else {
          m_fastCwActive=false;
        } //End of code for CW ID

        double const baud (12000.0 / m_nsps);
        // fade out parameters (no fade out for tuning)
        unsigned int i0,i1;
        if(m_tuning) {
          i1 = i0 = (m_bFastMode ? 999999 : 9999) * m_nsps;
        } else {
          i0=(m_symbolsLength - 0.017) * 4.0 * m_nsps;
          i1= m_symbolsLength * 4.0 * m_nsps;
        }
        if(m_bFastMode and !m_tuning) {
          i1=m_TRperiod*48000.0 - 24000.0;
          i0=i1-816;
        }

        qint16 sample;

        while (samples != end && m_ic <= i1) {
          isym=0;
          if(!m_tuning and m_TRperiod!=3.0) isym=m_ic/(4.0*m_nsps);   //Actual fsample=48000
          if(m_bFastMode) isym=isym%m_symbolsLength;
          if (isym != m_isym0 || m_frequency != m_frequency0) {
            if(itone[0]>=100) {
              m_toneFrequency0=itone[0];
            } else {
              if(m_toneSpacing==0.0) {
                m_toneFrequency0=m_frequency + itone[isym]*baud;
              } else {
                m_toneFrequency0=m_frequency + itone[isym]*m_toneSpacing;
              }
            }
            m_dphi = m_twoPi * m_toneFrequency0 / m_frameRate;
            m_isym0 = isym;
            m_frequency0 = m_frequency;         //???
          }

          int j=m_ic/480;
          if(m_fSpread>0.0 and j!=m_j0) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
            float x1=QRandomGenerator::global ()->generateDouble ();
            float x2=QRandomGenerator::global ()->generateDouble ();
#else
            float x1=(float)qrand()/RAND_MAX;
            float x2=(float)qrand()/RAND_MAX;
#endif
            toneFrequency = m_toneFrequency0 + 0.5*m_fSpread*(x1+x2-1.0);
            m_dphi = m_twoPi * toneFrequency / m_frameRate;
            m_j0=j;
          }

          if (m_tuning) {
            constexpr unsigned block = 256;
            float wave[block];
            unsigned const available = (end - samples) / (bytesPerFrame () / sizeof (qint16));
            unsigned n = std::min ({block, available, i1 - m_ic + 1});
            if (m_fSpread > 0.0) n = std::min (n, 480 - m_ic % 480);
            wsjt_render_tone (&m_phi, m_dphi, int (n), 1, wave);
            for (unsigned i = 0; i < n; ++i) {
              sample = static_cast<qint16> (std::lround (m_amp * wave[i]));
              samples = load (postProcessSample (sample), samples);
            }
            framesGenerated += n;
            m_ic += n;
            continue;
          }

          m_phi += m_dphi;
          if (m_phi > m_twoPi) m_phi -= m_twoPi;
          if (m_ic > i0) m_amp = 0.98 * m_amp;
          if (m_ic > i1) m_amp = 0.0;

//Here's where we transmit from a precomputed wave[] array:
          if(!m_tuning and (m_toneSpacing < 0) and (itone[0]<100)) {
            m_amp=32767.0;
            sample = static_cast<qint16> (std::lround (m_amp * foxcom_.wave[m_ic]));
            m_icmin=qMin(m_ic,m_icmin);
            m_icmax=qMax(m_ic,m_icmax);
          } else {
            sample = static_cast<qint16> (std::lround (m_amp * qSin (m_phi)));
          }
/*
          if((m_ic<1000 or (4*m_symbolsLength*m_nsps - m_ic) < 1000) and (m_ic%10)==0) {
            qDebug() << "cc" << QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz") << m_ic << sample;
          }
*/
          samples = load(postProcessSample(sample), samples);
          ++framesGenerated;
          ++m_ic;
        }

        if((m_TRperiod==3 or m_mode=="JTTY") and m_ic >i1) {
          sourceFinished ();
          return framesGenerated * bytesPerFrame ();
        }

//        qDebug() << "dd" << m_mode << QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz")
//                 << tsec << m_TRperiod << m_ic << i1;

        if (m_amp == 0.0) { // TODO G4WJS: compare double with zero might not be wise
          if (m_cwId.isEmpty ()) {
            // no CW ID to send
            sourceFinished ();
            return framesGenerated * bytesPerFrame ();
          }
          m_phi = 0.0;
        }

        m_frequency0 = m_frequency;
// done for this chunk - continue on next call

//        qDebug() << "Mod B" << m_ic << i1 << 0.001*(QDateTime::currentMSecsSinceEpoch() % (1000*m_TRperiod));

        while (samples != end)  // pad block with silence
          {
            samples = load (0, samples);
            ++framesGenerated;
          }
//        if(tsec<0.5) qDebug() << "ee" << QDateTime::currentDateTimeUtc().toString("hh:mm:ss.zzz")
//                 << tsec << m_ic << i1 << m_icmin << m_icmax;
        return framesGenerated * bytesPerFrame ();
      }
      // fall through

    case Idle:
      break;
    }

  Q_ASSERT (Idle == m_state.load (std::memory_order_relaxed));
  return 0;
}

qint16 Modulator::postProcessSample (qint16 sample) const
{
  if (m_silent) return 0;       // footswitch TX: operator supplies the modulation
  if (m_addNoise) {  // Test frame, we'll add noise
    qint32 s = m_fac * (gran () + sample * m_snr / 32768.0);
    if (s > std::numeric_limits<qint16>::max ()) {
      s = std::numeric_limits<qint16>::max ();
    }
    if (s < std::numeric_limits<qint16>::min ()) {
      s = std::numeric_limits<qint16>::min ();
    }
    sample = s;
  }
  return sample;
}
