#include <QtTest>
#include <QCoreApplication>
#include <QEvent>
#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QStringList>
#include <QWaitCondition>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <cmath>
#include <memory>
#include <vector>

#include <hamlib/rig.h>
#include <boost/log/keywords/channel.hpp>

#include "Audio/AudioDeviceInfo.hpp"
#include "Audio/HamlibAudioInput.hpp"
#include "DecoderEngine.h"
#include "Detector/Detector.hpp"
#include "ReceiveAudio.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "Transceiver/HamlibTransceiver.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "widgets/itoneAndicw.h"
#include "commons.h"

extern "C" void decoder_engine_test_signal (int16_t *, int8_t *, int8_t *, int32_t);
extern "C" void fil4_state_ (qint16 *, qint32 *, qint16 *, qint32 *, float *);

namespace
{
  dec_data_t storage {};

  struct QueuedRxFixture
  {
    static QueuedRxFixture * active;
    static constexpr int frames_per_block {240};
    static constexpr rig_model_t model {RIG_MAKE_MODEL (RIG_DUMMY, 998)};
    rig_caps caps {};
    int registration {-RIG_EINVAL};
    rig_stream_caps streams[2] {};
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QByteArray pcm;
    std::atomic_int permitted {0};
    std::atomic_int waiting {0};
    QMutex mutex;
    QWaitCondition changed;
    int completed {0};

    explicit QueuedRxFixture (QByteArray source) : pcm {std::move (source)}
    {
      if (!rig) return;
      caps = *rig->caps;
      caps.rig_model = model;
      caps.model_name = "Queued decode fixture";
      // The public adapter requires a CAT category; dummy_init still disables transport I/O.
      caps.port_type = RIG_PORT_NETWORK;
      streams[0].type = RIG_STREAM_TYPE_AUDIO_RX;
      streams[0].formats = RIG_STREAM_FORMAT_PCM_S16;
      streams[0].sample_rates[0] = 12000;
      streams[0].channels[0] = 1;
      streams[0].max_streams = 1;
      caps.stream_caps = streams;
      caps.stream_open = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
      caps.stream_close = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
      caps.stream_read = [] (RIG *, rig_stream_t *, void * buffer, size_t capacity,
                             size_t * bytes, int, rig_stream_read_info * info) -> int {
        auto& self = *active;
        *bytes = 0;
        *info = {};
        QMutexLocker lock {&self.mutex};
        if (self.completed >= self.permitted.load ())
          {
            self.waiting = self.completed;
            self.changed.wakeAll ();
            self.changed.wait (&self.mutex, 10);
            return RIG_OK;
          }
        info->sample_index = quint64 (self.completed) * frames_per_block;
        auto const offset = self.completed * frames_per_block * int (sizeof (qint16));
        *bytes = std::min (capacity, size_t (frames_per_block * sizeof (qint16)));
        if (offset + int (*bytes) > self.pcm.size ()) return -RIG_EINVAL;
        std::memcpy (buffer, self.pcm.constData () + offset, *bytes);
        ++self.completed;
        return RIG_OK;
      };
      active = this;
      registration = rig_register (&caps);
    }

    ~QueuedRxFixture ()
    {
      if (registration == RIG_OK) rig_unregister (model);
      active = nullptr;
    }

    bool readThrough (int blocks)
    {
      QMutexLocker lock {&mutex};
      permitted = blocks;
      changed.wakeAll ();
      QElapsedTimer deadline;
      deadline.start ();
      // Do not service the consumer's event loop while the real RX worker reads.
      while (waiting.load () < blocks)
        {
          auto const remaining = 2000 - deadline.elapsed ();
          if (remaining <= 0) break;
          changed.wait (&mutex, static_cast<unsigned long> (remaining));
        }
      return waiting.load () >= blocks;
    }
  };
  QueuedRxFixture * QueuedRxFixture::active {nullptr};
}

dec_data_t& dec_data = storage;
decltype (foxcom_) foxcom_ {};
int volatile itone[MAX_NUM_SYMBOLS] {};

