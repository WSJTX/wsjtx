#include <QtTest>

#include <algorithm>
#include <cmath>

#include "Audio/AudioOutputSink.hpp"
#include "Modulator/Modulator.hpp"
#include "widgets/itoneAndicw.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () { return 0; }

namespace
{
  class ScriptedOutput final : public AudioOutputSink
  {
  public:
    void setFormat (AudioDeviceInfo const&, unsigned, int) override {}
    void restart (QIODevice * source, TxEvidence::TxPlaybackContext context, qint64 = -1) override
    {
      m_context = context;
      m_source = source;
      startupBytesAvailable = source ? source->bytesAvailable () : -1;
      if (startupReadBytes)
        {
          startupPcm = source->read (startupReadBytes);
        }
    }
    void suspend () override {}
    void resume () override {}
    void reset () override { m_source = nullptr; }
    void stop () override { m_source = nullptr; }
    void setAttenuation (qreal) override {}
    void resetAttenuation () override {}
    int bufferSize () const override { return 0; }

    TxEvidence::TxPlaybackContext m_context;
    QIODevice * m_source {nullptr};
    qint64 startupBytesAvailable {-1};
    qint64 startupReadBytes {0};
    QByteArray startupPcm;
  };

  TxEvidence::TxRequest tuneRequest ()
  {
    TxEvidence::TxRequest request;
    request.tuning = true;
    request.synchronize = false;
    request.frequency_hz = 1234.56789;
    return request;
  }

  TxEvidence::TxRequest cwRequest ()
  {
    TxEvidence::TxRequest request;
    request.session_id = TxEvidence::TxSessionId {1};
    request.generation = TxEvidence::TxGeneration {1};
    request.mode = QStringLiteral ("JT9");
    request.symbols_length = 1;
    request.frames_per_symbol = 1;
    request.tone_spacing = 0;
    request.synchronize = false;
    request.tr_period_s = 60;
    request.cw_id = {1, 0, 1};
    return request;
  }
}

class TestModulator : public QObject
{
  Q_OBJECT

  QByteArray readFrames (Modulator& modulator, int frames)
  {
    QByteArray pcm (frames * modulator.bytesPerFrame (), '\0');
    pcm.resize (modulator.readData (pcm.data (), pcm.size ()));
    return pcm;
  }

private slots:
  void tuneBlocksPreservePhase_data ()
  {
    QTest::addColumn<AudioDevice::Channel> ("channel");
    QTest::addColumn<double> ("snr");
    for (auto channel : {AudioDevice::Mono, AudioDevice::Left, AudioDevice::Right, AudioDevice::Both})
      for (double snr : {99.0, -6.0})
        QTest::newRow (qPrintable (QString {"%1-%2"}.arg (AudioDevice::toString (channel)).arg (snr)))
          << channel << snr;
  }

  void tuneBlocksPreservePhase ()
  {
    QFETCH (AudioDevice::Channel, channel);
    QFETCH (double, snr);
    itone[0] = 0;
    auto request = tuneRequest ();
    request.channel = channel;
    request.snr_db = snr;
    ScriptedOutput output, splitOutput;
    Modulator whole {48000, 60}, split {48000, 60};
    whole.startAt (request, &output, 0);
    split.startAt (request, &splitOutput, 0);
    auto const expected = readFrames (whole, 4099);
    QCOMPARE (expected.size (), int (4099 * whole.bytesPerFrame ()));
    QByteArray actual;
    int remaining = 4099;
    while (remaining)
      for (int chunk : {1, 255, 256, 257, 17})
        {
          int const n = std::min (chunk, remaining);
          actual += readFrames (split, n);
          remaining -= n;
        }
    QCOMPARE (actual, expected);
    QCOMPARE (split.m_phi, whole.m_phi);
    auto const samples = reinterpret_cast<qint16 const *> (actual.constData ());
    int expectedFirst = qRound (32767.0 * std::sin (Modulator::m_twoPi * request.frequency_hz / 48000));
    if (snr < 0)
      {
        double const signal = std::pow (10.0, 0.05 * (snr - 6.0));
        expectedFirst = int (3000.0 * expectedFirst * signal / 32768.0);
      }
    QVERIFY (std::abs (int (samples[channel == AudioDevice::Right ? 1 : 0]) - expectedFirst) <= 1);
    if (channel != AudioDevice::Mono)
      for (int i = 0; i < 4099; ++i)
        {
          if (channel == AudioDevice::Left) QCOMPARE (samples[2 * i + 1], qint16 {0});
          if (channel == AudioDevice::Right) QCOMPARE (samples[2 * i], qint16 {0});
          if (channel == AudioDevice::Both) QCOMPARE (samples[2 * i], samples[2 * i + 1]);
        }
  }

