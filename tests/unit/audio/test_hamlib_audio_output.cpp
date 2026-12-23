#include <QtTest>
#include <QBuffer>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTimer>
#include <QStringList>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <vector>
#include <thread>
#include "wsjtx_config.h"
#include "Audio/HamlibAudioOutput.hpp"
#include "Audio/SoundOutputRouter.hpp"
#include "Modulator/Modulator.hpp"
#include "Modulator/JttyTxStream.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "commons.h"
#include "widgets/itoneAndicw.h"

decltype (foxcom_) foxcom_ {};
int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () {return 0.F;}

namespace
{
  struct ScopedLead
  {
    QByteArray previous {qgetenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS")};
    explicit ScopedLead (QByteArray value) {qputenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS", value);}
    ~ScopedLead ()
    {
      if (previous.isNull ()) qunsetenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS");
      else qputenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS", previous);
    }
  };
  TxEvidence::TxPlaybackContext playbackContext (qint64 generation = 1)
  {
    return {TxEvidence::TxSessionId {101}, TxEvidence::TxGeneration {generation}};
  }

  class CountingModulator final : public Modulator
  {
  public:
    using Modulator::Modulator;
    int reads {0};
  protected:
    qint64 readData (char * data, qint64 size) override
    {
      ++reads;
      return Modulator::readData (data, size);
    }
  };

  class FiniteSource final : public QIODevice
  {
  public:
    explicit FiniteSource (QByteArray pcm) : pcm_ {std::move (pcm)}
    {open (QIODevice::ReadOnly | QIODevice::Unbuffered);}
    bool isSequential () const override {return true;}
    int reads {0};
    int max_read {0};
  protected:
    qint64 readData (char * data, qint64 size) override
    {
      ++reads;
      max_read = qMax (max_read, int (size));
      auto const count = qMin (size, qint64 (pcm_.size ()));
      std::memcpy (data, pcm_.constData (), size_t (count));
      pcm_.remove (0, int (count));
      return count;
    }
    qint64 writeData (char const *, qint64) override {return -1;}
  private:
    QByteArray pcm_;
  };

#if HAVE_HAMLIB_STREAM_API
  struct Recording
  {
    std::mutex mutex;
    QByteArray pcm;
    std::vector<std::chrono::steady_clock::time_point> block_starts;
    std::atomic_int closes {0};
    std::atomic_int opens {0};
    std::atomic_int drains {0};
    std::atomic_bool stalled {false};
    std::atomic_bool reject {false};
    std::atomic_bool fail_close {false};
    std::atomic_bool permit_drain {true};
    std::condition_variable close_condition;
    bool hold_close {false};
    std::atomic_bool close_returned {false};
    int partial_bytes {1920};
    int open_delay_ms {0};
    std::atomic_int lead_ms {0};
    qint64 first_nonzero_utc_ms {-1};
    QByteArray bytes () {std::lock_guard<std::mutex> lock {mutex}; return pcm;}
    qint64 firstNonzeroUtcMs ()
    {std::lock_guard<std::mutex> lock {mutex}; return first_nonzero_utc_ms;}
  };

  class DeliveryEvidence
  {
  public:
    DeliveryEvidence (std::shared_ptr<Recording> recording, AudioOutputSink& output)
      : recording_ {std::move (recording)}, output_ {output},
        errors_ {&output, &AudioOutputSink::error},
        snapshots_ {&output, &AudioOutputSink::rawTxPlayoutSnapshot},
        active_ {&output, &AudioOutputSink::audioOutputActive},
        idle_ {&output, &AudioOutputSink::audioOutputIdle}
    {elapsed_.start ();}

    QString describe (QString const& stage, qint64 expectedBytes) const
    {
      qint64 capturedBytes, blocks, spanUs {0}, lastAgeUs {-1}, maximumGapUs {0};
      {
        std::lock_guard<std::mutex> lock {recording_->mutex};
        capturedBytes = recording_->pcm.size ();
        auto const& starts = recording_->block_starts;
        blocks = starts.size ();
        if (!starts.empty ())
          {
            auto usecs = [] (std::chrono::steady_clock::duration duration) {
              return std::chrono::duration_cast<std::chrono::microseconds> (duration).count ();
            };
            spanUs = usecs (starts.back () - starts.front ());
            lastAgeUs = usecs (std::chrono::steady_clock::now () - starts.back ());
            for (size_t i = 1; i < starts.size (); ++i)
              maximumGapUs = std::max (maximumGapUs, qint64 {usecs (starts[i] - starts[i - 1])});
          }
      }
      QStringList messages;
      for (auto const& event : errors_)
        {
          auto const error = qvariant_cast<TxEvidence::TxOutputError> (event[0]);
          messages.append (QStringLiteral ("%1: %2").arg (int (error.error)).arg (error.message));
        }
      auto result = QStringLiteral (
        "%1: elapsed_ms=%2 captured_bytes=%3 expected_bytes=%4 blocks=%5 "
        "delivery_span_us=%6 last_delivery_age_us=%7 max_block_gap_us=%8 "
        "unplayed_bytes=%9 idle=%10 active_signals=%11 idle_signals=%12 "
        "close_calls=%13 drain_calls=%14 errors=[%15]")
        .arg (stage).arg (elapsed_.elapsed ()).arg (capturedBytes).arg (expectedBytes)
        .arg (blocks).arg (spanUs).arg (lastAgeUs).arg (maximumGapUs)
        .arg (output_.unplayedBufferBytes ()).arg (output_.isIdle ())
        .arg (active_.size ()).arg (idle_.size ()).arg (recording_->closes.load ())
        .arg (recording_->drains.load ()).arg (messages.join (QStringLiteral ("; ")));
      if (!snapshots_.isEmpty ())
        {
          auto const last = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (snapshots_.last ()[0]);
          result += QStringLiteral (
            " last_snapshot={state=%1 error=%2 source_frames=%3 written_frames=%4 "
            "buffered_bytes=%5 elapsed_us=%6 diagnostic=%7}")
            .arg (int (last.state)).arg (int (last.error)).arg (last.source_served_frames)
            .arg (last.successfully_written_frames).arg (last.buffered_bytes)
            .arg (last.elapsed_usecs).arg (last.diagnostic);
        }
      return result;
    }

  private:
    std::shared_ptr<Recording> recording_;
    AudioOutputSink& output_;
    QElapsedTimer elapsed_;
    QSignalSpy errors_, snapshots_, active_, idle_;
  };

  class Backend final : public HamlibStreamSession::AudioTxBackend
  {
  public:
    explicit Backend (std::shared_ptr<Recording> recording) : recording_ {recording} {}
    QString configureLead (RIG *, int leadMs) override
    {recording_->lead_ms = leadMs; return {};}
    QString open (RIG *, int, int, int, int& conversions, QString& summary) override
    {
      ++recording_->opens;
      std::this_thread::sleep_for (std::chrono::milliseconds {recording_->open_delay_ms});
      conversions = 0;
      summary = "offline fake";
      return {};
    }
    QString write (QByteArray const& bytes, int offset, int, qint64& written) override
    {
      written = 0;
      if (recording_->reject) return "injected link failure";
      if (recording_->stalled) return {};
      std::lock_guard<std::mutex> lock {recording_->mutex};
      if (!offset) recording_->block_starts.push_back (std::chrono::steady_clock::now ());
      written = qMin (recording_->partial_bytes, bytes.size () - offset);
      if (recording_->first_nonzero_utc_ms < 0)
        for (int i = offset; i + int (sizeof (qint16)) <= offset + written; i += sizeof (qint16))
          {
            qint16 sample;
            std::memcpy (&sample, bytes.constData () + i, sizeof sample);
            if (sample)
              {
                recording_->first_nonzero_utc_ms = QDateTime::currentMSecsSinceEpoch ();
                break;
              }
          }
      recording_->pcm.append (bytes.constData () + offset, int (written));
      return {};
    }
    QString drain (int, bool& drained) override
    {++recording_->drains; drained = recording_->permit_drain; return {};}
    QString close () override
    {
      ++recording_->closes;
      std::unique_lock<std::mutex> lock {recording_->mutex};
      recording_->close_condition.wait_for (lock, std::chrono::seconds {2},
        [&] {return !recording_->hold_close;});
      recording_->close_returned = true;
      return recording_->fail_close ? QStringLiteral ("injected close failure") : QString {};
    }
  private:
    std::shared_ptr<Recording> recording_;
  };

  std::shared_ptr<HamlibStreamSession> session (std::shared_ptr<Recording> recording)
  {
    return std::make_shared<HamlibStreamSession> (
      std::unique_ptr<HamlibStreamSession::AudioTxBackend> {new Backend {recording}});
  }
#endif
}

class TestHamlibAudioOutput final : public QObject
{
  Q_OBJECT
private slots:
  void initTestCase ()
  {
    qRegisterMetaType<TxEvidence::TxOutputError> ();
    qRegisterMetaType<TxEvidence::TxRawPlayoutSnapshot> ();
    qRegisterMetaType<TxEvidence::TxStartSnapshot> ();
    qRegisterMetaType<TxAudioQueueDrainState> ();
  }