float gran ()
{
  return 0.F;
}

class TestHamlibAudioDecode final : public QObject
{
  Q_OBJECT

private slots:
  void networkRateReachesTwelveKhzDecoder_data ()
  {
    QTest::addColumn<int> ("networkRate");
    QTest::addColumn<bool> ("countedGap");
    QTest::addColumn<bool> ("unknownGap");
    QTest::addColumn<bool> ("estimatedClock");
    QTest::newRow ("native 12 kHz") << 12000 << false << false << false;
    QTest::newRow ("48 kHz input") << 48000 << false << false << false;
    QTest::newRow ("live counted gap 12 kHz") << 12000 << true << false << false;
    QTest::newRow ("live counted gap 48 kHz") << 48000 << true << false << false;
    QTest::newRow ("live unknown gap 12 kHz") << 12000 << false << true << false;
    QTest::newRow ("live unknown gap 48 kHz") << 48000 << false << true << false;
    QTest::newRow ("disciplined arrival 12 kHz") << 12000 << false << false << true;
    QTest::newRow ("disciplined arrival 48 kHz") << 48000 << false << false << true;
  }

  void networkRateReachesTwelveKhzDecoder ()
  {
    QFETCH (int, networkRate);
    QFETCH (bool, countedGap);
    QFETCH (bool, unknownGap);
    QFETCH (bool, estimatedClock);
    qint64 const cleanPeriod = estimatedClock ? 690000 : countedGap ? 135000 : unknownGap ? 120000 : 90000;
    auto const factor = networkRate / 12000;
    std::vector<int16_t> source (180000);
    std::array<int8_t, 77> payload;
    std::array<int8_t, 79> tones;
    decoder_engine_test_signal (source.data (), payload.data (), tones.data (), 6000);
    QByteArray networkPcm (static_cast<int> (source.size () * factor * sizeof (qint16)), Qt::Uninitialized);
    for (size_t i = 0; i < source.size (); ++i)
      for (int subframe = 0; subframe < factor; ++subframe)
        qToLittleEndian<qint16> (source[i], networkPcm.data () + (i * factor + subframe) * sizeof (qint16));

    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {0};
    Detector detector {48000, 15.0, 4};
    detector.setBlockSize (3456);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int blocks {0};
    bool sealedFinalNotified {false};
    bool accepted {true};
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      if (estimatedClock && audio->periodStartUtcMs != cleanPeriod) return;
      accepted = consumer.accept (audio, *received) && accepted;
      if (audio->periodStartUtcMs == 90000 && audio->end () == 49 * 3456)
        sealedFinalNotified = true;
    });
    connect (&input, &AudioInputSource::streamDescriptorChanged, &detector,
      [&] (AudioStreamDescriptor descriptor) {
        // Accelerated injection uses capture time instead of the test runner's wall clock.
        if (!countedGap && !unknownGap && !estimatedClock)
          {
            descriptor.clock_domain = AudioStreamDescriptor::ClockDomain::SystemClock;
            descriptor.timing_evidence = AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored;
            descriptor.capture_anchor_utc_ms = 90000;
          }
        detector.setStreamDescriptor (descriptor);
      });
    QSignalSpy errors {&input, &AudioInputSource::error};
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &detector, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, networkRate, 1, 0, QStringLiteral ("injected FT8 PCM"));
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QVERIFY (input.streamDescriptor ().isValid ());
    AudioInputBlockTiming timing;
    if (estimatedClock)
      {
        QByteArray silence (networkRate / 50 * 2, '\0');
        for (int i = 0; i < 30000; ++i)
          {
            auto const completionMs = i == 0 ? 50 : i == 1 ? 51 : (i + 1) * 20;
            timing.sourcePositionValid = true;
            timing.firstFrame = quint64 (i) * networkRate / 50;
            timing.arrivalUtcMs = 90000 + completionMs;
            timing.arrivalMonotonicNs = 1000000000LL + completionMs * 1000000LL;
            timing.locallyDrained = i != 1;
            Q_EMIT session->audioRxPcm (1, silence, 0, 0, timing);
            QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
          }
        QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
        QVERIFY (detector.timingStatistics ().clockCorrections > 0);
      }
    if (countedGap || unknownGap)
      {
        timing.sourcePositionValid = true;
        timing.arrivalUtcMs = 90000;
        Q_EMIT session->audioRxPcm (1, QByteArray (192, '\0'), 0, 0, timing);
        QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
        if (countedGap)
          {
            timing.omittedFrames = quint64 (networkRate) * 45 - 96;
            timing.firstFrame = quint64 (networkRate) * 45;
          }
        else
          {
            auto discard = [&] (qint64 arrival, bool unknown, bool drained) {
              timing.arrivalUtcMs = arrival;
              timing.unplaceable = unknown;
              timing.locallyDrained = drained;
              Q_EMIT session->audioRxPcm (1, networkPcm.left (1920), 0, 0, timing);
              QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
            };
            discard (91000, true, true);
            QVERIFY (sealedFinalNotified);
            discard (105000, false, false);
            QCOMPARE (consumer.periodStartUtcMs (), qint64 (90000));
            QCOMPARE (received->params.kin, 180000);
            discard (106000, false, true);
            discard (119999, false, false);
            QCOMPARE (consumer.periodStartUtcMs (), qint64 (90000));
          }
        timing.arrivalUtcMs = cleanPeriod;
      }
    auto const chunkBytes = estimatedClock ? networkRate / 50 * 2 : 1920;
    if (unknownGap) timing.locallyDrained = true;
    for (int offset = 0; offset < networkPcm.size (); offset += chunkBytes)
      {
        if (countedGap || unknownGap)
          timing.arrivalUtcMs = cleanPeriod + qint64 (offset / 2) * 1000 / networkRate;
        if (estimatedClock)
          {
            timing.firstFrame = quint64 (600) * networkRate + offset / 2;
            timing.arrivalUtcMs = cleanPeriod + qint64 ((offset + chunkBytes) / 2) * 1000 / networkRate;
            timing.arrivalMonotonicNs = 1000000000LL + (timing.arrivalUtcMs - 90000) * 1000000LL;
            timing.locallyDrained = true;
          }
        Q_EMIT session->audioRxPcm (1, networkPcm.mid (offset, chunkBytes), 0, 0, timing);
        QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
        timing.omittedFrames = 0;
      }
    if (estimatedClock) detector.finishInput ();
    detector.flushBufferedFrames (180000);
    QVERIFY (accepted);
    QVERIFY (blocks > 50);
    QCOMPARE (received->params.kin, 180000);
    QCOMPARE (errors.size (), 0);
    if (countedGap || unknownGap)
      {
        QCOMPARE (consumer.periodStartUtcMs (), cleanPeriod);
        QVERIFY (consumer.estimatedTiming ());
        if (networkRate == 12000)
          QVERIFY (std::equal (source.begin (), source.end (), received->d2));
      }
    if (estimatedClock)
      {
        QCOMPARE (consumer.periodStartUtcMs (), cleanPeriod);
        QVERIFY (consumer.estimatedTiming ());
        QCOMPARE (detector.timingStatistics ().discontinuities, quint64 (0));
        std::vector<qint16> referencePcm (source.begin (), source.end ());
        if (factor == 4)
          {
            std::vector<qint16> nativePcm (source.size () * factor);
            for (std::size_t i = 0; i < nativePcm.size (); ++i)
              nativePcm[i] = source[i / factor];
            std::array<float, 49> state {};
            qint32 nativeFrames = nativePcm.size ();
            qint32 referenceFrames = referencePcm.size ();
            fil4_state_ (nativePcm.data (), &nativeFrames, referencePcm.data (),
                         &referenceFrames, state.data ());
            QCOMPARE (referenceFrames, qint32 (referencePcm.size ()));
          }
        double bestCorrelation = -1;
        int bestLag = 0;
        for (int lag = -36; lag <= 36; ++lag)
          {
            double cross = 0, referenceEnergy = 0, observedEnergy = 0;
            for (int i = 12000; i < 160000; ++i)
              {
                auto const reference = double (referencePcm[i]);
                auto const observed = double (received->d2[i + lag]);
                cross += reference * observed;
                referenceEnergy += reference * reference;
                observedEnergy += observed * observed;
              }
            auto const correlation = cross / std::sqrt (referenceEnergy * observedEnergy);
            if (correlation > bestCorrelation)
              {
                bestCorrelation = correlation;
                bestLag = lag;
              }
          }
        auto const diagnostic = QStringLiteral ("%1 Hz arrival-disciplined correlation %2 at lag %3 samples")
          .arg (networkRate).arg (bestCorrelation, 0, 'f', 8).arg (bestLag);
        qInfo ().noquote () << diagnostic;
        QVERIFY2 (bestCorrelation > .99, qPrintable (diagnostic));
        QVERIFY2 (std::abs (bestLag) <= 24, qPrintable (diagnostic));
      }

    verifyKnownFt8 (*received, payload);
    qInfo () << "Injected Hamlib" << networkRate << "Hz PCM through Detector to FT8: CQ K1JT FN20";
  }

  void stalledHandoffPreservesSamplePositionsAndNextFt8Frame ()
  {
    constexpr int marker_blocks {24};
    constexpr int burst_blocks {20};
    constexpr int frames_per_block {QueuedRxFixture::frames_per_block};
    std::vector<int16_t> source (180000);
    std::array<int8_t, 77> payload;
    std::array<int8_t, 79> tones;
    decoder_engine_test_signal (source.data (), payload.data (), tones.data (), 6000);
    QByteArray pcm ((marker_blocks * frames_per_block + int (source.size ()))
                    * int (sizeof (qint16)), Qt::Uninitialized);
    for (int block = 0; block < marker_blocks; ++block)
      for (int frame = 0; frame < frames_per_block; ++frame)
        qToLittleEndian<qint16> (1000 + block,
          pcm.data () + (block * frames_per_block + frame) * sizeof (qint16));
    for (size_t frame = 0; frame < source.size (); ++frame)
      qToLittleEndian<qint16> (source[frame], pcm.data ()
        + (marker_blocks * frames_per_block + frame) * sizeof (qint16));

    rig_set_debug (RIG_DEBUG_NONE);
    QueuedRxFixture fixture {std::move (pcm)};
    QVERIFY (fixture.rig);
    QCOMPARE (fixture.registration, RIG_OK);
    TransceiverFactory::ParameterPack parameters {
      QStringLiteral ("None"), {}, {}, {}, {}, 0,
      TransceiverFactory::default_data_bits,
      TransceiverFactory::default_stop_bits,
      TransceiverFactory::handshake_default,
      false, false, false, false,
      TransceiverFactory::PTT_method_VOX,
      TransceiverFactory::TX_audio_source_front,
      TransceiverFactory::split_mode_none, {}, 0};
    Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, QueuedRxFixture::model, parameters};
    auto session = rig.streamSession ();
    HamlibAudioInput input {0};
    Detector detector {12000, 15.0, 1};
    detector.setBlockSize (frames_per_block);
    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    ReceiveAudio stale;
    bool accepted {true};
    int valid_descriptors {0};
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (!stale) stale = audio;
      accepted = consumer.accept (audio, *received) && accepted;
    });
    connect (&input, &AudioInputSource::streamDescriptorChanged, &detector,
      [&] (AudioStreamDescriptor descriptor) {
        if (descriptor.isValid ())
          {
            ++valid_descriptors;
            // Only period alignment is accelerated; the RX worker and bounded handoff are real.
            descriptor.clock_domain = AudioStreamDescriptor::ClockDomain::SystemClock;
            descriptor.timing_evidence = AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored;
            descriptor.capture_anchor_utc_ms = 90000;
          }
        detector.setStreamDescriptor (descriptor);
      });
    std::array<std::atomic_bool, marker_blocks> retained {};
    for (auto& present : retained) present = false;
    std::atomic<quint32> reported_loss {0};
    std::atomic_bool overrun {false};
    std::atomic<quint64> generation {0};
    std::atomic_int deliveries {0};
    auto observe = connect (session.get (), &HamlibStreamSession::audioRxPcm, this,
      [&] (quint64 current_generation, QByteArray const& block, quint32 dropped, quint8 flags) {
        generation = current_generation;
        ++deliveries;
        auto const marker = qFromLittleEndian<qint16> (block.constData ()) - 1000;
        if (marker >= 0 && marker < marker_blocks) retained[marker] = true;
        reported_loss += dropped;
        overrun = overrun.load () || bool (flags & RIG_STREAM_DROP_OVERRUN);
      }, Qt::DirectConnection);
    QSignalSpy errors {&input, &AudioInputSource::error};
    auto evidence = [&] (QString const& phase) {
      QStringList messages;
      for (auto const& event : errors) messages << event.at (0).toString ();
      return QStringLiteral ("%1: read=%2, permitted=%3, deliveries=%4, reported loss=%5, generation=%6, epoch=%7, descriptors=%8, decoder frames=%9; errors=%10")
        .arg (phase).arg (fixture.waiting.load ()).arg (fixture.permitted.load ())
        .arg (deliveries.load ()).arg (reported_loss.load ()).arg (generation.load ())
        .arg (consumer.epoch ()).arg (valid_descriptors).arg (received->params.kin)
        .arg (messages.join (QStringLiteral ("; "))).toLocal8Bit ();
    };
    auto cleanup = qScopeGuard ([&] {
      input.stop ();
      rig.stop ();
    });
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 1200, &detector, 1);
    rig.start (1);
    input.resume ();
    QTRY_VERIFY_WITH_TIMEOUT (input.streamDescriptor ().isValid (), 2000);
    QCOMPARE (input.streamDescriptor ().sample_rate_hz, 12000);
    QCOMPARE (input.streamDescriptor ().timing_evidence,
              AudioStreamDescriptor::TimingEvidence::PositionCountable);

    QVERIFY2 (fixture.readThrough (burst_blocks), evidence ("stalled burst").constData ());
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    auto const initial_epoch = consumer.epoch ();
    QVERIFY (initial_epoch > 0);
    QVERIFY2 (fixture.readThrough (burst_blocks + 1), evidence ("loss flush").constData ());
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QCOMPARE (consumer.epoch (), initial_epoch);
    QCOMPARE (valid_descriptors, 1);
    QCOMPARE (received->params.kin, (burst_blocks + 1) * frames_per_block);
    int missing_blocks {0};
    for (int block = 0; block <= burst_blocks; ++block)
      {
        auto const present = retained[block].load ();
        if (!present) ++missing_blocks;
        auto const expected = qint16 (present ? 1000 + block : 0);
        for (int frame = 0; frame < frames_per_block; ++frame)
          {
            auto const index = block * frames_per_block + frame;
            QVERIFY2 (received->d2[index] == expected,
              qPrintable (QStringLiteral ("Burst sample %1: expected %2, got %3; marker %4 retained=%5, reported loss=%6, epoch=%7")
                .arg (index).arg (expected).arg (received->d2[index]).arg (block)
                .arg (present).arg (reported_loss.load ()).arg (consumer.epoch ())));
          }
      }
    QVERIFY (missing_blocks > 0);
    QCOMPARE (reported_loss.load (), quint32 (missing_blocks * frames_per_block));
    QVERIFY (overrun.load ());
    disconnect (observe);

    // Old-generation deliveries remain queued while reception is replaced.
    QVERIFY2 (fixture.readThrough (marker_blocks), evidence ("queued obsolete generation").constData ());
    input.suspend ();
    input.resume ();
    QTRY_COMPARE_WITH_TIMEOUT (valid_descriptors, 2, 2000);
    QVERIFY (input.streamDescriptor ().isValid ());
    for (int block = marker_blocks;
         block < marker_blocks + int (source.size ()) / frames_per_block; ++block)
      {
        QVERIFY2 (fixture.readThrough (block + 1), evidence ("following FT8 frame").constData ());
        QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
      }
    detector.flushBufferedFrames (source.size ());
    QVERIFY2 (accepted, evidence ("consumer acceptance").constData ());
    QVERIFY2 (consumer.epoch () > initial_epoch, evidence ("replacement epoch").constData ());
    QCOMPARE (received->params.kin, int (source.size ()));
    QVERIFY (!consumer.accept (stale, *received));
    for (size_t frame = 0; frame < source.size (); ++frame)
      QVERIFY2 (received->d2[frame] == source[frame],
        qPrintable (QStringLiteral ("Restart sample %1: expected %2, got %3; frames=%4, previous epoch=%5, current epoch=%6")
          .arg (frame).arg (source[frame]).arg (received->d2[frame])
          .arg (received->params.kin).arg (initial_epoch).arg (consumer.epoch ())));
    QVERIFY2 (errors.isEmpty (), evidence ("complete receive").constData ());
    qInfo ().noquote () << evidence ("RX loss/restart verified");
    verifyKnownFt8 (*received, payload);
  }