  void silentTuneKeepsRunningWithZeroSamples_data ()
  {
    QTest::addColumn<double> ("snr");
    QTest::newRow ("clean") << 99.0;
    QTest::newRow ("noise") << -6.0;
  }

  void silentTuneKeepsRunningWithZeroSamples ()
  {
    QFETCH (double, snr);
    itone[0] = 0;
    auto audible = tuneRequest ();
    audible.snr_db = snr;
    auto silent = audible;
    silent.silent = true;
    ScriptedOutput audibleOutput, silentOutput;
    Modulator reference {48000, 60}, modulator {48000, 60};
    reference.startAt (audible, &audibleOutput, 0);
    modulator.startAt (silent, &silentOutput, 0);

    auto const expected = readFrames (reference, 4099);
    auto const pcm = readFrames (modulator, 4099);
    QCOMPARE (pcm.size (), expected.size ()); // same timing as an audible Tune
    QVERIFY (modulator.isActive ());          // still transmitting
    auto const samples = reinterpret_cast<qint16 const *> (pcm.constData ());
    for (int i = 0; i < 4099; ++i) QCOMPARE (samples[i], qint16 {0});

    modulator.stop (true);                    // a later normal Tune is audible again
    modulator.startAt (audible, &silentOutput, 0);
    QCOMPARE (readFrames (modulator, 4099), expected);
  }

  void tuneFrequencyChangeAndRestart ()
  {
    itone[0] = 0;
    auto request = tuneRequest ();
    ScriptedOutput output;
    Modulator modulator {48000, 60};
    modulator.startAt (request, &output, 0);
    auto const initial = readFrames (modulator, 257);
    double phase = modulator.m_phi;
    double const frequency = 4999.75;
    double const increment = 8.0 * std::atan (1.0) * frequency / 48000;
    modulator.setFrequency (frequency);
    auto const audio = readFrames (modulator, 513);
    QCOMPARE (audio.size (), 513 * int (sizeof (qint16)));
    auto const samples = reinterpret_cast<qint16 const *> (audio.constData ());
    for (int i = 0; i < 513; ++i)
      {
        phase += increment;
        if (phase >= Modulator::m_twoPi) phase -= Modulator::m_twoPi;
        QVERIFY (std::abs (int (samples[i]) - qRound (32767.0 * std::sin (phase))) <= 1);
      }
    QCOMPARE (modulator.m_phi, phase);
    modulator.stop (true);
    modulator.startAt (request, &output, 0);
    QCOMPARE (readFrames (modulator, 257), initial);
  }