  void unavailableNetworkTxFailsExplicitly ()
  {
    HamlibAudioOutput output;
    FiniteSource source {QByteArray (1920, 'a')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QCOMPARE (errors.size (), 1);
    auto const fault = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (fault.context == playbackContext ());
    QVERIFY (fault.error == TxEvidence::TxBackendError::Open);
    QCOMPARE (source.reads, 0);
    QCOMPARE (output.unplayedBufferBytes (), 0);
  }

  void queuedEventsRetainTheirAttemptContextAcrossRestart ()
  {
    HamlibAudioOutput output;
    FiniteSource oldSource {QByteArray (1920, 'a')};
    FiniteSource newSource {QByteArray (1920, 'b')};
    QVector<TxEvidence::TxOutputError> faults;
    QVector<TxEvidence::TxRawPlayoutSnapshot> snapshots;
    connect (&output, &AudioOutputSink::error, this,
      [&faults] (TxEvidence::TxOutputError const& fault) {faults.append (fault);},
      Qt::QueuedConnection);
    connect (&output, &AudioOutputSink::rawTxPlayoutSnapshot, this,
      [&snapshots] (TxEvidence::TxRawPlayoutSnapshot const& snapshot) {
        snapshots.append (snapshot);
      }, Qt::QueuedConnection);

    output.restart (&oldSource, playbackContext (1));
    output.restart (&newSource, playbackContext (2));
    QVERIFY (faults.isEmpty ());
    QVERIFY (snapshots.isEmpty ());
    QTRY_COMPARE (faults.size (), 2);
    QVERIFY (faults[0].context == playbackContext (1));
    QVERIFY (faults[1].context == playbackContext (2));
    QVERIFY (faults[0].error == TxEvidence::TxBackendError::Open);
    QVERIFY (faults[1].error == TxEvidence::TxBackendError::Open);
    bool sawOldFailure = false, sawNewFailure = false;
    for (auto const& snapshot : snapshots)
      {
        if (snapshot.error != TxEvidence::TxBackendError::Open) continue;
        QVERIFY (!snapshot.available);
        if (snapshot.backend_start_sequence == 1)
          {
            QVERIFY (snapshot.context == playbackContext (1));
            sawOldFailure = true;
          }
        else if (snapshot.backend_start_sequence == 2)
          {
            QVERIFY (snapshot.context == playbackContext (2));
            sawNewFailure = true;
          }
        else QFAIL ("Failure snapshot has no originating attempt");
      }
    QVERIFY (sawOldFailure);
    QVERIFY (sawNewFailure);
    QCOMPARE (oldSource.reads, 0);
    QCOMPARE (newSource.reads, 0);
  }

  void invalidatedSessionRejectsStartImmediately ()
  {
    auto shared = std::make_shared<HamlibStreamSession> ();
    shared->invalidate ();
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource source {QByteArray (1920, 'a')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    output.restart (&source, playbackContext ());
    QCOMPARE (errors.size (), 1);
    auto const fault = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (fault.context == playbackContext ());
    QVERIFY (fault.error == TxEvidence::TxBackendError::Open);
    QCOMPARE (idle.size (), 1);
    QVERIFY (output.isIdle ());
    QVERIFY (!output.timer_->isActive ());
    QCOMPARE (source.reads, 0);
  }

  void unavailableSessionCompletesWithError ()
  {
    HamlibAudioOutput output;
    output.setSession (std::make_shared<HamlibStreamSession> ());
    FiniteSource source {QByteArray (1920, 'u')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    output.restart (&source, playbackContext ());
    QTRY_COMPARE (idle.size (), 1);
    QCOMPARE (errors.size (), 1);
    QCOMPARE (source.reads, 0);
    QVERIFY (output.state_ == HamlibAudioOutput::State::Failed);
  }

#if HAVE_HAMLIB_STREAM_API
  void routerPinsHamlibUntilClose_data ()
  {
    QTest::addColumn<bool> ("reset");
    QTest::newRow ("stop") << false;
    QTest::newRow ("reset") << true;
  }

  void routerPinsHamlibUntilClose ()
  {
    QFETCH (bool, reset);
    auto recording = std::make_shared<Recording> ();
    recording->hold_close = true;
    SoundOutputRouter router;
    router.hamlib ()->setSession (session (recording));
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    QVERIFY (router.completionIsAsynchronous ());
    FiniteSource source {QByteArray (48000 * 2, 'a')};
    QSignalSpy active {&router, &AudioOutputSink::audioOutputActive};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    QSignalSpy deviceErrors {&router, &SoundOutputRouter::deviceError};
    router.restart (&source, playbackContext ());
    QTRY_COMPARE (active.size (), 1);
    router.selectSink (SoundOutputRouter::Sink::Device);
    QVERIFY (router.completionIsAsynchronous ());
    if (reset) router.reset (); else router.stop ();
    QTRY_COMPARE (recording->closes.load (), 1);
    QVERIFY (!router.isIdle ());
    QCOMPARE (idle.size (), 0);
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->hold_close = false;
    }
    recording->close_condition.notify_all ();
    QTRY_COMPARE (idle.size (), 1);
    QVERIFY (router.isIdle ());
    QVERIFY (!router.completionIsAsynchronous ());
    QCOMPARE (deviceErrors.size (), 0);
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    QVERIFY (router.completionIsAsynchronous ());
  }

  void routerReplacementRetainsRequestedRouteAndFencesOldIdle ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->hold_close = true;
    SoundOutputRouter router;
    router.hamlib ()->setSession (session (recording));
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    FiniteSource source {QByteArray (48000 * 2, 'a')};
    QSignalSpy active {&router, &AudioOutputSink::audioOutputActive};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&router, &AudioOutputSink::error};
    QSignalSpy deviceErrors {&router, &SoundOutputRouter::deviceError};
    router.restart (&source, playbackContext ());
    QTRY_COMPARE (active.size (), 1);
    router.selectSink (SoundOutputRouter::Sink::Device);
    router.restart (&source, playbackContext (2));
    QTRY_COMPARE (recording->closes.load (), 1);
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->hold_close = false;
    }
    recording->close_condition.notify_all ();
    QTRY_COMPARE (deviceErrors.size (), 1);
    QCOMPARE (errors.size (), 1);
    QCOMPARE (qvariant_cast<TxEvidence::TxOutputError> (errors.first ().first ()).context,
              playbackContext (2));
    QCOMPARE (idle.size (), 0);
    QCOMPARE (active.size (), 1);
    Q_EMIT router.hamlib ()->error ({playbackContext (), TxEvidence::TxBackendError::Io,
                                     QStringLiteral ("stale Hamlib failure")});
    Q_EMIT router.hamlib ()->audioOutputIdle ();
    QCOMPARE (errors.size (), 1);
    QCOMPARE (idle.size (), 0);
    router.stop ();
  }

  void modulatorFollowsRouterCompletionAcrossRouteChanges ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->permit_drain = false;
    SoundOutputRouter router;
    router.hamlib ()->setSession (session (recording));
    Modulator modulator {48000, 3};
    TxEvidence::TxRequest request;
    request.mode = "JTTY";
    request.symbols_length = 1;
    request.frames_per_symbol = 240;
    request.frequency_hz = 1500;
    request.channel = AudioDevice::Mono;
    request.tr_period_s = 3;
    request.synchronize = false;
    QSignalSpy deviceErrors {&router, &SoundOutputRouter::deviceError};
    modulator.start (request, &router);
    QCOMPARE (deviceErrors.size (), 1);
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    modulator.start (request, &router);
    QTRY_VERIFY_WITH_TIMEOUT (recording->drains.load () > 0, 1000);
    router.selectSink (SoundOutputRouter::Sink::Device);
    QVERIFY (modulator.isActive ());
    QVERIFY (router.completionIsAsynchronous ());
    recording->permit_drain = true;
    QTRY_VERIFY_WITH_TIMEOUT (!modulator.isActive (), 1000);
    QVERIFY (!router.completionIsAsynchronous ());
    modulator.start (request, &router);
    QCOMPARE (deviceErrors.size (), 2);
    modulator.stop (true);
  }