private:
  void verifyKnownFt8 (dec_data_t const& received, std::array<int8_t, 77> const& payload)
  {
    decoder_engine_options const options {DECODER_ENGINE_ABI};
    decoder_engine_handle handle {nullptr};
    QCOMPARE (decoder_engine_create (&options, &handle), int32_t {DECODER_OK});
    std::unique_ptr<void, decltype (&decoder_engine_destroy)> engine {handle, &decoder_engine_destroy};
    decoder_attempt_request request {};
    request.input_id = 1;
    request.analysis_id = 1;
    request.attempt_no = 1;
    request.mode = DECODER_MODE_FT8;
    request.phase = DECODER_PHASE_NORMAL;
    request.source = DECODER_SOURCE_LIVE;
    request.ft8.half_symbol_stage = 50;
    request.ft8.utc = 120000;
    request.ft8.receive_frequency_hz = 1500;
    request.ft8.transmit_frequency_hz = 1500;
    request.ft8.search_low_hz = 200;
    request.ft8.search_high_hz = 4000;
    request.ft8.tolerance_hz = 20;
    request.ft8.depth = 1;
    request.ft8.ap_width_hz = 75;
    request.ft8.cycles = 1;
    request.ft8.threads = 1;
    request.ft8.date = 261014;
    std::memset (request.ft8.mycall, ' ', sizeof request.ft8.mycall);
    std::memset (request.ft8.my_base_call, ' ', sizeof request.ft8.my_base_call);
    std::memset (request.ft8.hiscall, ' ', sizeof request.ft8.hiscall);
    std::memset (request.ft8.his_base_call, ' ', sizeof request.ft8.his_base_call);
    std::memset (request.ft8.mygrid, ' ', sizeof request.ft8.mygrid);
    std::memset (request.ft8.hisgrid, ' ', sizeof request.ft8.hisgrid);
    decoder_audio_view const audio {received.d2, 180000, 12000};
    decoder_attempt_outcome outcome {};
    struct Observation
    {
      bool found {false};
      std::array<int8_t, 77> payload {};
    } observation;
    auto observe = [] (decoder_observation const * result, void * context) {
      if (std::strcmp (result->message, "CQ K1JT FN20")) return;
      auto& observed = *static_cast<Observation *> (context);
      observed.found = true;
      std::copy_n (result->ft8.payload77, observed.payload.size (), observed.payload.begin ());
    };
    QCOMPARE (decoder_engine_decode (engine.get (), &request, &audio, observe,
                                     &observation, &outcome), int32_t {DECODER_OK});
    QCOMPARE (outcome.status, int32_t {DECODER_OK});
    QVERIFY (observation.found);
    QVERIFY (observation.payload == payload);
  }
};

QTEST_GUILESS_MAIN (TestHamlibAudioDecode)
#include "test_hamlib_audio_decode.moc"