  void tuneSpreadUpdatesAtFrameBoundary ()
  {
    itone[0] = 0;
    ScriptedOutput output;
    Modulator modulator {48000, 60};
    modulator.setSpread (20.0);
    modulator.startAt (tuneRequest (), &output, 0);
    QCOMPARE (readFrames (modulator, 1).size (), int (sizeof (qint16)));
    double phase = modulator.m_phi;
    double const firstIncrement = modulator.m_dphi;
    auto const audio = readFrames (modulator, 959);
    QCOMPARE (audio.size (), 959 * int (sizeof (qint16)));
    QCOMPARE (modulator.m_j0, 1);
    auto const samples = reinterpret_cast<qint16 const *> (audio.constData ());
    for (int i = 0; i < 959; ++i)
      {
        phase += i < 479 ? firstIncrement : modulator.m_dphi;
        if (phase >= Modulator::m_twoPi) phase -= Modulator::m_twoPi;
        QVERIFY (std::abs (int (samples[i]) - qRound (32767.0 * std::sin (phase))) <= 1);
      }
    QCOMPARE (modulator.m_phi, phase);
    QCOMPARE (readFrames (modulator, 1).size (), int (sizeof (qint16)));
    QCOMPARE (modulator.m_j0, 2);
  }

  void fastCwStartsIndependently_data ()
  {
    QTest::addColumn<bool> ("reuseInstance");
    QTest::newRow ("restart") << true;
    QTest::newRow ("second-instance") << false;
  }

  void fastCwStartsIndependently ()
  {
    QFETCH (bool, reuseInstance);
    auto request = cwRequest ();
    request.fast_mode = true;
    request.tr_period_s = 15;

    ScriptedOutput output;
    Modulator original {48000, 15};
    original.startAt (request, &output, 11000);
    QByteArray initialPcm (64, '\0');
    QCOMPARE (original.readDataAt (initialPcm.data (), initialPcm.size (), 11000),
              qint64 {64});
    QVERIFY (initialPcm != QByteArray (initialPcm.size (), '\0'));

    ScriptedOutput independentOutput;
    Modulator independent {48000, 15};
    auto& next = reuseInstance ? original : independent;
    if (reuseInstance)
      {
        original.stop (true);
      }
    next.startAt (request, reuseInstance ? &output : &independentOutput, 11000);
    QByteArray nextPcm (64, '\0');
    QCOMPARE (next.readDataAt (nextPcm.data (), nextPcm.size (), 11000), qint64 {64});
    QCOMPARE (nextPcm, initialPcm);
  }

  void firstCwIdStartsWithQuietRamp_data ()
  {
    QTest::addColumn<qint64> ("startMs");
    QTest::addColumn<int> ("messageFrames");
    QTest::newRow ("unsynchronized") << qint64 {0} << 5;
    QTest::newRow ("late") << qint64 {1001} << 0;
  }

  void firstCwIdStartsWithQuietRamp ()
  {
    QFETCH (qint64, startMs);
    QFETCH (int, messageFrames);
    ScriptedOutput output;
    Modulator modulator {48000, 60};
    modulator.startAt (cwRequest (), &output, startMs);
    if (messageFrames)
      {
        QCOMPARE (readFrames (modulator, messageFrames).size (),
                  messageFrames * int (sizeof (qint16)));
      }
    auto const pcm = readFrames (modulator, 32);
    QCOMPARE (pcm.size (), 32 * int (sizeof (qint16)));
    QCOMPARE (pcm.left (sizeof (qint16)), QByteArray (sizeof (qint16), '\0'));
    QVERIFY (pcm != QByteArray (pcm.size (), '\0'));
  }

  void restartDiscardsPartialCwRamp ()
  {
    ScriptedOutput output;
    Modulator reused {48000, 60};
    reused.startAt (cwRequest (), &output, 1001);
    QCOMPARE (readFrames (reused, 32).size (), 64);
    reused.stop (true);
    reused.startAt (cwRequest (), &output, 1001);
    auto const restartedPcm = readFrames (reused, 64);

    ScriptedOutput cleanOutput;
    Modulator clean {48000, 60};
    clean.startAt (cwRequest (), &cleanOutput, 1001);
    auto const cleanPcm = readFrames (clean, 64);
    QCOMPARE (restartedPcm.size (), 128);
    QCOMPARE (restartedPcm, cleanPcm);
  }

