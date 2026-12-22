#include <QtTest>

#include "Audio/soundin.h"

namespace
{
  class TestAudioSink final : public AudioDevice
  {
  public:
    void inputInterrupted () override {++interruptions;}
    void finishInput () override {++finishes;}
    int interruptions {0};
    int finishes {0};

  protected:
    qint64 readData (char *, qint64) override {return -1;}
    qint64 writeData (char const *, qint64 size) override {return size;}
  };
}

class TestSoundInput : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void invalid_processed_time_breaks_the_dropped_sample_baseline ()
  {
    SoundInput input;
    constexpr qint64 rollover = (1LL << 31) * 1'000'000 / 48'000;
    QCOMPARE (input.updateInputTiming (rollover, rollover - 10'000), 0LL);
    QCOMPARE (input.updateInputTiming (rollover + 10'000, 0), 0LL);
    QCOMPARE (input.updateInputTiming (rollover + 20'000, 0), 0LL);
    QCOMPARE (input.updateInputTiming (rollover + 30'000, rollover), 0LL);
    QCOMPARE (input.updateInputTiming (rollover * 2, 10'000), 0LL);

    auto const now = rollover * 2;
    QCOMPARE (input.updateInputTiming (now, now - 500'000), 0LL);
    QCOMPARE (input.updateInputTiming (now + 1'000'000, now + 200'000), 300'000LL);
    QCOMPARE (input.updateInputTiming (now + 2'000'000, now + 1'500'000), -300'000LL);
    input.stop ();
    QCOMPARE (input.updateInputTiming (20'000, 10'000), 0LL);
  }

#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
  void elapsed_time_wrap_preserves_the_latency_baseline ()
  {
    SoundInput input;
    constexpr qint64 day = 86'400'000'000LL;
    QCOMPARE (input.updateInputTiming (day - 10'000, day - 20'000), 0LL);
    QCOMPARE (input.updateInputTiming (500'000, day + 190'000), 300'000LL);
    QCOMPARE (input.updateInputTiming (500'000, 2 * day + 490'000), -300'000LL);
  }
#endif

  void suspend_and_stop_discard_the_previous_latency ()
  {
    SoundInput input;
    input.updateInputTiming (1'000'000, 950'000);
    input.suspend ();
    QCOMPARE (input.updateInputTiming (1'000'000, 500'000), 0LL);
    input.handleStateChanged (QAudio::StoppedState);
    QCOMPARE (input.updateInputTiming (1'000'000, 950'000), 0LL);
  }

  void stopped_input_does_not_keep_polling_health ()
  {
    SoundInput input;
    input.m_healthTimer = new QTimer {&input};
    input.m_healthTimer->start (1);
    QVERIFY (input.m_healthTimer->isActive ());

    input.handleStateChanged (QAudio::StoppedState);

    QVERIFY (!input.m_healthTimer->isActive ());
  }

  void device_loss_finishes_receive_before_safety_and_error_notifications ()
  {
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    QStringList notifications;
    connect (&input, &AudioInputSource::deviceUnavailable, this, [&] {
      QCOMPARE (sink.finishes, 1);
      notifications.append ("device unavailable");
    });
    connect (&input, &AudioInputSource::error, this, [&] (QString const& message) {
      QCOMPARE (sink.finishes, 1);
      notifications.append (message);
    });

    input.updateStreamInterruption (QAudio::StoppedState, QAudio::FatalError);
    QVERIFY (notifications.isEmpty ());

    input.reportDeviceUnavailable ("selected input disconnected");

    QCOMPARE (notifications, QStringList ({"device unavailable", "selected input disconnected"}));
  }

  void stream_error_makes_the_input_retryable_before_reporting_the_error_data ()
  {
    QTest::addColumn<QAudio::Error> ("fault");
    QTest::newRow ("open") << QAudio::OpenError;
    QTest::newRow ("read") << QAudio::IOError;
    QTest::newRow ("fatal") << QAudio::FatalError;
  }

  void stream_error_makes_the_input_retryable_before_reporting_the_error ()
  {
    QFETCH (QAudio::Error, fault);
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    QSignalSpy unavailable {&input, &AudioInputSource::deviceUnavailable};
    QSignalSpy errors {&input, &AudioInputSource::error};
    connect (&input, &AudioInputSource::error, this, [&] {
      QCOMPARE (sink.finishes, 1);
      QCOMPARE (unavailable.count (), 1);
    });

    QVERIFY (input.checkStream (QAudio::ActiveState, QAudio::NoError));
    QVERIFY (!input.checkStream (QAudio::StoppedState, fault));
    QVERIFY (!input.checkStream (QAudio::StoppedState, fault));
    QVERIFY (errors.isEmpty ());
    QCOMPARE (sink.finishes, 0);
    QVERIFY (!input.checkStream (QAudio::ActiveState, QAudio::NoError));
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QCOMPARE (sink.finishes, 1);
    QCOMPARE (unavailable.count (), 1);
    QCOMPARE (errors.count (), 1);
  }

  void retired_stream_error_does_not_stop_replacement_data ()
  {
    stream_error_makes_the_input_retryable_before_reporting_the_error_data ();
  }

  void retired_stream_error_does_not_stop_replacement ()
  {
    QFETCH (QAudio::Error, fault);
    TestAudioSink original;
    TestAudioSink replacement;
    SoundInput input;
    input.m_sink = &original;
    QSignalSpy unavailable {&input, &AudioInputSource::deviceUnavailable};
    QSignalSpy errors {&input, &AudioInputSource::error};

    QVERIFY (!input.checkStream (QAudio::StoppedState, fault));
    input.stop ();
    input.m_sink = &replacement;
    QVERIFY (input.checkStream (QAudio::ActiveState, QAudio::NoError));
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QCOMPARE (replacement.finishes, 0);
    QVERIFY (unavailable.isEmpty ());
    QVERIFY (errors.isEmpty ());
  }

  void suspension_after_an_open_failure_does_not_hide_the_error ()
  {
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    QSignalSpy unavailable {&input, &AudioInputSource::deviceUnavailable};
    QSignalSpy errors {&input, &AudioInputSource::error};
    QVERIFY (!input.checkStream (QAudio::StoppedState, QAudio::OpenError));
    input.suspend ();
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QCOMPARE (unavailable.count (), 1);
    QCOMPARE (errors.count (), 1);
    QCOMPARE (sink.finishes, 1);
  }

  void suspended_device_loss_preserves_safety_without_a_modal_error ()
  {
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    QSignalSpy unavailable {&input, &AudioInputSource::deviceUnavailable};
    QSignalSpy errors {&input, &AudioInputSource::error};
    input.suspend ();
    QVERIFY (!input.checkStream (QAudio::StoppedState, QAudio::FatalError));
    input.resume ();
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QCOMPARE (unavailable.count (), 1);
    QCOMPARE (errors.count (), 0);
  }

  void sticky_underrun_does_not_interrupt_recovered_input ()
  {
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    input.updateStreamInterruption (QAudio::ActiveState, QAudio::NoError);
    input.updateStreamInterruption (QAudio::IdleState, QAudio::UnderrunError);
    input.updateStreamInterruption (QAudio::IdleState, QAudio::UnderrunError);
    QCOMPARE (sink.interruptions, 1);

    input.updateStreamInterruption (QAudio::ActiveState, QAudio::UnderrunError);
    for (int notification = 0; notification < 5; ++notification)
      input.updateStreamInterruption (QAudio::ActiveState, QAudio::UnderrunError);
    QCOMPARE (sink.interruptions, 1);

    input.updateStreamInterruption (QAudio::IdleState, QAudio::UnderrunError);
    QCOMPARE (sink.interruptions, 2);
    input.updateStreamInterruption (QAudio::ActiveState, QAudio::UnderrunError);
    input.updateStreamInterruption (QAudio::ActiveState, QAudio::NoError);
    input.updateStreamInterruption (QAudio::ActiveState, QAudio::UnderrunError);
    QCOMPARE (sink.interruptions, 3);
  }

  void interruption_states_rearm_after_recovery ()
  {
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    QList<QAudio::State> states {QAudio::IdleState, QAudio::SuspendedState};
#if QT_VERSION >= QT_VERSION_CHECK (5, 10, 0) && QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    states.append (QAudio::InterruptedState);
#endif
    int expected = 0;
    for (auto state : states)
      {
        input.updateStreamInterruption (QAudio::ActiveState, QAudio::NoError);
        input.updateStreamInterruption (state, QAudio::NoError);
        input.updateStreamInterruption (state, QAudio::NoError);
        QCOMPARE (sink.interruptions, ++expected);
      }
  }

  void hard_errors_and_stream_replacement_remain_observable ()
  {
    TestAudioSink sink;
    SoundInput input;
    input.m_sink = &sink;
    int expected = 0;
    for (auto error : {QAudio::OpenError, QAudio::IOError, QAudio::FatalError})
      {
        input.updateStreamInterruption (QAudio::StoppedState, error);
        input.updateStreamInterruption (QAudio::StoppedState, error);
        QCOMPARE (sink.interruptions, ++expected);
        input.stop ();
      }
    input.updateStreamInterruption (QAudio::StoppedState, QAudio::FatalError);
    QCOMPARE (sink.interruptions, ++expected);
  }
};

QTEST_GUILESS_MAIN (TestSoundInput)
#include "test_sound_input.moc"
