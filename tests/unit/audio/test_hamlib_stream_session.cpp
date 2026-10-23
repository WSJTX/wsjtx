#include <QtTest>
#include <QElapsedTimer>
#include <QSignalSpy>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <memory>
#include <mutex>
#include <vector>

#include <hamlib/rig.h>
#include <hamlib/rig_state.h>

#include "Transceiver/HamlibStreamSession.hpp"

namespace
{
  struct BackendState
  {
    std::mutex mutex;
    QByteArray pcm;
    std::vector<std::chrono::steady_clock::time_point> blockStarts;
    bool writable {true};
    bool drainable {true};
    bool failWrite {false};
    bool failClose {false};
    int writeCalls {0};
    int drainCalls {0};
    int closeCalls {0};
    int partialWrites {0};
    int firstWriteDelayMs {0};
  };

  class FakeBackend final : public HamlibStreamSession::AudioTxBackend
  {
  public:
    explicit FakeBackend (std::shared_ptr<BackendState> state)
      : state_ {std::move (state)} {}

    QString open (RIG *, int, int, int, int& conversions, QString& summary) override
    {
      conversions = 0;
      summary = QStringLiteral ("offline PCM backend");
      return {};
    }

    QString write (QByteArray const& pcm, int offset, int timeoutMs,
                   qint64& written) override
    {
      std::lock_guard<std::mutex> lock {state_->mutex};
      ++state_->writeCalls;
      if (state_->writeCalls == 1 && state_->firstWriteDelayMs)
        std::this_thread::sleep_for (std::chrono::milliseconds {state_->firstWriteDelayMs});
      if (timeoutMs <= 0 || timeoutMs > 20) return QStringLiteral ("unbounded write timeout");
      if (state_->failWrite) return QStringLiteral ("simulated link loss");
      written = state_->writable ? std::min (126, pcm.size () - offset) : 0;
      if (written)
        {
          if (!offset) state_->blockStarts.push_back (std::chrono::steady_clock::now ());
          else ++state_->partialWrites;
          state_->pcm.append (pcm.constData () + offset, static_cast<int> (written));
        }
      return {};
    }

    QString drain (int timeoutMs, bool& drained) override
    {
      std::lock_guard<std::mutex> lock {state_->mutex};
      ++state_->drainCalls;
      if (timeoutMs != 20) return QStringLiteral ("unbounded drain timeout");
      drained = state_->drainable;
      return {};
    }

    QString close () override
    {
      std::lock_guard<std::mutex> lock {state_->mutex};
      ++state_->closeCalls;
      return state_->failClose ? QStringLiteral ("simulated close failure") : QString {};
    }

  private:
    std::shared_ptr<BackendState> state_;
  };

  struct TxRigFixture
  {
    std::mutex mutex;
    QByteArray pcm;
    size_t writeLimit {65536};
    int writeResult {RIG_OK};
    int closeResult {RIG_OK};
    int writeCalls {0};
    int closeCalls {0};
    rig_caps caps {};
    rig_stream_caps profiles[2] {};
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};

    TxRigFixture ()
    {
      if (!rig) return;
      profiles[0].type = RIG_STREAM_TYPE_AUDIO_TX;
      profiles[0].formats = RIG_STREAM_FORMAT_PCM_S16;
      profiles[0].sample_rates[0] = 12000;
      profiles[0].channels[0] = 2;
      profiles[0].max_streams = 1;
      caps = *rig->caps;
      caps.stream_caps = profiles;
      caps.stream_open = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
      caps.stream_close = [] (RIG * rig, rig_stream_t *) -> int {
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::lock_guard<std::mutex> lock {fixture.mutex};
        ++fixture.closeCalls;
        return fixture.closeResult;
      };
      caps.stream_write = [] (RIG * rig, rig_stream_t *, void const * data,
                              size_t length, size_t * written, int,
                              rig_stream_write_info const *) -> int {
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::lock_guard<std::mutex> lock {fixture.mutex};
        ++fixture.writeCalls;
        *written = std::min (length, fixture.writeLimit);
        fixture.pcm.append (static_cast<char const *> (data), int (*written));
        return fixture.writeResult;
      };
      caps.stream_drain = [] (RIG *, rig_stream_t *, int) -> int { return RIG_OK; };
      rig->caps = &caps;
      HAMLIB_STATE (rig.get ())->obj = this;
    }
  };

  int writeCalls (std::shared_ptr<BackendState> const& state)
  {
    std::lock_guard<std::mutex> lock {state->mutex};
    return state->writeCalls;
  }

  int drainCalls (std::shared_ptr<BackendState> const& state)
  {
    std::lock_guard<std::mutex> lock {state->mutex};
    return state->drainCalls;
  }
}

