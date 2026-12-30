#include <QtTest>

#include <QSemaphore>
#include <QSignalSpy>
#include <QThread>

#include <atomic>

#include "Audio/AudioDeviceInfo.hpp"
#include "Audio/AudioDevice.hpp"
#include "Audio/AudioSourceRouter.hpp"
#include "Audio/HamlibAudioInput.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "wsjtx_config.h"

namespace
{
  class RecordingSink final : public AudioDevice
  {
  public:
    QByteArray pcm;
    bool reset () override {return isOpen ();}
  protected:
    qint64 readData (char *, qint64) override {return -1;}
    qint64 writeData (char const * data, qint64 size) override
    {pcm.append (data, int (size)); return size;}
  };

  class DeviceFixture final : public AudioInputSource
  {
  public:
    bool started {false};
    bool rejectFormat {false};
    bool suspended {true};
    int startCount {0};
    int framesPerBuffer {0};
    unsigned downSampleFactor {0};
    AudioDevice::Channel channel {AudioDevice::Mono};
    AudioDevice * sink {nullptr};
    AudioStreamDescriptor descriptor;

    DeviceFixture ()
    {
      descriptor.sample_rate_hz = 12000;
      descriptor.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
      descriptor.sample_size_bits = 16;
      descriptor.byte_order = QSysInfo::ByteOrder == QSysInfo::LittleEndian
        ? AudioStreamDescriptor::ByteOrder::LittleEndian
        : AudioStreamDescriptor::ByteOrder::BigEndian;
      descriptor.channel_count = 1;
      descriptor.channel_layout = AudioStreamDescriptor::ChannelLayout::Mono;
      descriptor.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
      descriptor.timing_evidence = AudioStreamDescriptor::TimingEvidence::PositionCountable;
      descriptor.can_report_discontinuities = true;
    }

    void start (AudioDeviceInfo const&, int frames, AudioDevice * target, unsigned factor,
                AudioDevice::Channel selectedChannel) override
    {
      ++startCount;
      if (rejectFormat)
        {
          Q_EMIT error ("unsupported format");
          return;
        }
      sink = target;
      framesPerBuffer = frames;
      downSampleFactor = factor;
      channel = selectedChannel;
      started = sink->initialize (QIODevice::WriteOnly, channel);
      suspended = true;
      setStreamDescriptor (descriptor);
    }
    void suspend () override {suspended = true;}
    void resume () override {suspended = false;}
    void stop () override {started = false; sink = nullptr; clearStreamDescriptor ();}
    void reset (bool) override {}
    void deliver (QByteArray const& pcm)
    {if (started && !suspended) sink->write (pcm);}
  };

#if HAVE_HAMLIB_STREAM_API
  struct TxState
  {
    QSemaphore writes;
    std::atomic_int closes {0};
  };

  class TxBackend final : public HamlibStreamSession::AudioTxBackend
  {
  public:
    explicit TxBackend (std::shared_ptr<TxState> state) : state_ {std::move (state)} {}
    QString open (RIG *, int, int, int, int& conversions, QString& summary) override
    {conversions = 0; summary = QStringLiteral ("offline router fixture"); return {};}
    QString write (QByteArray const& pcm, int offset, int, qint64& written) override
    {written = pcm.size () - offset; state_->writes.release (); return {};}
    QString drain (int, bool& drained) override {drained = true; return {};}
    QString close () override {++state_->closes; return {};}
  private:
    std::shared_ptr<TxState> state_;
  };
#endif

}

