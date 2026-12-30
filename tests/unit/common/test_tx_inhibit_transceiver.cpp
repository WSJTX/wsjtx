#include <memory>

#include <QtTest>
#include <QThread>
#include <QTimer>

#include "Transceiver/TransceiverBase.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "Transceiver/TxInhibitTransceiver.hpp"

class FakeInhibitTransceiver final
  : public Transceiver
{
  Q_OBJECT

public:
  FakeInhibitTransceiver ()
    : Transceiver {nullptr, nullptr}
  {
  }

  void set (TransceiverState const& state, unsigned sequence_number) noexcept override
  {
    ++set_calls;
    last_set_thread = QThread::currentThread ();
    last_state = state;
    states.append (state);
    last_sequence_number = sequence_number;
  }

  void start (unsigned sequence_number) noexcept override
  {
    started = true;
    last_sequence_number = sequence_number;
  }

  void stop () noexcept override
  {
    stopped = true;
  }

  void send_update (TransceiverState const& state, unsigned sequence_number)
  {
    Q_EMIT update (state, sequence_number);
  }

  void send_receive_audio (ReceiveAudio audio) { Q_EMIT receiveAudio (audio); }
  void send_mode (ModeStatus const& status, unsigned sequence)
  { Q_EMIT mode_status (status, sequence); }
  void send_antennas (int rx, int tx) { Q_EMIT antennasReported (rx, tx); }
  void send_spectrum (IqSpectrumRow const& row) { Q_EMIT iqSpectrum (row); }

  TransceiverState last_state;
  QVector<TransceiverState> states;
  unsigned last_sequence_number {0};
  bool stopped {false};
  bool started {false};
  int set_calls {0};
  QThread * last_set_thread {nullptr};
};

class RecordingTransceiverBase final
  : public TransceiverBase
{
public:
  explicit RecordingTransceiverBase (logger_type * logger)
    : TransceiverBase {logger, nullptr}
  {
  }

  QStringList operations;
  int tx_commands = 0;
  Frequency keyed_frequency = 0;
  MODE keyed_mode = UNK;
  void report_split (bool on) { update_split (on); }

private:
  MODE vfo_b_mode_ = FM;

  int do_start () override
  {
    update_rx_frequency (144174000);
    update_other_frequency (147040000);
    update_split (true);
    return 0;
  }
  void do_stop () override {}
  void do_frequency (Frequency, MODE, bool) override {}
  void do_tx_frequency (Frequency frequency, MODE mode, bool force) override
  {
    ++tx_commands;
    update_split (frequency != 0);
    if (frequency && !force && !state ().ptt ())
      defer_frequency (RigFrequency::Path::Tx);
    else
      {
        update_other_frequency (frequency);
        if (frequency && mode != UNK) vfo_b_mode_ = mode;
      }
  }
  void do_mode (MODE) override {}

  void do_ptt (bool on) override
  {
    if (on)
      {
        keyed_frequency = state ().split () ? state ().tx_frequency () : state ().frequency ();
        keyed_mode = state ().split () ? vfo_b_mode_ : state ().mode ();
      }
    operations.append (QStringLiteral ("ptt:%1").arg (on));
    update_PTT (on);
  }

  void do_tune (bool on) override
  {
    operations.append (QStringLiteral ("tune:%1").arg (on));
  }
};

class TestTxInhibitTransceiver : public QObject
{
  Q_OBJECT

private:
  Q_SIGNAL void command (QString controller, quint32 ttl, QString station);

