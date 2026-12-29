#include <QtTest>

#include <QIODevice>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QThread>

#include <cmath>

#include "Audio/AudioDevice.hpp"
#include "Audio/HamlibAudioOutput.hpp"
#include "Audio/SoundOutputRouter.hpp"
#include "Audio/TxPlaybackEvidence.hpp"

namespace
{
  constexpr int native_rate {48000};

  // A modulator stand-in: an AudioDevice whose frames count up from one, so
  // that nothing it produces is silence.
  class RampSource final
    : public AudioDevice
  {
  public:
    explicit RampSource (qint64 frames, AudioDevice::Channel channel = AudioDevice::Mono)
      : m_frames {frames}
    {
      initialize (QIODevice::ReadOnly, channel);
    }
    qint64 served () const {return m_served;}

  protected:
    qint64 readData (char * data, qint64 maxSize) override
    {
      auto const frames = qMin (maxSize / qint64 (bytesPerFrame ()), m_frames - m_served);
      auto * samples = reinterpret_cast<qint16 *> (data);
      for (qint64 i = 0; i < frames; ++i)
        {
          samples = load (static_cast<qint16> (1 + (m_served + i) % 4000), samples);
        }
      m_served += frames;
      return frames * bytesPerFrame ();
    }
    qint64 writeData (char const *, qint64) override {return -1;}

  private:
    qint64 m_frames;
    qint64 m_served {0};
  };

  TxEvidence::TxOutputError fault (QSignalSpy const& spy, int index = 0)
  {
    return qvariant_cast<TxEvidence::TxOutputError> (spy.at (index).first ());
  }

  QString firstError (QSignalSpy const& spy)
  {
    return spy.isEmpty () ? QString {} : fault (spy).message;
  }

  // A restart () queued to `sink`'s thread with no source: every sink refuses
  // it with a fault carrying `session`.
  void restartWithoutSource (AudioOutputSink * sink, qint64 session)
  {
    QMetaObject::invokeMethod (sink, [sink, session] {
      sink->restart (nullptr, {TxEvidence::TxSessionId {session}, TxEvidence::TxGeneration {1}});
    }, Qt::QueuedConnection);
  }
  TxEvidence::TxPlaybackContext const context_a {TxEvidence::TxSessionId {101}, TxEvidence::TxGeneration {201}};
  TxEvidence::TxPlaybackContext const context_b {TxEvidence::TxSessionId {102}, TxEvidence::TxGeneration {202}};
}