class TestHamlibStreamSession final : public QObject
{
  Q_OBJECT

private slots:
  void abortReportsBackendCloseFailure ()
  {
    auto state = std::make_shared<BackendState> ();
    state->failClose = true;
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QCOMPARE (session.closeAudioTx (generation), QStringLiteral ("simulated close failure"));
    QTRY_COMPARE (errors.size (), 1);
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (errors.front ().at (1).toString (), QStringLiteral ("simulated close failure"));
    std::lock_guard<std::mutex> lock {session.audio_tx_mutex_};
    QCOMPARE (session.audio_tx_close_result_.generation, generation);
    QVERIFY (session.audio_tx_close_result_.completed);
    QCOMPARE (session.audio_tx_close_result_.error, QStringLiteral ("simulated close failure"));
  }

  void closeReturnsFailureAfterWorkerHasExited ()
  {
    auto state = std::make_shared<BackendState> ();
    state->failWrite = state->failClose = true;
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'f')), qint64 (1920));
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (session.closeAudioTx (generation), QStringLiteral ("simulated close failure"));
    std::lock_guard<std::mutex> lock {state->mutex};
    QCOMPARE (state->closeCalls, 1);
  }

  void closeEvidenceCannotCrossGenerations_data ()
  {
    QTest::addColumn<bool> ("firstCloseFails");
    QTest::newRow ("successful-close") << false;
    QTest::newRow ("failed-close") << true;
  }

  void closeEvidenceCannotCrossGenerations ()
  {
    QFETCH (bool, firstCloseFails);
    auto state = std::make_shared<BackendState> ();
    state->failClose = firstCloseFails;
    auto const firstResult = firstCloseFails
      ? QStringLiteral ("simulated close failure") : QString {};
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const first = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QCOMPARE (session.closeAudioTx (first), firstResult);
    QCOMPARE (session.closeAudioTx (first), firstResult);
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (errors.size (), firstCloseFails ? 1 : 0);
    {
      std::lock_guard<std::mutex> lock {session.audio_tx_mutex_};
      QCOMPARE (session.audio_tx_close_result_.generation, first);
      QVERIFY (session.audio_tx_close_result_.completed);
      QCOMPARE (session.audio_tx_close_result_.error, firstResult);
    }
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->closeCalls, 1);
      state->failClose = false;
    }
    auto const second = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 2);
    QVERIFY (session.closeAudioTx (first).isEmpty ());
    {
      std::lock_guard<std::mutex> lock {session.audio_tx_mutex_};
      QCOMPARE (session.audio_tx_close_result_.generation, second);
      QVERIFY (!session.audio_tx_close_result_.completed);
    }
    QCOMPARE (session.writeAudioTx (second, QByteArray (1920, 'n')), qint64 {1920});
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->closeCalls, 1);
    }
    QVERIFY (session.closeAudioTx ().isEmpty ());
    QVERIFY (session.closeAudioTx (second).isEmpty ());
    QTRY_COMPARE (closed.size (), 2);
    QCOMPARE (errors.size (), firstCloseFails ? 1 : 0);
    {
      std::lock_guard<std::mutex> lock {session.audio_tx_mutex_};
      QCOMPARE (session.audio_tx_close_result_.generation, second);
      QVERIFY (session.audio_tx_close_result_.completed);
      QVERIFY (session.audio_tx_close_result_.error.isEmpty ());
    }
    std::lock_guard<std::mutex> lock {state->mutex};
    QCOMPARE (state->closeCalls, 2);
  }

  void nativeStereoRxRequiresExplicitReceiverSelection ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    bool backendOpened {false};
    rig_caps caps {};
    rig_stream_caps profiles[2] {};
    profiles[0].type = RIG_STREAM_TYPE_AUDIO_RX;
    profiles[0].formats = RIG_STREAM_FORMAT_PCM_S16;
    profiles[0].sample_rates[0] = 12000;
    profiles[0].channels[0] = 2;
    profiles[0].max_streams = 1;
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QVERIFY (rig);
    caps = *rig->caps;
    caps.stream_caps = profiles;
    caps.stream_open = [] (RIG * rig, rig_stream_t *) -> int {
      *static_cast<bool *> (HAMLIB_STATE (rig)->obj) = true;
      return -RIG_EINTERNAL;
    };
    caps.stream_close = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    rig->caps = &caps;
    HAMLIB_STATE (rig.get ())->obj = &backendOpened;
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (rig.get ());
    QSignalSpy errors {&session, &HamlibStreamSession::audioRxError};
    QSignalSpy opened {&session, &HamlibStreamSession::audioRxOpened};
    session.requestAudioRx (12000, 1, 100);
    QTRY_COMPARE (errors.size (), 1);
    QCOMPARE (opened.size (), 0);
    QVERIFY (!backendOpened);
    session.detach ();
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
  }

  void convertedTxPreservesApplicationWriteContract_data ()
  {
    QTest::addColumn<int> ("writeLimit");
    QTest::addColumn<int> ("writeResult");
    QTest::newRow ("complete-writes") << 65536 << int {RIG_OK};
    QTest::newRow ("partial-writes") << 124 << int {RIG_OK};
    QTest::newRow ("partial-writes-with-timeout") << 124 << -RIG_ETIMEOUT;
  }

  void convertedTxPreservesApplicationWriteContract ()
  {
    QFETCH (int, writeLimit);
    QFETCH (int, writeResult);
    rig_set_debug (RIG_DEBUG_NONE);
    TxRigFixture fixture;
    fixture.writeLimit = size_t (writeLimit);
    fixture.writeResult = writeResult;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy progress {&session, &HamlibStreamSession::audioTxProgress};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1, 100);
    QTRY_VERIFY (!opened.isEmpty () || !errors.isEmpty ());
    if (!errors.isEmpty ()) QFAIL (qPrintable (errors.front ().at (1).toString ()));
    QCOMPARE (opened.size (), 1);
    auto const conversions = opened.front ().at (3).toInt ();
    QVERIFY (conversions & RIG_STREAM_CONV_RATE);
    QVERIFY (conversions & RIG_STREAM_CONV_CHANNELS);
    {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      QVERIFY (fixture.pcm.isEmpty ());
    }
    QByteArray input (9600, Qt::Uninitialized);
    for (int frame = 0; frame < 4800; ++frame)
      {
        qint16 const sample = frame < 2400 ? 2000 : -2000;
        std::memcpy (input.data () + 2 * frame, &sample, sizeof sample);
      }
    for (int offset = 0; offset < input.size (); offset += 1920)
      QCOMPARE (session.writeAudioTx (generation, input.mid (offset, 1920)), qint64 {1920});
    QVERIFY (session.drainAudioTx (generation));
    QTRY_COMPARE (drained.size (), 1);
    QCOMPARE (errors.size (), 0);
    QVERIFY (!progress.isEmpty ());
    QCOMPARE (progress.last ().at (1).toLongLong (), qint64 {input.size ()});
    QCOMPARE (progress.last ().at (2).toLongLong (), qint64 {0});
    {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      // Custom backend write hooks receive application PCM and own conversion dispatch.
      QCOMPARE (fixture.pcm, input);
    }
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void fatalWritePreservesAcceptedProgressWithoutReplay ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    TxRigFixture fixture;
    fixture.writeLimit = 124;
    fixture.writeResult = -RIG_EIO;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy progress {&session, &HamlibStreamSession::audioTxProgress};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QByteArray const input (1920, 'x');
    QCOMPARE (session.writeAudioTx (generation, input), qint64 {input.size ()});
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (errors.size (), 1);
    QCOMPARE (errors.front ().at (0).toULongLong (), generation);
    QVERIFY (errors.front ().at (1).toString ().contains (QStringLiteral ("write failed")));
    QCOMPARE (progress.size (), 1);
    QCOMPARE (progress.front ().at (0).toULongLong (), generation);
    QCOMPARE (progress.front ().at (1).toLongLong (), qint64 {124});
    QCOMPARE (progress.front ().at (2).toLongLong (), qint64 {input.size () - 124});
    QCOMPARE (session.pendingAudioTxBytes (generation), qint64 {0});
    QCOMPARE (drained.size (), 0);
    {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      QCOMPARE (fixture.writeCalls, 1);
      QCOMPARE (fixture.closeCalls, 1);
      QCOMPARE (fixture.pcm, input.left (124));
      fixture.writeLimit = 65536;
      fixture.writeResult = RIG_OK;
    }
    auto const replacement = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 2);
    QByteArray const fresh (1920, 'z');
    QCOMPARE (session.writeAudioTx (replacement, fresh), qint64 {fresh.size ()});
    QVERIFY (session.drainAudioTx (replacement));
    QTRY_COMPARE (drained.size (), 1);
    QCOMPARE (errors.size (), 1);
    {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      QCOMPARE (fixture.pcm, input.left (124) + fresh);
      QCOMPARE (fixture.writeCalls, 2);
    }
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void realCloseFailureInvalidatesStreamWithoutRetry ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    TxRigFixture fixture;
    fixture.closeResult = -RIG_EIO;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    auto const error = session.closeAudioTx (generation);
    QVERIFY (error.contains (QStringLiteral ("could not close")));
    QTRY_COMPARE (errors.size (), 1);
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (errors.front ().at (0).toULongLong (), generation);
    QCOMPARE (errors.front ().at (1).toString (), error);
    QCOMPARE (closed.front ().at (0).toULongLong (), generation);
    QCOMPARE (session.closeAudioTx (generation), error);
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'x')), qint64 {-1});
    QVERIFY (!session.drainAudioTx (generation));
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
    QCOMPARE (errors.size (), 1);
    QCOMPARE (closed.size (), 1);
    std::lock_guard<std::mutex> lock {fixture.mutex};
    QCOMPARE (fixture.closeCalls, 1);
  }

  void alreadyDueAudioDeadlinesDoNotWait ()
  {
    auto state = std::make_shared<BackendState> ();
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    std::unique_lock<std::mutex> lock {session.audio_tx_mutex_};
    session.stop_audio_tx_ = false;
    QElapsedTimer elapsed;
    elapsed.start ();
    for (int i = 0; i < 20; ++i)
      session.waitAudioTxUntil (lock, std::chrono::steady_clock::now ());
    QVERIFY (elapsed.elapsed () < 100);
  }

  void audioDeadlinesKeepAbsoluteSchedule ()
  {
    auto state = std::make_shared<BackendState> ();
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    std::unique_lock<std::mutex> lock {session.audio_tx_mutex_};
    session.stop_audio_tx_ = false;
    auto const epoch = std::chrono::steady_clock::now () - std::chrono::milliseconds {15};
    qint64 totalLateness {0};
    qint64 maximumLateness {0};
    for (int i = 0; i < 16; ++i)
      {
        auto const deadline = epoch + std::chrono::milliseconds {20 * i};
        session.waitAudioTxUntil (lock, deadline);
        auto const now = std::chrono::steady_clock::now ();
        QVERIFY (now >= deadline);
        QVERIFY (now - deadline < std::chrono::milliseconds {40});
        if (i)
          {
            auto const late = std::chrono::duration_cast<std::chrono::microseconds> (now - deadline).count ();
            totalLateness += late;
            maximumLateness = std::max (maximumLateness, qint64 {late});
          }
      }
    qInfo () << "Audio deadline lateness (us): mean=" << totalLateness / 15
             << "maximum=" << maximumLateness;
  }

  void audioDeadlineCanBeCancelled_data ()
  {
    QTest::addColumn<bool> ("asynchronous");
    QTest::newRow ("request-close") << true;
    QTest::newRow ("close") << false;
  }

  void audioDeadlineCanBeCancelled ()
  {
    QFETCH (bool, asynchronous);
    auto state = std::make_shared<BackendState> ();
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    session.stop_audio_tx_ = false;
    session.active_audio_tx_generation_ = 1;
    std::promise<void> entered;
    auto ready = entered.get_future ();
    auto waiter = std::async (std::launch::async, [&] {
      std::unique_lock<std::mutex> lock {session.audio_tx_mutex_};
      entered.set_value ();
      session.waitAudioTxUntil (lock,
        std::chrono::steady_clock::now () + std::chrono::seconds {1});
      return session.stop_audio_tx_;
    });
    ready.wait ();
    QElapsedTimer elapsed;
    elapsed.start ();
    if (asynchronous) session.requestAudioTxClose (1);
    else session.closeAudioTx (1);
    QVERIFY (waiter.get ());
    QVERIFY (elapsed.elapsed () < 250);
  }

  void partialWritesPreserveSamplesAndTwentyMillisecondPacing_data ()
  {
    QTest::addColumn<int> ("firstWriteDelayMs");
    QTest::newRow ("immediate-first-write") << 0;
    QTest::newRow ("delayed-first-write") << 15;
  }

  void partialWritesPreserveSamplesAndTwentyMillisecondPacing ()
  {
    QFETCH (int, firstWriteDelayMs);
    auto state = std::make_shared<BackendState> ();
    state->firstWriteDelayMs = firstWriteDelayMs;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QByteArray expected;
    for (int i = 0; i < 25; ++i)
      {
        QByteArray const block (1920, static_cast<char> ('A' + i));
        qint64 accepted {0};
        QElapsedTimer deadline;
        deadline.start ();
        while (!(accepted = session.writeAudioTx (generation, block))
               && deadline.elapsed () < 1000)
          QTest::qWait (1);
        QCOMPARE (accepted, qint64 {block.size ()});
        expected += block;
      }
    QVERIFY (session.drainAudioTx (generation));
    QTRY_COMPARE (drained.size (), 1);
    QCOMPARE (errors.size (), 0);
    QCOMPARE (session.pendingAudioTxBytes (generation), qint64 {0});
    QCOMPARE (closed.size (), 0);
    std::chrono::steady_clock::time_point epoch;
    {
      std::lock_guard<std::mutex> lock {session.audio_tx_mutex_};
      epoch = session.audio_tx_epoch_;
    }
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->pcm, expected);
      QVERIFY (state->partialWrites > 0);
      QCOMPARE (state->blockStarts.size (), size_t {25});
      for (size_t i = 0; i < state->blockStarts.size (); ++i)
        {
          auto const scheduled = epoch
            + std::chrono::milliseconds {static_cast<int> (20 * i)};
          QVERIFY (state->blockStarts[i] - scheduled < std::chrono::milliseconds {40});
          QVERIFY (state->blockStarts[i] >= scheduled);
        }
      QCOMPARE (state->closeCalls, 0);
    }
    session.closeAudioTx (generation);
    QTRY_COMPARE (closed.size (), 1);
  }

  void backpressureBoundsQueueAndAbortFencesReplacement ()
  {
    auto state = std::make_shared<BackendState> ();
    state->writable = false;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    auto const oldGeneration = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QByteArray const block (1920, 'x');
    for (int i = 0; i < 5; ++i)
      QCOMPARE (session.writeAudioTx (oldGeneration, block), qint64 {1920});
    QCOMPARE (session.writeAudioTx (oldGeneration, block), qint64 {0});
    QCOMPARE (session.pendingAudioTxBytes (oldGeneration), qint64 {9600});
    QElapsedTimer started;
    started.start ();
    while (!writeCalls (state) && started.elapsed () < 100)
      QTest::qSleep (1);
    QVERIFY (writeCalls (state) > 0);
    QElapsedTimer abort;
    abort.start ();
    session.closeAudioTx (oldGeneration);
    QVERIFY (abort.elapsed () < 250);
    QCOMPARE (drained.size (), 0);
    QCOMPARE (session.pendingAudioTxBytes (oldGeneration), qint64 {0});
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QVERIFY (state->pcm.isEmpty ());
      state->writable = true;
    }
    auto const replacement = session.requestAudioTx (48000, 1);
    QVERIFY (replacement > oldGeneration);
    QTRY_COMPARE (opened.size (), 2);
    session.closeAudioTx (oldGeneration);
    QCOMPARE (session.writeAudioTx (oldGeneration, block), qint64 {-1});
    QVERIFY (!session.drainAudioTx (oldGeneration));
    QByteArray const fresh (1920, 'y');
    QCOMPARE (session.writeAudioTx (replacement, fresh), qint64 {1920});
    QVERIFY (session.drainAudioTx (replacement));
    QTRY_COMPARE (drained.size (), 1);
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->pcm, fresh);
    }
    session.closeAudioTx (replacement);
  }

  void haltInterruptsDrainWithoutCompletion ()
  {
    auto state = std::make_shared<BackendState> ();
    state->drainable = false;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QVERIFY (session.drainAudioTx (generation));
    QTRY_VERIFY (drainCalls (state) > 0);
    QElapsedTimer abort;
    abort.start ();
    session.closeAudioTx (generation);
    QVERIFY (abort.elapsed () < 250);
    QCOMPARE (drained.size (), 0);
  }

  void linkLossClosesAndDoesNotReplayOnNextAttempt ()
  {
    auto state = std::make_shared<BackendState> ();
    state->failWrite = true;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'x')), qint64 {1920});
    QTRY_COMPARE (errors.size (), 1);
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (session.pendingAudioTxBytes (generation), qint64 {0});
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      state->failWrite = false;
    }
    auto const replacement = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 2);
    QByteArray const fresh (1920, 'z');
    QCOMPARE (session.writeAudioTx (replacement, fresh), qint64 {1920});
    QVERIFY (session.drainAudioTx (replacement));
    QTRY_COMPARE (drained.size (), 1);
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->pcm, fresh);
    }
    session.closeAudioTx (replacement);
  }

  void stalledWriteFailsWithinItsDeadline ()
  {
    auto state = std::make_shared<BackendState> ();
    state->writable = false;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QElapsedTimer deadline;
    deadline.start ();
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'x')), qint64 {1920});
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 250);
    QVERIFY (deadline.elapsed () < 250);
    QTRY_COMPARE (closed.size (), 1);
    QVERIFY (errors.front ().at (1).toString ().contains (QStringLiteral ("backpressure")));
    QCOMPARE (session.pendingAudioTxBytes (generation), qint64 {0});
  }

  void stalledDrainFailsWithoutClaimingCompletion ()
  {
    auto state = std::make_shared<BackendState> ();
    state->drainable = false;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QVERIFY (session.drainAudioTx (generation));
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 3000);
    QTRY_COMPARE (closed.size (), 1);
    QVERIFY (errors.front ().at (1).toString ().contains (QStringLiteral ("drain timed out")));
    QCOMPARE (drained.size (), 0);
  }
};

QTEST_GUILESS_MAIN (TestHamlibStreamSession)
#include "test_hamlib_stream_session.moc"