  void sourceCommitIgnoresSynchronousStartupReads_data ()
  {
    QTest::addColumn<qint64> ("startMs");
    QTest::addColumn<qint64> ("expectedTarget");
    QTest::newRow ("leading-silence") << qint64 {0} << qint64 {630720};
    QTest::newRow ("late-offset") << qint64 {750} << qint64 {594720};
  }

  void sourceCommitIgnoresSynchronousStartupReads ()
  {
    QFETCH (qint64, startMs);
    QFETCH (qint64, expectedTarget);
    TxEvidence::TxRequest request;
    request.session_id = TxEvidence::TxSessionId {42};
    request.generation = TxEvidence::TxGeneration {3};
    request.tone_spacing = 0;
    request.tr_period_s = 15;

    QVector<TxEvidence::TxStartSnapshot> snapshots;
    for (auto startupReadBytes : {0, 2048})
      {
        ScriptedOutput output;
        output.startupReadBytes = startupReadBytes;
        Modulator modulator {48000, 15};
        connect (&modulator, &Modulator::txSourceCommitted, this,
                 [&] (TxEvidence::TxStartSnapshot snapshot)
                 {
                   QCOMPARE (output.m_source, static_cast<QIODevice *> (&modulator));
                   QCOMPARE (output.startupPcm.size (), startupReadBytes);
                   QCOMPARE (output.m_context.session_id, request.session_id);
                   QCOMPARE (output.m_context.generation, request.generation);
                   snapshots.append (snapshot);
                 });
        modulator.startAt (request, &output, startMs);
      }

    QCOMPARE (snapshots.size (), 2);
    for (auto const& snapshot : snapshots)
      {
        QVERIFY (snapshot.target_known);
        QCOMPARE (snapshot.committed_end_sample, expectedTarget);
        QCOMPARE (snapshot.session_id.value (), request.session_id.value ());
        QCOMPARE (snapshot.generation.value (), request.generation.value ());
        QCOMPARE (snapshot.mode, request.mode);
        QCOMPARE (snapshot.sample_rate_hz, 48000);
      }
  }

  void bytesAvailableMatchesPlaybackState ()
  {
    Modulator modulator {48000, 15};
    QCOMPARE (modulator.bytesAvailable (), qint64 {0});

    // Synchronizing (leading silence) and stereo frame alignment.
    TxEvidence::TxRequest syncReq;
    syncReq.channel = AudioDevice::Both;
    syncReq.tone_spacing = 0;
    syncReq.tr_period_s = 15;
    ScriptedOutput output;
    modulator.startAt (syncReq, &output, 0);
    QVERIFY (output.startupBytesAvailable > 0);
    QCOMPARE (output.startupBytesAvailable % qint64 (modulator.bytesPerFrame ()), qint64 {0});
    QCOMPARE (modulator.bytesAvailable (), output.startupBytesAvailable);
    modulator.stop (true);
    QCOMPARE (modulator.bytesAvailable (), qint64 {0});

    // Active transmission and natural completion back to Idle.
    auto shortReq = cwRequest ();
    shortReq.cw_id = {1};
    modulator.startAt (shortReq, &output, 0);
    QVERIFY (output.startupBytesAvailable > 0);
    QCOMPARE (output.startupBytesAvailable % qint64 (modulator.bytesPerFrame ()), qint64 {0});
    int pulls = 0;
    while (modulator.isActive () && ++pulls < 64)
      {
        QVERIFY (modulator.bytesAvailable () > 0);
        auto const chunk = modulator.read (std::min<qint64> (modulator.bytesAvailable (), 1024));
        QVERIFY (chunk.size () >= 0);
      }
    QVERIFY (!modulator.isActive ());
    QCOMPARE (modulator.bytesAvailable (), qint64 {0});
  }
};

QTEST_GUILESS_MAIN (TestModulator)
#include "test_modulator.moc"