class TestSoundOutputRouter : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void initTestCase ()
  {
    qRegisterMetaType<TxEvidence::TxPlaybackContext> ();
    qRegisterMetaType<TxEvidence::TxOutputError> ();
    qRegisterMetaType<TxEvidence::TxRawPlayoutSnapshot> ();
  }

  Q_SLOT void defaults_to_the_sound_card ()
  {
    SoundOutputRouter router;
    QVERIFY (router.sink () == SoundOutputRouter::Sink::Device);
    QVERIFY (router.device () != nullptr);
    QCOMPARE (router.active (), router.device ());
  }

  Q_SLOT void rejected_preparation_never_restarts_the_device ()
  {
    SoundOutputRouter router;
    QSignalSpy failure {&router, &SoundOutputRouter::networkTxPreparationFailed};
    QSignalSpy closed {&router, &SoundOutputRouter::networkTxPreparationClosed};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&router, &AudioOutputSink::error};
    RampSource ramp {native_rate};
    for (qint64 id : {1, 2})
      {
        if (id == 2) router.selectSink (SoundOutputRouter::Sink::Hamlib);
        router.prepareNetworkTx (id);
        QCOMPARE (failure.size (), 1);
        QCOMPARE (failure.takeFirst ().first ().toLongLong (), id);
        QCOMPARE (closed.size (), 1);
        QCOMPARE (closed.takeFirst ().first ().toLongLong (), id);
        QVERIFY (!router.activateNetworkTx (id, &ramp, context_a));
      }
    QVERIFY (idle.isEmpty ());
    QVERIFY (errors.isEmpty ());
    QCOMPARE (ramp.served (), qint64 {0});
  }

  Q_SLOT void a_hamlib_fault_is_not_a_device_fault ()
  {
    SoundOutputRouter router;
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    QSignalSpy errors {&router, &AudioOutputSink::error};
    QSignalSpy device_errors {&router, &SoundOutputRouter::deviceError};
    RampSource ramp {native_rate};
    router.restart (&ramp, context_a);
    QCOMPARE (errors.count (), 1);
    QCOMPARE (fault (errors).context, context_a);
    QCOMPARE (device_errors.count (), 0);
    QCOMPARE (ramp.served (), qint64 {0});
  }

  Q_SLOT void forwards_to_the_sound_card_and_reports_its_faults_as_device_faults ()
  {
    SoundOutputRouter router;
    QSignalSpy errors {&router, &AudioOutputSink::error};
    QSignalSpy device_errors {&router, &SoundOutputRouter::deviceError};
    QSignalSpy snapshots {&router, &AudioOutputSink::rawTxPlayoutSnapshot};
    QStringList order;
    connect (&router, &SoundOutputRouter::deviceError, this, [&order] {order << "deviceError";});
    connect (&router, &AudioOutputSink::error, this, [&order] {order << "error";});

    RampSource ramp {native_rate};
    router.restart (&ramp, context_a);

    QCOMPARE (errors.count (), 1);
    QVERIFY2 (firstError (errors).contains ("No audio output device"), qPrintable (firstError (errors)));
    QCOMPARE (fault (errors).context, context_a);
    QCOMPARE (fault (errors).error, TxEvidence::TxBackendError::Open);
    QCOMPARE (device_errors.count (), 1);
    QCOMPARE (fault (device_errors).context, context_a);
    QCOMPARE (fault (device_errors).error, TxEvidence::TxBackendError::Open);
    QCOMPARE (fault (device_errors).message, fault (errors).message);
    QCOMPARE (order, (QStringList {"deviceError", "error"}));
    QVERIFY (snapshots.count () >= 1);
    QCOMPARE (qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (snapshots.first ().first ()).context,
              context_a);

    router.stop ();
    QCOMPARE (errors.count (), 1);
    disconnect (&router, nullptr, this, nullptr);
  }

  Q_SLOT void output_faults_reach_device_invalidation_before_the_report ()
  {
    QThread audio;
    auto * router = new SoundOutputRouter;
    auto * injected = new SoundOutput;
    router->moveToThread (&audio);
    injected->moveToThread (&audio);
    audio.start ();

    QObject window;
    QStringList calls;
    // On every exit, a failed check included: a running QThread destroyed
    // aborts the whole test binary.
    auto const stop_audio = qScopeGuard ([&] {
      QMetaObject::invokeMethod (router, [router, injected] {
        delete router;
        delete injected;
      }, Qt::BlockingQueuedConnection);
      audio.quit ();
      audio.wait ();
    });
    for (auto * sink : {static_cast<AudioOutputSink *> (router), static_cast<AudioOutputSink *> (injected)})
      {
        SoundOutputRouter::connectOutputFaults (
          sink, &window,
          [&calls] (TxEvidence::TxOutputError const& fault) {
            calls << QString {"invalidate %1"}.arg (fault.context.session_id.value ());
          },
          [&calls] (TxEvidence::TxOutputError const& fault) {
            calls << QString {"report %1"}.arg (fault.context.session_id.value ());
          });
      }

    constexpr int rounds {200};
    QStringList expected;
    for (int session = 1; session <= rounds; ++session)
      {
        restartWithoutSource (session % 2 ? static_cast<AudioOutputSink *> (router) : injected, session);
        expected << QString {"invalidate %1"}.arg (session) << QString {"report %1"}.arg (session);
      }
    QTRY_COMPARE_WITH_TIMEOUT (calls.size (), expected.size (), 10000);
    QCOMPARE (calls, expected);

    calls.clear ();
    router->selectSink (SoundOutputRouter::Sink::Hamlib);
    for (int session = 1001; session <= 1000 + rounds; ++session)
      {
        restartWithoutSource (router, session);
      }
    QTRY_COMPARE_WITH_TIMEOUT (calls.size (), rounds, 10000);
    QTest::qWait (100);
    QCOMPARE (calls.size (), rounds);
    for (auto const& call : calls)
      {
        QVERIFY2 (call.startsWith ("report "), qPrintable (call));
      }
  }

  Q_SLOT void stop_reaches_the_sink_that_ran ()
  {
    SoundOutputRouter router;
    RampSource ramp {native_rate};
    router.restart (&ramp, context_a);
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    QSignalSpy device_snapshots {router.device (), &AudioOutputSink::rawTxPlayoutSnapshot};
    QSignalSpy hamlib_snapshots {router.hamlib (), &AudioOutputSink::rawTxPlayoutSnapshot};
    router.stop ();
    QVERIFY (device_snapshots.count () >= 1);
    QCOMPARE (hamlib_snapshots.count (), 0);

    QSignalSpy errors {&router, &AudioOutputSink::error};
    router.restart (&ramp, context_b);
    QCOMPARE (errors.count (), 1);
    QCOMPARE (fault (errors).context, context_b);
    QCOMPARE (ramp.served (), qint64 {0});
  }

  Q_SLOT void reset_reaches_the_sink_that_ran ()
  {
    SoundOutputRouter router;
    RampSource ramp {native_rate};
    router.restart (&ramp, context_a);
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    QSignalSpy device_snapshots {router.device (), &AudioOutputSink::rawTxPlayoutSnapshot};
    QSignalSpy hamlib_snapshots {router.hamlib (), &AudioOutputSink::rawTxPlayoutSnapshot};
    router.reset ();
    QVERIFY (device_snapshots.count () >= 1);
    QCOMPARE (hamlib_snapshots.count (), 0);

    QSignalSpy errors {&router, &AudioOutputSink::error};
    router.restart (&ramp, context_b);
    QCOMPARE (errors.count (), 1);
    QCOMPARE (fault (errors).context, context_b);
    QCOMPARE (ramp.served (), qint64 {0});
  }

  Q_SLOT void inactive_sink_events_are_not_forwarded ()
  {
    SoundOutputRouter router;
    QSignalSpy errors {&router, &AudioOutputSink::error};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    QSignalSpy status {&router, &AudioOutputSink::status};
    Q_EMIT router.hamlib ()->error ({context_a, TxEvidence::TxBackendError::Io,
                                    QStringLiteral ("stale Hamlib fault")});
    Q_EMIT router.hamlib ()->audioOutputIdle ();
    Q_EMIT router.hamlib ()->status (QStringLiteral ("stale Hamlib status"));
    QVERIFY (errors.isEmpty ());
    QVERIFY (idle.isEmpty ());
    QVERIFY (status.isEmpty ());
  }

  Q_SLOT void attenuation_preserves_the_local_device_setting ()
  {
    SoundOutputRouter router;
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    router.setAttenuation (6.);
    router.selectSink (SoundOutputRouter::Sink::Device);
    QVERIFY (std::fabs (router.device ()->attenuation () - 6.) < 1e-6);
    router.resetAttenuation ();
    QVERIFY (std::fabs (router.device ()->attenuation ()) < 1e-6);
  }

  Q_SLOT void a_sink_selected_from_another_thread_is_applied_on_the_routers_thread ()
  {
    QThread worker;
    auto * router = new SoundOutputRouter;
    router->moveToThread (&worker);
    worker.start ();

    router->selectSink (SoundOutputRouter::Sink::Hamlib);

    SoundOutputRouter::Sink sink {SoundOutputRouter::Sink::Device};
    AudioOutputSink * active {nullptr};
    QThread * sink_thread {nullptr};
    QMetaObject::invokeMethod (router, [&] {
      sink = router->sink ();
      active = router->active ();
      sink_thread = active->thread ();
    }, Qt::BlockingQueuedConnection);

    auto * expected = static_cast<AudioOutputSink *> (router->hamlib ());
    QMetaObject::invokeMethod (router, [router] {delete router;}, Qt::BlockingQueuedConnection);
    worker.quit ();
    worker.wait ();

    QVERIFY (sink == SoundOutputRouter::Sink::Hamlib);
    QCOMPARE (active, expected);
    QCOMPARE (sink_thread, &worker);
  }
};

QTEST_GUILESS_MAIN (TestSoundOutputRouter)

#include "test_sound_output_router.moc"
