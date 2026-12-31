#include <QtTest>
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QMutexLocker>
#include <QThread>
#include <QTimer>
#include <QTemporaryDir>
#include <QFile>
#include <cmath>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <limits>
#include <mutex>
#include <utility>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Audio/AudioInputResampler.hpp"
#include "DecDataMutex.hpp"
#include "Detector/Detector.hpp"
#include "commons.h"
#include "ReferenceSpectrum.hpp"
#include "wsjtx_config.h"

extern "C" void refspectrum_ (short *, int *, bool *, bool *, bool *, char const *, fortran_charlen_t);

namespace
{
dec_data_t storage {};
constexpr int block = 3584;
constexpr int committed = 2 * block;
constexpr short patternA = 1234;
constexpr short patternB = 5678;

// Both conflicting accesses take place AFTER this rendezvous. In particular,
// there is no producer-completion acknowledgement before the DSP read.
class Rendezvous
{
public:
  bool arrive ()
  {
    std::unique_lock<std::mutex> lock {mutex_};
    ++arrivals_;
    changed_.notify_all ();
    return changed_.wait_for (lock, std::chrono::seconds {5},
                              [this] { return arrivals_ == 2; });
  }
private:
  std::mutex mutex_;
  std::condition_variable changed_;
  int arrivals_ = 0;
};

AudioStreamDescriptor descriptor (bool rollover)
{
  AudioStreamDescriptor result;
  result.sample_rate_hz = 12000;
  result.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
  result.sample_size_bits = 16;
  result.byte_order = AudioStreamDescriptor::ByteOrder::LittleEndian;
  result.channel_count = 1;
  result.channel_layout = AudioStreamDescriptor::ChannelLayout::Mono;
  result.clock_domain = AudioStreamDescriptor::ClockDomain::SystemClock;
  result.timing_evidence = AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored;
  // With a one-second period, 7168 samples advance 100.500 s to 101.097 s.
  // Detector's next write therefore takes its real period-reset path.
  result.capture_anchor_utc_ms = rollover ? 100500 : 90000;
  return result;
}

AudioStreamDescriptor arrivalDescriptor (int rate = 12000)
{
  auto result = descriptor (false);
  result.sample_rate_hz = rate;
  result.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
  result.timing_evidence = AudioStreamDescriptor::TimingEvidence::PositionCountable;
  result.capture_anchor_utc_ms = 0;
  return result;
}

AudioInputBlockTiming arrivalTiming (qint64 elapsedNs, bool drained = true)
{
  AudioInputBlockTiming result;
  result.sourcePositionValid = true;
  result.arrivalUtcMs = 90000 + elapsedNs / 1000000;
  result.arrivalMonotonicNs = 1000000000 + elapsedNs;
  result.locallyDrained = drained;
  return result;
}

bool writeSamples (Detector& detector, int count, short value)
{
  std::vector<short> samples (count, value);
  auto const bytes = qint64 (samples.size () * sizeof (short));
  return detector.write (reinterpret_cast<char const *> (samples.data ()), bytes) == bytes;
}

bool writeReferenceSpectrum (QFile& file)
{
  if (!file.open (QIODevice::WriteOnly)) return false;
  file.write (QString::asprintf ("%5d%5d%5d", 400, 2600, 5).toLatin1 ());
  for (int i = 0; i < 5; ++i)
    file.write (QString::asprintf ("%25.16e", 0.).toLatin1 ());
  file.write ("\n");
  for (int i = 1; i <= 3456; ++i)
    file.write (QString::asprintf ("%10.3f%12.3e%12.6f%12.6f%12.6f\n",
      12000. * i / 6912., 1., 0., 0.5, -6.0206).toLatin1 ());
  file.close ();
  return true;
}

std::vector<short> noiseSamples (int count)
{
  std::vector<short> samples (count);
  unsigned noise = 1;
  for (auto& sample : samples)
    {
      noise = 1664525u * noise + 1013904223u;
      sample = short (int (noise >> 20) - 2048);
    }
  return samples;
}

std::vector<short> runReferenceSpectrum (std::vector<short> const& original,
                                         int step, bool measure,
                                         QByteArray const& path)
{
  auto samples = original;
  bool clear = true, apply = !measure;
  int zero = 0;
  refspectrum_ (samples.data (), &zero, &clear, &measure, &apply,
                path.constData (), fortran_charlen_t (path.size ()));
  clear = false;
  ReferenceSpectrumInput reference;
  for (int end = std::min (step, int (samples.size ())); ;
       end = std::min (end + step, int (samples.size ())))
    {
      reference.consume (samples.data (), end, measure ? 1 : 2,
        [&] (short * p, int count) {
          refspectrum_ (p, &count, &clear, &measure, &apply,
                        path.constData (), fortran_charlen_t (path.size ()));
        });
      if (end == int (samples.size ())) break;
    }
  return samples;
}
}

dec_data_t& dec_data = storage;
extern "C" void symspec_silence_ (dec_data_t *, int *, int *, int *);
extern "C" void symspec_ (dec_data_t *, int *, int *, int *, bool *, int *,
                          float *, float *, float *, int *, int *, float *, int *);
extern "C" void wspr_downsample_ (short *, int *);
extern "C" void wspr_downsample_silence_ (int *);
extern "C" struct { float c0[180000][2]; } c0com_;
extern "C" void receive_reference_probe (short *, int);
extern "C" void receive_reference_apply_probe (short *, int);
extern "C" void fil4_state_ (qint16 *, qint32 *, qint16 *, qint32 *, float *);
extern "C" void save_echo_params_ (int *, int *, int *, float *, float *,
                                   int *, int *, short *, int *);

struct EchoMetadata
{
  int total = 123456, audio = 789, rit = 123, spacing = 15;
  float frequency = 1500.5f, spread = 2.5f;
  std::array<int, 6> tones {{0, 1, 2, 3, 4, 5}};

  void transfer (short * samples, int direction)
  {
    save_echo_params_ (&total, &audio, &rit, &frequency, &spread,
                       &spacing, tones.data (), samples, &direction);
  }
};

class TestReceiveAudioHandoff : public QObject
{
  Q_OBJECT

  void notificationTest (bool rollover)
  {
    Detector detector {12000, 1.0, 1};
    detector.setBlockSize (block);
    auto * guiThread = QThread::currentThread ();
    std::vector<short> observed;
    std::vector<qint64> counts;
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int rejected = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (!consumer.accept (audio, *received)) { ++rejected; return; }
      counts.push_back (audio->end ());
      observed.push_back (received->d2[audio->end () - 1]);
    }, Qt::QueuedConnection);

    bool wrote = false;
    std::unique_ptr<QThread> worker {QThread::create ([&] {
      bool ok = detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono);
      detector.setStreamDescriptor (descriptor (true));
      ok = writeSamples (detector, committed, patternA) && ok;
      if (rollover) ok = writeSamples (detector, committed, patternB) && ok;
      wrote = ok;
      detector.moveToThread (guiThread);
    })};
    detector.moveToThread (worker.get ());
    worker->start ();
    // Intentionally withhold GUI delivery until *all* writes have completed.
    // There is no data race here: the assertion checks period identity.
    worker->wait ();
    QCoreApplication::sendPostedEvents (this, QEvent::MetaCall);
    QVERIFY (wrote);
    QCOMPARE (counts.size (), std::size_t (2));
    QCOMPARE (rejected, rollover ? 2 : 0);
    QCOMPARE (counts[0], qint64 (block));
    QCOMPARE (counts[1], qint64 (committed));
    QCOMPARE (observed[0], rollover ? patternB : patternA);
    QCOMPARE (observed[1], rollover ? patternB : patternA);
  }

  void consumerRace (bool rollover, bool echo = false)
  {
    int const initialFrames = echo ? 8 * block : committed;
    Detector detector {12000, rollover ? (echo ? 3.0 : 1.0) : 15.0, 1};
    detector.setBlockSize (block);
    auto * guiThread = QThread::currentThread ();
    Rendezvous start;
    bool consumed = false;
    bool consumerReady = false;
    bool producerReady = false;
    bool wrote = false;
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    QEventLoop events;
    QTimer timeout;
    timeout.setSingleShot (true);
    connect (&timeout, &QTimer::timeout, &events, &QEventLoop::quit);
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (consumed || !consumer.accept (audio, *received)) return;
      int const frames = audio->end ();
      if (frames != initialFrames) return;
      consumed = true;
      // Use the production committed-range adapter, independent of MSK's
      // 3584-sample notification step or symbol length.
      auto * input = echo ? received->d2
                         : received->d2 + frames - 3456;
      consumerReady = start.arrive ();
      if (consumerReady)
        {
          if (echo)
            {
              EchoMetadata metadata;
              metadata.transfer (input, 1);
            }
          else
            {
              ReferenceSpectrumInput reference;
              reference.consume (input, 3456, 1, receive_reference_probe);
            }
        }
    }, Qt::QueuedConnection);

    std::unique_ptr<QThread> worker {QThread::create ([&] {
      bool ok = detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono);
      detector.setStreamDescriptor (descriptor (rollover));
      ok = writeSamples (detector, initialFrames, patternA) && ok;
      producerReady = start.arrive ();
      if (producerReady) ok = writeSamples (detector, block, patternB) && ok;
      wrote = ok;
      detector.moveToThread (guiThread);
    })};
    connect (worker.get (), &QThread::finished, &events, &QEventLoop::quit);
    detector.moveToThread (worker.get ());
    timeout.start (15000);
    worker->start ();
    events.exec ();
    worker->wait ();
    QCoreApplication::sendPostedEvents (this, QEvent::MetaCall);
    QVERIFY (wrote);
    QVERIFY (consumed);
    QVERIFY (producerReady);
    QVERIFY (consumerReady);
    QVERIFY (std::all_of (received->d2 + (echo ? 15 : 0),
                         received->d2 + initialFrames,
                         [] (short x) { return x == patternA; }));
    if (echo)
      {
        EchoMetadata actual;
        actual.total = actual.audio = actual.rit = actual.spacing = 0;
        actual.frequency = actual.spread = 0;
        actual.tones.fill (0);
        actual.transfer (received->d2, -1);
        EchoMetadata expected;
        QCOMPARE (actual.total, expected.total);
        QCOMPARE (actual.audio, expected.audio);
        QCOMPARE (actual.rit, expected.rit);
        QCOMPARE (actual.spacing, expected.spacing);
        QCOMPARE (actual.frequency, expected.frequency);
        QCOMPARE (actual.spread, expected.spread);
        QVERIFY (actual.tones == expected.tones);
        // Header insertion must leave all captured audio after sample 15 intact.
        QVERIFY (std::all_of (received->d2 + 15, received->d2 + initialFrames,
                             [] (short x) { return x == patternA; }));
      }
    // TSan checks conflicting accesses when the compiler instruments them.
    // See echo-jtty-ownership.md for the local Echo array-copy blind spot.
    QCOMPARE (received->params.kin, initialFrames);
  }