class TestAudioSourceRouter : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void switches_device_hamlib_and_back_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::newRow ("same-rate") << 12000;
    QTest::newRow ("native-48k") << 48000;
  }

  Q_SLOT void switches_device_hamlib_and_back ()
  {
    QFETCH (int, rate);
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    RecordingSink sink;
    AudioSourceRouter router {std::move (fixture), nullptr};
    auto session = std::make_shared<HamlibStreamSession> ();
    router.setHamlibSession (session);
    router.start ({}, 0, &sink, 1, AudioDevice::Mono);
    router.resume ();
    device->deliver (QByteArray {"dv", 2});
    QCOMPARE (sink.pcm.size (), 2);
    auto const localDescriptor = router.streamDescriptor ();
    QSignalSpy descriptors {&router, &AudioInputSource::streamDescriptorChanged};

    router.selectSource (AudioSourceRouter::Source::Hamlib);
    QVERIFY (!device->started);
    QVERIFY (!router.streamDescriptor ().isValid ());
    QCOMPARE (descriptors.size (), 1);
    Q_EMIT session->audioRxOpened (1, rate, 1, 0, {});
    Q_EMIT session->audioRxPcm (1, QByteArray {"hl", 2}, 0, 0);
    QTRY_COMPARE (sink.pcm.size (), 4);
    QCOMPARE (router.streamDescriptor ().sample_rate_hz, rate);
    if (rate == 12000) QVERIFY (router.streamDescriptor () == localDescriptor);
    QCOMPARE (descriptors.size (), 2);
    device->deliver (QByteArray {"old device", 10});
    QCOMPARE (sink.pcm.size (), 4);

    router.selectSource (AudioSourceRouter::Source::Device);
    Q_EMIT session->audioRxPcm (1, QByteArray {"stale hamlib", 12}, 0, 0);
    QCoreApplication::processEvents ();
    QCOMPARE (sink.pcm.size (), 4);
    QVERIFY (device->started);
    QVERIFY (!device->suspended);
    QVERIFY (router.streamDescriptor () == localDescriptor);
    auto const beforeDevice = sink.pcm.size ();
    device->deliver (QByteArray {"dv", 2});
    QCOMPARE (sink.pcm.size (), beforeDevice + 2);
    router.stop ();
  }

  Q_SLOT void monitor_off_source_switches_do_not_deliver_pcm ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    RecordingSink sink;
    AudioSourceRouter router {std::move (fixture), nullptr};
    auto session = std::make_shared<HamlibStreamSession> ();
    router.setHamlibSession (session);
    router.start ({}, 0, &sink, 1, AudioDevice::Mono);
    device->deliver (QByteArray {"dv", 2});
    QVERIFY (sink.pcm.isEmpty ());
    router.selectSource (AudioSourceRouter::Source::Hamlib);
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, {});
    Q_EMIT session->audioRxPcm (1, QByteArray {"hl", 2}, 0, 0);
    QCoreApplication::processEvents ();
    QVERIFY (sink.pcm.isEmpty ());
    QVERIFY (!router.streamDescriptor ().isValid ());
    router.selectSource (AudioSourceRouter::Source::Device);
    QVERIFY (device->started);
    QVERIFY (device->suspended);
    device->deliver (QByteArray {"dv", 2});
    QVERIFY (sink.pcm.isEmpty ());
    router.selectSource (AudioSourceRouter::Source::Hamlib);
    router.resume ();
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, {});
    Q_EMIT session->audioRxPcm (1, QByteArray {"hl", 2}, 0, 0);
    QTRY_COMPARE (sink.pcm, QByteArray ("hl", 2));
    router.suspend ();
    Q_EMIT session->audioRxPcm (1, QByteArray {"hl", 2}, 0, 0);
    QCoreApplication::processEvents ();
    QCOMPARE (sink.pcm, QByteArray ("hl", 2));
    router.stop ();
  }

  Q_SLOT void session_replacement_fences_equal_format_and_stale_events ()
  {
    RecordingSink sink;
    AudioSourceRouter router {std::make_unique<DeviceFixture> (), nullptr};
    auto first = std::make_shared<HamlibStreamSession> ();
    auto second = std::make_shared<HamlibStreamSession> ();
    router.setHamlibSession (first);
    router.selectSource (AudioSourceRouter::Source::Hamlib);
    router.start ({}, 0, &sink, 1, AudioDevice::Mono);
    router.resume ();
    Q_EMIT first->audioRxOpened (1, 12000, 1, 0, {});
    QTRY_VERIFY (router.streamDescriptor ().isValid ());
    auto const descriptor = router.streamDescriptor ();
    QSignalSpy descriptors {&router, &AudioInputSource::streamDescriptorChanged};
    QSignalSpy errors {&router, &AudioInputSource::error};
    Q_EMIT first->audioRxPcm (1, QByteArray {"old!", 4}, 0, 0);
    Q_EMIT first->audioRxError (1, "old failure");
    router.setHamlibSession (second);
    QVERIFY (!router.streamDescriptor ().isValid ());
    Q_EMIT second->audioRxOpened (1, 12000, 1, 0, {});
    Q_EMIT second->audioRxPcm (1, QByteArray {"new!", 4}, 0, 0);
    QTRY_COMPARE (sink.pcm, QByteArray ("new!", 4));
    QVERIFY (errors.isEmpty ());
    QCOMPARE (descriptors.size (), 2);
    QVERIFY (router.streamDescriptor () == descriptor);
    router.stop ();
  }

  Q_SLOT void only_active_device_errors_invalidate_the_device ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    AudioSourceRouter router {std::move (fixture), nullptr};
    QSignalSpy errors {&router, &AudioInputSource::error};
    QSignalSpy deviceErrors {&router, &AudioSourceRouter::deviceError};
    Q_EMIT device->error ("device failure");
    QCOMPARE (errors.size (), 1);
    QCOMPARE (deviceErrors.size (), 1);
    router.selectSource (AudioSourceRouter::Source::Hamlib);
    Q_EMIT device->error ("inactive device failure");
    Q_EMIT router.active ()->error ("Hamlib failure");
    QCOMPARE (errors.size (), 2);
    QCOMPARE (deviceErrors.size (), 1);
  }

  Q_SLOT void resume_reopens_a_lost_local_input_with_its_original_settings ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    RecordingSink sink;
    AudioSourceRouter router {std::move (fixture), nullptr};
    QSignalSpy deviceErrors {&router, &AudioSourceRouter::deviceError};
    router.start ({}, 512, &sink, 4, AudioDevice::Right);
    router.resume ();
    router.suspend ();
    device->stop ();
    Q_EMIT device->deviceUnavailable ();
    QCOMPARE (device->startCount, 1);
    router.resume ();
    QCOMPARE (device->startCount, 2);
    QCOMPARE (device->framesPerBuffer, 512);
    QCOMPARE (device->downSampleFactor, 4u);
    QCOMPARE (device->channel, AudioDevice::Right);
    device->deliver ("rx");
    QCOMPARE (sink.pcm, QByteArray {"rx"});

    router.suspend ();
    router.resume ();
    QCOMPARE (device->startCount, 2);
    device->stop ();
    Q_EMIT device->deviceUnavailable ();
    Q_EMIT device->error ("disconnected");
    QCOMPARE (deviceErrors.count (), 0);
    router.stop ();
    router.resume ();
    QCOMPARE (device->startCount, 2);
  }

  Q_SLOT void failed_reopen_preserves_the_device_for_another_attempt ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    RecordingSink sink;
    AudioSourceRouter router {std::move (fixture), nullptr};
    router.start ({}, 512, &sink, 4, AudioDevice::Right);
    router.resume ();
    device->stop ();
    Q_EMIT device->deviceUnavailable ();
    router.suspend ();

    QSignalSpy unavailable {&router, &AudioInputSource::deviceUnavailable};
    QSignalSpy errors {&router, &AudioInputSource::error};
    QSignalSpy invalidations {&router, &AudioSourceRouter::deviceError};
    device->rejectFormat = true;
    router.resume ();
    QCOMPARE (unavailable.count (), 1);
    QCOMPARE (errors.count (), 1);
    QVERIFY (invalidations.isEmpty ());
    QVERIFY (!router.streamDescriptor ().isValid ());

    router.suspend ();
    device->rejectFormat = false;
    router.resume ();
    QCOMPARE (device->startCount, 3);
    device->deliver ("rx");
    QCOMPARE (sink.pcm, QByteArray {"rx"});
    Q_EMIT device->error ("unrelated failure");
    QCOMPARE (invalidations.count (), 1);
  }

  Q_SLOT void device_unavailability_follows_the_active_source ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    AudioSourceRouter router {std::move (fixture), nullptr};
    QSignalSpy unavailable {&router, &AudioInputSource::deviceUnavailable};

    Q_EMIT device->deviceUnavailable ();
    QCOMPARE (unavailable.size (), 1);

    router.selectSource (AudioSourceRouter::Source::Hamlib);
    Q_EMIT device->deviceUnavailable ();
    QCOMPARE (unavailable.size (), 1);
  }

  Q_SLOT void hamlib_configuration_is_queued_on_the_audio_thread ()
  {
    QThread worker;
    auto * router = new AudioSourceRouter {std::make_unique<DeviceFixture> (), nullptr};
    auto * sink = new RecordingSink;
    sink->setParent (router);
    auto session = std::make_shared<HamlibStreamSession> ();
    router->moveToThread (&worker);
    worker.start ();
    router->setHamlibSession (session);
    router->setHamlibAttenuationDb (90);
    router->selectSource (AudioSourceRouter::Source::Hamlib);
    bool correctThread {false};
    QMetaObject::invokeMethod (router, [&] {
      correctThread = router->active ()->thread () == &worker
        && router->active ()->parent () == router;
      router->start ({}, 0, sink, 1, AudioDevice::Mono);
      router->resume ();
    }, Qt::BlockingQueuedConnection);
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, {});
    Q_EMIT session->audioRxPcm (1, QByteArray (2, char (1)), 0, 0);
    QByteArray received;
    QMetaObject::invokeMethod (router, [&] {received = sink->pcm;},
                               Qt::BlockingQueuedConnection);
    QMetaObject::invokeMethod (router, [router] {delete router;},
                               Qt::BlockingQueuedConnection);
    worker.quit ();
    worker.wait ();
    QVERIFY (correctThread);
    QCOMPARE (received, QByteArray (2, char (0)));
  }

  Q_SLOT void switching_rx_does_not_close_shared_hamlib_tx ()
  {
#if HAVE_HAMLIB_STREAM_API
    auto state = std::make_shared<TxState> ();
    auto session = std::make_shared<HamlibStreamSession> (
      std::make_unique<TxBackend> (state));
    QSignalSpy opened {session.get (), &HamlibStreamSession::audioTxOpened};
    auto const generation = session->requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    RecordingSink sink;
    AudioSourceRouter router {std::make_unique<DeviceFixture> (), nullptr};
    router.setHamlibSession (session);
    router.selectSource (AudioSourceRouter::Source::Hamlib);
    router.start ({}, 0, &sink, 1, AudioDevice::Mono);
    router.resume ();
    router.selectSource (AudioSourceRouter::Source::Device);
    QCOMPARE (session->writeAudioTx (generation, QByteArray (1920, 't')), qint64 {1920});
    // A polling interval can consume the next block's entire pacing budget.
    QVERIFY (state->writes.tryAcquire (1, 5000));
    router.stop ();
    QCOMPARE (session->writeAudioTx (generation, QByteArray (1920, 't')), qint64 {1920});
    QVERIFY (state->writes.tryAcquire (1, 5000));
    QCOMPARE (state->closes.load (), 0);
    QVERIFY (session->closeAudioTx (generation).isEmpty ());
    QCOMPARE (state->closes.load (), 1);
    QCOMPARE (state->writes.available (), 0);
#else
    QSKIP ("Shared TX requires the Hamlib streaming API.");
#endif
  }

  Q_SLOT void defaults_to_the_sound_card ()
  {
    AudioSourceRouter router;
    QVERIFY (router.source () == AudioSourceRouter::Source::Device);
    QVERIFY (router.active () != nullptr);
  }

  Q_SLOT void switching_back_restarts_injected_device_fixture ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    RecordingSink sink;
    AudioSourceRouter router {std::move (fixture), nullptr};
    QSignalSpy errors {&router, &AudioInputSource::error};

    router.start ({}, 1920, &sink, 4, AudioDevice::Left);
    router.resume ();
    QCOMPARE (device->startCount, 1);
    QVERIFY (device->started);
    QVERIFY (router.streamDescriptor ().isValid ());

    router.selectSource (AudioSourceRouter::Source::Hamlib);
    QVERIFY (qobject_cast<HamlibAudioInput *> (router.active ()));
    QVERIFY (!device->started);

    router.selectSource (AudioSourceRouter::Source::Device);
    QCOMPARE (router.active (), static_cast<AudioInputSource *> (device));
    QCOMPARE (device->startCount, 2);
    QCOMPARE (device->sink, static_cast<AudioDevice *> (&sink));
    QCOMPARE (device->framesPerBuffer, 1920);
    QCOMPARE (device->downSampleFactor, 4u);
    QCOMPARE (device->channel, AudioDevice::Left);
    QVERIFY (device->started);
    QVERIFY (!device->suspended);
    QVERIFY (device->streamDescriptor ().isValid ());
    QVERIFY (router.streamDescriptor () == device->streamDescriptor ());
    device->deliver (QByteArray {"rx", 2});
    QCOMPARE (sink.pcm, QByteArray ("rx", 2));
    QVERIFY (errors.isEmpty ());

    router.stop ();
  }

  Q_SLOT void stop_releases_every_source ()
  {
    auto fixture = std::make_unique<DeviceFixture> ();
    auto * device = fixture.get ();
    RecordingSink sink;
    AudioSourceRouter router {std::move (fixture), nullptr};
    auto session = std::make_shared<HamlibStreamSession> ();
    router.setHamlibSession (session);
    router.start ({}, 0, &sink, 1, AudioDevice::Mono);
    router.resume ();
    router.selectSource (AudioSourceRouter::Source::Hamlib);
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, {});
    Q_EMIT session->audioRxPcm (1, QByteArray {"hl", 2}, 0, 0);
    QTRY_COMPARE (sink.pcm, QByteArray ("hl", 2));

    router.stop ();
    QVERIFY (!device->started);
    QVERIFY (!router.streamDescriptor ().isValid ());
    Q_EMIT session->audioRxPcm (1, QByteArray {"stale!", 6}, 0, 0);
    router.selectSource (AudioSourceRouter::Source::Device);
    QVERIFY (!device->started);
    device->deliver (QByteArray {"dv", 2});
    QCoreApplication::processEvents ();
    QCOMPARE (sink.pcm, QByteArray ("hl", 2));
  }
};

QTEST_GUILESS_MAIN (TestAudioSourceRouter)

#include "test_audio_source_router.moc"