  void bufferedLeadRejectsInvalidSettingBeforeReading ()
  {
    ScopedLead setting {"200"};
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource source {QByteArray (1920, 'x')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy snapshots {&output, &AudioOutputSink::rawTxPlayoutSnapshot};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (output.isIdle (), 2000);
    QCOMPARE (errors.size (), 0);
    QCOMPARE (recording->bytes (), QByteArray (1920, 'x'));
    auto const previous = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (snapshots.last ()[0]);
    QCOMPARE (recording->opens.load (), 1);
    FiniteSource invalidSource {QByteArray (1920, 'y')};
    qputenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS", "101");
    output.restart (&invalidSource, playbackContext (2));
    QCOMPARE (errors.size (), 1);
    QCOMPARE (invalidSource.reads, 0);
    QCOMPARE (recording->opens.load (), 1);
    auto const failed = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (snapshots.last ()[0]);
    QCOMPARE (failed.context, playbackContext (2));
    QCOMPARE (failed.backend_start_sequence, previous.backend_start_sequence + 1);
    QCOMPARE (failed.state, TxEvidence::TxBackendState::Unavailable);
    QCOMPARE (failed.tier, TxEvidence::TxPlayoutTier::Unavailable);
    QVERIFY (!failed.available);
    QCOMPARE (failed.buffered_bytes, qint64 {0});
    HamlibAudioOutput fresh;
    QCOMPARE (failed.capacity_bytes, fresh.bufferSize ());
    QVERIFY (failed.capacity_bytes < previous.capacity_bytes);
  }

  void bufferedLeadBurstsThenPreservesPcmAndTail_data ()
  {
    QTest::addColumn<int> ("lead");
    QTest::newRow ("0-ms") << 0;
    QTest::newRow ("100-ms") << 100;
    QTest::newRow ("200-ms") << 200;
  }

  void bufferedLeadBurstsThenPreservesPcmAndTail ()
  {
    QFETCH (int, lead);
    ScopedLead setting {QByteArray::number (lead)};
    auto recording = std::make_shared<Recording> ();
    recording->partial_bytes = 240;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    QByteArray pcm (1920 * 20 + 16, Qt::Uninitialized);
    for (int i = 0; i < pcm.size (); ++i) pcm[i] = char (i % 251);
    FiniteSource source {pcm};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy snapshots {&output, &AudioOutputSink::rawTxPlayoutSnapshot};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Feeding, 1000);
    auto const snapshot = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (snapshots.last ()[0]);
    QVERIFY2 (snapshot.diagnostic.contains (QStringLiteral ("%1 ms lead").arg (lead)),
              qPrintable (snapshot.diagnostic));
    QVERIFY2 (snapshot.diagnostic.contains (QStringLiteral ("provisional %1 ms remote tail")
      .arg (lead ? lead + 200 : 120)), qPrintable (snapshot.diagnostic));
    QVERIFY (snapshot.diagnostic.contains (QStringLiteral ("Host acceptance")));
    QVERIFY (snapshot.diagnostic.contains (QStringLiteral ("no radio playback clock or measured RF completion")));
    QCOMPARE (recording->lead_ms.load (), lead);
    QVERIFY (source.reads >= lead / 20);
    qputenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS", "0");
    QCOMPARE (output.lead_ms_, lead);
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Tail, 1500);
    QCOMPARE (recording->bytes (), pcm);
    QCOMPARE (errors.size (), 0);
    QCOMPARE (source.max_read, 1920);
    QVERIFY (output.deadline_ms_ - output.clock_.elapsed () > (lead ? lead + 100 : 50));
    if (lead)
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      auto const& starts = recording->block_starts;
      QVERIFY (starts.size () > size_t (lead / 20));
      QVERIFY (starts[lead / 20 - 1] - starts.front () < std::chrono::milliseconds {40});
      for (size_t i = 0; i < starts.size (); ++i)
        QVERIFY (starts[i] >= output.tx_epoch_ + std::chrono::milliseconds {int ((i + 1) * 20) - lead});
    }
    QTRY_VERIFY_WITH_TIMEOUT (output.isIdle (), 1000);
    QCOMPARE (errors.size (), 0);
  }

  void bufferedLeadAdmissionUsesDeadlineMargin_data ()
  {
    QTest::addColumn<int> ("lead");
    QTest::addColumn<int> ("remainingToDeadlineMs");
    QTest::newRow ("100-ms-42-ms-remaining") << 100 << 42;
    QTest::newRow ("100-ms-15-ms-remaining") << 100 << 15;
    QTest::newRow ("200-ms-42-ms-remaining") << 200 << 42;
    QTest::newRow ("200-ms-15-ms-remaining") << 200 << 15;
  }

  void bufferedLeadAdmissionUsesDeadlineMargin ()
  {
    QFETCH (int, lead);
    QFETCH (int, remainingToDeadlineMs);
    ScopedLead setting {QByteArray::number (lead)};
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    QByteArray pcm (1920 * 30, Qt::Uninitialized);
    for (int i = 0; i < pcm.size (); ++i) pcm[i] = char (i % 251);
    FiniteSource source {pcm};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (recording->bytes ().size () >= lead * 96, 1000);
    output.timer_->stop ();
    auto const before = source.reads;
    auto const originalEpoch = output.tx_epoch_;
    // Set the remaining producer deadline margin at the sampling instant.
    // The real worker and fake backend do not model elapsed producer stalls
    // or an independently advancing receiver clock.
    output.tx_epoch_ = NetworkAudioTxTiming::Clock::now ()
      - NetworkAudioTxTiming::duration (output.submitted_bytes_ / 2, 48000)
      + std::chrono::milliseconds {remainingToDeadlineMs};
    output.pump ();
    QVERIFY (source.reads >= before + 2);
    QCOMPARE (errors.size (), 0);
    QVERIFY (output.state_ == HamlibAudioOutput::State::Feeding);
    output.tx_epoch_ = originalEpoch;
    output.timer_->start ();
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Tail, 1500);
    QCOMPARE (recording->bytes (), pcm);
    QCOMPARE (errors.size (), 0);
    QTRY_VERIFY_WITH_TIMEOUT (output.isIdle (), 1000);
  }

  void bufferedLeadExhaustionAbortsBeforeReadingMore_data ()
  {
    QTest::addColumn<int> ("lead");
    QTest::addColumn<int> ("remainingMs");
    QTest::newRow ("100-ms-at-boundary") << 100 << 0;
    QTest::newRow ("100-ms-expired") << 100 << -10;
    QTest::newRow ("200-ms-at-boundary") << 200 << 0;
    QTest::newRow ("200-ms-expired") << 200 << -10;
  }

  void bufferedLeadExhaustionAbortsBeforeReadingMore ()
  {
    QFETCH (int, lead);
    QFETCH (int, remainingMs);
    ScopedLead setting {QByteArray::number (lead)};
    auto recording = std::make_shared<Recording> ();
    auto transport = session (recording);
    HamlibAudioOutput output;
    output.setSession (transport);
    FiniteSource source {QByteArray (1920 * 30, 'a')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (recording->bytes ().size () >= lead * 96, 1000);
    output.timer_->stop ();
    auto const before = source.reads;
    auto const generation = output.generation_;
    output.tx_epoch_ = NetworkAudioTxTiming::Clock::now ()
      - NetworkAudioTxTiming::duration (output.submitted_bytes_ / 2, 48000)
      + std::chrono::milliseconds {remainingMs};
    output.pump ();
    QCOMPARE (source.reads, before);
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 1000);
    QCOMPARE (recording->drains.load (), 0);
    QVERIFY (transport->isValid ());
    auto const prefix = recording->bytes ();
    qputenv ("WSJTX_NETWORK_AUDIO_TX_LEAD_MS", "0");
    QByteArray replacementPcm (126, 'b');
    FiniteSource replacement {replacementPcm};
    output.restart (&replacement, playbackContext (2));
    QCOMPARE (transport->writeAudioTx (generation, QByteArray (126, 'x')), qint64 {-1});
    QTRY_VERIFY_WITH_TIMEOUT (output.isIdle (), 1000);
    QCOMPARE (recording->lead_ms.load (), 0);
    QCOMPARE (recording->bytes (), prefix + replacementPcm);
    QCOMPARE (errors.size (), 1);
  }

  void partialWritesPreservePcmAndPaceBlocks ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->partial_bytes = 240;
    HamlibAudioOutput output;
    DeliveryEvidence delivery {recording, output};
    auto streamSession = session (recording);
    output.setSession (streamSession);
    QByteArray pcm (1920 * 4 + 16, Qt::Uninitialized);
    for (int i = 0; i < pcm.size (); ++i) pcm[i] = char (i % 251);
    FiniteSource source {pcm};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy evidence {&output, &AudioOutputSink::rawTxPlayoutSnapshot};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY2_WITH_TIMEOUT (idle.size () == 1,
      qPrintable (delivery.describe (QStringLiteral ("partial-write completion"), pcm.size ())), 4000);
    QVERIFY2 (errors.isEmpty (),
      qPrintable (delivery.describe (QStringLiteral ("partial-write completion"), pcm.size ())));
    QCOMPARE (recording->bytes (), pcm);
    QCOMPARE (source.max_read, 1920);
    QCOMPARE (output.unplayedBufferBytes (), 0);
    QCOMPARE (recording->closes.load (), 1);
    std::chrono::steady_clock::time_point epoch;
    {
      std::lock_guard<std::mutex> lock {streamSession->audio_tx_mutex_};
      epoch = streamSession->audio_tx_epoch_;
    }
    auto const timingDiagnostic = delivery.describe (QStringLiteral ("partial-write pacing"), pcm.size ());
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      QCOMPARE (recording->block_starts.size (), size_t (5));
      for (size_t i = 0; i < recording->block_starts.size (); ++i)
        {
          auto const scheduled = epoch + std::chrono::milliseconds {int (i * 20)};
          auto const lateness = std::chrono::duration_cast<std::chrono::microseconds> (
            recording->block_starts[i] - scheduled).count ();
          auto const diagnostic = timingDiagnostic
            + QStringLiteral (" block=%1 scheduled_offset_ms=%2 lateness_us=%3")
              .arg (i).arg (i * 20).arg (lateness);
          QVERIFY2 (recording->block_starts[i] >= scheduled, qPrintable (diagnostic));
          QVERIFY2 (recording->block_starts[i] - scheduled < std::chrono::milliseconds {40},
            qPrintable (diagnostic));
        }
    }
    for (auto const& event : evidence)
      {
        auto const snapshot = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (event[0]);
        QVERIFY (snapshot.tier != TxEvidence::TxPlayoutTier::DeviceClock);
        QCOMPARE (snapshot.processed_usecs, qint64 (-1));
      }
  }

  void invalidatedSessionCannotActivateQueuedOpen ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = 50;
    auto streamSession = session (recording);
    HamlibAudioOutput output;
    output.setSession (streamSession);
    FiniteSource source {QByteArray (1920, 'a')};
    QSignalSpy active {&output, &AudioOutputSink::audioOutputActive};
    output.restart (&source, playbackContext ());
    QVERIFY (output.generation_);
    Q_EMIT streamSession->audioTxOpened (output.generation_, 48000, 1, 0, {});
    streamSession->invalidate ();
    QCoreApplication::processEvents ();
    QCOMPARE (active.count (), 0);
    QCOMPARE (source.reads, 0);
    QVERIFY (recording->bytes ().isEmpty ());
    output.reset ();
    QTRY_VERIFY (output.isIdle ());
  }

  void normalCompletionWaitsForDrainAndRemoteTail ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->permit_drain = false;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource source {QByteArray (1920, 'b')};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (recording->drains.load () > 0, 1000);
    QCOMPARE (idle.size (), 0);
    QVERIFY (output.unplayedBufferBytes () > 0);
    recording->permit_drain = true;
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Tail, 1000);
    QCOMPARE (idle.size (), 0);
    QVERIFY (output.unplayedBufferBytes () > 0);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
  }

  void delayedCloseKeepsAudioEventLoopResponsive_data ()
  {
    QTest::addColumn<bool> ("halt");
    QTest::addColumn<bool> ("failClose");
    QTest::newRow ("finite") << false << false;
    QTest::newRow ("Halt") << true << false;
    QTest::newRow ("failed Halt") << true << true;
  }

  void delayedCloseKeepsAudioEventLoopResponsive ()
  {
    QFETCH (bool, halt);
    QFETCH (bool, failClose);
    auto recording = std::make_shared<Recording> ();
    recording->hold_close = true;
    recording->fail_close = failClose;
    auto shared = session (recording);
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource source {QByteArray (1920, 'c')};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    connect (&output, &AudioOutputSink::audioOutputActive, this, [&] {
      if (halt) output.reset ();
    });
    output.restart (&source, playbackContext ());
    auto const generation = output.generation_;
    QTRY_COMPARE_WITH_TIMEOUT (recording->closes.load (), 1, 1000);
    QVERIFY (!recording->close_returned);
    QVERIFY (output.state_ == HamlibAudioOutput::State::Closing);
    QCOMPARE (output.unplayedBufferBytes (), 0);
    QVERIFY (!output.isIdle ());
    QCOMPARE (idle.size (), 0);
    QCOMPARE (shared->writeAudioTx (generation, QByteArray (1920, 'x')), qint64 (-1));
    auto const before = recording->bytes ();
    bool serviced = false;
    QMetaObject::invokeMethod (&output, [&] {
      serviced = true;
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->hold_close = false;
      recording->close_condition.notify_all ();
    }, Qt::QueuedConnection);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QVERIFY (serviced);
    QVERIFY (output.isIdle ());
    QCOMPARE (errors.size (), failClose ? 1 : 0);
    QCOMPARE (recording->bytes (), before);
    QCOMPARE (before.size (), halt ? 0 : 1920);
  }

  void haltDiscardsPendingAudioAndFencesOldCallbacks ()
  {
    auto recording = std::make_shared<Recording> ();
    auto shared = session (recording);
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource oldSource {QByteArray (1920 * 50, 'x')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&oldSource, playbackContext ());
    auto const oldGeneration = output.generation_;
    QTRY_VERIFY_WITH_TIMEOUT (oldSource.reads >= 1, 1000);
    recording->stalled = true;
    output.reset ();
    auto const reads = oldSource.reads;
    QCOMPARE (output.unplayedBufferBytes (), 0);
    QCOMPARE (recording->drains.load (), 0);
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->pcm.clear ();
    }
    recording->stalled = false;
    FiniteSource freshSource {QByteArray (1920, 'n')};
    output.restart (&freshSource, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (output.generation_ && output.generation_ != oldGeneration, 1000);
    Q_EMIT shared->audioTxError (oldGeneration, "stale failure");
    Q_EMIT shared->audioTxClosed (oldGeneration);
    Q_EMIT shared->audioTxDrained (oldGeneration);
    Q_EMIT shared->audioTxProgress (oldGeneration, 999999, 0);
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Stopped, 2000);
    QCOMPARE (errors.size (), 0);
    QCOMPARE (oldSource.reads, reads);
    QCOMPARE (recording->bytes (), QByteArray (1920, 'n'));
  }

  void txAbortReachesRunningHamlibSink ()
  {
    auto recording = std::make_shared<Recording> ();
    auto shared = session (recording);
    SoundOutputRouter router;
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    router.hamlib ()->setSession (shared);
    FiniteSource source {QByteArray (1920 * 50, 'x')};
    QSignalSpy active {&router, &AudioOutputSink::audioOutputActive};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    router.restart (&source, playbackContext ());
    QTRY_COMPARE (active.size (), 1);

    shared->setTransmitting (true);
    router.selectSink (SoundOutputRouter::Sink::Device);
    router.abortTransmit ();
    router.reset ();
    {
      std::lock_guard<std::mutex> lock {shared->audio_tx_mutex_};
      QVERIFY (shared->audio_tx_close_prefers_unkey_);
    }
    shared->setTransmitting (false);
    QTRY_COMPARE (idle.size (), 1);
    QCOMPARE (recording->closes.load (), 1);
    QCOMPARE (recording->drains.load (), 0);
  }

  void restartWaitsForCloseAndHonorsLatestIntent_data ()
  {
    QTest::addColumn<bool> ("replaceSession");
    QTest::addColumn<bool> ("cancel");
    QTest::newRow ("restart") << false << false;
    QTest::newRow ("replace session then restart") << true << false;
    QTest::newRow ("Halt pending restart") << false << true;
    QTest::newRow ("Halt after session replacement") << true << true;
  }

  void restartWaitsForCloseAndHonorsLatestIntent ()
  {
    QFETCH (bool, replaceSession);
    QFETCH (bool, cancel);
    auto original = std::make_shared<Recording> ();
    original->hold_close = true;
    auto replacement = replaceSession ? std::make_shared<Recording> () : original;
    auto shared = session (original);
    auto nextSession = replaceSession ? session (replacement) : shared;
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource first {QByteArray (1920, 'f')};
    FiniteSource displaced {QByteArray (1920, 'd')};
    FiniteSource latest {QByteArray (1920, 'n')};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    bool replaced = false;
    connect (&output, &AudioOutputSink::audioOutputActive, this, [&] {
      if (replaced) return;
      replaced = true;
      if (replaceSession) output.setSession (nextSession);
      output.restart (&displaced, playbackContext (2));
      output.restart (&latest, playbackContext (3));
      if (cancel) output.reset ();
    });
    output.restart (&first, playbackContext (1));
    QTRY_COMPARE_WITH_TIMEOUT (original->closes.load (), 1, 1000);
    QVERIFY (!original->close_returned);
    QCOMPARE (first.reads, 0);
    QCOMPARE (latest.reads, 0);
    {
      std::lock_guard<std::mutex> lock {original->mutex};
      original->hold_close = false;
      original->close_condition.notify_all ();
    }
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 2000);
    QCOMPARE (errors.size (), 0);
    QCOMPARE (displaced.reads, 0);
    QCOMPARE (replacement->bytes (), cancel ? QByteArray {} : QByteArray (1920, 'n'));
    QVERIFY (output.session_ == nextSession);
  }

  void restartDuringCloseCanStopOrFail_data ()
  {
    QTest::addColumn<bool> ("failClose");
    QTest::newRow ("stop before close completes") << false;
    QTest::newRow ("failed close rejects replacement") << true;
  }

  void restartDuringCloseCanStopOrFail ()
  {
    QFETCH (bool, failClose);
    auto recording = std::make_shared<Recording> ();
    recording->fail_close = failClose;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource first {QByteArray (1920, 'f')};
    FiniteSource next {QByteArray (1920, 'n')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    connect (&output, &AudioOutputSink::audioOutputActive, this, [&] {
      if (output.context_ != playbackContext (1)) return;
      output.restart (&next, playbackContext (2));
      QVERIFY (output.state_ == HamlibAudioOutput::State::Closing);
      if (!failClose) output.stop ();
    });
    output.restart (&first, playbackContext (1));
    QTRY_COMPARE (idle.size (), 1);
    QCOMPARE (recording->opens.load (), 1);
    QCOMPARE (next.reads, 0);
    QCOMPARE (errors.size (), failClose ? 2 : 0);
    if (failClose)
      {
        auto const original = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
        auto const replacement = qvariant_cast<TxEvidence::TxOutputError> (errors[1][0]);
        QVERIFY (original.context == playbackContext (1));
        QVERIFY (replacement.context == playbackContext (2));
        QVERIFY (replacement.error == TxEvidence::TxBackendError::Open);
        QVERIFY (replacement.message.contains (QStringLiteral ("injected close failure")));
      }
  }

  void sessionChangeRejectsQueuedReplacement_data ()
  {
    QTest::addColumn<bool> ("clearSession");
    QTest::newRow ("replace session") << false;
    QTest::newRow ("clear session") << true;
  }

  void sessionChangeRejectsQueuedReplacement ()
  {
    QFETCH (bool, clearSession);
    auto original = std::make_shared<Recording> ();
    original->hold_close = true;
    auto nextRecording = std::make_shared<Recording> ();
    auto nextSession = clearSession ? nullptr : session (nextRecording);
    HamlibAudioOutput output;
    output.setSession (session (original));
    FiniteSource first {QByteArray (1920, 'f')};
    FiniteSource queued {QByteArray (1920, 'q')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    connect (&output, &AudioOutputSink::audioOutputActive, this, [&] {
      if (output.context_ != playbackContext (1)) return;
      output.restart (&queued, playbackContext (2));
      QVERIFY (output.state_ == HamlibAudioOutput::State::Closing);
      output.setSession (nextSession);
    });
    output.restart (&first, playbackContext (1));
    QTRY_COMPARE_WITH_TIMEOUT (original->closes.load (), 1, 1000);
    QCOMPARE (errors.size (), 1);
    auto const fault = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (fault.context == playbackContext (2));
    QVERIFY (fault.error == TxEvidence::TxBackendError::Open);
    {
      std::lock_guard<std::mutex> lock {original->mutex};
      original->hold_close = false;
      original->close_condition.notify_all ();
    }
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QCOMPARE (errors.size (), 1);
    QCOMPARE (queued.reads, 0);
    QVERIFY (output.session_ == nextSession);
    QVERIFY (output.isIdle ());
  }

  void preCloseFailureAllowsCleanCloseReplacement_data ()
  {
    QTest::addColumn<bool> ("backendWriteFailure");
    QTest::newRow ("sink timeout before close") << false;
    QTest::newRow ("backend write error queued during close") << true;
  }

  void preCloseFailureAllowsCleanCloseReplacement ()
  {
    QFETCH (bool, backendWriteFailure);
    auto recording = std::make_shared<Recording> ();
    recording->hold_close = true;
    recording->reject = backendWriteFailure;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource first {QByteArray (19200, 'f')};
    FiniteSource next {QByteArray (1920, 'n')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    if (!backendWriteFailure)
      {
        connect (&output, &AudioOutputSink::audioOutputActive, this, [&output, &next] {
          if (output.context_ != playbackContext (1)) return;
          output.fail (QStringLiteral ("injected pre-close failure"));
          QVERIFY (output.state_ == HamlibAudioOutput::State::Closing);
          output.restart (&next, playbackContext (2));
        });
      }
    output.restart (&first, playbackContext (1));
    QTRY_COMPARE_WITH_TIMEOUT (recording->closes.load (), 1, 1000);
    QVERIFY (!recording->close_returned);
    if (backendWriteFailure)
      {
        recording->reject = false;
        output.restart (&next, playbackContext (2));
        QVERIFY (output.state_ == HamlibAudioOutput::State::Closing);
      }
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->hold_close = false;
      recording->close_condition.notify_all ();
    }
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 2000);
    QCOMPARE (errors.size (), 1);
    auto const original = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (original.context == playbackContext (1));
    QVERIFY (original.message.contains (backendWriteFailure
      ? QStringLiteral ("injected link failure")
      : QStringLiteral ("injected pre-close failure")));
    QCOMPARE (recording->opens.load (), 2);
    QCOMPARE (recording->bytes (), QByteArray (1920, 'n'));
    QVERIFY (output.isIdle ());
  }

  void pendingSessionChangeSurvivesCloseFailure_data ()
  {
    QTest::addColumn<bool> ("clearSession");
    QTest::newRow ("replace session") << false;
    QTest::newRow ("clear session") << true;
  }

  void pendingSessionChangeSurvivesCloseFailure ()
  {
    QFETCH (bool, clearSession);
    auto original = std::make_shared<Recording> ();
    original->hold_close = true;
    original->fail_close = true;
    auto shared = session (original);
    auto replacement = std::make_shared<Recording> ();
    auto nextSession = clearSession ? nullptr : session (replacement);
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource first {QByteArray (1920, 'f')};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    connect (&output, &AudioOutputSink::audioOutputActive, this,
      [&] { output.setSession (nextSession); });
    output.restart (&first, playbackContext (1));
    QTRY_COMPARE_WITH_TIMEOUT (original->closes.load (), 1, 1000);
    QVERIFY (!original->close_returned);
    QVERIFY (output.session_ == shared);
    QCOMPARE (first.reads, 0);
    {
      std::lock_guard<std::mutex> lock {original->mutex};
      original->hold_close = false;
      original->close_condition.notify_all ();
    }
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QCOMPARE (errors.size (), 1);
    QVERIFY (output.session_ == nextSession);
    QVERIFY (!output.session_change_pending_);
    QVERIFY (output.isIdle ());
    QVERIFY (qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]).context
             == playbackContext (1));
    QCOMPARE (original->bytes (), QByteArray {});
    QCOMPARE (replacement->bytes (), QByteArray {});
  }

  void closeFailureReachesSinkBeforeIdle_data ()
  {
    QTest::addColumn<bool> ("halt");
    QTest::newRow ("finite completion") << false;
    QTest::newRow ("immediate Halt") << true;
  }

  void closeFailureReachesSinkBeforeIdle ()
  {
    QFETCH (bool, halt);
    auto recording = std::make_shared<Recording> ();
    recording->fail_close = true;
    recording->stalled = halt;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource source {QByteArray (1920, 'f')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy snapshots {&output, &AudioOutputSink::rawTxPlayoutSnapshot};
    QStringList events;
    connect (&output, &AudioOutputSink::error, this, [&] {events << "error";});
    connect (&output, &AudioOutputSink::audioOutputIdle, this, [&] {events << "idle";});
    output.restart (&source, playbackContext ());
    if (halt)
      {
        QTRY_VERIFY_WITH_TIMEOUT (source.reads > 0, 1000);
        output.reset ();
      }
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 1000);
    QCoreApplication::processEvents ();
    QCOMPARE (errors.size (), 1);
    QCOMPARE (events, (QStringList {"error", "idle"}));
    auto const fault = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (fault.context == playbackContext ());
    QCOMPARE (fault.message, QStringLiteral ("injected close failure"));
    QVERIFY (fault.error == TxEvidence::TxBackendError::Io);
    QVERIFY (output.state_ == HamlibAudioOutput::State::Failed);
    QCOMPARE (recording->closes.load (), 1);
    QCOMPARE (recording->bytes ().size (), halt ? 0 : 1920);
    for (auto const& event : snapshots)
      {
        auto const snapshot = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (event[0]);
        if (snapshot.context == playbackContext ())
          QVERIFY (snapshot.state != TxEvidence::TxBackendState::Idle);
      }
  }

  void closeErrorObserverReplacementSurvivesOuterReset_data ()
  {
    QTest::addColumn<bool> ("replaceSession");
    QTest::newRow ("restart") << false;
    QTest::newRow ("setSession") << true;
  }

  void closeErrorObserverReplacementSurvivesOuterReset ()
  {
    QFETCH (bool, replaceSession);
    auto recording = std::make_shared<Recording> ();
    recording->fail_close = true;
    auto shared = session (recording);
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource failed {QByteArray (19200, 'f')};
    FiniteSource displaced {QByteArray (1920, 'd')};
    FiniteSource replacement {QByteArray (1920, 'r')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    connect (&output, &AudioOutputSink::error, this, [&] {
      recording->fail_close = false;
      output.restart (&replacement, playbackContext (3));
    });
    bool resetAttempted {false};
    connect (&output, &AudioOutputSink::audioOutputActive, this, [&] {
      if (resetAttempted) return;
      resetAttempted = true;
      if (replaceSession) output.setSession (session (std::make_shared<Recording> ()));
      else output.restart (&displaced, playbackContext (2));
    });
    output.restart (&failed, playbackContext (1));
    QTRY_VERIFY_WITH_TIMEOUT (resetAttempted, 1000);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QCOMPARE (errors.size (), 1);
    QCOMPARE (failed.reads, 0);
    QCOMPARE (displaced.reads, 0);
    QVERIFY (output.session_ == shared);
    QVERIFY (output.context_ == playbackContext (3));
    QCOMPARE (recording->bytes (), QByteArray (1920, 'r'));
    QVERIFY (qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]).context
             == playbackContext (1));
  }

  void closeErrorObserverMayDeleteSinkDuringReset ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->fail_close = true;
    QPointer<HamlibAudioOutput> output {new HamlibAudioOutput};
    output->setSession (session (recording));
    FiniteSource source {QByteArray (1920, 'f')};
    connect (output, &AudioOutputSink::error, this, [&] {delete output.data ();});
    connect (output, &AudioOutputSink::audioOutputActive, this, [&] {output->reset ();});
    output->restart (&source, playbackContext ());
    QTRY_VERIFY (!output);
    QCOMPARE (recording->closes.load (), 1);
    QCOMPARE (source.reads, 0);
    QCoreApplication::processEvents ();
  }

  void failedSnapshotObserverCannotHideCloseError ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->fail_close = true;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource first {QByteArray (1920, 'f')};
    FiniteSource next {QByteArray (1920, 'n')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    bool restarted = false;
    connect (&output, &AudioOutputSink::rawTxPlayoutSnapshot, this,
      [&] (TxEvidence::TxRawPlayoutSnapshot const& snapshot) {
        if (restarted || snapshot.error == TxEvidence::TxBackendError::None) return;
        restarted = true;
        recording->fail_close = false;
        output.restart (&next, playbackContext (2));
      });
    output.restart (&first, playbackContext (1));
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 2000);
    QCOMPARE (errors.size (), 1);
    auto const fault = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (fault.context == playbackContext (1));
    QCOMPARE (fault.message, QStringLiteral ("injected close failure"));
    QCOMPARE (recording->bytes (), QByteArray (1920, 'f') + QByteArray (1920, 'n'));
  }

  void detachedSessionDuringTailFailsImmediately ()
  {
    auto recording = std::make_shared<Recording> ();
    auto shared = session (recording);
    HamlibAudioOutput output;
    output.setSession (shared);
    FiniteSource source {QByteArray (1920, 't')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Tail, 1000);
    shared->closeAudioTx (output.generation_);
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 1000);
    QVERIFY (output.state_ == HamlibAudioOutput::State::Failed);
    QCOMPARE (output.unplayedBufferBytes (), 0);
  }

  void backpressureBoundsSourceConsumptionAndFails ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->stalled = true;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource source {QByteArray (1920 * 100, 's')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 3000);
    QVERIFY (source.reads <= 7);
    QVERIFY (recording->bytes ().isEmpty ());
    QCOMPARE (output.unplayedBufferBytes (), 0);
  }

  void missedDeadlineAbortsInsteadOfReadingCatchupBlocks ()
  {
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource source {QByteArray (1920 * 100, 'd')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (source.reads > 0, 1000);
    auto const reads = source.reads;
    output.next_block_ns_ = output.clock_.nsecsElapsed () - 41000000;
    output.pump ();
    QTRY_COMPARE (errors.size (), 1);
    QCOMPARE (source.reads, reads);
    QCOMPARE (output.unplayedBufferBytes (), 0);
  }

  void linkFailureAbortsWithoutDraining ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->reject = true;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource source {QByteArray (1920 * 10, 'f')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy snapshots {&output, &AudioOutputSink::rawTxPlayoutSnapshot};
    QStringList terminalEvents;
    connect (&output, &AudioOutputSink::error, this,
             [&] {terminalEvents << "error";});
    connect (&output, &AudioOutputSink::audioOutputIdle, this,
             [&] {terminalEvents << "idle";});
    output.restart (&source, playbackContext ());
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 1000);
    QCOMPARE (recording->drains.load (), 0);
    auto const fault = qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]);
    QVERIFY (fault.context == playbackContext ());
    QVERIFY (fault.error == TxEvidence::TxBackendError::Io);
    QVERIFY (fault.message.contains ("injected link failure"));
    QCOMPARE (output.unplayedBufferBytes (), 0);
    QCOMPARE (terminalEvents, (QStringList {"error", "idle"}));
    output.reset ();
    auto const terminal = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (
      snapshots.last ()[0]);
    QVERIFY (!terminal.available);
    QVERIFY (terminal.tier == TxEvidence::TxPlayoutTier::Unavailable);
    QVERIFY (terminal.state == TxEvidence::TxBackendState::Unavailable);
    QVERIFY (terminal.error == TxEvidence::TxBackendError::Io);
    QVERIFY (terminal.context == playbackContext ());
    QCOMPARE (terminal.processed_usecs, qint64 (-1));
    for (auto const& event : snapshots)
      {
        auto const snapshot = qvariant_cast<TxEvidence::TxRawPlayoutSnapshot> (event[0]);
        if (snapshot.backend_start_sequence == terminal.backend_start_sequence)
          QVERIFY (snapshot.state != TxEvidence::TxBackendState::Idle);
      }
  }

  void errorObserverCanStartReplacementWithoutStaleIdle ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->reject = true;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    FiniteSource failed {QByteArray (1920 * 10, 'f')};
    FiniteSource replacement {QByteArray (1920, 'r')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    connect (&output, &AudioOutputSink::error, this, [&] {
      recording->reject = false;
      output.restart (&replacement, playbackContext (2));
    });
    output.restart (&failed, playbackContext ());
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 1000);
    QVERIFY (qvariant_cast<TxEvidence::TxOutputError> (errors[0][0]).context
             == playbackContext (1));
    QCOMPARE (idle.size (), 0);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QCOMPARE (recording->bytes (), QByteArray (1920, 'r'));
    QVERIFY (output.state_ == HamlibAudioOutput::State::Stopped);
  }

  void modulatorFailureReportsErrorBeforeIdle ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->reject = true;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    Modulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.tuning = true;
    QStringList terminalEvents;
    connect (&output, &AudioOutputSink::error, this,
             [&] {terminalEvents << "error";});
    connect (&modulator, &Modulator::stateChanged, this,
             [&] (Modulator::ModulatorState state) {
               if (state == Modulator::Idle) terminalEvents << "idle";
             });
    modulator.start (request, &output);
    QTRY_VERIFY_WITH_TIMEOUT (!modulator.isActive (), 1000);
    QCOMPARE (terminalEvents, (QStringList {"error", "idle"}));
    QVERIFY (!modulator.isOpen ());
  }

  void replacedSessionCannotDeliverQueuedFailure ()
  {
    auto oldRecording = std::make_shared<Recording> ();
    auto oldSession = session (oldRecording);
    auto freshRecording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (oldSession);
    FiniteSource oldSource {QByteArray (1920 * 10, 'o')};
    output.restart (&oldSource, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (oldSource.reads > 0, 1000);
    auto const oldGeneration = output.generation_;
    output.setSession (session (freshRecording));
    FiniteSource freshSource {QByteArray (1920, 'r')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&freshSource, playbackContext ());
    QTRY_VERIFY_WITH_TIMEOUT (output.session_ != oldSession, 1000);
    Q_EMIT oldSession->audioTxError (oldGeneration, "queued old-session failure");
    QTRY_VERIFY_WITH_TIMEOUT (output.state_ == HamlibAudioOutput::State::Stopped, 2000);
    QCOMPARE (errors.size (), 0);
    QCOMPARE (freshRecording->bytes (), QByteArray (1920, 'r'));
  }

  void tuneAttenuationRemainsStableAcrossPartialWrites ()
  {
    constexpr int blockBytes = 1920;
    constexpr int transitionBlocks = 10;
    auto recording = std::make_shared<Recording> ();
    recording->partial_bytes = 126;
    HamlibAudioOutput output;
    DeliveryEvidence delivery {recording, output};
    output.setSession (session (recording));
    output.setAttenuation (6);
    Modulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.tuning = true;
    request.frequency_hz = 1500;
    QSignalSpy errors {&output, &AudioOutputSink::error};
    QSignalSpy active {&output, &AudioOutputSink::audioOutputActive};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    modulator.start (request, &output);

    QString diagnostic;
    auto checkWindow = [&] (QString const& stage, int first, int count, int peak,
                            int transitionPeak = 0) {
      auto const pcm = recording->bytes ();
      double minimumRms = 32768., maximumRms = 0.;
      for (int block = first; block < first + count; ++block)
        {
          int actualPeak = 0;
          double sumSquares = 0.;
          for (int byte = block * blockBytes; byte < (block + 1) * blockBytes; byte += 2)
            {
              qint16 sample;
              std::memcpy (&sample, pcm.constData () + byte, sizeof sample);
              actualPeak = std::max (actualPeak, std::abs (int (sample)));
              sumSquares += double (sample) * sample;
            }
          auto const rms = std::sqrt (sumSquares / (blockBytes / 2));
          auto matches = [actualPeak, rms] (int expectedPeak) {
            return std::abs (actualPeak - expectedPeak) <= 1
              && std::abs (rms - expectedPeak / std::sqrt (2.)) <= 2.;
          };
          if (!matches (peak) && !(transitionPeak && block - first < transitionBlocks
                                  && matches (transitionPeak)))
            {
              diagnostic = QStringLiteral ("%1 block %2: peak=%3 RMS=%4, expected peak=%5")
                .arg (stage).arg (block).arg (actualPeak).arg (rms).arg (peak)
                + QLatin1Char (' ') + delivery.describe (stage, (first + count) * blockBytes);
              return false;
            }
          if (!transitionPeak || block - first >= transitionBlocks)
            {
              minimumRms = std::min (minimumRms, rms);
              maximumRms = std::max (maximumRms, rms);
            }
        }
      qInfo ().noquote () << QStringLiteral ("%1: %2 captured 20 ms blocks, peak=%3, steady RMS=%4..%5")
        .arg (stage).arg (count).arg (peak).arg (minimumRms).arg (maximumRms);
      return true;
    };
    auto nextWholeBlock = [&] {
      return (recording->bytes ().size () + blockBytes - 1) / blockBytes;
    };

    QTRY_VERIFY2_WITH_TIMEOUT (recording->bytes ().size () >= 10 * blockBytes,
      qPrintable (delivery.describe (QStringLiteral ("initial 6 dB"), 10 * blockBytes)), 1500);
    QVERIFY2 (checkWindow (QStringLiteral ("initial 6 dB"), 0, 10, 16422), qPrintable (diagnostic));
    auto const lower = nextWholeBlock ();
    output.setAttenuation (20);
    QTRY_VERIFY2_WITH_TIMEOUT (recording->bytes ().size () >= (lower + 80) * blockBytes,
      qPrintable (delivery.describe (QStringLiteral ("lower 20 dB"), (lower + 80) * blockBytes)), 2500);
    QVERIFY2 (checkWindow (QStringLiteral ("lower 20 dB"), lower, 80, 3277, 16422), qPrintable (diagnostic));
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      auto const sustained = recording->block_starts.at (lower + 79)
        - recording->block_starts.at (lower + transitionBlocks);
      QVERIFY (sustained >= std::chrono::milliseconds {1200});
    }
    auto const restored = nextWholeBlock ();
    output.setAttenuation (6);
    QTRY_VERIFY2_WITH_TIMEOUT (recording->bytes ().size () >= (restored + 40) * blockBytes,
      qPrintable (delivery.describe (QStringLiteral ("restored 6 dB"), (restored + 40) * blockBytes)), 1500);
    QVERIFY2 (checkWindow (QStringLiteral ("restored 6 dB"), restored, 40, 16422, 3277), qPrintable (diagnostic));
    auto const reset = nextWholeBlock ();
    output.resetAttenuation ();
    QTRY_VERIFY2_WITH_TIMEOUT (recording->bytes ().size () >= (reset + 40) * blockBytes,
      qPrintable (delivery.describe (QStringLiteral ("reset 0 dB"), (reset + 40) * blockBytes)), 1500);
    QVERIFY2 (checkWindow (QStringLiteral ("reset 0 dB"), reset, 40, 32767, 16422), qPrintable (diagnostic));
    QCOMPARE (active.size (), 1);
    QCOMPARE (recording->closes.load (), 0);
    QCOMPARE (errors.size (), 0);
    modulator.tune (false);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QCOMPARE (recording->drains.load (), 0);
  }

  void tuneOffAbortsImmediatelyWithoutDrain ()
  {
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    Modulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.mode = "FT8";
    request.symbols_length = 79;
    request.frames_per_symbol = 1920;
    request.frequency_hz = 1500;
    request.channel = AudioDevice::Mono;
    request.tr_period_s = 15;
    request.tuning = true;
    request.synchronize = false;
    request.snr_db = 0;
    modulator.start (request, &output);
    QTRY_VERIFY_WITH_TIMEOUT (!recording->bytes ().isEmpty (), 1000);
    modulator.tune (false);
    QVERIFY (!modulator.isActive ());
    QCOMPARE (output.unplayedBufferBytes (), 0);
    QCOMPARE (recording->drains.load (), 0);
    QTRY_COMPARE (recording->closes.load (), 1);
  }

  void modulatorRestartDuringCloseDoesNotReceiveStaleIdle ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->hold_close = true;
    HamlibAudioOutput output;
    auto shared = session (recording);
    output.setSession (shared);
    Modulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.tuning = true;
    request.frequency_hz = 1500;
    QSignalSpy active {&output, &AudioOutputSink::audioOutputActive};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    modulator.start (request, &output);
    QTRY_COMPARE (active.size (), 1);
    shared->setTransmitting (true);
    modulator.tune (false);
    QTRY_COMPARE (recording->closes.load (), 1);
    QVERIFY (!recording->close_returned);
    {
      std::lock_guard<std::mutex> lock {shared->audio_tx_mutex_};
      QVERIFY (!shared->audio_tx_close_prefers_unkey_);
    }
    modulator.start (request, &output);
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->hold_close = false;
      recording->close_condition.notify_all ();
    }
    QTRY_COMPARE_WITH_TIMEOUT (active.size (), 2, 1000);
    QVERIFY (shared->isTransmitting ());
    QVERIFY (modulator.isActive ());
    QVERIFY (modulator.isOpen ());
    QCOMPARE (idle.size (), 0);
    QCOMPARE (errors.size (), 0);
    shared->setTransmitting (false);
    modulator.tune (false);
    QTRY_COMPARE (idle.size (), 1);
    QCOMPARE (recording->drains.load (), 0);
  }

  void modulatorQuickStopWithHeldCloseAllowsReplacement ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->hold_close = true;
    SoundOutputRouter router;
    router.hamlib ()->setSession (session (recording));
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    Modulator modulator {48000, 15};
    TxEvidence::TxRequest first;
    first.session_id = TxEvidence::TxSessionId {1};
    first.generation = TxEvidence::TxGeneration {1};
    first.mode = QStringLiteral ("FT8");
    first.symbols_length = 79;
    first.frames_per_symbol = 1920;
    first.frequency_hz = 1500;
    first.tr_period_s = 15;
    first.synchronize = false;
    TxEvidence::TxRequest replacement = first;
    replacement.session_id = TxEvidence::TxSessionId {2};
    replacement.generation = TxEvidence::TxGeneration {2};
    replacement.tuning = true;
    QSignalSpy active {&router, &AudioOutputSink::audioOutputActive};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&router, &AudioOutputSink::error};
    modulator.start (first, &router);
    QTRY_COMPARE_WITH_TIMEOUT (active.size (), 1, 1000);
    QVERIFY (modulator.isActive ());
    // Abnormal Hamlib stop uses quick close plus sink reset while backend close is still pending.
    modulator.stop (true);
    router.reset ();
    QVERIFY (!modulator.isActive ());
    QTRY_COMPARE_WITH_TIMEOUT (recording->closes.load (), 1, 1000);
    QVERIFY (!recording->close_returned);
    QSignalSpy busy {&router, &SoundOutputRouter::networkTxPreparationBusy};
    QSignalSpy failure {&router, &SoundOutputRouter::networkTxPreparationFailed};
    QSignalSpy closed {&router, &SoundOutputRouter::networkTxPreparationClosed};
    router.prepareNetworkTx (99);
    QCOMPARE (busy.size (), 1);
    QCOMPARE (busy.first ().first ().toLongLong (), 99);
    QCOMPARE (closed.size (), 1);
    QCOMPARE (closed.first ().first ().toLongLong (), 99);
    QVERIFY (failure.isEmpty ());
    modulator.start (replacement, &router);
    QVERIFY (modulator.isActive ());
    {
      std::lock_guard<std::mutex> lock {recording->mutex};
      recording->hold_close = false;
      recording->close_condition.notify_all ();
    }
    QTRY_COMPARE_WITH_TIMEOUT (active.size (), 2, 1000);
    QVERIFY (modulator.isActive ());
    QVERIFY (modulator.isOpen ());
    QCOMPARE (idle.size (), 0);
    QCOMPARE (errors.size (), 0);
    modulator.stop (true);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QCOMPARE (recording->drains.load (), 0);
  }

  void modulatorDefersIdleUntilNetworkTailCompletes ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->permit_drain = false;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    Modulator modulator {48000, 3};
    TxEvidence::TxRequest request;
    request.mode = "JTTY";
    request.symbols_length = 1;
    request.frames_per_symbol = 240;
    request.frequency_hz = 1500;
    request.channel = AudioDevice::Mono;
    request.tr_period_s = 3;
    request.synchronize = false;
    request.snr_db = 0;
    modulator.start (request, &output);
    QTRY_VERIFY_WITH_TIMEOUT (recording->drains.load () > 0, 1000);
    QVERIFY (modulator.isActive ());
    recording->permit_drain = true;
    QTRY_VERIFY_WITH_TIMEOUT (!modulator.isActive (), 1000);
  }

  void networkPreparationAdvancesScheduledWaveform ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = 80;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    Modulator modulator {48000, 3};
    TxEvidence::TxRequest request;
    request.mode = "FT4";
    request.fast_mode = true;
    request.tr_period_s = 3;
    request.synchronize = false;
    request.tone_spacing = 0;
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    modulator.start (request, &output);
    QCOMPARE (committed.size (), 0);
    QTRY_COMPARE_WITH_TIMEOUT (committed.size (), 1, 1000);
    auto const snapshot = qvariant_cast<TxEvidence::TxStartSnapshot> (committed[0][0]);
    QVERIFY (snapshot.target_known);
    QVERIFY (snapshot.committed_end_sample <= 120000 - 3840);
    QVERIFY (snapshot.committed_end_sample > 0);
    modulator.stop (true);
  }

  void preparedStreamPreservesSampleZero_data ()
  {
    QTest::addColumn<int> ("openDelayMs");
    QTest::addColumn<int> ("leadMs");
    QTest::newRow ("unbuffered") << 0 << 0;
    QTest::newRow ("100 ms open") << 100 << 100;
    QTest::newRow ("500 ms open") << 500 << 200;
  }

  void preparedStreamPreservesSampleZero ()
  {
    QFETCH (int, openDelayMs);
    QFETCH (int, leadMs);
    ScopedLead setting {QByteArray::number (leadMs)};
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = openDelayMs;
    SoundOutputRouter router;
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    auto * output = router.hamlib ();
    output->setSession (session (recording));
    CountingModulator modulator {48000, 15};
    QSignalSpy prepared {&router, &SoundOutputRouter::networkTxPrepared};
    QSignalSpy active {&router, &AudioOutputSink::audioOutputActive};
    QSignalSpy errors {&router, &AudioOutputSink::error};
    QSignalSpy evidence {&router, &AudioOutputSink::rawTxPlayoutSnapshot};
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};

    router.prepareNetworkTx (42);
    QTRY_COMPARE_WITH_TIMEOUT (prepared.size (), 1, 5000);
    QCOMPARE (prepared.first ().first ().toLongLong (), 42);
    QVERIFY (router.hasPreparedNetworkTx (42));
    QVERIFY (!output->timer_->isActive ());
    QVERIFY (output->tx_epoch_ == NetworkAudioTxTiming::Clock::time_point {});
    QCOMPARE (router.unplayedBufferBytes (), 0);
    QVERIFY (active.isEmpty () && evidence.isEmpty () && committed.isEmpty ());
    QVERIFY (recording->bytes ().isEmpty ());
    QCOMPARE (recording->opens.load (), 1);
    QCOMPARE (recording->lead_ms.load (), leadMs);
    QCOMPARE (modulator.reads, 0);

    TxEvidence::TxRequest request;
    request.network_preparation_id = 42;
    request.symbols_length = 1;
    request.frames_per_symbol = 240;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () + 300;
    request.scheduled_latest_start_ms = request.scheduled_audio_start_ms + 10750;
    std::fill_n (foxcom_.wave, 961, 0.5f);
    foxcom_.wave[0] = 0.25f;
    modulator.start (request, &router);
    QCOMPARE (active.size (), 1);
    QCOMPARE (committed.size (), 1);
    QVERIFY (!router.hasPreparedNetworkTx (42));
    router.cancelNetworkTx (42);
    QTRY_VERIFY_WITH_TIMEOUT (recording->firstNonzeroUtcMs () >= 0, 5000);
    auto const bytes = recording->bytes ();
    auto const first = bytes.constData ();
    auto const snapshot = qvariant_cast<TxEvidence::TxStartSnapshot> (committed.first ().first ());
    auto const prefix = snapshot.committed_end_sample - 960;
    QVERIFY (prefix > 0 && prefix * 2 + 2 <= bytes.size ());
    QVERIFY (std::all_of (first, first + prefix * 2, [] (char b) {return b == 0;}));
    qint16 marker;
    std::memcpy (&marker, first + prefix * 2, sizeof marker);
    QCOMPARE (marker, qint16 {8192});
    modulator.stop (true);
    QTRY_VERIFY_WITH_TIMEOUT (router.isIdle (), 5000);
    QCOMPARE (recording->opens.load (), 1);
    QCOMPARE (recording->closes.load (), 1);
    QVERIFY (errors.isEmpty ());
  }

  void cancelledPreparationCannotActivateItsReplacement ()
  {
    auto recording = std::make_shared<Recording> ();
    auto shared = session (recording);
    SoundOutputRouter router;
    router.hamlib ()->setSession (shared);
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    QSignalSpy closed {&router, &SoundOutputRouter::networkTxPreparationClosed};
    QSignalSpy ready {&router, &SoundOutputRouter::networkTxPrepared};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    QSignalSpy failed {&router, &SoundOutputRouter::networkTxPreparationFailed};
    router.prepareNetworkTx (7);
    auto const obsolete = router.hamlib ()->generation_;
    router.cancelNetworkTx (7);
    QTRY_COMPARE_WITH_TIMEOUT (closed.size (), 1, 5000);
    QCOMPARE (closed.first ().first ().toLongLong (), 7);
    QVERIFY (ready.isEmpty () && failed.isEmpty () && idle.isEmpty ());
    router.prepareNetworkTx (8);
    QTRY_COMPARE_WITH_TIMEOUT (ready.size (), 1, 5000);

    Q_EMIT shared->audioTxOpened (obsolete, 48000, 1, 0, {});
    Q_EMIT shared->audioTxClosed (obsolete);
    QCoreApplication::sendPostedEvents (router.hamlib (), QEvent::MetaCall);
    CountingModulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.network_preparation_id = 7;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch ();
    request.scheduled_latest_start_ms = request.scheduled_audio_start_ms + 10750;
    QSignalSpy rejected {&modulator, &Modulator::startFailed};
    modulator.start (request, &router);
    QCOMPARE (rejected.size (), 1);
    QVERIFY (router.hasPreparedNetworkTx (8));
    QCOMPARE (ready.size (), 1);
    QCOMPARE (closed.size (), 1);
    QVERIFY (!modulator.isActive ());
    request.network_preparation_id = 8;
    request.scheduled_audio_start_ms -= 20000;
    request.scheduled_latest_start_ms -= 20000;
    QSignalSpy deferred {&modulator, &Modulator::startDeferred};
    modulator.start (request, &router);
    QCOMPARE (deferred.size (), 1);
    QTRY_COMPARE_WITH_TIMEOUT (closed.size (), 2, 5000);
    QCOMPARE (closed.last ().first ().toLongLong (), 8);
    QVERIFY (recording->bytes ().isEmpty ());
    QVERIFY (idle.isEmpty () && failed.isEmpty ());
    QCOMPARE (modulator.reads, 0);
  }

  void playbackQueuedBehindPreparationUsesReplacementSession ()
  {
    auto original = std::make_shared<Recording> ();
    auto replacement = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (original));
    QSignalSpy closed {&output, &HamlibAudioOutput::networkTxPreparationClosed};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.prepareNetworkTx (11);
    QTRY_VERIFY_WITH_TIMEOUT (output.hasPreparedNetworkTx (11), 5000);
    output.setSession (session (replacement));
    FiniteSource source {QByteArray (1920, 'n')};
    output.restart (&source, playbackContext ());
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 5000);
    QCOMPARE (closed.size (), 1);
    QVERIFY (original->close_returned);
    QVERIFY (original->bytes ().isEmpty ());
    QCOMPARE (replacement->bytes (), QByteArray (1920, 'n'));
    QVERIFY (replacement->close_returned);
    QVERIFY (errors.isEmpty ());
  }

  void preparedStreamLossReportsOnlyItsOwnAttempt_data ()
  {
    QTest::addColumn<QString> ("cause");
    for (auto cause : {"route", "session", "close"}) QTest::newRow (cause) << QString::fromLatin1 (cause);
  }

  void preparedStreamLossReportsOnlyItsOwnAttempt ()
  {
    QFETCH (QString, cause);
    auto recording = std::make_shared<Recording> ();
    SoundOutputRouter router;
    router.selectSink (SoundOutputRouter::Sink::Hamlib);
    router.hamlib ()->setSession (session (recording));
    QSignalSpy failed {&router, &SoundOutputRouter::networkTxPreparationFailed};
    QSignalSpy closed {&router, &SoundOutputRouter::networkTxPreparationClosed};
    QSignalSpy errors {&router, &AudioOutputSink::error};
    QSignalSpy idle {&router, &AudioOutputSink::audioOutputIdle};
    router.prepareNetworkTx (9);
    QTRY_VERIFY_WITH_TIMEOUT (router.hasPreparedNetworkTx (9), 5000);
    if (cause == "route") router.selectSink (SoundOutputRouter::Sink::Device);
    else if (cause == "session") router.hamlib ()->setSession (nullptr);
    else
      {
        recording->fail_close = true;
        router.cancelNetworkTx (9);
      }
    QTRY_COMPARE_WITH_TIMEOUT (closed.size (), 1, 5000);
    QCOMPARE (closed.first ().first ().toLongLong (), 9);
    QCOMPARE (failed.size (), 1);
    QCOMPARE (failed.first ().first ().toLongLong (), 9);
    QVERIFY (recording->close_returned);
    QVERIFY (recording->bytes ().isEmpty ());
    QVERIFY (idle.isEmpty () && errors.isEmpty ());
  }

  void scheduledNetworkPreparationPreservesWaveformPrefix_data ()
  {
    QTest::addColumn<int> ("openDelayMs");
    QTest::newRow ("ready immediately") << 0;
    QTest::newRow ("100 ms preparation") << 100;
    QTest::newRow ("500 ms preparation") << 500;
  }

  void scheduledNetworkPreparationPreservesWaveformPrefix ()
  {
    QFETCH (int, openDelayMs);
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = openDelayMs;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    CountingModulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.symbols_length = 1;
    request.frames_per_symbol = 240;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () + 1000;
    request.scheduled_latest_start_ms = request.scheduled_audio_start_ms + 10750;
    std::fill_n (foxcom_.wave, 961, 0.5f);
    foxcom_.wave[0] = 0.25f;
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    QSignalSpy failed {&modulator, &Modulator::startFailed};
    modulator.start (request, &output);
    QCOMPARE (modulator.reads, 0);
    QTRY_COMPARE_WITH_TIMEOUT (committed.size (), 1, 1000);
    auto const snapshot = qvariant_cast<TxEvidence::TxStartSnapshot> (committed[0][0]);
    QVERIFY (snapshot.target_known);
    QVERIFY (snapshot.committed_end_sample >= 960);
    auto firstSample = [&recording] {
      auto const bytes = recording->bytes ();
      for (int offset = 0; offset + 2 <= bytes.size (); offset += 2)
        {
          qint16 sample;
          std::memcpy (&sample, bytes.constData () + offset, 2);
          if (sample) return int (sample);
        }
      return 0;
    };
    QTRY_COMPARE_WITH_TIMEOUT (firstSample (), 8192, 3500);
    auto const submissionOffset = recording->firstNonzeroUtcMs () - request.scheduled_audio_start_ms;
    qInfo () << "First nonzero backend submission relative to requested UTC (ms):"
             << submissionOffset << "open delay (ms):" << openDelayMs;
    // A submitted 20 ms block can contain samples scheduled later than its first frame.
    QVERIFY (submissionOffset >= -20);
    QVERIFY (submissionOffset <= 100);
    QCOMPARE (failed.size (), 0);
    modulator.stop (true);
  }

  void scheduledNetworkReadinessAfterDeadlineRejectsWithoutReading ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = 2500;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    CountingModulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () + 1500;
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    QSignalSpy failed {&modulator, &Modulator::startFailed};
    modulator.start (request, &output);
    QTRY_COMPARE_WITH_TIMEOUT (failed.size (), 1, 4000);
    QCOMPARE (failed[0][0].toLongLong (), request.session_id.value ());
    QCOMPARE (failed[0][1].toLongLong (), request.generation.value ());
    QVERIFY (failed[0][2].toString ().contains ("deadline"));
    QCOMPARE (committed.size (), 0);
    QCOMPARE (modulator.reads, 0);
    QVERIFY (recording->bytes ().isEmpty ());
    QVERIFY (!modulator.isActive ());
  }

  void permittedLateNetworkStartKeepsOriginalTimeline_data ()
  {
    QTest::addColumn<QString> ("mode");
    QTest::addColumn<int> ("symbols");
    QTest::addColumn<int> ("framesPerSymbol");
    QTest::addColumn<int> ("periodMs");
    QTest::addColumn<int> ("nominalDelayMs");
    QTest::addColumn<bool> ("prepared");
    QTest::newRow ("FT8 late Enable TX") << QStringLiteral ("FT8") << 79 << 1920 << 15000 << 500 << false;
    QTest::newRow ("FT4 late reply") << QStringLiteral ("FT4") << 105 << 576 << 7500 << 300 << false;
    QTest::newRow ("FT8 prepared") << QStringLiteral ("FT8") << 79 << 1920 << 15000 << 500 << true;
    QTest::newRow ("FT4 prepared") << QStringLiteral ("FT4") << 105 << 576 << 7500 << 300 << true;
  }

  void permittedLateNetworkStartKeepsOriginalTimeline ()
  {
    QFETCH (QString, mode);
    QFETCH (int, symbols);
    QFETCH (int, framesPerSymbol);
    QFETCH (int, periodMs);
    QFETCH (int, nominalDelayMs);
    QFETCH (bool, prepared);
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = 100;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    CountingModulator modulator {48000, periodMs / 1000.};
    TxEvidence::TxRequest request;
    request.mode = mode;
    request.symbols_length = symbols;
    request.frames_per_symbol = framesPerSymbol;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () - 1000;
    request.scheduled_latest_start_ms = request.scheduled_audio_start_ms - nominalDelayMs
      + periodMs * 3 / 4;
    auto const endSample = symbols * 4 * framesPerSymbol;
    std::fill_n (foxcom_.wave, endSample + 1, 0.5f);
    std::fill_n (foxcom_.wave, 48000, 0.25f);
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    QSignalSpy failed {&modulator, &Modulator::startFailed};
    QSignalSpy deferred {&modulator, &Modulator::startDeferred};
    auto const requestedAt = QDateTime::currentMSecsSinceEpoch ();
    if (prepared)
      {
        request.network_preparation_id = 42;
        output.prepareNetworkTx (42);
        QTRY_VERIFY_WITH_TIMEOUT (output.hasPreparedNetworkTx (42), 5000);
        QCOMPARE (modulator.reads, 0);
      }
    modulator.start (request, &output);
    if (!prepared) QCOMPARE (modulator.reads, 0);
    QTRY_COMPARE_WITH_TIMEOUT (committed.size (), 1, 1000);
    auto const snapshot = qvariant_cast<TxEvidence::TxStartSnapshot> (committed[0][0]);
    QVERIFY (snapshot.target_known);
    QVERIFY (snapshot.committed_end_sample <= endSample - 48000 - 4800);
    QVERIFY (snapshot.committed_end_sample > 0);
    QTRY_VERIFY_WITH_TIMEOUT (recording->bytes ().size () >= 2, 1000);
    qint16 firstSample;
    auto const bytes = recording->bytes ();
    std::memcpy (&firstSample, bytes.constData (), 2);
    QCOMPARE (firstSample, qint16 {16384});
    auto const submittedAt = recording->firstNonzeroUtcMs ();
    qInfo () << mode << "first nonzero backend submission relative to requested UTC (ms):"
             << submittedAt - request.scheduled_audio_start_ms
             << "request-to-submission (ms):" << submittedAt - requestedAt;
    QVERIFY (submittedAt >= requestedAt + recording->open_delay_ms);
    if (!prepared) QVERIFY (submittedAt <= requestedAt + recording->open_delay_ms + 150);
    QCOMPARE (recording->opens.load (), 1);
    QCOMPARE (failed.size (), 0);
    QCOMPARE (deferred.size (), 0);
    modulator.stop (true);
  }

  void lateNetworkReadinessDefersAfterPermittedWindow ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = 200;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    CountingModulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () - 1000;
    request.scheduled_latest_start_ms = QDateTime::currentMSecsSinceEpoch () + 100;
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    QSignalSpy failed {&modulator, &Modulator::startFailed};
    QSignalSpy deferred {&modulator, &Modulator::startDeferred};
    modulator.start (request, &output);
    QTRY_COMPARE_WITH_TIMEOUT (deferred.size (), 1, 1000);
    QCOMPARE (failed.size (), 0);
    QCOMPARE (committed.size (), 0);
    QCOMPARE (modulator.reads, 0);
    QVERIFY (recording->bytes ().isEmpty ());
    QVERIFY (!modulator.isActive ());
  }

  void deferredStartDoesNotCancelReentrantReplacement ()
  {
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    CountingModulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () - 2000;
    request.scheduled_latest_start_ms = QDateTime::currentMSecsSinceEpoch () - 1000;
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    QSignalSpy deferred {&modulator, &Modulator::startDeferred};
    connect (&modulator, &Modulator::startDeferred, &modulator, [&] {
      auto replacement = request;
      replacement.tuning = true;
      modulator.start (replacement, &output);
    });
    modulator.start (request, &output);
    QCOMPARE (deferred.size (), 1);
    QTRY_VERIFY_WITH_TIMEOUT (!recording->bytes ().isEmpty (), 1000);
    QCOMPARE (committed.size (), 1);
    QVERIFY (modulator.isActive ());
    modulator.stop (true);
  }

  void scheduledStartRejectionDoesNotCancelReentrantReplacement ()
  {
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    CountingModulator modulator {48000, 15};
    TxEvidence::TxRequest request;
    request.scheduled_audio_start_ms = QDateTime::currentMSecsSinceEpoch () - 1000;
    QSignalSpy committed {&modulator, &Modulator::txSourceCommitted};
    QSignalSpy failed {&modulator, &Modulator::startFailed};
    connect (&modulator, &Modulator::startFailed, &modulator, [&] {
      QCOMPARE (modulator.reads, 0);
      QCOMPARE (committed.size (), 0);
      auto replacement = request;
      replacement.tuning = true;
      modulator.start (replacement, &output);
    });
    modulator.start (request, &output);
    QCOMPARE (failed.size (), 1);
    QTRY_VERIFY_WITH_TIMEOUT (!recording->bytes ().isEmpty (), 1000);
    QCOMPARE (committed.size (), 1);
    QVERIFY (modulator.isActive ());
    modulator.stop (true);
  }

  void jttyFinishDrainsAfterItsSilenceGuard ()
  {
    auto recording = std::make_shared<Recording> ();
    HamlibAudioOutput output;
    output.setSession (session (recording));
    TxAudioQueue queue;
    TxAudioQueueEpoch const epoch {1};
    queue.clear (epoch);
    queue.applyPendingReset ();
    QVERIFY (queue.enqueue (QVector<qint16> (960, 1234), epoch).accepted);
    JttyTxStream source {queue};
    TxEvidence::TxRequest request;
    request.mode = "JTTY";
    request.queue_epoch = epoch;
    QSignalSpy drained {&source, &JttyTxStream::drained};
    QSignalSpy idle {&output, &AudioOutputSink::audioOutputIdle};
    source.start (request, &output);
    QTRY_COMPARE_WITH_TIMEOUT (drained.size (), 1, 2000);
    QCOMPARE (idle.size (), 0);
    source.finish ();
    QVERIFY (output.unplayedBufferBytes () > 0);
    QTRY_COMPARE_WITH_TIMEOUT (idle.size (), 1, 1000);
    QVERIFY (recording->drains.load () > 0);
    auto const pcm = recording->bytes ();
    QVERIFY (pcm.size () >= 1920);
    for (int offset = 0; offset < 1920; offset += 2)
      {
        qint16 sample;
        std::memcpy (&sample, pcm.constData () + offset, 2);
        QCOMPARE (sample, qint16 (1234));
      }
  }

  void preparationCannotMissConstrainedStartWindow ()
  {
    auto recording = std::make_shared<Recording> ();
    recording->open_delay_ms = 250;
    HamlibAudioOutput output;
    output.setSession (session (recording));
    Modulator modulator {48000, 3};
    TxEvidence::TxRequest request;
    request.mode = "JTTY";
    request.start_window_open_ms = QDateTime::currentMSecsSinceEpoch ();
    request.start_window_close_ms = request.start_window_open_ms + 100;
    QSignalSpy decided {&modulator, &Modulator::constrainedStartDecided};
    modulator.start (request, &output);
    QTRY_COMPARE_WITH_TIMEOUT (decided.size (), 1, 1000);
    QCOMPARE (decided[0][3].toBool (), false);
    QVERIFY (recording->bytes ().isEmpty ());
    QVERIFY (!modulator.isActive ());
  }
#else
  void disabledStreamingSessionFailsBeforeReadingSource ()
  {
    HamlibAudioOutput output;
    output.setSession (std::make_shared<HamlibStreamSession> ());
    FiniteSource source {QByteArray (1920, 'a')};
    QSignalSpy errors {&output, &AudioOutputSink::error};
    output.restart (&source, playbackContext ());
    QTRY_COMPARE_WITH_TIMEOUT (errors.size (), 1, 1000);
    QCOMPARE (source.reads, 0);
  }
#endif
};

QTEST_GUILESS_MAIN (TestHamlibAudioOutput)
#include "test_hamlib_audio_output.moc"