private Q_SLOTS:
  void arrival_jitter_preserves_committed_prefix ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (120);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio latest;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      latest = audio;
    });
    std::vector<short> samples (240, patternA);
    auto write = [&] (qint64 completionNs, int frames, bool drained) {
      auto timing = arrivalTiming (completionNs, drained);
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       frames * 2, timing);
    };
    QCOMPARE (write (50000000, 240, true), qint64 (480));
    QCOMPARE (received->params.kin, 600);
    QVERIFY (std::all_of (received->d2, received->d2 + 360,
                         [] (short value) { return value == 0; }));
    QVERIFY (std::all_of (received->d2 + 360, received->d2 + 600,
                         [] (short value) { return value == patternA; }));
    auto const committed = latest;
    auto const prefix = committed->samples;
    QCOMPARE (write (51000000, 240, false), qint64 (480));
    QCOMPARE (write (60000000, 240, true), qint64 (480));
    QCOMPARE (write (65000000, 60, true), qint64 (120));
    QCOMPARE (write (80000000, 180, true), qint64 (360));
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
    QCOMPARE (detector.timingStatistics ().discardedFrames, quint64 (0));
    QVERIFY (committed->samples == prefix);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (90000));
    QVERIFY (consumer.estimatedTiming ());
  }

  void arrival_clock_tracks_independent_rate_data ()
  {
    QTest::addColumn<int> ("ppm");
    QTest::newRow ("nominal") << 0;
    QTest::newRow ("fast 20 ppm") << 20;
    QTest::newRow ("slow 20 ppm") << -20;
  }

  void arrival_clock_tracks_independent_rate ()
  {
    QFETCH (int, ppm);
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    ReceiveAudio first;
    ReceiveAudio latest;
    bool ordered = true;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (!first) first = audio;
      if (latest)
        ordered = ordered && (audio->periodStartUtcMs == latest->periodStartUtcMs
          ? audio->start == latest->end ()
          : audio->periodStartUtcMs == latest->periodStartUtcMs + 15000
            && latest->end () == 180000 && audio->start == 0);
      latest = audio;
    });
    std::array<short, 240> samples;
    samples.fill (patternA);
    qint64 completionNs {0};
    for (int i = 0; i < 360000; ++i)
      {
        completionNs = 20000000 + std::llround (i * 20000000.L / (1.L + ppm * 1.e-6L));
        auto const jitterNs = i % 7 == 1 && i != 359999 ? 8000000 : 0;
        auto timing = arrivalTiming (completionNs + jitterNs, i % 5 != 3);
        timing.firstFrame = quint64 (i) * samples.size ();
        auto const result = detector.writeInputBlock (
          reinterpret_cast<char const *> (samples.data ()), samples.size () * 2, timing);
        if (result != qint64 (samples.size () * 2)) QFAIL ("Clock-disciplined input rejected PCM");
        samples.fill (0);
      }
    detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QVERIFY (first && latest);
    QVERIFY (ordered);
    QVERIFY (std::all_of (first->samples.begin (), first->samples.end (),
                         [] (short value) { return value == patternA; }));
    auto const observedEndMs = latest->periodStartUtcMs + latest->end () / 12.L;
    auto const expectedEndMs = 90000 + completionNs / 1000000.L;
    auto const errorMs = observedEndMs - expectedEndMs;
    QVERIFY2 (std::abs (errorMs) <= 3.L,
              qPrintable (QStringLiteral ("Placement error %1 ms at %2 ppm")
                .arg (double (errorMs), 0, 'f', 6).arg (ppm)));
    auto const statistics = detector.timingStatistics ();
    QCOMPARE (statistics.discontinuities, quint64 (0));
    QCOMPARE (statistics.discardedFrames, quint64 (0));
    QCOMPARE (statistics.countedOmittedFrames, quint64 (0));
    if (ppm)
      {
        QVERIFY (statistics.clockCorrections > 0);
        QVERIFY (std::abs (statistics.clockCorrectionPpm - ppm) < 2.);
      }
    else QCOMPARE (statistics.clockCorrections, quint64 (0));
  }

  void disciplined_large_gap_uses_corrected_rate ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    ReceiveAudio latest;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { latest = audio; });
    std::array<short, 240> samples {};
    qint64 sourceFrames = 0;
    AudioInputBlockTiming timing;
    auto write = [&] (quint64 omitted) {
      sourceFrames += omitted + samples.size ();
      timing = arrivalTiming (std::llround (sourceFrames * 1.e9L / (12000 * 1.00002L)));
      timing.omittedFrames = omitted;
      timing.deliveryInterrupted = omitted != 0;
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    for (int i = 0; i < 15000; ++i) QCOMPARE (write (0), qint64 (480));
    QVERIFY (detector.timingStatistics ().clockCorrectionPpm > 19.);
    samples.fill (patternA);
    auto const gap = quint64 {12000} * 20000;
    QCOMPARE (write (gap), qint64 (480));
    detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QVERIFY (latest);
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
    QCOMPARE (detector.timingStatistics ().countedOmittedFrames, gap);
    auto const end = latest->periodStartUtcMs + latest->end () / 12.L;
    auto const expected = 90000 + sourceFrames * 1000.L / (12000 * 1.00002L);
    QVERIFY2 (std::abs (end - expected) < 10,
      qPrintable (QStringLiteral ("Corrected gap placement error %1 ms").arg (double (end - expected))));
    QVERIFY (std::any_of (latest->samples.begin (), latest->samples.end (),
                         [] (short value) { return value != 0; }));
  }

  void arrival_backlog_keeps_counted_positions ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });
    std::array<short, 240> samples;
    samples.fill (patternA);
    auto write = [&] (qint64 completionNs, bool drained) {
      auto timing = arrivalTiming (completionNs, drained);
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    for (int i = 1; i <= 200; ++i)
      QCOMPARE (write (i * 20000000LL, true), qint64 (480));
    samples.fill (patternB);
    for (int i = 0; i < 50; ++i)
      QCOMPARE (write (5020000000LL, false), qint64 (480));
    samples.fill (patternA);
    QCOMPARE (write (5020000000LL, true), qint64 (480));
    QCOMPARE (received->params.kin, 60240);
    QVERIFY (std::all_of (received->d2, received->d2 + 48000,
                         [] (short value) { return value == patternA; }));
    QVERIFY (std::all_of (received->d2 + 48000, received->d2 + 60000,
                         [] (short value) { return value == patternB; }));
    QCOMPARE (received->d2[60000], patternA);
    auto const statistics = detector.timingStatistics ();
    QCOMPARE (statistics.discontinuities, quint64 (0));
    QCOMPARE (statistics.clockCorrections, quint64 (0));
    QCOMPARE (statistics.discardedFrames, quint64 (0));
  }

  void arrival_stall_waits_for_counted_catchup_data ()
  {
    QTest::addColumn<int> ("stallMs");
    QTest::addColumn<bool> ("countedLoss");
    QTest::newRow ("300 ms") << 300 << false;
    QTest::newRow ("800 ms") << 800 << false;
    QTest::newRow ("2000 ms across period") << 2000 << false;
    QTest::newRow ("800 ms with counted packet loss") << 800 << true;
  }

  void arrival_stall_waits_for_counted_catchup ()
  {
    QFETCH (int, stallMs);
    QFETCH (bool, countedLoss);
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    std::vector<short> published;
    std::vector<short> expected;
    ReceiveAudio sealedPeriod;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      published.insert (published.end (), audio->samples.begin (), audio->samples.end ());
      if (audio->periodStartUtcMs == 90000 && audio->end () == 180000) sealedPeriod = audio;
    });
    int blocks = 0;
    auto write = [&] (qint64 completionNs, bool drained, bool interrupted = false, int missing = 0) {
      std::array<short, 240> samples;
      samples.fill (short (100 + blocks % 200));
      auto timing = arrivalTiming (completionNs, drained);
      timing.omittedFrames = missing * samples.size ();
      blocks += missing;
      timing.firstFrame = quint64 (blocks++) * samples.size ();
      expected.insert (expected.end (), timing.omittedFrames, short (0));
      timing.deliveryInterrupted = interrupted;
      expected.insert (expected.end (), samples.begin (), samples.end ());
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    for (int i = 1; i <= 740; ++i)
      QCOMPARE (write (i * 20000000LL, true), qint64 (480));
    auto const before = published.size ();
    auto const arrivalNs = 14800000000LL + (stallMs + 20) * 1000000LL;
    QCOMPARE (write (arrivalNs, true, stallMs >= 500), qint64 (480));
    QCOMPARE (published.size (), before);
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
    for (int i = 1; i < stallMs / 20; ++i)
      {
        int const missing = countedLoss && i == 2 ? 1 : 0;
        i += missing;
        QCOMPARE (write (arrivalNs, false, false, missing), qint64 (480));
      }
    QCOMPARE (published.size (), before);
    QCOMPARE (write (arrivalNs, true), qint64 (480));
    for (int i = 1; i <= 4; ++i)
      QCOMPARE (write (arrivalNs + i * 20000000LL, true), qint64 (480));
    detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QVERIFY (published == expected);
    QVERIFY (sealedPeriod);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (105000));
    auto const retainedFrames = received->params.kin;
    QVERIFY (!consumer.accept (sealedPeriod, *received));
    QCOMPARE (received->params.kin, retainedFrames);
    auto const stats = detector.timingStatistics ();
    QCOMPARE (stats.discontinuities, quint64 (0));
    QCOMPARE (stats.discardedFrames, quint64 (0));
    QCOMPARE (stats.countedOmittedFrames, quint64 (countedLoss ? 240 : 0));
    QCOMPARE (stats.clockCorrections, quint64 (0));
  }

  void arrival_pause_requires_current_drain_at_recovery ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio latest;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      latest = audio;
    });
    std::array<short, 240> samples;
    samples.fill (patternA);
    auto write = [&] (qint64 completionNs, bool drained) {
      auto timing = arrivalTiming (completionNs, drained);
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    QCOMPARE (write (20000000, true), qint64 (480));
    auto const beforePause = latest;
    samples.fill (patternB);
    for (int i = 0; i < 150; ++i)
      {
        QCOMPARE (write (1040000000LL + i * 20000000LL, true), qint64 (480));
        QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
        QVERIFY (latest == beforePause);
      }
    QCOMPARE (write (4040000000LL, true), qint64 (480));
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (1));
    QCOMPARE (received->params.kin, 180000);
    QVERIFY (std::all_of (received->d2, received->d2 + 240,
                         [] (short value) { return value == patternA; }));
    QVERIFY (std::all_of (received->d2 + 240, received->d2 + 180000,
                         [] (short value) { return value == 0; }));
    auto const sealed = latest;
    auto const sealedEpoch = consumer.epoch ();
    QCOMPARE (write (5000000000LL, true), qint64 (480));
    QCOMPARE (write (15010000000LL, true), qint64 (480));
    QCOMPARE (consumer.epoch (), sealedEpoch);
    QCOMPARE (write (15020000000LL, false), qint64 (480));
    QCOMPARE (consumer.epoch (), sealedEpoch);
    samples.fill (patternB);
    QCOMPARE (write (15040000000LL, true), qint64 (480));
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (105000));
    QCOMPARE (received->params.kin, 480);
    QCOMPARE (received->d2[0], short (0));
    QCOMPARE (received->d2[240], patternB);
    QCOMPARE (detector.timingStatistics ().estimatedRecoveries, quint64 (1));
    QVERIFY (!consumer.accept (sealed, *received));
  }

  void arrival_catchup_discards_uncertain_pending_audio_data ()
  {
    QTest::addColumn<int> ("cause");
    QTest::newRow ("unknown gap") << 0;
    QTest::newRow ("buffer bound") << 1;
    QTest::newRow ("context replacement") << 2;
    QTest::newRow ("replay blocks publication") << 3;
    QTest::newRow ("packet metadata bound") << 4;
  }

  void arrival_catchup_discards_uncertain_pending_audio ()
  {
    QFETCH (int, cause);
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });
    std::array<short, 240> samples;
    samples.fill (patternA);
    auto timing = arrivalTiming (20000000);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing), qint64 (480));
    samples.fill (patternB);
    timing = arrivalTiming (10000000000LL);
    auto const heldBlocks = cause == 1 ? 150 : 1;
    for (int i = 0; i < heldBlocks; ++i)
      {
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing), qint64 (480));
        QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
      }
    if (cause == 4)
      {
        timing.locallyDrained = false;
        for (int i = 0; i < 1024; ++i)
          QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 2, timing), qint64 (2));
      }
    else if (cause >= 2)
      {
        set_dec_data_input_blocked (cause == 3);
        detector.setReceiveContext (42);
        set_dec_data_input_blocked (false);
      }
    else
      {
        timing.unplaceable = cause == 0;
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing), qint64 (480));
      }
    QCOMPARE (received->params.kin, cause == 3 ? 240 : 180000);
    QVERIFY (std::all_of (received->d2, received->d2 + 240,
                         [] (short sample) { return sample == patternA; }));
    QVERIFY (std::all_of (received->d2 + 240, received->d2 + 180000,
                         [] (short sample) { return sample == 0; }));
    QCOMPARE (detector.timingStatistics ().discardedFrames,
              cause == 4 ? quint64 (240 + 1024) : quint64 ((heldBlocks + (cause >= 2 ? 0 : 1)) * 240));
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (cause == 2 || cause == 3 ? 0 : 1));
    QCOMPARE (detector.timingStatistics ().catchupAttempts, quint64 (1));
    QCOMPARE (detector.timingStatistics ().catchupRejected, quint64 (1));
    QCOMPARE (detector.timingStatistics ().catchupRecoveries, quint64 (0));
    if (cause == 2 || cause == 3)
      {
        timing = arrivalTiming (15020000000LL);
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing), qint64 (480));
        detector.finishInput ();
        detector.flushBufferedFrames (180000);
        QCOMPARE (consumer.periodStartUtcMs (), qint64 (105000));
        QCOMPARE (received->params.kin, 240);
        QVERIFY (std::all_of (received->d2, received->d2 + 240,
                             [] (short sample) { return sample == patternB; }));
      }
  }

  void arrival_catchup_setting_changes_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::addColumn<QString> ("setting");
    QTest::addColumn<bool> ("queued");
    for (int rate : {12000, 48000})
      for (auto setting : {"block", "shorter", "longer", "origin", "source", "reset"})
        for (bool queued : {false, true})
          QTest::newRow (qPrintable (QString {"%1-%2-%3"}.arg (rate).arg (setting)
                                    .arg (queued ? "queued" : "direct")))
            << rate << QString {setting} << queued;
  }

  void arrival_catchup_setting_changes ()
  {
    QFETCH (int, rate);
    QFETCH (QString, setting);
    QFETCH (bool, queued);
    Detector detector {unsigned (rate), 60., unsigned (rate / 12000)};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor (rate));
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    std::vector<ReceiveAudio> emitted;
    int accepted = 0;
    int rejected = 0;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { emitted.push_back (audio); });
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (consumer.accept (audio, *received)) ++accepted;
      else ++rejected;
    }, queued ? Qt::QueuedConnection : Qt::DirectConnection);
    std::vector<short> samples (rate / 50, patternA);
    auto const bytes = qint64 (samples.size () * sizeof (short));
    auto write = [&] (qint64 elapsedNs) {
      auto timing = arrivalTiming (elapsedNs);
      timing.arrivalUtcMs += 30000;
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       bytes, timing);
    };
    for (int i = 1; i <= 2000; ++i)
      QCOMPARE (write (qint64 (i) * 20001000), bytes);
    bool delivered = false;
    QMetaObject::invokeMethod (this, [&] { delivered = true; }, Qt::QueuedConnection);
    QTRY_VERIFY_WITH_TIMEOUT (delivered, 5000);
    QCOMPARE (rejected, 0);
    QVERIFY (accepted > 0);
    QVERIFY (received->params.kin > 180000);
    auto const oldEpoch = consumer.epoch ();
    std::vector<short> prefix (received->d2, received->d2 + received->params.kin);
    QVERIFY (detector.timingStatistics ().clockCorrections > 0);
    samples.assign (samples.size (), patternB);
    QCOMPARE (write (2000LL * 20001000 + 320000000), bytes);
    QCOMPARE (detector.timingStatistics ().catchupHighWaterFrames, quint64 (rate / 50));
    emitted.clear ();
    accepted = rejected = 0;
    double newPeriod = 60.;
    if (setting == "block") detector.setBlockSize (480);
    if (setting == "shorter") detector.setTRPeriod (newPeriod = 15.);
    if (setting == "longer") detector.setTRPeriod (newPeriod = 120.);
    if (setting == "origin") detector.setTRPeriod (60., Detector::PeriodOrigin::FirstSample);
    if (setting == "source") detector.setStreamDescriptor (arrivalDescriptor (rate));
    if (setting == "reset") QVERIFY (detector.reset ());
    QVERIFY (!emitted.empty ());
    auto const outgoing = emitted;
    for (auto const& audio : outgoing)
      {
        QCOMPARE (audio->epoch, oldEpoch);
        QCOMPARE (audio->periodFrames, 720000);
        QCOMPARE (audio->periodStartUtcMs, qint64 (120000));
        QVERIFY (audio->end () <= 720000);
      }
    QCOMPARE (outgoing.back ()->end (), 720000);
    std::vector<short> sealed = prefix;
    for (auto const& audio : outgoing)
      {
        QCOMPARE (audio->start, int (sealed.size ()));
        sealed.insert (sealed.end (), audio->samples.begin (), audio->samples.end ());
      }
    QVERIFY (std::equal (prefix.begin (), prefix.end (), sealed.begin ()));
    QVERIFY (std::all_of (sealed.begin () + 480256, sealed.end (),
                          [] (short sample) { return sample == 0; }));
    QVERIFY (std::find (sealed.begin (), sealed.end (), patternB) == sealed.end ());
    delivered = false;
    QMetaObject::invokeMethod (this, [&] { delivered = true; }, Qt::QueuedConnection);
    QTRY_VERIFY_WITH_TIMEOUT (delivered, 5000);
    bool const obsolete = queued && setting != "block";
    QCOMPARE (rejected, obsolete ? int (outgoing.size ()) : 0);
    QCOMPARE (accepted, obsolete ? 0 : int (outgoing.size ()));
    if (!obsolete) QCOMPARE (received->params.kin, 720000);
    emitted.clear ();
    accepted = rejected = 0;
    QCOMPARE (write (120020000000LL), bytes);
    QCOMPARE (write (120040000000LL), bytes);
    delivered = false;
    QMetaObject::invokeMethod (this, [&] { delivered = true; }, Qt::QueuedConnection);
    QTRY_VERIFY_WITH_TIMEOUT (delivered, 5000);
    QCOMPARE (rejected, 0);
    QVERIFY (accepted > 0);
    QVERIFY (consumer.epoch () > oldEpoch);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (240000));
    QCOMPARE (received->params.kin, 480);
    QCOMPARE (emitted.back ()->periodFrames, int (newPeriod * RX_SAMPLE_RATE));
    std::vector<short> expected (480, patternB);
    if (rate == 48000)
      {
        std::vector<short> raw (2 * samples.size (), patternB);
        std::array<float, 49> history {};
        qint32 inputFrames = int (raw.size ());
        qint32 outputFrames = int (expected.size ());
        fil4_state_ (raw.data (), &inputFrames, expected.data (), &outputFrames,
                     history.data ());
        QCOMPARE (outputFrames, 480);
      }
    QVERIFY (std::equal (expected.begin (), expected.end (), received->d2));
    auto const retained = received->params.kin;
    QVERIFY (!consumer.accept (outgoing.back (), *received));
    QCOMPARE (received->params.kin, retained);
    if (setting != "source")
      {
        QCOMPARE (detector.timingStatistics ().discardedFrames, quint64 (rate / 50));
        QCOMPARE (detector.timingStatistics ().catchupRejected, quint64 (1));
      }
  }

  void arrival_catchup_context_cancellation_does_not_compress_time ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });
    auto write = [&] (int sourceBlock, int ms, bool drained, short marker) {
      std::array<short, 240> samples;
      samples.fill (marker);
      auto timing = arrivalTiming (qint64 (ms) * 1000000, drained);
      timing.firstFrame = sourceBlock * samples.size ();
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing);
    };
    QCOMPARE (write (0, 20, true, patternA), qint64 (480));
    QCOMPARE (write (1, 340, true, patternB), qint64 (480));
    detector.setReceiveContext (42);
    QCOMPARE (write (2, 340, false, 3333), qint64 (480));
    QCOMPARE (received->params.kin, 180000);
    QVERIFY (std::all_of (received->d2, received->d2 + 240,
                         [] (short value) { return value == patternA; }));
    QVERIFY (std::all_of (received->d2 + 240, received->d2 + 180000,
                         [] (short value) { return value == 0; }));
    QCOMPARE (detector.timingStatistics ().discardedFrames, quint64 (480));
    QCOMPARE (detector.timingStatistics ().catchupRejected, quint64 (1));
    QCOMPARE (write (3, 15020, true, 4444), qint64 (480));
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (105000));
    QCOMPARE (received->params.kin, 240);
    QCOMPARE (write (4, 15340, true, 5004), qint64 (480));
    QCOMPARE (received->params.kin, 240);
    for (int i = 5; i < 19; ++i)
      QCOMPARE (write (i, 15340, false, short (5000 + i)), qint64 (480));
    QCOMPARE (received->params.kin, 240);
    QCOMPARE (write (19, 15340, true, 5019), qint64 (480));
    detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (105000));
    QCOMPARE (received->params.kin, 17 * 240);
    QVERIFY (std::all_of (received->d2, received->d2 + 240,
                         [] (short value) { return value == 4444; }));
    for (int i = 240; i < 17 * 240; ++i)
      QCOMPARE (received->d2[i], short (5003 + i / 240));
    auto const stats = detector.timingStatistics ();
    QCOMPARE (stats.catchupAttempts, quint64 (2));
    QCOMPARE (stats.catchupRejected, quint64 (1));
    QCOMPARE (stats.catchupRecoveries, quint64 (1));
    QCOMPARE (stats.discardedFrames, quint64 (480));
    QCOMPARE (stats.countedOmittedFrames, quint64 (0));
    QCOMPARE (stats.clockCorrections, quint64 (0));
  }

  void arrival_catchup_repeated_stall_preserves_accepted_prefix ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });
    int sourceBlock = 0;
    auto write = [&] (int ms, bool drained, bool interrupted = false) {
      std::array<short, 240> samples;
      samples.fill (100 + sourceBlock);
      auto timing = arrivalTiming (qint64 (ms) * 1000000, drained);
      timing.firstFrame = sourceBlock++ * samples.size ();
      timing.deliveryInterrupted = interrupted;
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing);
    };
    QCOMPARE (write (20, true), qint64 (480));
    QCOMPARE (write (340, true), qint64 (480));
    for (int i = 2; i < 16; ++i) QCOMPARE (write (340, false), qint64 (480));
    QCOMPARE (received->params.kin, 240);
    QCOMPARE (write (340, true), qint64 (480));
    QCOMPARE (detector.timingStatistics ().catchupRecoveries, quint64 (1));
    QCOMPARE (received->params.kin, 17 * 240);
    QCOMPARE (write (800, true), qint64 (480));
    QCOMPARE (write (2300, true, true), qint64 (480));
    QCOMPARE (received->params.kin, 17 * 240);
    QCOMPARE (write (3800, true, true), qint64 (480));
    QCOMPARE (received->params.kin, 180000);
    for (int i = 0; i < 17 * 240; ++i) QCOMPARE (received->d2[i], short (100 + i / 240));
    QVERIFY (std::all_of (received->d2 + 17 * 240, received->d2 + 180000,
                         [] (short value) { return value == 0; }));
    auto const stats = detector.timingStatistics ();
    QCOMPARE (stats.catchupAttempts, quint64 (2));
    QCOMPARE (stats.catchupRecoveries, quint64 (1));
    QCOMPARE (stats.catchupRejected, quint64 (1));
    QCOMPARE (stats.catchupDurationNs, qint64 (3000000000));
    QCOMPARE (stats.catchupLastReason, QStringLiteral ("timing unresolved within observation budget"));
    QCOMPARE (stats.discardedFrames, quint64 (3 * 240));
    QCOMPARE (stats.clockCorrections, quint64 (0));
    detector.finishInput ();
    QCOMPARE (detector.timingStatistics ().catchupRejected, quint64 (1));
  }

  void arrival_continuous_catchup_preserves_segment ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    detector.setReceiveContext (7);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr source) { mailbox = source; });
    for (int i = 0; i < 40; ++i)
      {
        std::array<short, 240> samples;
        samples.fill (100 + i);
        bool const held = i >= 1 && i < 39;
        auto timing = arrivalTiming (held ? 800000000 : (i + 1) * 20000000LL,
                                     !held || i == 1);
        timing.deliveryInterrupted = i == 1;
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()), 480, timing), qint64 (480));
      }
    detector.finishInput ();
    QVERIFY (mailbox);
    JttyReceiveEvent event;
    std::vector<short> captured;
    int begins = 0;
    int ends = 0;
    while (mailbox->take (event))
      {
        QCOMPARE (event.context, quint64 (7));
        QVERIFY (event.kind != JttyReceiveEvent::Kind::Gap);
        if (event.kind == JttyReceiveEvent::Kind::Begin) ++begins;
        if (event.kind == JttyReceiveEvent::Kind::End) ++ends;
        if (event.kind == JttyReceiveEvent::Kind::Samples)
          {
            QCOMPARE (event.firstSample, qint64 (captured.size ()));
            captured.insert (captured.end (), event.samples.begin (), event.samples.end ());
          }
      }
    QCOMPARE (begins, 1);
    QCOMPARE (ends, 1);
    QCOMPARE (captured.size (), size_t (40 * 240));
    for (size_t i = 0; i < captured.size (); ++i) QCOMPARE (captured[i], short (100 + i / 240));
    QCOMPARE (detector.timingStatistics ().catchupAttempts, quint64 (1));
    QCOMPARE (detector.timingStatistics ().catchupRecoveries, quint64 (1));
    QCOMPARE (detector.timingStatistics ().catchupRejected, quint64 (0));
  }

  void arrival_holdover_expires_without_drainage ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    std::array<short, 240> samples {};
    for (int i = 0; i <= 6001; ++i)
      {
        auto timing = arrivalTiming ((i + 1) * 20000000LL, i == 0);
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                            samples.size () * 2, timing), qint64 (480));
        if (i == 6000)
          QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
      }
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (1));
    QCOMPARE (detector.timingStatistics ().clockCorrections, quint64 (0));
    QCOMPARE (detector.timingStatistics ().discardedFrames, quint64 (240));
  }

  void arrival_counted_gap_accounts_for_read_timeout ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio latest;
    bool retainedPrefix = false;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      latest = audio;
      if (audio->periodStartUtcMs == 90000 && audio->end () == 180000)
        retainedPrefix = std::all_of (received->d2, received->d2 + 240,
          [] (short sample) { return sample == patternA; })
          && std::all_of (received->d2 + 240, received->d2 + 180000,
            [] (short sample) { return sample == 0; });
    });
    std::array<short, 240> samples;
    samples.fill (patternA);
    auto timing = arrivalTiming (20000000);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (480));
    auto const prefix = latest;
    auto const prefixSamples = prefix->samples;
    samples.fill (patternB);
    timing = arrivalTiming (300040000000LL);
    timing.omittedFrames = 300 * 12000;
    timing.firstFrame = 240 + timing.omittedFrames;
    timing.deliveryInterrupted = true;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (480));
    QVERIFY (retainedPrefix);
    QVERIFY (prefix->samples == prefixSamples);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (390000));
    QCOMPARE (received->params.kin, 480);
    QVERIFY (std::all_of (received->d2, received->d2 + 240,
                         [] (short sample) { return sample == 0; }));
    QVERIFY (std::all_of (received->d2 + 240, received->d2 + 480,
                         [] (short sample) { return sample == patternB; }));
    timing = arrivalTiming (300060000000LL);
    timing.firstFrame = 300 * 12000 + 480;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (480));
    QCOMPARE (received->params.kin, 720);
    auto const statistics = detector.timingStatistics ();
    QCOMPARE (statistics.discontinuities, quint64 (0));
    QCOMPARE (statistics.discardedFrames, quint64 (0));
    QCOMPARE (statistics.countedOmittedFrames, quint64 (300 * 12000));
    QCOMPARE (statistics.skippedPeriods, quint64 (19));
    QCOMPARE (statistics.clockCorrections, quint64 (0));
  }

  void clock_resampler_preserves_packetization_and_gaps ()
  {
    std::vector<short> input (12000);
    for (std::size_t i = 0; i < input.size (); ++i)
      input[i] = short (std::lround (12000 * std::sin (2 * std::acos (-1.) * 1500 * i / 12000)));
    for (double step : {0.99998, 1., 1.00002})
      {
        AudioInputResampler whole;
        AudioInputResampler packets;
        auto expected = whole.process (input.data (), input.size (), step);
        std::vector<short> actual;
        for (std::size_t offset = 0; offset < input.size ();)
          {
            auto const count = std::min<std::size_t> (input.size () - offset, 1 + offset % 241);
            auto block = packets.process (input.data () + offset, count, step);
            actual.insert (actual.end (), block.begin (), block.end ());
            offset += count;
          }
        QVERIFY (actual == expected);
        QVERIFY (whole.valid () && packets.valid ());
        for (std::size_t i = 32; i < expected.size (); ++i)
          {
            auto const tone = 12000 * std::sin (2 * std::acos (-1.) * 1500 * i * step / 12000);
            QVERIFY (std::abs (expected[i] - tone) < 4.);
          }
        std::vector<short> zero (20000);
        auto explicitSilence = whole.process (zero.data (), zero.size (), step);
        auto gap = packets.advanceGap (zero.size (), step);
        QVERIFY (gap.valid);
        std::vector<short> skipped = gap.prefix;
        skipped.resize (skipped.size () + gap.omittedFrames, 0);
        QVERIFY (skipped == explicitSilence);
        auto expectedSuffix = whole.process (input.data (), input.size (), step);
        auto actualSuffix = packets.process (input.data (), input.size (), step);
        QVERIFY (actualSuffix == expectedSuffix);
      }
  }

  void arrival_finish_flushes_only_captured_tail ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    ReceiveAudio latest;
    int notifications = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      latest = audio;
      ++notifications;
    });
    std::array<short, 240> samples;
    samples.fill (patternA);
    for (int i = 0; i < 120; ++i)
      {
        auto const completion = i == 0 ? 50000000LL : i == 1 ? 51000000LL : (i + 1) * 20000000LL;
        auto timing = arrivalTiming (completion, i != 1);
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                            samples.size () * 2, timing), qint64 (480));
      }
    QVERIFY (detector.timingStatistics ().clockCorrections > 0);
    detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QVERIFY (latest);
    auto const end = latest->end ();
    auto const finished = latest;
    auto const snapshot = finished->samples;
    auto const afterFinish = notifications;
    detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QCOMPARE (notifications, afterFinish);
    QCOMPARE (latest->end (), end);
    QVERIFY (finished->samples == snapshot);
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto timing = arrivalTiming (15020000000LL);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (480));
    QCOMPARE (latest->periodStartUtcMs, qint64 (105000));
    QCOMPARE (latest->start, 0);
    QCOMPARE (latest->end (), 240);
    QVERIFY (latest->epoch > finished->epoch);
    QVERIFY (finished->samples == snapshot);
  }

  void disciplined_continuous_segment_boundaries_data ()
  {
    QTest::addColumn<int> ("omittedFrames");
    QTest::newRow ("context change") << 0;
    QTest::newRow ("one omitted sample") << 1;
    QTest::newRow ("ten omitted samples") << 10;
  }

  void disciplined_continuous_segment_boundaries ()
  {
    QFETCH (int, omittedFrames);
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (240);
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    detector.setReceiveContext (7);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor ());
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr source) { mailbox = source; });
    std::array<short, 240> samples;
    samples.fill (patternA);
    for (int i = 0; i < 120; ++i)
      {
        auto const completion = i == 0 ? 50000000LL : i == 1 ? 51000000LL : (i + 1) * 20000000LL;
        auto timing = arrivalTiming (completion, i != 1);
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                            samples.size () * 2, timing), qint64 (480));
      }
    QVERIFY (detector.timingStatistics ().clockCorrectionPpm > 100.);
    if (!omittedFrames) detector.setReceiveContext (8);
    samples.fill (0);
    auto timing = arrivalTiming (2420000000LL + std::llround (omittedFrames * 1.e9 / 12000));
    timing.omittedFrames = omittedFrames;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (480));
    detector.finishInput ();
    QVERIFY (mailbox);
    std::array<std::vector<short>, 2> captured;
    std::array<qint64, 2> anchors {};
    std::array<quint64, 2> sessions {};
    int begins = 0;
    int ends = 0;
    JttyReceiveEvent event;
    while (mailbox->take (event))
      {
        QVERIFY (event.kind != JttyReceiveEvent::Kind::Gap);
        if (event.kind == JttyReceiveEvent::Kind::Begin)
          {
            QVERIFY (begins < 2);
            anchors[begins] = event.anchorUtcMs;
            sessions[begins] = event.session;
            ++begins;
          }
        QVERIFY (begins > 0);
        auto const index = begins - 1;
        QCOMPARE (event.session, sessions[index]);
        QCOMPARE (event.context, quint64 (index == 0 || omittedFrames ? 7 : 8));
        if (event.kind == JttyReceiveEvent::Kind::Samples)
          {
            QCOMPARE (event.firstSample, qint64 (captured[index].size ()));
            captured[index].insert (captured[index].end (), event.samples.begin (), event.samples.end ());
          }
        if (event.kind == JttyReceiveEvent::Kind::End)
          {
            QCOMPARE (event.firstSample, qint64 (captured[index].size ()));
            QCOMPARE (event.reason, index == 1 ? JttyReceiveReason::MonitorStopped
              : omittedFrames ? JttyReceiveReason::Overrun : JttyReceiveReason::SourceChanged);
            ++ends;
          }
      }
    QCOMPARE (begins, 2);
    QCOMPARE (ends, 2);
    QVERIFY (sessions[0] != sessions[1]);
    QCOMPARE (anchors[0], qint64 (90030));
    // The correction removes only a few samples; all pending filter support belongs to this segment.
    QVERIFY (captured[0].size () >= 28790 && captured[0].size () <= 28800);
    QVERIFY (captured[0].back () != 0);
    QVERIFY (captured[1].size () >= 239 && captured[1].size () <= 240);
    QVERIFY (std::all_of (captured[1].begin (), captured[1].end (),
                         [] (short sample) { return sample == 0; }));
    auto const previousEndMs = anchors[0] + qint64 (captured[0].size ()) / 12;
    QVERIFY (anchors[1] >= previousEndMs && anchors[1] <= previousEndMs + 2);
    QCOMPARE (detector.timingStatistics ().countedOmittedFrames, quint64 (omittedFrames));
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
  }

  void positioned_late_start_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::addColumn<int> ("period");
    QTest::newRow ("native WSPR") << 12000 << 120;
    QTest::newRow ("downsampled FST4") << 48000 << 1800;
  }

  void positioned_late_start ()
  {
    QFETCH (int, rate);
    QFETCH (int, period);
    int const factor = rate / 12000;
    Detector detector {unsigned (rate), double (period), unsigned (factor)};
    constexpr int step = 3456;
    detector.setBlockSize (step);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor (rate));
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int blocks = 0;
    int symbols = 0, nsps = 2 * step;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      QVERIFY (consumer.accept (audio, *received));
      int end = audio->end ();
      if (blocks == 1)
        {
          QCOMPARE (audio->silentPrefix, end);
          symspec_silence_ (received.get (), &end, &nsps, &symbols);
        }
      else
        {
          QCOMPARE (audio->silentPrefix, 0);
          int gain = 0, smoothing = 0, eighths = 0, percentile = 0;
          float power = 0, width = 0, peak = 0;
          bool windowed = false;
          std::array<float, NSMAX> bins {};
          symspec_ (received.get (), &end, &nsps, &gain, &windowed, &smoothing,
                    &power, bins.data (), &width, &symbols, &eighths, &peak, &percentile);
          QVERIFY (std::isfinite (peak) && peak > 0);
        }
    });
    AudioInputBlockTiming timing;
    int const offsetMs = period * 1000 - 2100;
    timing.arrivalUtcMs = 1800000 + offsetMs;
    auto const samples = noiseSamples (step * factor);
    int const prefix = offsetMs * 12;
    int const whole = prefix / step * step;
    int const partial = prefix - whole;
    auto const bytes = qint64 (samples.size () * sizeof (short));
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        bytes, timing), bytes);
    QCOMPARE (blocks, 2);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (1800000));
    QCOMPARE (received->params.kin, whole + step);
    QCOMPARE (symbols, whole / step + 1);
    QVERIFY (std::all_of (received->d2, received->d2 + whole,
                          [] (short s) { return s == 0; }));
    std::vector<short> expected (step);
    if (factor == 4)
      {
        std::vector<short> raw (step * factor);
        std::copy_n (samples.begin (), (step - partial) * factor, raw.begin () + partial * factor);
        std::array<float, 49> history {};
        qint32 input = raw.size (), output = step;
        fil4_state_ (raw.data (), &input, expected.data (), &output, history.data ());
      }
    else
      std::copy_n (samples.begin (), step - partial, expected.begin () + partial);
    QVERIFY (std::equal (expected.begin (), expected.end (), received->d2 + whole));
  }

  void positioned_late_start_skips_reference_prefix_data ()
  {
    QTest::addColumn<int> ("mode");
    QTest::newRow ("measure") << 1;
    QTest::newRow ("apply") << 2;
  }

  void positioned_late_start_skips_reference_prefix ()
  {
    QFETCH (int, mode);
    constexpr int rate = 48000;
    constexpr int period = 1800;
    constexpr int factor = 4;
    constexpr int step = 3456;
    Detector detector {rate, double (period), factor};
    detector.setBlockSize (step);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor (rate));
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReferenceSpectrumInput refInput;
    QVector<QPair<int, int>> calls;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      auto const previousEpoch = consumer.epoch ();
      QVERIFY (consumer.accept (audio, *received));
      if (previousEpoch != consumer.epoch ()) refInput.reset ();
      int const end = audio->end ();
      if (audio->silentPrefix)
        {
          refInput.reset (end);
          return;
        }
      refInput.consume (received->d2, end, mode, [&] (short * ptr, int count) {
        calls.append ({int (ptr - received->d2), count});
      });
    });
    AudioInputBlockTiming timing;
    int const offsetMs = period * 1000 - 2100;
    timing.arrivalUtcMs = 1800000 + offsetMs;
    auto const samples = noiseSamples (step * factor);
    int const whole = (offsetMs * 12) / step * step;
    auto const bytes = qint64 (samples.size () * sizeof (short));
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        bytes, timing), bytes);
    QCOMPARE (calls.size (), 2);
    QCOMPARE (calls[0], qMakePair (0, 0));
    QCOMPARE (calls[1], qMakePair (whole, step));
  }

  void wspr_downsample_silence_resets_and_matches_replay ()
  {
    constexpr int step = 3456;
    constexpr int nmax = 120 * 12000;
    // Contaminate c0 and mixlpf state with a 1-block period (k0 == 3456).
    std::vector<short> loud (nmax, 0);
    for (int i = 0; i < step; ++i)
      loud[i] = short (12000.0 * std::sin (2.0 * 3.14159265358979323846 * 1500.0 * i / 12000.0));
    int first = step;
    wspr_downsample_ (loud.data (), &first);
    bool hadEnergy = false;
    for (int i = 0; i < 384; ++i)
      if (c0com_.c0[i][0] != 0.f || c0com_.c0[i][1] != 0.f) hadEnergy = true;
    QVERIFY (hadEnergy);

    // Next period starts with silentPrefix == 3456 (would collide with k0 == 3456).
    std::vector<short> d2 (nmax, 0);
    auto const live = noiseSamples (step);
    std::copy (live.begin (), live.end (), d2.begin () + step);
    int prefix = step;
    wspr_downsample_silence_ (&prefix);
    int second = 2 * step;
    wspr_downsample_ (d2.data (), &second);
    for (int i = 0; i < 384; ++i)
      {
        QCOMPARE (c0com_.c0[i][0], 0.f);
        QCOMPARE (c0com_.c0[i][1], 0.f);
      }
    std::vector<std::array<float, 2>> fastSingle (832);
    for (int i = 0; i < 832; ++i) fastSingle[i] = {c0com_.c0[i][0], c0com_.c0[i][1]};

    // Compare against a clean full-replay reference for the same silent + live period.
    int zeroReset = 0;
    wspr_downsample_silence_ (&zeroReset);
    wspr_downsample_ (d2.data (), &first);
    wspr_downsample_ (d2.data (), &second);
    for (int i = 0; i < 832; ++i)
      {
        QVERIFY (std::abs (fastSingle[i][0] - c0com_.c0[i][0]) < 1e-3f);
        QVERIFY (std::abs (fastSingle[i][1] - c0com_.c0[i][1]) < 1e-3f);
      }

    // Late WSPR-120 start: skip whole silent prefix and verify numerical equivalence.
    int const whole = (117900 * 12) / step * step;
    std::fill (d2.begin (), d2.end (), short {0});
    std::copy (live.begin (), live.end (), d2.begin () + whole);
    int latePrefix = whole;
    int lateEnd = whole + step;
    wspr_downsample_silence_ (&latePrefix);
    wspr_downsample_ (d2.data (), &lateEnd);
    int const outEnd = (lateEnd / 512) * 64;
    std::vector<std::array<float, 2>> fastLate (outEnd);
    for (int i = 0; i < outEnd; ++i) fastLate[i] = {c0com_.c0[i][0], c0com_.c0[i][1]};

    wspr_downsample_silence_ (&zeroReset);
    wspr_downsample_ (d2.data (), &lateEnd);
    for (int i = 0; i < outEnd; ++i)
      {
        QVERIFY (std::abs (fastLate[i][0] - c0com_.c0[i][0]) < 1e-3f);
        QVERIFY (std::abs (fastLate[i][1] - c0com_.c0[i][1]) < 1e-3f);
      }

    // Late FST4W-300 prefix past NMAX must leave k0 reset for the next normal WSPR block.
    int beyondNmax = 200 * 12000;
    wspr_downsample_silence_ (&beyondNmax);
    wspr_downsample_ (loud.data (), &first);
    bool nextHasEnergy = false;
    for (int i = 0; i < 384; ++i)
      if (c0com_.c0[i][0] != 0.f || c0com_.c0[i][1] != 0.f) nextHasEnergy = true;
    QVERIFY (nextHasEnergy);
  }

  void positioned_late_start_blocked_resets_positioning ()
  {
    constexpr int step = 3456;
    Detector detector {12000, 120.0, 1};
    detector.setBlockSize (step);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (arrivalDescriptor (12000));
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int blocks = 0;
    int silentBlocks = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      QVERIFY (consumer.accept (audio, *received));
      if (audio->silentPrefix) ++silentBlocks;
    });
    auto const samples = noiseSamples (step);
    auto const bytes = qint64 (samples.size () * sizeof (short));
    AudioInputBlockTiming timing;
    int const offsetMs = 117900;
    timing.arrivalUtcMs = 1800000 + offsetMs;
    set_dec_data_input_blocked (true);
    auto unblock = qScopeGuard ([] { set_dec_data_input_blocked (false); });
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        bytes, timing), bytes);
    QCOMPARE (blocks, 0);
    set_dec_data_input_blocked (false);
    timing.arrivalUtcMs += 288;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        bytes, timing), bytes);
    int const whole = ((offsetMs + 288) * 12) / step * step;
    QCOMPARE (blocks, 2);
    QCOMPARE (silentBlocks, 1);
    QCOMPARE (received->params.kin, whole + step);
  }

  void echo_capture_starts_at_first_sample ()
  {
    Detector detector {12000, 3.0, 1};
    detector.setBlockSize (3456);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setTRPeriod (3.0, Detector::PeriodOrigin::FirstSample);
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int blocks = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      QVERIFY (consumer.accept (audio, *received));
    });
    std::vector<short> samples (3456, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 92700;
    for (int i = 1; i <= 9; ++i)
      {
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                            6912, timing), qint64 (6912));
        QCOMPARE (blocks, i);
        timing.arrivalUtcMs += 288;
      }
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (92700));
    QCOMPARE (received->params.kin, 9 * 3456);
    QVERIFY (std::all_of (received->d2, received->d2 + 9 * 3456,
                          [] (short sample) { return sample == patternA; }));
  }

  void echo_quarantine_recovers_without_utc_boundary ()
  {
    Detector detector {12000, 3.0, 1};
    detector.setBlockSize (3456);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setTRPeriod (3.0, Detector::PeriodOrigin::FirstSample);
    detector.setStreamDescriptor (arrivalDescriptor ());
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int blocks = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      QVERIFY (consumer.accept (audio, *received));
    });
    std::vector<short> initial (3456, patternA);
    std::vector<short> resumed (3456, patternB);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 92700;
    timing.locallyDrained = true;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (initial.data ()),
                                        6912, timing), qint64 (6912));
    QCOMPARE (blocks, 1);
    AudioInputBlockTiming broken;
    broken.arrivalUtcMs = 93500;
    broken.unplaceable = true;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (initial.data ()),
                                        6912, broken), qint64 (6912));
    auto const blocksAfterQuarantine = blocks;
    // Recover mid-UTC-period (94200 % 3000 == 1200 ms) without waiting for 96000.
    AudioInputBlockTiming clean;
    clean.arrivalUtcMs = 94200;
    clean.locallyDrained = true;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (resumed.data ()),
                                        6912, clean), qint64 (6912));
    QCOMPARE (detector.timingStatistics ().estimatedRecoveries, quint64 (1));
    QCOMPARE (blocks, blocksAfterQuarantine + 1);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (94200));
    QCOMPARE (received->params.kin, 3456);
    QVERIFY (std::all_of (received->d2, received->d2 + 3456,
                          [] (short sample) { return sample == patternB; }));
  }

  void positioned_fractional_period_crosses_midnight ()
  {
    Detector detector {12000, 7.5, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });
    std::vector<short> samples (64, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 86399990;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    detector.flushBufferedFrames (89944);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (86392500));
    QCOMPARE (received->d2[89880], patternA);
    timing.omittedFrames = 180056;
    timing.arrivalUtcMs = 86415000;
    std::fill (samples.begin (), samples.end (), patternB);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (86415000));
    QCOMPARE (received->params.kin, 64);
    QCOMPARE (received->d2[0], patternB);
    QCOMPARE (detector.timingStatistics ().skippedPeriods, quint64 (2));
  }

  void positioned_downsampling_keeps_boundary_history ()
  {
    Detector detector {48000, 1.0, 4};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.sample_rate_hz = 48000;
    detector.setStreamDescriptor (input);
    std::vector<short> inputSamples (48256);
    for (std::size_t i = 0; i < inputSamples.size (); ++i)
      inputSamples[i] = short (int ((i * 33) % 30000) - 15000);
    std::vector<short> expected (12064);
    std::array<float, 49> filter {};
    qint32 inputCount = inputSamples.size ();
    qint32 outputCount = expected.size ();
    fil4_state_ (inputSamples.data (), &inputCount, expected.data (), &outputCount,
                  filter.data ());
    std::vector<short> observed;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      observed.insert (observed.end (), audio->samples.begin (), audio->samples.end ());
    });
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (inputSamples.data ()),
                                        inputSamples.size () * 2, {}), qint64 (96512));
    QCOMPARE (observed.size (), expected.size ());
    QVERIFY (observed == expected);
  }

  void positioned_continuous_gaps_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::newRow ("native") << 12000;
    QTest::newRow ("downsampled") << 48000;
  }

  void positioned_continuous_context_keeps_sample_time_data ()
  {
    positioned_continuous_gaps_data ();
  }

  void positioned_continuous_context_keeps_sample_time ()
  {
    QFETCH (int, rate);
    auto const factor = rate / 12000;
    Detector detector {unsigned (rate), 15.0, unsigned (factor)};
    detector.setBlockSize (64);
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.sample_rate_hz = rate;
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr source) { mailbox = source; });
    AudioInputBlockTiming timing;
    auto write = [&] (int frames, qint64 arrival) {
      std::vector<short> samples (frames * factor, patternA);
      timing.arrivalUtcMs = arrival;
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    QCOMPARE (write (130, 90000), qint64 (260 * factor));
    detector.setReceiveContext (7);
    QCOMPARE (write (64, 90011), qint64 (128 * factor));
    detector.setBlockSize (32);
    QCOMPARE (write (32, 90017), qint64 (64 * factor));
    QVERIFY (mailbox);
    JttyReceiveEvent event;
    std::vector<qint64> anchors;
    while (mailbox->take (event))
      if (event.kind == JttyReceiveEvent::Kind::Begin) anchors.push_back (event.anchorUtcMs);
    QVERIFY (anchors == (std::vector<qint64> {90000, 90010, 90016}));
  }

  void positioned_continuous_gaps ()
  {
    QFETCH (int, rate);
    auto const factor = rate / 12000;
    Detector detector {unsigned (rate), 15.0, unsigned (factor)};
    detector.setBlockSize (64);
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.sample_rate_hz = rate;
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr source) { mailbox = source; });
    std::vector<short> samples (130 * factor, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    auto write = [&] {
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    QCOMPARE (write (), qint64 (samples.size () * 2));
    timing.omittedFrames = quint64 (rate) * 1000000;
    timing.arrivalUtcMs = 1000090010;
    samples.assign (64 * factor, patternB);
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QVERIFY (mailbox);
    JttyReceiveEvent event;
    quint64 originalSession = 0;
    quint64 afterGapSession = 0;
    bool retainedPartial = false;
    int begins = 0;
    while (mailbox->take (event))
      {
        if (event.kind == JttyReceiveEvent::Kind::Begin)
          {
            ++begins;
            if (!originalSession) originalSession = event.session;
            else
              {
                afterGapSession = event.session;
                QCOMPARE (event.anchorUtcMs, qint64 (1000090010));
              }
          }
        if (event.kind == JttyReceiveEvent::Kind::End)
          {
            QCOMPARE (event.reason, JttyReceiveReason::Overrun);
            QCOMPARE (event.firstSample, qint64 (130));
            retainedPartial = true;
          }
      }
    QCOMPARE (begins, 2);
    QVERIFY (retainedPartial);
    QVERIFY (afterGapSession != originalSession);
    timing.omittedFrames = 0;
    timing.unplaceable = true;
    timing.arrivalUtcMs += 1000;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QCOMPARE (event.reason, JttyReceiveReason::InputError);
    timing.unplaceable = false;
    timing.arrivalUtcMs += 1000;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QVERIFY (!mailbox->take (event));
    timing.locallyDrained = true;
    ++timing.arrivalUtcMs;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QCOMPARE (event.anchorUtcMs, timing.arrivalUtcMs);
    QVERIFY (event.session != afterGapSession);
    auto const stats = detector.timingStatistics ();
    QCOMPARE (stats.countedOmittedFrames, quint64 (rate) * 1000000);
    QCOMPARE (stats.discardedFrames, quint64 (128 * factor));
    QCOMPARE (stats.estimatedRecoveries, quint64 (1));
  }

  void unknown_gap_retains_prefix_and_recovers_at_boundary_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::newRow ("native") << 12000;
    QTest::newRow ("downsampled") << 48000;
  }

  void unknown_gap_retains_prefix_and_recovers_at_boundary ()
  {
    QFETCH (int, rate);
    auto const factor = rate / 12000;
    Detector detector {unsigned (rate), 15.0, unsigned (factor)};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.sample_rate_hz = rate;
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    input.timing_evidence = AudioStreamDescriptor::TimingEvidence::PositionCountable;
    detector.setStreamDescriptor (input);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio latest;
    QSignalSpy status {&detector, &Detector::receiveTimingStatus};
    QSignalSpy statistics {&detector, &Detector::receiveTimingStatistics};
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      latest = audio;
    });
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    std::vector<short> samples (130 * factor, patternA);
    auto write = [&] {
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       samples.size () * 2, timing);
    };
    QCOMPARE (write (), qint64 (samples.size () * 2));
    std::vector<short> prefix (received->d2, received->d2 + 128);
    samples.assign (64 * factor, patternB);
    timing.arrivalUtcMs = 94000;
    timing.unplaceable = true;
    timing.locallyDrained = true;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QCOMPARE (received->params.kin, 180000);
    QVERIFY (std::equal (prefix.begin (), prefix.end (), received->d2));
    QVERIFY (std::all_of (received->d2 + 130, received->d2 + 180000,
                          [] (short x) { return x == 0; }));
    auto const sealed = latest;
    auto const epoch = consumer.epoch ();
    timing.unplaceable = false;
    timing.locallyDrained = false;
    for (auto arrival : {105000, 120000})
      {
        timing.arrivalUtcMs = arrival;
        QCOMPARE (write (), qint64 (samples.size () * 2));
        QCOMPARE (consumer.epoch (), epoch);
      }
    timing.locallyDrained = true;
    timing.arrivalUtcMs = 121000;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    timing.locallyDrained = false;
    timing.arrivalUtcMs = 134999;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QCOMPARE (consumer.epoch (), epoch);
    timing.arrivalUtcMs = 135000;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QCOMPARE (consumer.epoch (), epoch);
    timing.locallyDrained = true;
    QCOMPARE (write (), qint64 (samples.size () * 2));
    QVERIFY (consumer.epoch () > epoch);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (135000));
    QVERIFY (consumer.estimatedTiming ());
    QCOMPARE (received->params.kin, 64);
    QVERIFY (!consumer.accept (sealed, *received));
    auto const stats = detector.timingStatistics ();
    QCOMPARE (stats.discontinuities, quint64 (1));
    QCOMPARE (stats.discardedFrames, quint64 (6 * 64 * factor));
    QCOMPARE (stats.estimatedRecoveries, quint64 (1));
    QCOMPARE (status.size (), 2);
    QVERIFY (status.last ().at (0).toString ().contains ("estimated"));
    QCOMPARE (statistics.last ().at (0).value<AudioInputTimingStatistics> ().estimatedRecoveries,
              quint64 (1));
  }

  void recovery_requires_new_drainage_after_more_loss ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    ReceiveAudio latest;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { latest = audio; });
    std::vector<short> samples (64, patternA);
    AudioInputBlockTiming timing;
    auto write = [&] (qint64 arrival, bool unknown, bool drained, quint64 omitted = 0) {
      timing.arrivalUtcMs = arrival;
      timing.unplaceable = unknown;
      timing.locallyDrained = drained;
      timing.omittedFrames = omitted;
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       128, timing);
    };
    QCOMPARE (write (90000, false, false), qint64 (128));
    QCOMPARE (write (94000, true, false), qint64 (128));
    auto const epoch = latest->epoch;
    QCOMPARE (write (95000, false, true), qint64 (128));
    QCOMPARE (write (104000, false, true, 7), qint64 (128));
    QCOMPARE (write (105000, false, false), qint64 (128));
    QCOMPARE (latest->epoch, epoch);
    QCOMPARE (write (106000, false, true), qint64 (128));
    QCOMPARE (write (110000, true, true), qint64 (128));
    QCOMPARE (write (120000, false, false), qint64 (128));
    QCOMPARE (latest->epoch, epoch);
    QCOMPARE (write (121000, false, true), qint64 (128));
    QCOMPARE (write (135000, false, true), qint64 (128));
    QVERIFY (latest->epoch > epoch);
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (2));
    QCOMPARE (detector.timingStatistics ().estimatedRecoveries, quint64 (1));
  }

  void recovery_waits_for_an_available_boundary ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    ReceiveAudio latest;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { latest = audio; });
    std::vector<short> samples (64, patternA);
    AudioInputBlockTiming timing;
    auto write = [&] (qint64 arrival, bool unknown = false, bool drained = false) {
      timing.arrivalUtcMs = arrival;
      timing.unplaceable = unknown;
      timing.locallyDrained = drained;
      return detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                       128, timing);
    };
    QCOMPARE (write (90000), qint64 (128));
    QCOMPARE (write (94000, true), qint64 (128));
    auto const epoch = latest->epoch;
    QCOMPARE (write (95000, false, true), qint64 (128));
    QCOMPARE (write (112000), qint64 (128));
    QCOMPARE (latest->epoch, epoch);
    set_dec_data_input_blocked (true);
    auto const ignored = write (113000, true, true);
    set_dec_data_input_blocked (false);
    QCOMPARE (ignored, qint64 (128));
    QCOMPARE (write (120000), qint64 (128));
    QCOMPARE (latest->epoch, epoch);
    QCOMPARE (write (121000, false, true), qint64 (128));
    QCOMPARE (write (142000), qint64 (128));
    QCOMPARE (latest->epoch, epoch);
    QCOMPARE (write (150000, false, true), qint64 (128));
    QVERIFY (latest->epoch > epoch);
    QCOMPARE (latest->periodStartUtcMs, qint64 (150000));
  }

  void unreasonable_count_seals_prefix_data ()
  {
    QTest::addColumn<quint64> ("gap");
    QTest::newRow ("future mapping") << quint64 (12000ULL * 1000000);
    QTest::newRow ("unrepresentable mapping") << std::numeric_limits<quint64>::max ();
  }

  void unreasonable_count_seals_prefix ()
  {
    QFETCH (quint64, gap);
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });
    std::vector<short> samples (64, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    timing.omittedFrames = gap;
    timing.arrivalUtcMs = 90010;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    QCOMPARE (received->params.kin, 180000);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (90000));
    QCOMPARE (received->d2[63], patternA);
    QVERIFY (std::all_of (received->d2 + 64, received->d2 + 180000,
                          [] (short x) { return x == 0; }));
    QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (1));
  }

  void positioned_counted_gaps ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    input.timing_evidence = AudioStreamDescriptor::TimingEvidence::PositionCountable;
    detector.setStreamDescriptor (input);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio prefix;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      if (!prefix) prefix = audio;
    });
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    std::vector<short> samples (128, patternA);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (256));
    timing.omittedFrames = 48000;
    timing.arrivalUtcMs = 94010;
    std::fill (samples.begin (), samples.end (), patternB);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (256));
    QCOMPARE (received->params.kin, 48256);
    QVERIFY (std::all_of (received->d2, received->d2 + 128,
                          [] (short x) { return x == patternA; }));
    QVERIFY (std::all_of (received->d2 + 128, received->d2 + 48128,
                          [] (short x) { return x == 0; }));
    QVERIFY (std::all_of (received->d2 + 48128, received->d2 + 48256,
                          [] (short x) { return x == patternB; }));
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (90000));
    QVERIFY (consumer.estimatedTiming ());
    QCOMPARE (prefix->samples.front (), patternA);

    auto inconsistent = std::make_shared<ReceiveAudioBlock> (*prefix);
    inconsistent->periodStartUtcMs += 15000;
    QVERIFY (!consumer.accept (inconsistent, *received));
    consumer.invalidate ();
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (0));
    QVERIFY (!consumer.accept (prefix, *received));
  }

  void positioned_period_boundaries_data ()
  {
    QTest::addColumn<quint64> ("gap");
    QTest::addColumn<int> ("suffixOffset");
    QTest::addColumn<qint64> ("periodStart");
    QTest::newRow ("exact boundary") << quint64 (11936) << 0 << qint64 (101000);
    QTest::newRow ("multiple exact boundaries") << quint64 (35936) << 0 << qint64 (103000);
    QTest::newRow ("multiple boundary remainder") << quint64 (36000) << 64 << qint64 (103000);
    QTest::newRow ("large bounded work") << quint64 (12000ULL * 1000000 - 64)
      << 0 << qint64 (1000100000);
  }

  void positioned_period_boundaries ()
  {
    QFETCH (quint64, gap);
    QFETCH (int, suffixOffset);
    QFETCH (qint64, periodStart);
    Detector detector {12000, 1.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio old;
    int blocks = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      QVERIFY (consumer.accept (audio, *received));
      if (!old) old = audio;
    });
    std::vector<short> samples (64, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 100000;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    timing.omittedFrames = gap;
    timing.arrivalUtcMs = periodStart + suffixOffset / 12;
    std::fill (samples.begin (), samples.end (), patternB);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    QCOMPARE (consumer.periodStartUtcMs (), periodStart);
    QCOMPARE (received->params.kin, suffixOffset + 64);
    QVERIFY (std::all_of (received->d2, received->d2 + suffixOffset,
                          [] (short x) { return x == 0; }));
    QCOMPARE (received->d2[suffixOffset], patternB);
    QVERIFY (!consumer.accept (old, *received));
    QCOMPARE (old->samples.front (), patternA);
    QVERIFY (blocks < 200);
  }

  void positioned_write_splits_boundaries ()
  {
    Detector detector {12000, 1.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (descriptor (false));
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int completed = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      if (audio->end () == 12000) ++completed;
    });
    AudioInputBlockTiming timing;
    std::vector<short> samples (24064, patternA);
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        samples.size () * 2, timing), qint64 (48128));
    QCOMPARE (completed, 2);
    QCOMPARE (consumer.periodStartUtcMs (), qint64 (92000));
    QCOMPARE (received->params.kin, 64);
    QCOMPARE (received->d2[63], patternA);
  }

  void positioned_replay_reanchors_live_input_data ()
  {
    QTest::addColumn<bool> ("unknownDuringReplay");
    QTest::newRow ("continuous stream") << false;
    QTest::newRow ("unknown during replay") << true;
  }

  void positioned_replay_reanchors_live_input ()
  {
    QFETCH (bool, unknownDuringReplay);
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    ReceiveAudio received;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { received = audio; });
    std::vector<short> samples (64, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    auto const old = received;
    set_dec_data_input_blocked (true);
    timing.arrivalUtcMs = 120000;
    timing.unplaceable = unknownDuringReplay;
    auto const blockedResult = detector.writeInputBlock (
      reinterpret_cast<char const *> (samples.data ()), 128, timing);
    set_dec_data_input_blocked (false);
    timing.unplaceable = false;
    QCOMPARE (blockedResult, qint64 (128));
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, timing), qint64 (128));
    if (unknownDuringReplay)
      {
        QCOMPARE (received->epoch, old->epoch);
        timing.locallyDrained = true;
        timing.arrivalUtcMs = 121000;
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                            128, timing), qint64 (128));
        timing.arrivalUtcMs = 135000;
        QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                            128, timing), qint64 (128));
      }
    QVERIFY (received->epoch > old->epoch);
    QCOMPARE (received->periodStartUtcMs, unknownDuringReplay ? qint64 (135000) : qint64 (120000));
    QCOMPARE (received->start, 0);
  }

  void positioned_block_size_change_reanchors_partial_input ()
  {
    Detector detector {48000, 15.0, 4};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.sample_rate_hz = 48000;
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    ReceiveAudio received;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { received = audio; });
    std::vector<short> samples (256, patternA);
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        513, timing), qint64 (-1));
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        510, timing), qint64 (510));
    QVERIFY (!received);
    detector.setBlockSize (32);
    timing.arrivalUtcMs = 105000;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        256, timing), qint64 (256));
    QVERIFY (received);
    QCOMPARE (received->periodStartUtcMs, qint64 (105000));
    QCOMPARE (received->start, 0);
    QCOMPARE (received->end (), 32);
  }

  void block_size_changes_preserve_captured_partial_audio ()
  {
    Detector detector {12000, 180.0, 1};
    detector.setBlockSize (block);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr value) { mailbox = value; });
    QVERIFY (writeSamples (detector, 100, patternA));
    detector.setBlockSize (0);
    detector.setBlockSize (block + 1);
    detector.setBlockSize (block);
    JttyReceiveEvent event;
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    auto const firstSession = event.session;
    QVERIFY (!mailbox->take (event));

    detector.setBlockSize (256);
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Samples);
    QCOMPARE (event.session, firstSession);
    QCOMPARE (event.samples, std::vector<short> (100, patternA));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QCOMPARE (event.firstSample, qint64 {100});
    QVERIFY (!mailbox->take (event));
    QVERIFY (writeSamples (detector, 256, patternB));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QVERIFY (event.session != firstSession);
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Samples);
    QCOMPARE (event.firstSample, qint64 {0});
    QCOMPARE (event.samples, std::vector<short> (256, patternB));
    QVERIFY (!mailbox->take (event));
  }

  void continuous_receive_preserves_partial_block_across_clock_wrap ()
  {
    Detector detector {12000, 1.0, 1};
    detector.setBlockSize (block);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (descriptor (true));
    detector.setReceiveContext (91);
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    JttyReceiveMailboxPtr mailbox;
    int notifications = 0;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr value) { mailbox = value; ++notifications; });

    QVERIFY (writeSamples (detector, committed + 100, patternA));
    QVERIFY (writeSamples (detector, block, patternB));
    detector.finishInput ();
    QVERIFY (mailbox);
    QCOMPARE (notifications, 1);
    JttyReceiveEvent event;
    std::vector<short> observed;
    quint64 session = 0;
    bool ended = false;
    while (mailbox->take (event))
      {
        if (event.kind == JttyReceiveEvent::Kind::Begin)
          {
            QCOMPARE (session, quint64 {0});
            session = event.session;
          }
        QCOMPARE (event.session, session);
        QCOMPARE (event.context, quint64 {91});
        if (event.kind == JttyReceiveEvent::Kind::Samples)
          {
            QCOMPARE (event.firstSample, qint64 (observed.size ()));
            observed.insert (observed.end (), event.samples.begin (), event.samples.end ());
          }
        if (event.kind == JttyReceiveEvent::Kind::End)
          {
            QCOMPARE (event.firstSample, qint64 (observed.size ()));
            ended = true;
          }
      }
    QVERIFY (ended);
    QCOMPARE (observed.size (), std::size_t (committed + 100 + block));
    QVERIFY (std::all_of (observed.begin (), observed.begin () + committed + 100,
                         [] (short sample) { return sample == patternA; }));
    QVERIFY (std::all_of (observed.begin () + committed + 100, observed.end (),
                         [] (short sample) { return sample == patternB; }));
    detector.setReceiveContext (92);
    QVERIFY (writeSamples (detector, block, patternB));
    detector.finishInput ();
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QCOMPARE (event.context, quint64 {92});
    QVERIFY (event.session != session);
  }

  void continuous_stop_flushes_only_captured_downsampled_audio ()
  {
    Detector detector {48000, 180.0, 4};
    detector.setBlockSize (block);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr value) { mailbox = value; });
    std::vector<short> input (4 * block + 103, patternA);
    QCOMPARE (detector.write (reinterpret_cast<char const *> (input.data ()),
                              qint64 (input.size () * sizeof (short))),
              qint64 (input.size () * sizeof (short)));
    detector.setInputStopReason (JttyReceiveReason::Transmission);
    detector.finishInput ();
    std::vector<short> actual;
    JttyReceiveEvent event;
    bool ended = false;
    while (mailbox->take (event))
      {
        if (event.kind == JttyReceiveEvent::Kind::Samples)
          actual.insert (actual.end (), event.samples.begin (), event.samples.end ());
        if (event.kind == JttyReceiveEvent::Kind::End)
          {
            QCOMPARE (event.reason, JttyReceiveReason::Transmission);
            ended = true;
          }
      }
    QVERIFY (ended);
    std::vector<short> expected (input.size () / 4);
    std::array<float, 49> filter {};
    qint32 inputFrames = int (expected.size () * 4), outputFrames = 0;
    fil4_state_ (input.data (), &inputFrames, expected.data (), &outputFrames, filter.data ());
    QVERIFY (actual == expected);
    detector.finishInput ();
    QVERIFY (!mailbox->take (event));
    QVERIFY (writeSamples (detector, 103, patternA));
    detector.inputInterrupted ();
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    auto const interruptedSession = event.session;
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Samples);
    QCOMPARE (event.samples.size (), std::size_t {25});
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QCOMPARE (event.reason, JttyReceiveReason::InputError);
    QVERIFY (!mailbox->take (event));
    QVERIFY (writeSamples (detector, 4 * block, patternB));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QVERIFY (event.session != interruptedSession);
    QCOMPARE (event.firstSample, qint64 {0});
    detector.setReceivePolicy (ReceivePolicy::Timed);
    quint64 drainedRequest = 0;
    JttyReceiveMailboxPtr drainedMailbox;
    connect (&detector, &Detector::continuousReceiveDrained, this,
             [&] (quint64 request, JttyReceiveMailboxPtr value) {
               drainedRequest = request;
               drainedMailbox = std::move (value);
             });
    detector.requestContinuousReceiveDrain (55);
    QCOMPARE (drainedRequest, quint64 {55});
    QVERIFY (drainedMailbox == mailbox);
  }

  void continuous_mailbox_overrun_is_explicit_and_rearms_notification ()
  {
    JttyReceivePublisher publisher;
    QVERIFY (publisher.begin (100000));
    std::vector<short> samples (3456, patternA);
    for (int i = 0; i < 630; ++i)
      QVERIFY (!publisher.append (samples.data (), int (samples.size ())));
    auto mailbox = publisher.mailbox ();
    JttyReceiveEvent event;
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Gap);
    QCOMPARE (event.reason, JttyReceiveReason::Overrun);
    auto const oldSession = event.session;
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QVERIFY (event.session > oldSession);
    qint64 total = 0;
    while (mailbox->take (event))
      {
        QCOMPARE (event.kind, JttyReceiveEvent::Kind::Samples);
        QCOMPARE (event.firstSample, total);
        total += qint64 (event.samples.size ());
      }
    QVERIFY (total <= JttyReceiveMailbox::capacitySamples);
    QVERIFY (publisher.append (samples.data (), int (samples.size ())));
  }

  void continuous_detached_batch_excludes_later_publications ()
  {
    JttyReceivePublisher publisher;
    publisher.setContext (42);
    QVERIFY (publisher.begin (100000));
    short const first[] {patternA, patternB};
    QVERIFY (!publisher.append (first, 2));
    auto pending = publisher.mailbox ()->detachPending ();
    short const later = patternB;
    QVERIFY (publisher.append (&later, 1));
    publisher.end (JttyReceiveReason::MonitorStopped);
    JttyReceiveEvent event;
    QVERIFY (pending->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QCOMPARE (event.context, quint64 {42});
    auto const session = event.session;
    QVERIFY (pending->take (event));
    QCOMPARE (event.session, session);
    QCOMPARE (event.firstSample, qint64 {0});
    QVERIFY (event.samples == std::vector<short> (first, first + 2));
    QVERIFY (!pending->take (event));
    QVERIFY (publisher.mailbox ()->take (event));
    QCOMPARE (event.session, session);
    QCOMPARE (event.firstSample, qint64 {2});
    QVERIFY (event.samples == std::vector<short> {later});
    QVERIFY (publisher.mailbox ()->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QCOMPARE (event.endSample (), qint64 {3});
    QVERIFY (!publisher.mailbox ()->take (event));
  }

  void continuous_end_overflow_keeps_original_session ()
  {
    JttyReceivePublisher publisher;
    QVERIFY (publisher.begin (100000));
    JttyReceiveEvent event;
    auto mailbox = publisher.mailbox ();
    QVERIFY (mailbox->take (event));
    auto const session = event.session;
    short const sample = patternA;
    for (int i = 0; i < 1024; ++i) QVERIFY (!publisher.append (&sample, 1));
    QVERIFY (!publisher.end (JttyReceiveReason::MonitorStopped));
    QVERIFY (!publisher.active ());
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Gap);
    QCOMPARE (event.session, session);
    QCOMPARE (event.firstSample, qint64 {1024});
    QCOMPARE (event.reason, JttyReceiveReason::Overrun);
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QCOMPARE (event.session, session);
    QCOMPARE (event.firstSample, qint64 {1024});
    QCOMPARE (event.reason, JttyReceiveReason::MonitorStopped);
    QVERIFY (!mailbox->take (event));
    QVERIFY (publisher.begin (101000));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QVERIFY (event.session != session);
  }

  void detectorTracksInputRateAcrossSources ()
  {
    Detector constructorOnly {12000, 15.0, 2};
    constructorOnly.setBlockSize (16);
    QVERIFY (constructorOnly.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    QVERIFY (writeSamples (constructorOnly, 1, patternA));
    constructorOnly.setStreamDescriptor ({});
    QVERIFY (writeSamples (constructorOnly, 1, patternA));

    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (16);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    ReceiveAudio received;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { received = std::move (audio); });
    auto inputDescriptor = descriptor (false);
    std::vector<short> input (64, patternA), expected (16);
    std::array<float, 49> filter {};
    qint32 inputFrames = 64, outputFrames = 0;
    fil4_state_ (input.data (), &inputFrames, expected.data (), &outputFrames, filter.data ());

    for (int rate : {48000, 12000, 48000})
      {
        inputDescriptor.sample_rate_hz = rate;
        detector.setStreamDescriptor (inputDescriptor);
        received.reset ();
        QVERIFY (writeSamples (detector, rate == 48000 ? 64 : 16, patternA));
        QVERIFY (received);
        QCOMPARE (received->end (), qint64 {16});
        auto const& samples = received->samples;
        QVERIFY (std::equal (samples.begin (), samples.begin () + 16,
                            rate == 48000 ? expected.begin () : input.begin ()));
        QVERIFY (writeSamples (detector, 7, patternB));
      }
    fil4_state_ (input.data (), &inputFrames, expected.data (), &outputFrames, filter.data ());
    detector.setStreamDescriptor (inputDescriptor);
    received.reset ();
    QVERIFY (writeSamples (detector, 64, patternA));
    QVERIFY (received);
    QVERIFY (std::equal (received->samples.begin (), received->samples.begin () + 16,
                        expected.begin ()));

    inputDescriptor.sample_rate_hz = 44100;
    detector.setStreamDescriptor (inputDescriptor);
    short sample = patternA;
    QCOMPARE (detector.write (reinterpret_cast<char const *> (&sample), sizeof sample), qint64 {-1});
    detector.setStreamDescriptor ({});
    QVERIFY (writeSamples (detector, 1, patternB));
    inputDescriptor.sample_rate_hz = 12000;
    detector.setStreamDescriptor (inputDescriptor);
    QVERIFY (writeSamples (detector, 16, patternB));
  }

  void continuousRateChangeFlushesOldGeometry ()
  {
    Detector detector {12000, 180.0, 1};
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr value) { mailbox = value; });
    auto inputDescriptor = descriptor (false);
    inputDescriptor.sample_rate_hz = 48000;
    detector.setStreamDescriptor (inputDescriptor);
    QVERIFY (writeSamples (detector, 103, patternA));
    inputDescriptor.sample_rate_hz = 12000;
    detector.setStreamDescriptor (inputDescriptor);
    QVERIFY (mailbox);
    JttyReceiveEvent event;
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    auto const oldSession = event.session;
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Samples);
    QCOMPARE (event.samples.size (), std::size_t {25});
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QCOMPARE (event.reason, JttyReceiveReason::SourceChanged);
    QVERIFY (!mailbox->take (event));
    QVERIFY (writeSamples (detector, 3, patternB));
    detector.finishInput ();
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Begin);
    QVERIFY (event.session != oldSession);
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::Samples);
    QCOMPARE (event.samples.size (), std::size_t {3});
    QVERIFY (std::all_of (event.samples.begin (), event.samples.end (),
                         [] (short sample) { return sample == patternB; }));
    QVERIFY (mailbox->take (event));
    QCOMPARE (event.kind, JttyReceiveEvent::Kind::End);
    QVERIFY (!mailbox->take (event));
  }

  void downsamplersRetainIndependentHistory ()
  {
    std::array<float, 49> firstState {}, secondState {}, referenceState {};
    std::array<qint16, 16> firstInput, secondInput, interferingInput;
    firstInput.fill (1200);
    secondInput.fill (2400);
    interferingInput.fill (-3000);
    std::array<qint16, 4> ignored {}, actual {}, expected {};
    qint32 inputFrames = int (firstInput.size ());
    qint32 outputFrames = 0;

    fil4_state_ (firstInput.data (), &inputFrames, ignored.data (),
                 &outputFrames, firstState.data ());
    fil4_state_ (interferingInput.data (), &inputFrames, ignored.data (),
                 &outputFrames, secondState.data ());
    fil4_state_ (secondInput.data (), &inputFrames, actual.data (),
                 &outputFrames, firstState.data ());
    fil4_state_ (firstInput.data (), &inputFrames, ignored.data (),
                 &outputFrames, referenceState.data ());
    fil4_state_ (secondInput.data (), &inputFrames, expected.data (),
                 &outputFrames, referenceState.data ());

    QVERIFY (actual == expected);
  }

  void producersRemainIsolatedAcrossSourceSwitch ()
  {
    ReceiveAudioProducer first;
    ReceiveAudioProducer second;
    ReceiveAudio firstPrefix, firstContinuation, secondPrefix, secondContinuation;
    {
      QMutexLocker lock {&dec_data_mutex ()};
      first.reset (15.0);
      std::fill_n (first.data ().d2, block, patternA);
      first.setFrames (block);
      firstPrefix = first.capture (block, 15.0);

      second.reset (15.0);
      std::fill_n (second.data ().d2, block, patternB);
      second.setFrames (block);
      secondPrefix = second.capture (block, 15.0);

      std::fill_n (first.data ().d2 + block, block, patternA);
      first.setFrames (committed);
      firstContinuation = first.capture (committed, 15.0);
      std::fill_n (second.data ().d2 + block, block, patternB);
      second.setFrames (committed);
      secondContinuation = second.capture (committed, 15.0);
    }

    QCOMPARE (first.frames (), committed);
    QCOMPARE (second.frames (), committed);
    QCOMPARE (firstContinuation->start, block);
    QCOMPARE (secondContinuation->start, block);
    QVERIFY (std::all_of (firstContinuation->samples.begin (),
                          firstContinuation->samples.end (),
                          [] (short sample) { return sample == patternA; }));
    QVERIFY (std::all_of (secondContinuation->samples.begin (),
                          secondContinuation->samples.end (),
                          [] (short sample) { return sample == patternB; }));

    auto target = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    QVERIFY (consumer.accept (firstPrefix, *target));
    QVERIFY (consumer.accept (secondPrefix, *target));
    QVERIFY (!consumer.accept (firstContinuation, *target));
    QVERIFY (consumer.accept (secondContinuation, *target));
    QCOMPARE (target->params.kin, committed);
    QCOMPARE (target->d2[committed - 1], patternB);
  }

  void handoff_rejects_gaps_and_disk_stale_work ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (block);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (descriptor (false));
    std::vector<ReceiveAudio> blocks;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { blocks.push_back (std::move (audio)); });
    QVERIFY (writeSamples (detector, committed, patternA));
    QCOMPARE (blocks.size (), std::size_t (2));
    ReceiveAudioConsumer consumer;
    auto received = std::make_unique<dec_data_t> ();
    QVERIFY (!consumer.accept (blocks[1], *received)); // missing prefix
    QCOMPARE (received->params.kin, 0);
    QVERIFY (consumer.accept (blocks[0], *received));
    QVERIFY (!consumer.accept (blocks[0], *received)); // duplicate
    QVERIFY (consumer.accept (blocks[1], *received));
    QCOMPARE (received->params.kin, committed);
    // Installing a WAV invalidates all queued work from the old live epoch.
    consumer.invalidate ();
    std::fill_n (received->d2, committed, short {-123});
    QVERIFY (!consumer.accept (blocks[0], *received));
    QCOMPARE (received->d2[0], short {-123});
    detector.reset ();
    QVERIFY (writeSamples (detector, block, patternB));
    QCOMPARE (blocks.size (), std::size_t (3));
    QVERIFY (consumer.accept (blocks.back (), *received));
    QCOMPARE (received->params.kin, block);
    QVERIFY (std::all_of (received->d2, received->d2 + block,
                         [] (short x) { return x == patternB; }));
    QVERIFY (std::all_of (received->d2 + block, received->d2 + committed,
                         [] (short x) { return x == 0; }));
    // Producer reset and consumer writes cannot change an already owned block.
    QVERIFY (std::all_of (blocks[0]->samples.begin (), blocks[0]->samples.end (),
                         [] (short x) { return x == patternA; }));
    detector.setTRPeriod (30.0);
    QVERIFY (writeSamples (detector, block, patternA));
    QCOMPARE (blocks.size (), std::size_t (4));
    QVERIFY (!consumer.accept (blocks[2], *received));
    QVERIFY (consumer.accept (blocks[3], *received));
    QCOMPARE (received->params.kin, block);
    QCOMPARE (received->d2[0], patternA);
    QVERIFY (writeSamples (detector, 288, patternB));
    QCOMPARE (blocks.size (), std::size_t (4)); // incomplete notification
    detector.flushBufferedFrames (block + 288);
    QCOMPARE (blocks.size (), std::size_t (5));
    QVERIFY (consumer.accept (blocks.back (), *received));
    QCOMPARE (received->params.kin, block + 288);
    QCOMPARE (received->d2[block + 287], patternB);
    detector.flushBufferedFrames (block + 288);
    QCOMPARE (blocks.size (), std::size_t (5)); // flush is idempotent
  }
  void stale_echo_metadata_must_not_modify_next_period ()
  {
    constexpr int echoFrames = 8 * block;
    Detector detector {12000, 3.0, 1};
    detector.setBlockSize (block);
    auto * guiThread = QThread::currentThread ();
    bool handled = false, wrote = false;
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int rejected = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (!consumer.accept (audio, *received)) { ++rejected; return; }
      if (audio->end () != echoFrames) return;
      handled = true; // B is still processed; stale A cannot change it.
      EchoMetadata metadata;
      metadata.transfer (received->d2, 1);
    }, Qt::QueuedConnection);
    std::unique_ptr<QThread> worker {QThread::create ([&] {
      bool ok = detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono);
      detector.setStreamDescriptor (descriptor (true));
      ok = writeSamples (detector, echoFrames, patternA) && ok;
      ok = writeSamples (detector, echoFrames, patternB) && ok;
      wrote = ok;
      detector.moveToThread (guiThread);
    })};
    detector.moveToThread (worker.get ());
    worker->start ();
    worker->wait ();
    QCoreApplication::sendPostedEvents (this, QEvent::MetaCall);
    QVERIFY (wrote);
    QVERIFY (handled);
    QCOMPARE (rejected, 8);
    QCOMPARE (received->params.kin, echoFrames);
    QVERIFY (std::all_of (received->d2 + 15, received->d2 + echoFrames,
                         [] (short x) { return x == patternB; }));
  }

  void queued_prefix_without_reuse () { notificationTest (false); }
  void queued_period_must_retain_identity () { notificationTest (true); }
  void reference_measurement_vs_append () { consumerRace (false); }
  void reference_measurement_vs_reset () { consumerRace (true); }
  void reference_application_preserves_uncommitted_suffix ()
  {
    std::fill_n (dec_data.d2, committed, patternA);
    dec_data.params.kin = committed;
    std::fill_n (dec_data.d2 + committed, 3456, patternB);
    std::array<short, 3456> suffix;
    std::copy_n (dec_data.d2 + committed, suffix.size (), suffix.begin ());

    ReferenceSpectrumInput reference;
    reference.consume (dec_data.d2, committed, 2, receive_reference_apply_probe);
    QVERIFY (std::equal (suffix.begin (), suffix.end (),
                         dec_data.d2 + committed));
  }
  void reference_input_packetization ()
  {
    std::vector<short> samples (13952);
    std::vector<std::pair<int, int>> calls;
    ReferenceSpectrumInput reference;
    auto record = [&] (short * p, int count) {
      calls.emplace_back (int (p - samples.data ()), count);
    };

    reference.consume (samples.data (), 128, 2, record);
    reference.consume (samples.data (), 2176, 2, record);
    reference.consume (samples.data (), 5760, 2, record);
    reference.consume (samples.data (), 13952, 2, record);
    reference.consume (samples.data (), 13952, 2, record);

    std::vector<std::pair<int, int>> const expected {
      {0, 0}, {0, 128}, {128, 2048}, {2176, 3456}, {5632, 128},
      {5760, 3456}, {9216, 3456}, {12672, 1280}
    };
    QVERIFY (calls == expected);

    calls.clear ();
    reference.consume (samples.data (), 32, 2, record);
    std::vector<std::pair<int, int>> const newPeriod {{0, 0}, {0, 32}};
    QVERIFY (calls == newPeriod);

    calls.clear ();
    reference.reset ();
    reference.consume (samples.data (), 64, 2, record);
    std::vector<std::pair<int, int>> const reset {{0, 0}, {0, 64}};
    QVERIFY (calls == reset);
  }
  void reference_application_packetization ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto path = (directory.path () + "/refspec.dat").toLocal8Bit ();
    QFile file (QString::fromLocal8Bit (path));
    QVERIFY (writeReferenceSpectrum (file));
    auto const original = noiseSamples (2 * 3456);
    auto const baseline = runReferenceSpectrum (original, 3456, false, path);
    QCOMPARE (baseline.size (), original.size ());
    QVERIFY (baseline != original);
    QVERIFY (std::any_of (baseline.begin (), baseline.end (), [] (short s) {return s != 0;}));
    auto const output = runReferenceSpectrum (original, 3584, false, path);
    QCOMPARE (output.size (), baseline.size ());
    for (std::size_t i = 0; i < output.size (); ++i)
      QVERIFY (std::abs (int (output[i]) - int (baseline[i])) <= 1);
  }
  void reference_measurement_packetization ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto path = (directory.path () + "/refspec.dat").toLocal8Bit ();
    QFile file (QString::fromLocal8Bit (path));
    auto const original = noiseSamples (4 * 3456);

    QCOMPARE (runReferenceSpectrum (original, 3456, true, path), original);
    QVERIFY (file.open (QIODevice::ReadOnly));
    auto const measured = file.readAll ();
    file.close ();
    QVERIFY (!measured.isEmpty ());
    QCOMPARE (runReferenceSpectrum (original, 3584, true, path), original);
    QVERIFY (file.open (QIODevice::ReadOnly));
    QCOMPARE (file.readAll (), measured);
  }
  // A reference file that cannot be written leaves the measurement running.
  void reference_measurement_survives_unwritable_file ()
  {
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());
    auto path = (directory.path () + "/missing/refspec.dat").toLocal8Bit ();
    auto const original = noiseSamples (8 * 3456);

    QCOMPARE (runReferenceSpectrum (original, 3456, true, path), original);
    QVERIFY (!QFile::exists (QString::fromLocal8Bit (path)));
  }
  void echo_metadata_vs_append () { consumerRace (false, true); }
  void echo_metadata_vs_reset () { consumerRace (true, true); }

  void mid_period_set_block_size_preserves_native_12khz_audio ()
  {
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (3456);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (descriptor (true));
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
    });

    // Buffer 1000 native 12 kHz samples under FT8 block size (3456), then
    // switch mid-period to MSK144-15 block size (512).
    std::vector<short> part1 (1000, patternA);
    std::vector<short> part2 (512, patternB);
    QCOMPARE (detector.write (reinterpret_cast<char const *> (part1.data ()),
                              qint64 (part1.size () * sizeof (short))),
              qint64 (part1.size () * sizeof (short)));
    QCOMPARE (received->params.kin, 0);

    detector.setBlockSize (512);
    QCOMPARE (detector.write (reinterpret_cast<char const *> (part2.data ()),
                              qint64 (part2.size () * sizeof (short))),
              qint64 (part2.size () * sizeof (short)));

    QCOMPARE (received->params.kin, 1512);
    QCOMPARE (received->d2[0], patternA);
    QCOMPARE (received->d2[999], patternA);
    QCOMPARE (received->d2[1000], patternB);
    QCOMPARE (received->d2[1511], patternB);
  }

  void positioned_mid_write_replay_block_reanchors_later_periods ()
  {
    Detector detector {12000, 1.0, 1};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    auto input = descriptor (false);
    input.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
    detector.setStreamDescriptor (input);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    bool blockOnFirstPeriodEnd = true;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      QVERIFY (consumer.accept (audio, *received));
      // Simulate a WAV load setting dec_data_input_blocked(true) mid-call right
      // after period 1 seals and before the remainder of the write enters period 2.
      if (blockOnFirstPeriodEnd && audio->end () == 12000)
        {
          blockOnFirstPeriodEnd = false;
          set_dec_data_input_blocked (true);
        }
    });

    // Write 12,064 samples spanning period [90000, 91000) plus 64 samples into
    // [91000, 92000). The final 64 samples hit dec_data_input_blocked(true).
    std::vector<short> spanning (12064, patternA);
    AudioInputBlockTiming t1;
    t1.arrivalUtcMs = 90000;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (spanning.data ()),
                                        qint64 (spanning.size () * sizeof (short)), t1),
              qint64 (spanning.size () * sizeof (short)));
    QVERIFY (dec_data_input_blocked ());

    // WAV load finishes before the next live Hamlib packet arrives at 91005 ms
    // (60 samples into period [91000, 92000)). Positioning must re-anchor cleanly
    // rather than leaving period 2 offset by the dropped 64-sample tail.
    set_dec_data_input_blocked (false);
    std::vector<short> afterReplay (68, patternB);
    AudioInputBlockTiming t2;
    t2.arrivalUtcMs = 91005;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (afterReplay.data ()),
                                        qint64 (afterReplay.size () * sizeof (short)), t2),
              qint64 (afterReplay.size () * sizeof (short)));

    QCOMPARE (consumer.periodStartUtcMs (), qint64 {91000});
    QCOMPARE (received->params.kin, 128);
    // Samples [0, 60) are sub-period arrival silence; [60, 128) are patternB.
    QVERIFY (std::all_of (received->d2, received->d2 + 60, [] (short s) { return s == 0; }));
    QCOMPARE (received->d2[60], patternB);
    QCOMPARE (received->d2[127], patternB);
  }
};

QTEST_GUILESS_MAIN (TestReceiveAudioHandoff)
#include "test_receive_audio_handoff.moc"
