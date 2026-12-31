#include <QtTest>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <future>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <vector>

#include <hamlib/rig.h>
#include <hamlib/rig_state.h>

#include "Transceiver/HamlibStreamSession.hpp"
#include "Audio/NetworkAudioTxTiming.hpp"
#include "Transceiver/HamlibRigLock.hpp"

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
    bool supportsLead {true};
    int leadMs {0};
  };

  class FakeBackend final : public HamlibStreamSession::AudioTxBackend
  {
  public:
    explicit FakeBackend (std::shared_ptr<BackendState> state,
                          std::function<void ()> firstWriteAction = {},
                          std::function<std::chrono::steady_clock::time_point ()> now = {})
      : state_ {std::move (state)}
      , first_write_action_ {std::move (firstWriteAction)}
      , now_ {std::move (now)}
    {
      if (!now_) now_ = [] {return std::chrono::steady_clock::now ();};
    }

    QString configureLead (RIG *, int leadMs) override
    {
      std::lock_guard<std::mutex> lock {state_->mutex};
      state_->leadMs = leadMs;
      return leadMs && !state_->supportsLead ? QStringLiteral ("unsupported TX lead") : QString {};
    }

    QString open (RIG *, int, int, int, int& conversions, QString& summary) override
    {
      conversions = 0;
      summary = QStringLiteral ("offline PCM backend");
      return {};
    }

    QString write (QByteArray const& pcm, int offset, int timeoutMs,
                   qint64& written) override
    {
      bool firstWrite;
      {
        std::lock_guard<std::mutex> lock {state_->mutex};
        firstWrite = ++state_->writeCalls == 1;
      }
      if (firstWrite && first_write_action_) first_write_action_ ();
      std::lock_guard<std::mutex> lock {state_->mutex};
      if (timeoutMs <= 0 || timeoutMs > 20) return QStringLiteral ("unbounded write timeout");
      if (state_->failWrite) return QStringLiteral ("simulated link loss");
      written = state_->writable ? std::min<qint64> (126, pcm.size () - offset) : 0;
      if (written)
        {
          if (!offset) state_->blockStarts.push_back (now_ ());
          else ++state_->partialWrites;
          state_->pcm.append (pcm.constData () + offset, static_cast<int> (written));
        }
      return {};
    }

    QString drain (int timeoutMs, bool& drained) override
    {
      std::lock_guard<std::mutex> lock {state_->mutex};
      ++state_->drainCalls;
      if (timeoutMs <= 0 || timeoutMs > 20) return QStringLiteral ("unbounded drain timeout");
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
    std::function<void ()> first_write_action_;
    std::function<std::chrono::steady_clock::time_point ()> now_;
  };

  struct TxRigFixture
  {
    std::mutex mutex;
    QByteArray pcm;
    size_t writeLimit {65536};
    QVector<int> endOffsets;
    int endResult {RIG_OK};
    int writeResult {RIG_OK};
    int closeResult {RIG_OK};
    int writeCalls {0};
    int closeCalls {0};
    int leadMs {0};
    std::function<int ()> drainAction;
    std::function<void ()> closeAction;
    QVector<int> configuredLeads;
    QVector<int> openedLeads;
    confparams configuration[2] {};
    rig_caps caps {};
    rig_stream_caps profiles[2] {};
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};

    explicit TxRigFixture (int nativeRate = 48000, int nativeChannels = 1)
    {
      if (!rig) return;
      profiles[0].type = RIG_STREAM_TYPE_AUDIO_TX;
      profiles[0].formats = RIG_STREAM_FORMAT_PCM_S16;
      profiles[0].sample_rates[0] = nativeRate;
      profiles[0].channels[0] = nativeChannels;
      profiles[0].max_streams = 1;
      caps = *rig->caps;
      caps.stream_caps = profiles;
      caps.stream_open = [] (RIG * rig, rig_stream_t *) -> int {
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::lock_guard<std::mutex> lock {fixture.mutex};
        fixture.openedLeads.append (fixture.leadMs);
        return RIG_OK;
      };
      caps.stream_close = [] (RIG * rig, rig_stream_t *) -> int {
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::lock_guard<std::mutex> lock {fixture.mutex};
        ++fixture.closeCalls;
        if (fixture.closeAction) fixture.closeAction ();
        return fixture.closeResult;
      };
      caps.stream_write = [] (RIG * rig, rig_stream_t *, void const * data,
                              size_t length, size_t * written, int,
                              rig_stream_write_info const * info) -> int {
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::lock_guard<std::mutex> lock {fixture.mutex};
        if (info && info->flags == RIG_STREAM_TIME_FLAG_EOB && !length)
          {
            fixture.endOffsets.append (int (fixture.pcm.size ()));
            *written = 0;
            return fixture.endResult;
          }
        ++fixture.writeCalls;
        *written = std::min (length, fixture.writeLimit);
        fixture.pcm.append (static_cast<char const *> (data), int (*written));
        return fixture.writeResult;
      };
      caps.stream_drain = [] (RIG * rig, rig_stream_t *, int) -> int {
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        return fixture.drainAction ? fixture.drainAction () : RIG_OK;
      };
      rig->caps = &caps;
      HAMLIB_STATE (rig.get ())->obj = this;
    }

    void supportLeadConfiguration (int initialLead)
    {
      leadMs = initialLead;
      configuration[0].token = 1;
      configuration[0].name = "net_tx_lead_ms";
      configuration[0].type = RIG_CONF_STRING;
      caps.cfgparams = configuration;
      caps.set_conf = [] (RIG * rig, hamlib_token_t token, char const * value) -> int {
        if (token != 1) return -RIG_EINVAL;
        auto& fixture = *static_cast<TxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::lock_guard<std::mutex> lock {fixture.mutex};
        fixture.leadMs = QByteArray {value}.toInt ();
        fixture.configuredLeads.append (fixture.leadMs);
        return RIG_OK;
      };
    }
  };

  struct RxRigFixture
  {
    std::mutex mutex;
    std::condition_variable condition;
    bool blockOpen {false};
    bool opening {false};
    int openResult {RIG_OK};
    std::atomic_int readResult {RIG_OK};
    std::atomic_int closeCalls {0};
    std::atomic_bool deliverPcm {false};
    bool incompletePcm {false};
    std::atomic_int reads {0};
    bool countedPositions {false};
    quint64 producedFrames {0};
    bool gateReads {false};
    int allowedReads {0};
    int completedReads {0};
    bool readGateTimedOut {false};
    rig_caps caps {};
    rig_stream_caps profiles[2] {};
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};

    RxRigFixture ()
    {
      profiles[0].type = RIG_STREAM_TYPE_AUDIO_RX;
      profiles[0].formats = RIG_STREAM_FORMAT_PCM_S16;
      profiles[0].sample_rates[0] = profiles[0].native_sample_rates[0] = 12000;
      profiles[0].channels[0] = profiles[0].native_channels[0] = 1;
      profiles[0].max_streams = 1;
      caps = *rig->caps;
      caps.stream_caps = profiles;
      caps.stream_open = [] (RIG * rig, rig_stream_t *) -> int {
        auto& fixture = *static_cast<RxRigFixture *> (HAMLIB_STATE (rig)->obj);
        std::unique_lock<std::mutex> lock {fixture.mutex};
        fixture.opening = true;
        fixture.condition.notify_all ();
        fixture.condition.wait (lock, [&] {return !fixture.blockOpen;});
        return fixture.openResult;
      };
      caps.stream_close = [] (RIG * rig, rig_stream_t *) -> int {
        ++static_cast<RxRigFixture *> (HAMLIB_STATE (rig)->obj)->closeCalls;
        return RIG_OK;
      };
      caps.stream_read = [] (RIG * rig, rig_stream_t *, void * buffer, size_t capacity,
                            size_t * bytes, int, rig_stream_read_info * info) -> int {
        auto& fixture = *static_cast<RxRigFixture *> (HAMLIB_STATE (rig)->obj);
        auto const read = ++fixture.reads;
        {
          std::unique_lock<std::mutex> lock {fixture.mutex};
          fixture.condition.notify_all ();
          if (fixture.gateReads && !fixture.condition.wait_for (
                lock, std::chrono::seconds {2}, [&] {return read <= fixture.allowedReads;}))
            {
              fixture.readGateTimedOut = true;
              fixture.gateReads = false;
            }
        }
        std::this_thread::sleep_for (std::chrono::milliseconds {2});
        *info = {};
        *bytes = fixture.deliverPcm ? std::min (capacity, size_t {480}) : 0;
        if (*bytes && fixture.incompletePcm) --*bytes;
        if (*bytes) std::memset (buffer, 0, *bytes);
        if (fixture.countedPositions)
          {
            info->sample_index = fixture.producedFrames;
            fixture.producedFrames += *bytes / sizeof (qint16);
          }
        {
          std::lock_guard<std::mutex> lock {fixture.mutex};
          fixture.completedReads = read;
        }
        fixture.condition.notify_all ();
        return fixture.readResult;
      };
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

  class ManualAudioTxClock final : public HamlibStreamSession::AudioTxClock
  {
  public:
    using Clock = HamlibStreamSession::AudioTxClock::Clock;
    std::function<void ()> waiting;
    std::function<void ()> clockRead;

    Clock::time_point now () const override
    {
      Clock::time_point sampled;
      {
        std::lock_guard<std::mutex> lock {mutex_};
        sampled = now_;
      }
      if (clockRead) clockRead ();
      return sampled;
    }

    void waitUntil (Clock::time_point deadline) override
    {
      std::lock_guard<std::mutex> lock {mutex_};
      if (now_ < deadline) now_ = deadline;
    }

    bool waitForConditionUntil (std::condition_variable& condition,
                                std::unique_lock<std::mutex>& lock,
                                Clock::time_point,
                                std::function<bool ()> const& ready) override
    {
      if (waiting) waiting ();
      condition.wait (lock, ready);
      return true;
    }

    void advance (std::chrono::milliseconds amount)
    {
      std::lock_guard<std::mutex> lock {mutex_};
      now_ += amount;
    }

  private:
    mutable std::mutex mutex_;
    Clock::time_point now_ {std::chrono::seconds {1}};
  };

private slots:
  void watchdogTracksDemandEpochsAndCompleteReads ()
  {
    HamlibStreamSession::RxWatchdog watchdog;
    QVERIFY (!watchdog.update (1000, 1, 1000, true, false));
    QVERIFY (!watchdog.update (8999, 1, 1000, true, false));
    QVERIFY (watchdog.update (9000, 1, 1000, true, false));

    watchdog = {};
    QVERIFY (!watchdog.update (1000, 1, 1000, true, false));
    QVERIFY (!watchdog.update (8000, 1, 1000, true, true));
    QVERIFY (!watchdog.update (15999, 1, 1000, true, false));
    QVERIFY (watchdog.update (16000, 1, 1000, true, false));

    QVERIFY (!watchdog.update (50000, 2, 50000, false, false));
    QVERIFY (!watchdog.update (100000, 2, 50000, false, false));
    QVERIFY (!watchdog.update (101000, 3, 100500, true, false));
    QVERIFY (!watchdog.update (108499, 3, 100500, true, false));
    QVERIFY (watchdog.update (108500, 3, 100500, true, false));
    QVERIFY (!watchdog.update (109000, 4, 109000, true, false));
    QVERIFY (!watchdog.update (116999, 4, 109000, true, false));
  }

  void invalidationFencesLateRxOpen ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioRxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::recoveryFailure};
    fixture.blockOpen = true;
    auto request = std::async (std::launch::async, [&] {
      return session.requestAudioRx (12000, 1, 100);
    });
    bool opening;
    {
      std::unique_lock<std::mutex> lock {fixture.mutex};
      opening = fixture.condition.wait_for (lock, std::chrono::seconds {2},
                                             [&] {return fixture.opening;});
    }
    session.invalidate ();
    {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      fixture.blockOpen = false;
    }
    fixture.condition.notify_all ();
    QCOMPARE (request.get (), quint64 {0});
    QVERIFY (opening);
    QCOMPARE (fixture.closeCalls.load (), 1);
    QVERIFY (!session.isValid ());
    QVERIFY (!session.rxExpected ());
    QCOMPARE (session.requestAudioRx (12000, 1, 100), quint64 {0});
    QCOMPARE (session.requestAudioTx (12000, 1), quint64 {0});
    QCOMPARE (opened.size (), 0);
    QCOMPARE (errors.size (), 0);
    session.detach ();
    session.attach (fixture.rig.get ());
    QVERIFY (!session.rig_);
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void queuedRxBurstWaitsForConsumerAcknowledgement ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.deliverPcm = true;
    fixture.countedPositions = true;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    quint64 receivedFrames {0};
    quint32 droppedFrames {0};
    bool valid {true};
    bool acknowledge {false};
    QVector<quint64> deferred;
    QObject consumer;
    connect (&session, &HamlibStreamSession::audioRxPcm, &consumer,
      [&] (quint64 generation, QByteArray const& pcm, quint32 dropped, quint8 flags,
           AudioInputBlockTiming timing) {
        valid = valid && timing.sourcePositionValid && !timing.unplaceable
          && timing.firstFrame == receivedFrames && !timing.omittedFrames && !flags;
        receivedFrames += pcm.size () / sizeof (qint16);
        droppedFrames += dropped;
        if (acknowledge) session.acknowledgeAudioRxPcm (generation);
        else deferred.append (generation);
      }, Qt::QueuedConnection);
    session.requestAudioRx (12000, 1, 1000);
    // Hold acknowledgements through more than five backend reads, then drain
    // them on the consumer event loop without changing the source timeline.
    QTimer::singleShot (50, &consumer, [&] {
      acknowledge = true;
      for (auto generation : deferred) session.acknowledgeAudioRxPcm (generation);
      deferred.clear ();
    });
    QTRY_VERIFY_WITH_TIMEOUT (receivedFrames >= 20 * 240, 2000);
    session.detach ();
    QCoreApplication::sendPostedEvents (&consumer, QEvent::MetaCall);
    QVERIFY (valid);
    QCOMPARE (droppedFrames, quint32 {0});
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void saturatedRxHandoffCancellation_data ()
  {
    QTest::addColumn<QString> ("action");
    QTest::newRow ("suspend-resume") << QStringLiteral ("suspend");
    QTest::newRow ("invalidate") << QStringLiteral ("invalidate");
    QTest::newRow ("close-reopen") << QStringLiteral ("close");
    QTest::newRow ("replace-generation") << QStringLiteral ("replace");
  }

  void saturatedRxHandoffCancellation ()
  {
    QFETCH (QString, action);
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.deliverPcm = true;
    fixture.countedPositions = true;
    fixture.gateReads = true;
    fixture.allowedReads = 6;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QVector<quint64> deliveredGenerations;
    QVector<quint64> deliveredPositions;
    bool acknowledge {false};
    bool validPcm {true};
    connect (&session, &HamlibStreamSession::audioRxPcm, &session,
      [&] (quint64 generation, QByteArray const& pcm, quint32 dropped, quint8 flags,
           AudioInputBlockTiming timing) {
        bool acknowledgeBlock;
        {
          std::lock_guard<std::mutex> lock {fixture.mutex};
          deliveredGenerations.append (generation);
          deliveredPositions.append (timing.firstFrame);
          validPcm = validPcm && pcm == QByteArray (480, '\0')
            && timing.sourcePositionValid && !timing.unplaceable && !dropped && !flags;
          acknowledgeBlock = acknowledge;
        }
        fixture.condition.notify_all ();
        if (acknowledgeBlock) session.acknowledgeAudioRxPcm (generation);
      }, Qt::DirectConnection);
    auto const original = session.requestAudioRx (12000, 1, 100);
    bool saturated;
    {
      std::unique_lock<std::mutex> lock {fixture.mutex};
      saturated = fixture.condition.wait_for (lock, std::chrono::seconds {2},
        [&] {return fixture.completedReads >= 6;});
    }
    int pending;
    {
      std::lock_guard<std::mutex> handoff {session.audio_rx_handoff_mutex_};
      pending = session.audio_rx_pending_blocks_;
    }

    quint64 replacement {0};
    bool cancellationProgressed {true};
    if (action == QStringLiteral ("invalidate"))
      {
        session.invalidate ();
        session.detach ();
        replacement = session.requestAudioRx (12000, 1, 100);
      }
    else
      {
        if (action == QStringLiteral ("suspend"))
          {
            session.suspendAudioRx ();
            std::unique_lock<std::mutex> lock {fixture.mutex};
            cancellationProgressed = fixture.condition.wait_for (
              lock, std::chrono::seconds {1}, [&] {return fixture.reads.load () >= 7;});
          }
        else if (action == QStringLiteral ("close")) session.stopAudioRx ();
        replacement = session.requestAudioRx (12000, 1, 100);
        {
          std::lock_guard<std::mutex> lock {fixture.mutex};
          acknowledge = true;
          fixture.allowedReads = 10;
        }
        fixture.condition.notify_all ();
        std::unique_lock<std::mutex> lock {fixture.mutex};
        cancellationProgressed = fixture.condition.wait_for (
          lock, std::chrono::seconds {1}, [&] {
            return deliveredGenerations.contains (replacement);
          }) && cancellationProgressed;
      }
    {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      fixture.allowedReads = std::numeric_limits<int>::max ();
    }
    fixture.condition.notify_all ();
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);

    QVERIFY (saturated);
    QCOMPARE (pending, 5);
    QVERIFY (cancellationProgressed);
    QVERIFY (!fixture.readGateTimedOut);
    QVERIFY (validPcm);
    QCOMPARE (deliveredGenerations.count (original), 5);
    for (int i = 0; i < 5; ++i) QCOMPARE (deliveredPositions[i], quint64 (i * 240));
    if (action == QStringLiteral ("invalidate"))
      {
        QVERIFY (!session.isValid ());
        QCOMPARE (replacement, quint64 {0});
        QCOMPARE (deliveredGenerations.size (), 5);
      }
    else
      {
        QVERIFY (session.isValid ());
        QVERIFY (replacement && replacement != original);
        QVERIFY (deliveredGenerations.size () > 5);
        for (int i = 5; i < deliveredGenerations.size (); ++i)
          {
            QCOMPARE (deliveredGenerations[i], replacement);
            QVERIFY (deliveredPositions[i] >= 6 * 240);
          }
      }
  }

  void zeroPcmProgressPrecedesBlockedHandoffAndResetsAfterTx ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.deliverPcm = true;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    session.requestAudioRx (12000, 1, 100);
    QTRY_VERIFY (fixture.reads.load () > 10);
    auto const progress = session.rxProgress ();
    QVERIFY (progress > 0);
    {
      std::lock_guard<std::mutex> lock {session.audio_rx_handoff_mutex_};
      QCOMPARE (session.audio_rx_pending_blocks_, 5);
    }
    QTRY_VERIFY (session.rxProgress () > progress);
    session.setTransmitting (true);
    QCOMPARE (session.rxProgress (), qint64 {0});
    QVERIFY (!session.rxExpected ());
    fixture.deliverPcm = false;
    session.setTransmitting (false);
    QVERIFY (session.rxExpected ());
    QCOMPARE (session.rxProgress (), qint64 {0});
    session.suspendAudioRx ();
    QVERIFY (!session.rxExpected ());
    session.requestAudioRx (12000, 1, 100);
    QCOMPARE (session.rxProgress (), qint64 {0});
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void startupEmptyReadsExpireWithStructuredFailure ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    QSignalSpy closed {&session, &HamlibStreamSession::audioRxClosed};
    auto const generation = session.requestAudioRx (12000, 1, 100);
    QTRY_VERIFY (fixture.reads.load () > 1);
    QCOMPARE (session.rxProgress (), qint64 {0});
    session.audio_rx_reset_ms_ = HamlibStreamSession::monotonicMs () - 8000;
    session.audio_rx_watchdog_epoch_.fetch_add (1);
    QTRY_COMPARE (failures.size (), 1);
    QCOMPARE (qvariant_cast<HamlibStreamSession::FailureKind> (failures.front ().at (0)),
               HamlibStreamSession::FailureKind::Watchdog);
    QCOMPARE (failures.front ().at (1).toString (), QStringLiteral ("watchdog"));
    QCOMPARE (failures.front ().at (2).toInt (), -RIG_ETIMEOUT);
    QCOMPARE (failures.front ().at (3).toULongLong (), generation);
    QCOMPARE (closed.size (), 1);
    QCOMPARE (fixture.closeCalls.load (), 1);
    QVERIFY (session.acceptsRecoveryFailure (generation));
    auto const replacement = session.requestAudioRx (12000, 1, 100);
    QVERIFY (replacement != generation);
    QVERIFY (!session.acceptsRecoveryFailure (generation));
    QVERIFY (session.acceptsRecoveryFailure (replacement));
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void rxAuthenticationReadFailurePreservesGuidance ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.readResult = -RIG_ESECURITY;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.setRecoveryErrorsManaged (true);
    session.attach (fixture.rig.get ());
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    QSignalSpy errors {&session, &HamlibStreamSession::audioRxError};
    auto const generation = session.requestAudioRx (12000, 1, 100);
    QTRY_COMPARE (failures.size (), 1);
    QCOMPARE (qvariant_cast<HamlibStreamSession::FailureKind> (failures.front ().at (0)),
               HamlibStreamSession::FailureKind::Authentication);
    QCOMPARE (failures.front ().at (1).toString (), QStringLiteral ("read"));
    QCOMPARE (failures.front ().at (2).toInt (), -RIG_ESECURITY);
    QCOMPARE (failures.front ().at (3).toULongLong (), generation);
    QVERIFY (failures.front ().at (4).toULongLong ());
    auto const message = failures.front ().at (5).toString ();
    QVERIFY (message.contains ("authentication failed"));
    QVERIFY (message.contains ("Settings > Radio"));
    QVERIFY (message.contains ("reading RX audio"));
    QCOMPARE (errors.size (), 0);
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void rxOpenFailurePreservesBackendOrigin_data ()
  {
    QTest::addColumn<int> ("result");
    QTest::newRow ("authentication") << -RIG_ESECURITY;
    QTest::newRow ("authentication-positive") << int (RIG_ESECURITY);
    QTest::newRow ("configuration") << -RIG_ECONF;
    QTest::newRow ("invalid") << -RIG_EINVAL;
    QTest::newRow ("unavailable") << -RIG_ENAVAIL;
    QTest::newRow ("unimplemented") << -RIG_ENIMPL;
    QTest::newRow ("communication") << -RIG_EIO;
  }

  void managedFailureDefersCleanupAndTracksBackendLifetime ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.deliverPcm = true;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.setRecoveryErrorsManaged (true);
    session.attach (fixture.rig.get ());
    auto const first = session.requestAudioRx (12000, 1, 100);
    QTRY_VERIFY (session.hasReceivedPcm ());
    auto const lifetime = session.audio_rx_lifetime_.load ();
    session.suspendAudioRx ();
    auto const resumed = session.requestAudioRx (12000, 1, 100);
    QVERIFY (first != resumed);
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    std::unique_lock<std::mutex> lifecycle {session.lifecycle_mutex_};
    auto report = std::async (std::launch::async, [&] {
      session.handleAudioRxFailure (lifetime, QStringLiteral ("link lost"));
    });
    auto const status = report.wait_for (std::chrono::milliseconds {100});
    lifecycle.unlock ();
    report.get ();
    QVERIFY (status == std::future_status::ready);
    QCOMPARE (failures.size (), 1);
    QCOMPARE (failures.front ().at (3).toULongLong (), resumed);
    QCOMPARE (failures.front ().at (4).toULongLong (), lifetime);
    QCOMPARE (fixture.closeCalls.load (), 0);
    QVERIFY (session.acceptsRecoveryFailure (first, lifetime));
    session.stopFailedAudioRx (resumed, lifetime + 1);
    QCOMPARE (fixture.closeCalls.load (), 0);
    session.stopFailedAudioRx (resumed, lifetime);
    QCOMPARE (fixture.closeCalls.load (), 1);
    QVERIFY (session.hasReceivedPcm ());
    QVERIFY (!session.acceptsRecoveryFailure (resumed, lifetime));
    session.requestAudioRx (12000, 1, 100);
    session.handleAudioRxFailure (lifetime, QStringLiteral ("stale lifetime"));
    QCOMPARE (failures.size (), 1);
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void queuedWatchdogCannotCrossTxEndReset ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.setRecoveryErrorsManaged (true);
    session.attach (fixture.rig.get ());
    session.requestAudioRx (12000, 1, 100);
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    QTRY_VERIFY (fixture.reads.load () > 1);
    session.audio_rx_reset_ms_ = HamlibStreamSession::monotonicMs () - 8000;
    session.audio_rx_watchdog_epoch_.fetch_add (1);
    QTest::qSleep (20);
    session.setTransmitting (true);
    session.setTransmitting (false);
    QCoreApplication::processEvents ();
    QCOMPARE (failures.size (), 0);
    fixture.deliverPcm = true;
    QTRY_VERIFY (session.rxProgress () > 0);
    fixture.deliverPcm = false;
    session.audio_rx_reset_ms_ = HamlibStreamSession::monotonicMs () - 8000;
    session.audio_rx_watchdog_epoch_.fetch_add (1);
    QTRY_COMPARE (failures.size (), 1);
    QVERIFY (session.watchdogFailureCurrent ());
    session.setTransmitting (true);
    session.setTransmitting (false);
    QVERIFY (!session.watchdogFailureCurrent ());
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void rxOpenFailurePreservesBackendOrigin ()
  {
    QFETCH (int, result);
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.openResult = result;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    QSignalSpy errors {&session, &HamlibStreamSession::audioRxError};
    auto const generation = session.requestAudioRx (12000, 1, 100);
    QCOMPARE (failures.size (), 1);
    QCOMPARE (errors.size (), 1);
    auto const authentication = result == -RIG_ESECURITY || result == RIG_ESECURITY;
    QCOMPARE (qvariant_cast<HamlibStreamSession::FailureKind> (failures.front ().at (0)),
               authentication ? HamlibStreamSession::FailureKind::Authentication
                              : HamlibStreamSession::FailureKind::Backend);
    auto const message = failures.front ().at (5).toString ();
    QCOMPARE (message, errors.front ().at (1).toString ());
    QCOMPARE (message.contains ("authentication failed"), authentication);
    if (authentication)
      {
        QVERIFY (message.contains ("Settings > Radio"));
        QVERIFY (message.contains ("opening the RX audio stream"));
      }
    QCOMPARE (failures.front ().at (1).toString (), QStringLiteral ("open"));
    QCOMPARE (failures.front ().at (2).toInt (), result);
    QCOMPARE (failures.front ().at (3).toULongLong (), generation);
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void unsupportedRxChannelLayoutReportsLocalConfiguration ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    QSignalSpy opened {&session, &HamlibStreamSession::audioRxOpened};
    session.requestAudioRx (12000, 2, 100);
    QCOMPARE (failures.size (), 1);
    QCOMPARE (qvariant_cast<HamlibStreamSession::FailureKind> (failures.front ().at (0)),
               HamlibStreamSession::FailureKind::LocalConfiguration);
    QCOMPARE (failures.front ().at (1).toString (), QStringLiteral ("open"));
    QCOMPARE (opened.size (), 0);
    QVERIFY (!fixture.opening);
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void incompleteRxPcmReportsLocalConfiguration ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    RxRigFixture fixture;
    fixture.incompletePcm = true;
    fixture.deliverPcm = true;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy failures {&session, &HamlibStreamSession::recoveryFailure};
    QSignalSpy pcm {&session, &HamlibStreamSession::audioRxPcm};
    auto const generation = session.requestAudioRx (12000, 1, 100);
    QTRY_COMPARE (failures.size (), 1);
    QCOMPARE (qvariant_cast<HamlibStreamSession::FailureKind> (failures.front ().at (0)),
               HamlibStreamSession::FailureKind::LocalConfiguration);
    QCOMPARE (failures.front ().at (2).toInt (), -RIG_EINVAL);
    QCOMPARE (failures.front ().at (3).toULongLong (), generation);
    QCOMPARE (pcm.size (), 0);
    QCOMPARE (session.rxProgress (), qint64 {0});
    QVERIFY (!session.hasReceivedPcm ());
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void abortReportsBackendCloseFailure ()
  {
    auto state = std::make_shared<BackendState> ();
    state->failClose = true;
    HamlibStreamSession session {std::make_unique<FakeBackend> (state)};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy recoveryFailures {&session, &HamlibStreamSession::recoveryFailure};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QCOMPARE (session.closeAudioTx (generation), QStringLiteral ("simulated close failure"));
    QTRY_COMPARE (errors.size (), 1);
    QTRY_COMPARE (closed.size (), 1);
    QCOMPARE (errors.front ().at (1).toString (), QStringLiteral ("simulated close failure"));
    QCOMPARE (recoveryFailures.size (), 0);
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

  void networkBurstEnd_data ()
  {
    QTest::addColumn<bool> ("proxy");
    QTest::addColumn<bool> ("cancel");
    QTest::addColumn<bool> ("failEnd");
    QTest::newRow ("proxy-retry") << true << false << false;
    QTest::newRow ("proxy-cancel") << true << true << false;
    QTest::newRow ("proxy-end-failure") << true << false << true;
    QTest::newRow ("direct-radio") << false << false << false;
  }

  void networkBurstEnd ()
  {
    QFETCH (bool, proxy);
    QFETCH (bool, cancel);
    QFETCH (bool, failEnd);
    TxRigFixture fixture;
    QVERIFY (fixture.rig);
    if (proxy) fixture.caps.rig_model = RIG_MODEL_NETRIGCTL;
    fixture.writeLimit = 124;
    QVector<int> endsAtDrain;
    fixture.drainAction = [&] {
      std::lock_guard<std::mutex> lock {fixture.mutex};
      endsAtDrain.append (int (fixture.endOffsets.size ()));
      return endsAtDrain.size () == 1 ? -RIG_ETIMEOUT : RIG_OK;
    };
    if (failEnd) fixture.endResult = -RIG_EIO;
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QByteArray const pcm (960, 'a');
    QCOMPARE (session.writeAudioTx (generation, pcm), qint64 {960});
    if (cancel)
      {
        QTRY_COMPARE (session.pendingAudioTxBytes (generation), qint64 {0});
      }
    else
      {
        QVERIFY (session.drainAudioTx (generation));
        QTRY_VERIFY (!drained.isEmpty () || !errors.isEmpty ());
      }
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
    QCOMPARE (fixture.pcm, pcm);
    QCOMPARE (fixture.endOffsets, proxy && !cancel ? QVector<int> {960} : QVector<int> {});
    if (cancel || failEnd)
      QVERIFY (endsAtDrain.isEmpty ());
    else
      QCOMPARE (endsAtDrain, QVector<int> (2, proxy ? 1 : 0));
    QCOMPARE (errors.size (), failEnd ? 1 : 0);
    QCOMPARE (drained.size (), cancel || failEnd ? 0 : 1);
  }

  void convertedTxPreservesApplicationWriteContract_data ()
  {
    QTest::addColumn<int> ("writeLimit");
    QTest::addColumn<int> ("writeResult");
    QTest::newRow ("complete-writes") << 65536 << int {RIG_OK};
    QTest::newRow ("partial-writes") << 124 << int {RIG_OK};
    QTest::newRow ("partial-writes-with-timeout") << 124 << -RIG_ETIMEOUT;
  }

  void realBackendDrainExcludesCatControl ()
  {
    std::promise<void> drainEntered;
    auto started = drainEntered.get_future ();
    std::promise<void> catEntered;
    auto acquired = catEntered.get_future ();
    std::promise<void> drainLeft;
    auto finished = drainLeft.get_future ();
    bool overlap = false;
    TxRigFixture fixture;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    fixture.drainAction = [&]
      {
        drainEntered.set_value ();
        overlap = acquired.wait_for (std::chrono::milliseconds {500}) == std::future_status::ready;
        drainLeft.set_value ();
        return RIG_OK;
      };
    std::thread cat_control {[&]
      {
        if (started.wait_for (std::chrono::seconds {2}) != std::future_status::ready) return;
        rig_lock (fixture.rig.get (), 1);
        catEntered.set_value ();
        finished.wait_for (std::chrono::seconds {2});
        rig_lock (fixture.rig.get (), 0);
      }};
    auto const requested = session.drainAudioTx (generation);
    cat_control.join ();
    QVERIFY (requested);
    QTRY_COMPARE (drained.size (), 1);
    session.detach ();
    QVERIFY2 (!overlap, "CAT control acquired the API lock before TX drain finished");
    QCOMPARE (errors.size (), 0);
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void catContentionLeavesTimeForDrain_data ()
  {
    QTest::addColumn<int> ("catWaitMs");
    QTest::addColumn<bool> ("shouldDrain");
    QTest::newRow ("within finish watchdog") << 2100 << true;
    QTest::newRow ("finish watchdog expired") << NetworkAudioTxTiming::finish_timeout_ms << false;
  }

  void catContentionLeavesTimeForDrain ()
  {
    QFETCH (int, catWaitMs);
    QFETCH (bool, shouldDrain);
    std::promise<void> drainQueued;
    auto started = drainQueued.get_future ();
    std::atomic_bool sampled {false};
    auto clock = std::make_shared<ManualAudioTxClock> ();
    clock->clockRead = [&] {
      if (!sampled.exchange (true)) drainQueued.set_value ();
    };
    TxRigFixture fixture;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.audio_tx_clock_ = clock;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    std::atomic_int drainCalls {0};
    fixture.drainAction = [&] {++drainCalls; return RIG_OK;};

    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    {
      HamlibRigLock const cat {fixture.rig.get ()};
      QVERIFY (session.drainAudioTx (generation));
      QVERIFY (started.wait_for (std::chrono::seconds {3}) == std::future_status::ready);
      clock->advance (std::chrono::milliseconds {catWaitMs});
    }
    QTRY_COMPARE (drained.size () + errors.size (), 1);
    QCOMPARE (drainCalls.load (), shouldDrain ? 1 : 0);
    QCOMPARE (drained.size (), shouldDrain ? 1 : 0);
    if (!shouldDrain)
      QVERIFY (errors.front ().at (1).toString ().contains (QStringLiteral ("drain timed out")));
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void haltedDrainLetsPttOffPrecedeClose ()
  {
    std::promise<void> entered;
    std::promise<void> release;
    auto drainStarted = entered.get_future ();
    auto drainReply = release.get_future ();
    std::promise<bool> closeOrder;
    auto order = closeOrder.get_future ();
    std::atomic_bool observedOrder {false};
    std::atomic_int drainCalls {0};
    std::atomic_bool closedWhileKeyed {false};
    TxRigFixture fixture;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    auto clock = std::make_shared<ManualAudioTxClock> ();
    HamlibStreamSession session;
    session.audio_tx_clock_ = clock;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy closed {&session, &HamlibStreamSession::audioTxClosed};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    fixture.drainAction = [&] {
      if (++drainCalls == 1)
        {
          entered.set_value ();
          drainReply.wait_for (std::chrono::seconds {3});
        }
      return -RIG_ETIMEOUT;
    };
    clock->waiting = [&] {
      if (!observedOrder.exchange (true)) closeOrder.set_value (true);
    };
    fixture.closeAction = [&] {
      closedWhileKeyed = session.isTransmitting ();
      if (!observedOrder.exchange (true)) closeOrder.set_value (false);
    };

    auto const generation = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    session.setTransmitting (true);
    QVERIFY (session.drainAudioTx (generation));
    auto const began = drainStarted.wait_for (std::chrono::seconds {2});
    session.requestAudioTxClose (generation, true);
    release.set_value ();
    auto const observed = order.wait_for (std::chrono::seconds {2});
    // This is the acknowledgement boundary used by HamlibTransceiver::do_ptt.
    session.setTransmitting (false);
    QTRY_COMPARE (closed.size (), 1);
    QVERIFY (began == std::future_status::ready);
    QVERIFY (observed == std::future_status::ready);
    QVERIFY (order.get ());
    QCOMPARE (drainCalls.load (), 1);
    QVERIFY (!closedWhileKeyed.load ());
    QCOMPARE (errors.size (), 0);
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void realBackendRejectsLeadWithoutConfigurationToken ()
  {
    TxRigFixture fixture;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1, 100, 100);
    QTRY_COMPARE (errors.size (), 1);
    QCOMPARE (opened.size (), 0);
    QVERIFY (errors[0][1].toString ().contains ("does not support TX audio lead"));
    session.closeAudioTx (generation);
    session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
  }

  void convertedTxPreservesApplicationWriteContract ()
  {
    QFETCH (int, writeLimit);
    QFETCH (int, writeResult);
    rig_set_debug (RIG_DEBUG_NONE);
    TxRigFixture fixture {12000, 2};
    fixture.writeLimit = size_t (writeLimit);
    fixture.writeResult = writeResult;
    QVERIFY (fixture.rig);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    auto const * caps = rig_stream_caps_at (fixture.rig.get (), 0);
    QVERIFY (caps);
    QCOMPARE (caps->type, RIG_STREAM_TYPE_AUDIO_TX);
    auto const& rates = caps->sample_rates;
    if (std::find (std::begin (rates), std::end (rates), 48000) == std::end (rates))
      QSKIP ("The linked Hamlib does not advertise 48 kHz TX rate conversion for the 12 kHz fixture (requires libsamplerate).");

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

  void bufferedLeadNegotiationRejectsUnsupportedBackend ()
  {
    auto state = std::make_shared<BackendState> ();
    state->supportsLead = false;
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1, 100, 100);
    QTRY_COMPARE (errors.size (), 1);
    QCOMPARE (opened.size (), 0);
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'x')), qint64 {-1});
    session.closeAudioTx (generation);
    session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 1);
    QCOMPARE (state->leadMs, 0);
  }

  void successfulBufferedTxClearsLeadBeforeReopening_data ()
  {
    QTest::addColumn<int> ("lead");
    QTest::newRow ("100-to-zero") << 100;
    QTest::newRow ("200-to-zero") << 200;
  }

  void successfulBufferedTxClearsLeadBeforeReopening ()
  {
    QFETCH (int, lead);
    TxRigFixture fixture;
    fixture.supportLeadConfiguration (200);
    QCOMPARE (rig_open (fixture.rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (fixture.rig.get ());
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QByteArray expected;
    quint64 previous {0};
    for (auto currentLead : {lead, 0})
      {
        auto const generation = session.requestAudioTx (48000, 1, 100, currentLead);
        QTRY_COMPARE (opened.size (), previous ? 2 : 1);
        QVERIFY (generation && generation != previous);
        if (previous)
          QCOMPARE (session.writeAudioTx (previous, QByteArray (1920, 'x')), qint64 {-1});
        {
          std::lock_guard<std::mutex> lock {fixture.mutex};
          QCOMPARE (fixture.configuredLeads.last (), currentLead);
          QCOMPARE (fixture.openedLeads.last (), currentLead);
        }
        if (currentLead)
          QVERIFY (session.beginAudioTx (generation) != std::chrono::steady_clock::time_point {});
        QByteArray const pcm (1920, previous ? 'z' : 'a');
        QCOMPARE (session.writeAudioTx (generation, pcm), qint64 {pcm.size ()});
        expected += pcm;
        QVERIFY (session.drainAudioTx (generation));
        QTRY_COMPARE (drained.size (), previous ? 2 : 1);
        QCOMPARE (session.closeAudioTx (generation), QString {});
        previous = generation;
      }
    session.detach ();
    QCOMPARE (rig_close (fixture.rig.get ()), RIG_OK);
    QCOMPARE (errors.size (), 0);
    std::lock_guard<std::mutex> lock {fixture.mutex};
    QCOMPARE (fixture.configuredLeads, QVector<int> ({lead, 0}));
    QCOMPARE (fixture.openedLeads, fixture.configuredLeads);
    QCOMPARE (fixture.pcm, expected);
  }

  void bufferedLeadDoesNotAddASecondPacer ()
  {
    auto state = std::make_shared<BackendState> ();
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    auto const generation = session.requestAudioTx (48000, 1, 100, 100);
    QTRY_COMPARE (opened.size (), 1);
    auto const epoch = session.beginAudioTx (generation);
    QVERIFY (epoch != std::chrono::steady_clock::time_point {});
    QByteArray expected;
    for (int i = 0; i < 5; ++i)
      {
        QByteArray block (1920, char ('a' + i));
        QCOMPARE (session.writeAudioTx (generation, block), qint64 {1920});
        expected += block;
      }
    QVERIFY (session.drainAudioTx (generation));
    QTRY_COMPARE (drained.size (), 1);
    QCOMPARE (errors.size (), 0);
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->pcm, expected);
      QCOMPARE (state->blockStarts.size (), size_t {5});
      QVERIFY (state->partialWrites > 0);
      QVERIFY (state->blockStarts.back () < epoch + std::chrono::milliseconds {40});
    }
    session.closeAudioTx (generation);
  }

  void bufferedLeadRejectsLateCompleteFinalWrite_data ()
  {
    QTest::addColumn<int> ("lead");
    QTest::newRow ("legacy-unchanged") << 0;
    QTest::newRow ("100-ms") << 100;
    QTest::newRow ("200-ms") << 200;
  }

  void bufferedLeadRejectsLateCompleteFinalWrite ()
  {
    QFETCH (int, lead);
    auto state = std::make_shared<BackendState> ();
    auto backend = std::make_unique<FakeBackend> (state, [] {
      std::this_thread::sleep_for (std::chrono::milliseconds {50});
    });
    HamlibStreamSession session {std::move (backend)};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    QSignalSpy drained {&session, &HamlibStreamSession::audioTxDrained};
    QSignalSpy progress {&session, &HamlibStreamSession::audioTxProgress};
    auto const generation = session.requestAudioTx (48000, 1, 100, lead);
    QTRY_COMPARE (opened.size (), 1);
    if (lead) QVERIFY (session.beginAudioTx (generation) != std::chrono::steady_clock::time_point {});
    // This final block fits in one fake-backend write, so no later partial
    // write or source block can discover its missed completion deadline.
    QByteArray finalBlock (126, 'a');
    QCOMPARE (session.writeAudioTx (generation, finalBlock), qint64 {126});
    QVERIFY (session.drainAudioTx (generation));
    QTRY_COMPARE_WITH_TIMEOUT (errors.size () + drained.size (), 1, 1000);
    QCOMPARE (errors.size (), lead ? 1 : 0);
    QCOMPARE (drained.size (), lead ? 0 : 1);
    if (lead)
      QVERIFY (errors[0][1].toString ().contains ("Estimated network TX audio delivery budget expired after a PCM write"));
    QTRY_COMPARE (progress.size (), 1);
    QCOMPARE (progress[0][1].toLongLong (), qint64 {126});
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->pcm, finalBlock);
      QCOMPARE (state->writeCalls, 1);
      QCOMPARE (state->drainCalls, lead ? 0 : 1);
    }
    QVERIFY (session.isValid ());
    auto const replacement = session.requestAudioTx (48000, 1, 100, lead);
    QTRY_COMPARE (opened.size (), 2);
    QVERIFY (replacement != generation);
    if (lead) QVERIFY (session.beginAudioTx (replacement) != std::chrono::steady_clock::time_point {});
    QCOMPARE (session.writeAudioTx (generation, QByteArray (126, 'x')), qint64 {-1});
    QCOMPARE (session.writeAudioTx (replacement, QByteArray (126, 'b')), qint64 {126});
    QVERIFY (session.drainAudioTx (replacement));
    QTRY_COMPARE (drained.size (), lead ? 1 : 2);
    QCOMPARE (errors.size (), lead ? 1 : 0);
    std::lock_guard<std::mutex> lock {state->mutex};
    QCOMPARE (state->pcm, finalBlock + QByteArray (126, 'b'));
  }

  void bufferedLeadRejectsQueuedStartupAudioAfterProducerDeadline_data ()
  {
    QTest::addColumn<int> ("lead");
    QTest::newRow ("100-ms") << 100;
    QTest::newRow ("200-ms") << 200;
  }

  void bufferedLeadRejectsQueuedStartupAudioAfterProducerDeadline ()
  {
    QFETCH (int, lead);
    auto state = std::make_shared<BackendState> ();
    auto clock = std::make_shared<ManualAudioTxClock> ();
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    session.audio_tx_clock_ = clock;
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1, 100, lead);
    QTRY_COMPARE (opened.size (), 1);
    session.beginAudioTx (generation);
    clock->advance (std::chrono::milliseconds {50});
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'x')), qint64 {1920});
    QTRY_COMPARE (errors.size (), 1);
    std::lock_guard<std::mutex> lock {state->mutex};
    QVERIFY (state->pcm.isEmpty ());
  }

  void bufferedLeadStarvationFailsWithoutAnotherSourceWrite ()
  {
    auto state = std::make_shared<BackendState> ();
    HamlibStreamSession session {std::unique_ptr<FakeBackend> {new FakeBackend {state}}};
    QSignalSpy opened {&session, &HamlibStreamSession::audioTxOpened};
    QSignalSpy errors {&session, &HamlibStreamSession::audioTxError};
    auto const generation = session.requestAudioTx (48000, 1, 100, 100);
    QTRY_COMPARE (opened.size (), 1);
    session.beginAudioTx (generation);
    for (int i = 0; i < 5; ++i)
      QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'a')), qint64 {1920});
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 500);
    QVERIFY (errors[0][1].toString ().contains ("budget expired while waiting for source audio"));
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'b')), qint64 {-1});
    {
      std::lock_guard<std::mutex> lock {state->mutex};
      QCOMPARE (state->pcm, QByteArray (9600, 'a'));
      QCOMPARE (state->drainCalls, 0);
    }
    QVERIFY (session.isValid ());
    auto const replacement = session.requestAudioTx (48000, 1);
    QTRY_COMPARE (opened.size (), 2);
    QVERIFY (replacement != generation);
    QCOMPARE (session.writeAudioTx (generation, QByteArray (1920, 'x')), qint64 {-1});
    QCOMPARE (session.writeAudioTx (replacement, QByteArray (1920, 'b')), qint64 {1920});
    QVERIFY (session.drainAudioTx (replacement));
    QTRY_COMPARE (session.pendingAudioTxBytes (replacement), qint64 {0});
    std::lock_guard<std::mutex> lock {state->mutex};
    QCOMPARE (state->pcm, QByteArray (9600, 'a') + QByteArray (1920, 'b'));
  }

  void partialWritesPreserveSamplesAndTwentyMillisecondPacing_data ()
  {
    QTest::addColumn<int> ("firstWriteLatenessMs");
    QTest::newRow ("immediate-first-write") << 0;
    QTest::newRow ("delayed-first-write") << 15;
  }

  void partialWritesPreserveSamplesAndTwentyMillisecondPacing ()
  {
    QFETCH (int, firstWriteLatenessMs);
    auto state = std::make_shared<BackendState> ();
    auto clock = std::make_shared<ManualAudioTxClock> ();
    auto backend = std::make_unique<FakeBackend> (
      state,
      [clock, firstWriteLatenessMs] {
        clock->advance (std::chrono::milliseconds {firstWriteLatenessMs});
      },
      [clock] {return clock->now ();});
    HamlibStreamSession session {std::move (backend)};
    session.audio_tx_clock_ = clock;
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
               && deadline.elapsed () < 5000)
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
