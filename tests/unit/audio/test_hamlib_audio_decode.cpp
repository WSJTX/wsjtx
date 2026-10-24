#include <QtTest>
#include <QAudioDeviceInfo>
#include <QCoreApplication>
#include <QEvent>
#include <QSignalSpy>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <memory>
#include <vector>

#include "Audio/HamlibAudioInput.hpp"
#include "DecoderEngine.h"
#include "Detector/Detector.hpp"
#include "ReceiveAudio.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "commons.h"

extern "C" void decoder_engine_test_signal (int16_t *, int8_t *, int8_t *, int32_t);
extern "C" void fil4_state_ (qint16 *, qint32 *, qint16 *, qint32 *, float *);

namespace
{
  dec_data_t storage {};
}

dec_data_t& dec_data = storage;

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
    input.start (QAudioDeviceInfo {}, 4800, &detector, 4);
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
    decoder_audio_view const audio {received->d2, 180000, 12000};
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
    qInfo () << "Injected Hamlib" << networkRate << "Hz PCM through Detector to FT8: CQ K1JT FN20";
  }
};

QTEST_GUILESS_MAIN (TestHamlibAudioDecode)
#include "test_hamlib_audio_decode.moc"
