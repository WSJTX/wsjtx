#include <QtTest>
#include <QAudioDeviceInfo>
#include <QCoreApplication>
#include <QEvent>
#include <QSignalSpy>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <vector>

#include "Audio/HamlibAudioInput.hpp"
#include "DecoderEngine.h"
#include "Detector/Detector.hpp"
#include "ReceiveAudio.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "commons.h"

extern "C" void decoder_engine_test_signal (int16_t *, int8_t *, int8_t *, int32_t);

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
    QTest::newRow ("native 12 kHz") << 12000;
    QTest::newRow ("48 kHz input") << 48000;
  }

  void networkRateReachesTwelveKhzDecoder ()
  {
    QFETCH (int, networkRate);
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
    bool accepted {true};
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++blocks;
      accepted = consumer.accept (audio, *received) && accepted;
    });
    connect (&input, &AudioInputSource::streamDescriptorChanged, &detector,
      [&] (AudioStreamDescriptor descriptor) {
        // Accelerated injection uses capture time instead of the test runner's wall clock.
        descriptor.clock_domain = AudioStreamDescriptor::ClockDomain::SystemClock;
        descriptor.timing_evidence = AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored;
        descriptor.capture_anchor_utc_ms = 90000;
        detector.setStreamDescriptor (descriptor);
      });
    QSignalSpy errors {&input, &AudioInputSource::error};
    input.setSession (session);
    input.start (QAudioDeviceInfo {}, 4800, &detector, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, networkRate, 1, 0, QStringLiteral ("injected FT8 PCM"));
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QVERIFY (input.streamDescriptor ().isValid ());
    for (int offset = 0; offset < networkPcm.size (); offset += 1920)
      {
        Q_EMIT session->audioRxPcm (1, networkPcm.mid (offset, 1920), 0, 0);
        QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
      }
    detector.flushBufferedFrames (180000);
    QVERIFY (accepted);
    QVERIFY (blocks > 50);
    QCOMPARE (received->params.kin, 180000);
    QCOMPARE (errors.size (), 0);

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