  Q_SLOT void forwardsModeStatusWithoutChangingItsSequence ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy statuses {&transceiver, &Transceiver::mode_status};
    fake->send_mode ({Transceiver::CW, Transceiver::ModeStatusKind::Observed}, 17);
    QCOMPARE (statuses.size (), 1);
    auto const status = qvariant_cast<Transceiver::ModeStatus> (statuses.first ().at (0));
    QCOMPARE (status.mode, Transceiver::CW);
    QCOMPARE (status.kind, Transceiver::ModeStatusKind::Observed);
    QCOMPARE (statuses.first ().at (1).toUInt (), 17u);
  }

  Q_SLOT void intermediateUnkeyRetainsOldFrequencyIdentity ()
  {
    using namespace RigFrequency;
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    transceiver.start (1);
    Transceiver::TransceiverState state;
    state.online (true);
    state.mode (Transceiver::DIG_U);
    state.frequency (144200000);
    state.tx_frequency (144201000);
    state.ptt (true);
    state.frequency_request ({4, 1, Path::Rx, state.frequency ()});
    state.frequency_request ({4, 2, Path::Tx, state.tx_frequency ()});
    transceiver.set (state, 2);
    QCOMPARE (fake->states.size (), 2);
    QCOMPARE (fake->states.first ().frequency_request (Path::Tx).id, quint64 (2));
    QVERIFY (!fake->states.first ().ptt ());
    QCOMPARE (fake->states.first ().mode (), Transceiver::UNK);
    QCOMPARE (fake->states.last ().mode (), Transceiver::DIG_U);
    state.ptt (false);
    state.mode (Transceiver::USB);
    state.tx_frequency (144202000);
    state.frequency_request ({4, 3, Path::Tx, state.tx_frequency ()});
    transceiver.set (state, 3);
    QCOMPARE (fake->states.size (), 4);
    auto const unkey = fake->states.at (2);
    auto const final = fake->states.at (3);
    QVERIFY (!unkey.ptt ());
    QCOMPARE (unkey.mode (), Transceiver::UNK);
    QCOMPARE (final.mode (), Transceiver::USB);
    QVERIFY (!unkey.tx_frequency_command ());
    QCOMPARE (unkey.frequency_request (Path::Tx).id, quint64 (2));
    QCOMPARE (unkey.tx_frequency (), Radio::Frequency (144201000));
    QCOMPARE (final.frequency_request (Path::Tx).id, quint64 (3));
    QCOMPARE (final.tx_frequency (), Radio::Frequency (144202000));
  }

  Q_SLOT void forwardsReceiveAudio ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    ReceiveAudio observed;
    connect (&transceiver, &Transceiver::receiveAudio,
             this, [&observed] (ReceiveAudio audio) { observed = std::move (audio); });
    auto block = std::make_shared<ReceiveAudioBlock> ();

    fake->send_receive_audio (block);

    QCOMPARE (observed, ReceiveAudio {block});
  }

  Q_SLOT void forwardsReportedAntennas ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<QPair<int, int>> reports;
    connect (&transceiver, &Transceiver::antennasReported,
             this, [&reports] (int rx, int tx) { reports.append ({rx, tx}); });

    fake->send_antennas (2, 3);

    QCOMPARE (reports.size (), 1);
    QCOMPARE (reports.first ().first, 2);
    QCOMPARE (reports.first ().second, 3);
  }

  Q_SLOT void forwardsIqSpectrumRows ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<IqSpectrumRow> rows;
    connect (&transceiver, &Transceiver::iqSpectrum,
             this, [&rows] (IqSpectrumRow const& row) { rows.append (row); });
    IqSpectrumRow row;
    row.centre_hz = 3572000.0;
    row.bin_hz = 23.4375;
    row.db = {-90.0f, -60.0f, -30.0f};

    fake->send_spectrum (row);

    QCOMPARE (rows.size (), 1);
    QCOMPARE (rows.first ().centre_hz, 3572000.0);
    QCOMPARE (rows.first ().bin_hz, 23.4375);
    QCOMPARE (rows.first ().db, row.db);
  }

  Q_SLOT void holdFiltersPttAndTuneWithoutChangingReportedRigState ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    QSignalSpy updates {&transceiver, &Transceiver::update};
    transceiver.start (10);
    QVERIFY (!status.isEmpty ());

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    requested.tune (true);
    transceiver.set (requested, 11);
    QVERIFY (fake->last_state.ptt ());
    QVERIFY (fake->last_state.tune ());

    transceiver.tx_inhibit_command (QStringLiteral ("W1AW"), 600, QStringLiteral ("W1AW"));
    QTRY_VERIFY (!fake->last_state.ptt ());
    QVERIFY (!fake->last_state.tune ());

    Transceiver::TransceiverState physical;
    physical.online (true);
    physical.ptt (false);
    physical.tune (false);
    fake->send_update (physical, 11);
    QCOMPARE (updates.size (), 1);
    auto const reported = qvariant_cast<Transceiver::TransceiverState> (updates.takeFirst ().at (0));
    QVERIFY (!reported.ptt ());
    QVERIFY (!reported.tune ());
  }

  Q_SLOT void pttAndTuneTransitionsReachTransceiverBaseInSafeOrder ()
  {
    Transceiver::logger_type logger;
    auto * recorder = new RecordingTransceiverBase {&logger};
    TxInhibitTransceiver transceiver {
      &logger, std::unique_ptr<Transceiver> {recorder}};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (12);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    requested.tune (true);
    transceiver.set (requested, 13);
    QCOMPARE (recorder->operations.mid (recorder->operations.size () - 2),
              QStringList ({QStringLiteral ("tune:1"), QStringLiteral ("ptt:1")}));

    transceiver.tx_inhibit_command (QStringLiteral ("W1AW"), 600, QStringLiteral ("W1AW"));
    QTRY_COMPARE (recorder->operations.mid (recorder->operations.size () - 2),
                  QStringList ({QStringLiteral ("ptt:0"), QStringLiteral ("tune:0")}));

    transceiver.tx_inhibit_command (QStringLiteral ("W1AW"), 0, QStringLiteral ("W1AW"));
    QTRY_COMPARE (recorder->operations.mid (recorder->operations.size () - 2),
                  QStringList ({QStringLiteral ("tune:1"), QStringLiteral ("ptt:1")}));
  }

  Q_SLOT void partialSplitRestoreReachesOnlyPhysicalKeyDown ()
  {
    auto * rig = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {rig}};
    transceiver.start (1);
    transceiver.tx_inhibit_command ("controller", 10000, {});
    Transceiver::TransceiverState state;
    state.online (true);
    state.ptt (true);
    state.tx_frequency_command (false);
    state.restore_partial_split (true);
    transceiver.set (state, 2);
    state.restore_partial_split (false);
    state.txvolume (0.5);
    state.tx_frequency (147040000);
    state.split (true);
    transceiver.set (state, 3);
    for (auto const& command : rig->states)
      {
        QVERIFY (!command.ptt ());
        QVERIFY (!command.restore_partial_split ());
      }

    rig->states.clear ();
    transceiver.tx_inhibit_command ("controller", 0, {});
    QVERIFY (!rig->states.isEmpty ());
    for (auto const& command : rig->states)
      QCOMPARE (command.restore_partial_split (), command.ptt ());
    QVERIFY (rig->last_state.ptt ());
    QCOMPARE (rig->last_state.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!rig->last_state.split ());
    QVERIFY (!rig->last_state.tx_frequency_command ());

    rig->states.clear ();
    state.ptt (false);
    transceiver.set (state, 4);
    QVERIFY (!rig->states.isEmpty ());
    for (auto const& command : rig->states)
      QVERIFY (!command.restore_partial_split ());
  }

  Q_SLOT void volumeDuringHoldPreservesKeyTarget_data ()
  {
    QTest::addColumn<bool> ("authorizeKey");
    QTest::addColumn<qint64> ("replacement");
    QTest::addColumn<quint64> ("expected");
    QTest::newRow ("one-vfo") << true << qint64 (-1) << quint64 (144175000);
    QTest::newRow ("test-ptt") << false << qint64 (-1) << quint64 (147040000);
    QTest::newRow ("newer-tx") << true << qint64 (144176000) << quint64 (144176000);
    QTest::newRow ("split-off") << true << qint64 (0) << quint64 (144174000);
  }

  Q_SLOT void volumeDuringHoldPreservesKeyTarget ()
  {
    QFETCH (bool, authorizeKey);
    QFETCH (qint64, replacement);
    QFETCH (quint64, expected);
    using namespace RigFrequency;
    Transceiver::logger_type logger;
    auto * rig = new RecordingTransceiverBase {&logger};
    TxInhibitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {rig}};
    transceiver.start (1);
    transceiver.tx_inhibit_command ("controller", 10000, {});

    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (144174000);
    state.ptt (true);
    state.mode (Transceiver::DIG_U);
    state.tx_frequency (144175000);
    state.split (true);
    state.tx_frequency_command (authorizeKey);
    transceiver.set (state, 2);
    if (replacement >= 0)
      {
        state.tx_frequency (replacement);
        state.split (replacement != 0);
        state.frequency_request ({1, 1, Path::Tx, state.tx_frequency ()});
        transceiver.set (state, 3);
      }

    auto const before_volume = rig->tx_commands;
    state.txvolume (0.5);
    state.mode (Transceiver::UNK);
    state.tx_frequency (147040000);
    state.split (true);
    state.frequency_request (Path::Tx, {});
    state.tx_frequency_command (false);
    transceiver.set (state, 4);
    QCOMPARE (rig->tx_commands, before_volume);
    QVERIFY (!rig->state ().ptt ());
    if (!replacement) rig->report_split (true);

    transceiver.tx_inhibit_command ("controller", 0, {});
    QVERIFY (rig->state ().ptt ());
    QCOMPARE (rig->keyed_frequency, expected);
    if (replacement != 0)
      QCOMPARE (rig->keyed_mode, authorizeKey ? Transceiver::DIG_U : Transceiver::FM);
    if (!authorizeKey) QCOMPARE (rig->tx_commands, before_volume);
  }

  Q_SLOT void holdTransitionsPreserveModeUntilAnExplicitRequest ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    transceiver.start (1);
    Transceiver::TransceiverState state;
    state.online (true);
    state.mode (Transceiver::DIG_U);
    transceiver.set (state, 2);
    QCOMPARE (fake->last_state.mode (), Transceiver::DIG_U);

    fake->states.clear ();
    transceiver.tx_inhibit_command ("controller", 10000, {});
    for (auto const& command : fake->states) QCOMPARE (command.mode (), Transceiver::UNK);
    state.mode (Transceiver::USB);
    transceiver.set (state, 3);
    QCOMPARE (fake->last_state.mode (), Transceiver::USB);
    fake->states.clear ();
    transceiver.tx_inhibit_command ("controller", 0, {});
    for (auto const& command : fake->states) QCOMPARE (command.mode (), Transceiver::UNK);

    transceiver.tx_inhibit_command ("controller", 10000, {});
    state.ptt (true);
    transceiver.set (state, 4);
    QVERIFY (!fake->last_state.ptt ());
    QCOMPARE (fake->last_state.mode (), Transceiver::UNK);
    transceiver.tx_inhibit_command ("controller", 0, {});
    QVERIFY (fake->last_state.ptt ());
    QCOMPARE (fake->last_state.mode (), Transceiver::USB);

    fake->states.clear ();
    transceiver.tx_inhibit_command ("controller", 10000, {});
    QVERIFY (!fake->states.isEmpty ());
    for (auto const& command : fake->states)
      {
        QVERIFY (!command.ptt ());
        QCOMPARE (command.mode (), Transceiver::UNK);
      }
  }

  Q_SLOT void holdBeforeFirstRequestDoesNotForwardAnOfflineState ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (15);

    transceiver.tx_inhibit_command (QStringLiteral ("W1AW"), 600, QStringLiteral ("W1AW"));
    QTRY_VERIFY (status.last ().at (1).toBool ());
    QCOMPARE (fake->set_calls, 0);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 16);
    QVERIFY (fake->last_state.online ());
    QVERIFY (!fake->last_state.ptt ());
  }

  Q_SLOT void releasesAreScopedToControllerIdentity ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    qint64 now = 0;
    transceiver.lease_now_ = [&] {return now;};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (20);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 21);

    transceiver.tx_inhibit_command (QStringLiteral ("OWNER"), 600, QStringLiteral ("OWNER"));
    QTRY_VERIFY (!fake->last_state.ptt ());

    transceiver.tx_inhibit_command (QStringLiteral ("OTHER"), 0, QStringLiteral ("OTHER"));
    QVERIFY (!fake->last_state.ptt ());

    transceiver.tx_inhibit_command (QStringLiteral ("OTHER"), 600, QStringLiteral ("OWNER"));
    QTRY_COMPARE (status.last ().at (3).toUInt (), 2u);
    transceiver.tx_inhibit_command (QStringLiteral ("OWNER"), 0, QStringLiteral ("OWNER"));
    QVERIFY (!fake->last_state.ptt ());

    transceiver.tx_inhibit_command (QStringLiteral ("OTHER"), 0, QStringLiteral ("OTHER"));
    QTRY_VERIFY (fake->last_state.ptt ());
  }

  Q_SLOT void excessHoldersRemainBoundedAndFailClosed ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    qint64 now = 0;
    transceiver.lease_now_ = [&] {return now;};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (22);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 23);

    for (auto i = 0; i < TxInhibitTransceiver::maximum_tracked_holds; ++i)
      {
        transceiver.tx_inhibit_command (QStringLiteral ("HOLDER_%1").arg (i), 1200, QStringLiteral ("HOLDER_%1").arg (i));
      }
    QTRY_COMPARE (status.last ().at (2).toString ().split (QStringLiteral (", ")).size (),
                  TxInhibitTransceiver::maximum_tracked_holds);

    transceiver.tx_inhibit_command (QStringLiteral ("HOLDER_0"), 2400, QStringLiteral ("HOLDER_0"));

    transceiver.tx_inhibit_command (QStringLiteral ("OVERFLOW"), 1800, QStringLiteral ("OVERFLOW"));

    transceiver.tx_inhibit_command (QStringLiteral ("OVERFLOW"), 0, QStringLiteral ("OVERFLOW"));

    now = 1200;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QCOMPARE (status.last ().at (2).toString (), QStringLiteral ("HOLDER_0"));
    QVERIFY (transceiver.expiry_timer_->isActive ());
    QCOMPARE (transceiver.expiry_timer_->interval (), 600);

    transceiver.tx_inhibit_command (QStringLiteral ("HOLDER_0"), 0, QStringLiteral ("HOLDER_0"));
    QTRY_VERIFY (status.last ().at (2).toString ().isEmpty ());
    QVERIFY (status.last ().at (1).toBool ());
    QVERIFY (!fake->last_state.ptt ());
    now = 1799;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (transceiver.expiry_timer_->isActive ());
    QCOMPARE (transceiver.expiry_timer_->interval (), 1);
    QVERIFY (!fake->last_state.ptt ());
    now = 1800;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (!transceiver.expiry_timer_->isActive ());
    QVERIFY (fake->last_state.ptt ());
  }

  Q_SLOT void leaseTimerRestoresCurrentPttIntent ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    transceiver.start (30);
    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 31);
    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 100, QStringLiteral ("W2SZ"));
    QVERIFY (!fake->last_state.ptt ());
    QTRY_VERIFY_WITH_TIMEOUT (fake->last_state.ptt (), 10000);
  }

  Q_SLOT void leaseExpiresAndClearedIntentDoesNotRekey ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    qint64 now = 0;
    transceiver.lease_now_ = [&] {return now;};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (30);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 31);

    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 100, QStringLiteral ("W2SZ"));
    QTRY_VERIFY (!fake->last_state.ptt ());
    now = 99;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (transceiver.expiry_timer_->isActive ());
    QCOMPARE (transceiver.expiry_timer_->interval (), 1);
    QVERIFY (!fake->last_state.ptt ());
    now = 100;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (!transceiver.expiry_timer_->isActive ());
    QVERIFY (fake->last_state.ptt ());
    QCOMPARE (status.last ().at (5).toUInt (), 1u);

    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 600, QStringLiteral ("W2SZ"));
    QTRY_VERIFY (!fake->last_state.ptt ());
    requested.ptt (false);
    transceiver.set (requested, 32);
    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 0, QStringLiteral ("W2SZ"));
    now = 700;
    QVERIFY (!transceiver.expiry_timer_->isActive ());
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (!fake->last_state.ptt ());
  }

  Q_SLOT void refreshedHoldExtendsItsDeadline ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    qint64 now = 0;
    transceiver.lease_now_ = [&] {return now;};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (35);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 36);

    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 800, QStringLiteral ("W2SZ"));
    QTRY_VERIFY (!fake->last_state.ptt ());
    now = 450;
    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 800, QStringLiteral ("W2SZ"));
    now = 800;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (transceiver.expiry_timer_->isActive ());
    QCOMPARE (transceiver.expiry_timer_->interval (), 450);
    QVERIFY (!fake->last_state.ptt ());
    QCOMPARE (status.last ().at (5).toUInt (), 0u);
    now = 1249;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (transceiver.expiry_timer_->isActive ());
    QCOMPARE (transceiver.expiry_timer_->interval (), 1);
    QVERIFY (!fake->last_state.ptt ());
    now = 1250;
    QVERIFY (transceiver.expiry_timer_->isActive ());
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (!transceiver.expiry_timer_->isActive ());
    QVERIFY (fake->last_state.ptt ());
    QCOMPARE (status.last ().at (3).toUInt (), 2u);
    QCOMPARE (status.last ().at (5).toUInt (), 1u);
  }

  Q_SLOT void stopDoesNotRestorePttFromAnActiveHold ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    qint64 now = 0;
    transceiver.lease_now_ = [&] {return now;};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (37);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 38);

    transceiver.tx_inhibit_command (QStringLiteral ("W2SZ"), 100, QStringLiteral ("W2SZ"));
    QTRY_VERIFY (!fake->last_state.ptt ());
    auto const set_calls = fake->set_calls;

    transceiver.stop ();
    QVERIFY (fake->stopped);
    QVERIFY (!status.last ().at (0).toBool ());
    QVERIFY (!status.last ().at (1).toBool ());
    now = 100;
    QVERIFY (!transceiver.expiry_timer_->isActive ());
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QCOMPARE (fake->set_calls, set_calls);
    QVERIFY (!fake->last_state.ptt ());
  }

  Q_SLOT void counterOnlyChangesEmitStatus ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (39);

    auto status_count = status.size ();

    transceiver.tx_inhibit_invalid (3);
    QCOMPARE (status.size (), ++status_count);
    QCOMPARE (status.last ().at (6).toUInt (), 3u);

    transceiver.tx_inhibit_command (QStringLiteral ("COUNTER"), 0, {});
    QCOMPARE (status.size (), ++status_count);
    QCOMPARE (status.last ().at (4).toUInt (), 1u);
    transceiver.tx_inhibit_command (QStringLiteral ("COUNTER"), 600, {});
    QCOMPARE (status.size (), ++status_count);
    transceiver.tx_inhibit_command (QStringLiteral ("COUNTER"), 600, {});
    QCOMPARE (status.size (), ++status_count);
    QCOMPARE (status.last ().at (3).toUInt (), 2u);
  }

  Q_SLOT void pttOffWithChangedTxRequestForwardsFinalState ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (41);

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    transceiver.set (requested, 42);

    auto next_request = requested.tx_request ();
    next_request.mode = QStringLiteral ("JT9");
    next_request.fast_mode = true;
    requested.ptt (false);
    requested.tx_request (next_request);
    transceiver.set (requested, 43);

    QVERIFY (!fake->last_state.ptt ());
    QCOMPARE (fake->last_state.tx_request ().mode, QStringLiteral ("JT9"));
    QVERIFY (fake->last_state.tx_request ().fast_mode);
  }

  Q_SLOT void txRequestEqualityIncludesAllFields ()
  {
    TxEvidence::TxRequest lhs;
    auto rhs = lhs;
    QVERIFY (lhs == rhs);

    rhs.mode = QStringLiteral ("JT9");
    QVERIFY (lhs != rhs);
    rhs = lhs;
    rhs.fast_mode = true;
    QVERIFY (lhs != rhs);
    rhs = lhs;
    rhs.channel = AudioDevice::Right;
    QVERIFY (lhs != rhs);
    rhs = lhs;
    rhs.queue_epoch = TxAudioQueueEpoch {1};
    QVERIFY (lhs != rhs);
    rhs = lhs;
    rhs.start_window_open_ms = 1;
    QVERIFY (lhs != rhs);
  }

  Q_SLOT void txInhibitCapabilityMatchesPttMethod ()
  {
    QVERIFY (TransceiverFactory::supports_tx_inhibit (TransceiverFactory::PTT_method_DTR));
    QVERIFY (TransceiverFactory::supports_tx_inhibit (TransceiverFactory::PTT_method_RTS));
    QVERIFY (!TransceiverFactory::supports_tx_inhibit (TransceiverFactory::PTT_method_CAT));
    QVERIFY (!TransceiverFactory::supports_tx_inhibit (TransceiverFactory::PTT_method_VOX));
  }

  Q_SLOT void queuedCommandsApplyOnTransceiverThread ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QThread worker;
    auto * gui_thread = QThread::currentThread ();
    fake->moveToThread (&worker);
    transceiver.moveToThread (&worker);
    connect (this, &TestTxInhibitTransceiver::command,
             &transceiver, &TxInhibitTransceiver::tx_inhibit_command, Qt::QueuedConnection);
    worker.start ();
    QMetaObject::invokeMethod (&transceiver, [&] {
      transceiver.start (70);
      Transceiver::TransceiverState requested;
      requested.online (true);
      requested.ptt (true);
      transceiver.set (requested, 71);
    }, Qt::BlockingQueuedConnection);
    Q_EMIT command (QStringLiteral ("KEY"), 600, {});
    bool held_on_worker {false};
    QMetaObject::invokeMethod (&transceiver, [&] {
      held_on_worker = !fake->last_state.ptt () && fake->last_set_thread == &worker;
    }, Qt::BlockingQueuedConnection);
    Q_EMIT command (QStringLiteral ("KEY"), 0, {});
    bool released_on_worker {false};
    QMetaObject::invokeMethod (&transceiver, [&] {
      released_on_worker = fake->last_state.ptt () && fake->last_set_thread == &worker;
      transceiver.stop ();
      fake->moveToThread (gui_thread);
      transceiver.moveToThread (gui_thread);
    }, Qt::BlockingQueuedConnection);
    worker.quit ();
    worker.wait ();
    QVERIFY (held_on_worker);
    QVERIFY (released_on_worker);
  }

  Q_SLOT void noHoldAllowsPttAndTune ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy status {&transceiver, &TxInhibitTransceiver::statusChanged};
    transceiver.start (50);
    QVERIFY (fake->started);
    QVERIFY (status.last ().at (0).toBool ());
    QVERIFY (!status.last ().at (1).toBool ());
    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    requested.tune (true);
    transceiver.set (requested, 51);
    QVERIFY (fake->last_state.ptt ());
    QVERIFY (fake->last_state.tune ());
    requested.ptt (false);
    requested.tune (false);
    transceiver.set (requested, 52);
    QVERIFY (!fake->last_state.ptt ());
    QVERIFY (!fake->last_state.tune ());
  }

  Q_SLOT void endedTuneAndUpdatedMetadataDoNotRestartAfterRelease ()
  {
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    transceiver.start (60);
    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.ptt (true);
    requested.tune (true);
    transceiver.set (requested, 61);
    transceiver.tx_inhibit_command (QStringLiteral ("KEY"), 600, {});
    requested.ptt (false);
    requested.tune (false);
    auto request = requested.tx_request ();
    request.mode = QStringLiteral ("JT9");
    request.fast_mode = true;
    requested.tx_request (request);
    transceiver.set (requested, 62);
    transceiver.tx_inhibit_command (QStringLiteral ("KEY"), 0, {});
    QVERIFY (!fake->last_state.ptt ());
    QVERIFY (!fake->last_state.tune ());
    QVERIFY (fake->last_state.tx_request () == request);
  }

  Q_SLOT void holdTransitionsDoNotReplayRxFrequencyCommand ()
  {
    using namespace RigFrequency;
    auto * fake = new FakeInhibitTransceiver;
    TxInhibitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    qint64 now = 0;
    transceiver.lease_now_ = [&] { return now; };
    transceiver.start (70);

    Transceiver::TransceiverState rx_cmd;
    rx_cmd.online (true);
    rx_cmd.frequency (14075000);
    rx_cmd.frequency_request ({1, 10, Path::Rx, 14075000});
    rx_cmd.tx_frequency_command (false);
    transceiver.set (rx_cmd, 71);
    QCOMPARE (fake->states.size (), 1);
    QVERIFY (fake->states.last ().rx_frequency_command ());
    QCOMPARE (fake->states.last ().frequency_request (Path::Rx).id, quint64 {10});

    // Acquiring, releasing, or expiring a hold must not replay the one-shot RX command.
    fake->states.clear ();
    transceiver.tx_inhibit_command (QStringLiteral ("CTRL"), 500, {});
    QVERIFY (!fake->states.isEmpty ());
    for (auto const& command : fake->states)
      {
        QVERIFY (!command.rx_frequency_command ());
        QVERIFY (!command.frequency_request (Path::Rx));
      }

    fake->states.clear ();
    now = 500;
    transceiver.expiry_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (transceiver.expiry_timer_, "timeout", Qt::DirectConnection));
    QVERIFY (!fake->states.isEmpty ());
    for (auto const& command : fake->states)
      {
        QVERIFY (!command.rx_frequency_command ());
        QVERIFY (!command.frequency_request (Path::Rx));
      }

    // Keyed hold acquisition's intermediate unkey also strips rx_frequency_command.
    Transceiver::TransceiverState keyed = rx_cmd;
    keyed.ptt (true);
    transceiver.set (keyed, 72);
    fake->states.clear ();
    transceiver.tx_inhibit_command (QStringLiteral ("CTRL"), 500, {});
    QVERIFY (!fake->states.isEmpty ());
    for (auto const& command : fake->states)
      QVERIFY (!command.rx_frequency_command ());
  }

};

QTEST_GUILESS_MAIN (TestTxInhibitTransceiver)
#include "test_tx_inhibit_transceiver.moc"
