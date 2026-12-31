#include <memory>

#include <QtTest>

#include "Transceiver/EmulateSplitTransceiver.hpp"
#include "Transceiver/TransceiverBase.hpp"
#include "OperatingFrequency.hpp"

class ReadbackTransceiver final : public TransceiverBase
{
public:
  explicit ReadbackTransceiver (logger_type * logger) : TransceiverBase {logger, nullptr} {}
  bool delayed = false;
  int resolution = 0;
  qreal tx_volume = 0;
  Frequency commanded = 0;
  int commands = 0;
  bool readback_while_ptt = true;
  void readback (Frequency value) { update_rx_frequency (value, RigFrequency::Basis::Readback); }
  void poll_complete () { frequency_poll_complete (); }

private:
  int do_start () override { readback (14074000); return resolution; }
  void do_stop () override {}
  void do_frequency (Frequency value, MODE, bool) override
  {
    commanded = value;
    ++commands;
    if (!delayed) readback (value);
  }
  void do_tx_frequency (Frequency, MODE, bool) override {}
  void do_txvolume (qreal value) override { tx_volume = value; }
  void do_mode (MODE mode) override { update_mode (mode); }
  void do_ptt (bool value) override { update_PTT (value); }
  bool frequency_readback_expected (RigFrequency::Path, Frequency) const override
  { return readback_while_ptt || !state ().ptt (); }
};

class FakeTransceiver final
  : public Transceiver
{
  Q_OBJECT

public:
  FakeTransceiver ()
    : Transceiver {nullptr, nullptr}
  {
  }

  void set (TransceiverState const& state, unsigned sequence_number) noexcept override
  {
    last_state = state;
    last_sequence_number = sequence_number;
  }

  void start (unsigned sequence_number) noexcept override
  {
    last_sequence_number = sequence_number;
  }

  void stop () noexcept override {}

  void send_update (TransceiverState const& state, unsigned sequence_number)
  {
    Q_EMIT update (state, sequence_number);
  }

  void send_receive_audio (ReceiveAudio audio) { Q_EMIT receiveAudio (audio); }
  void send_resolution (int code) { Q_EMIT resolution (code); }
  void send_result (RigFrequency::Result const& result) { Q_EMIT frequency_result (result); }
  void send_observation (RigFrequency::Evidence const& evidence)
  { Q_EMIT frequency_observation (evidence); }
  void send_mode (ModeStatus const& status, unsigned sequence)
  { Q_EMIT mode_status (status, sequence); }
  void send_antennas (int rx, int tx) { Q_EMIT antennasReported (rx, tx); }
  void send_spectrum (IqSpectrumRow const& row) { Q_EMIT iqSpectrum (row); }

  TransceiverState last_state;
  unsigned last_sequence_number {0};
};

class TestEmulateSplitTransceiver : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void forwards_mode_status_without_changing_its_sequence ()
  {
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QSignalSpy statuses {&transceiver, &Transceiver::mode_status};
    fake->send_mode ({Transceiver::CW, Transceiver::ModeStatusKind::Observed}, 17);
    QCOMPARE (statuses.size (), 1);
    auto const status = qvariant_cast<Transceiver::ModeStatus> (statuses.first ().at (0));
    QCOMPARE (status.mode, Transceiver::CW);
    QCOMPARE (status.kind, Transceiver::ModeStatusKind::Observed);
    QCOMPARE (statuses.first ().at (1).toUInt (), 17u);
  }

  Q_SLOT void legacyRxRestorationRequiresEvidence_data ()
  {
    QTest::addColumn<int> ("resolution");
    QTest::addColumn<int> ("delta");
    QTest::newRow ("exact") << 0 << 0;
    QTest::newRow ("rounded-up") << 1 << 9;
    QTest::newRow ("rounded-down") << -1 << -9;
  }

  Q_SLOT void legacyRxRestorationRequiresEvidence ()
  {
    using namespace RigFrequency;
    QFETCH (int, resolution);
    QFETCH (int, delta);
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& report) { observations.append (report); });
    fake->send_resolution (resolution);
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (14076000);
    state.tx_frequency (14074500);
    state.split (true);
    Request const tx {1, 2, Path::Tx, state.tx_frequency ()};
    state.frequency_request (tx);
    state.ptt (true);
    transceiver.set (state, 1);
    fake->send_result ({tx, Outcome::Established, Basis::Readback, tx.target});
    auto const restored = Radio::Frequency (Radio::FrequencyDelta (state.frequency ()) + delta);
    fake->send_observation ({1, 1, Path::Rx, restored, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Tx);

    state.frequency_request (Path::Tx, {});
    state.ptt (false);
    transceiver.set (state, 2);
    QVERIFY (!fake->last_state.frequency_request (Path::Rx));
    fake->send_observation ({1, 2, Path::Rx, restored, Basis::Retained, {}});
    QCOMPARE (observations.last ().path, Path::Tx);
    fake->send_observation ({1, 3, Path::Rx, tx.target, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Tx);
    // Operation-associated evidence retains the backend's logical path.
    fake->send_observation ({1, 4, Path::Tx, tx.target, Basis::Readback, tx});
    QCOMPARE (observations.last ().path, Path::Tx);
    fake->send_observation ({1, 5, Path::Rx, restored, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Rx);
    fake->send_result ({tx, Outcome::Established, Basis::Readback, tx.target});
    fake->send_observation ({1, 6, Path::Tx, tx.target, Basis::Readback, tx});
    QCOMPARE (observations.last ().path, Path::Tx);
    fake->send_observation ({1, 7, Path::Rx, state.frequency () + 1000, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Rx);
  }

  Q_SLOT void refusedBandChangeDuringRxRestore ()
  {
    using namespace RigFrequency;
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& report) { observations.append (report); });
    Request const rx {1, 1, Path::Rx, 145600000};
    Request const tx {1, 2, Path::Tx, 145599000};
    Transceiver::TransceiverState state;
    state.online (true);
    state.split (true);
    state.frequency (rx.target);
    state.tx_frequency (tx.target);
    state.frequency_request (rx);
    state.frequency_request (tx);
    transceiver.set (state, 1);
    fake->send_result ({rx, Outcome::Established, Basis::Readback, rx.target});

    state.frequency_request (Path::Rx, {});
    state.frequency_request (Path::Tx, {});
    state.rx_frequency_command (false);
    state.tx_frequency_command (false);
    state.ptt (true);
    transceiver.set (state, 2);
    state.ptt (false);
    transceiver.set (state, 3);
    QVERIFY (same_operation (fake->last_state.frequency_request (Path::Rx), rx));

    // The radio restored RX, but a band change superseded its pending readback.
    Request const band {1, 3, Path::Rx, 432065000};
    state.rx_frequency_command (true);
    state.frequency (band.target);
    state.frequency_request (band);
    transceiver.set (state, 4);
    Result refusal {band, Outcome::Deferred, Basis::Retained, rx.target};
    refusal.refused = true;
    fake->send_result (refusal);
    fake->send_observation ({1, 1, Path::Rx, tx.target, Basis::Readback, {}});
    fake->send_observation ({1, 2, Path::Rx, rx.target, Basis::Readback, {}});
    QCOMPARE (observations.size (), 2);
    QCOMPARE (observations.at (0).path, Path::Tx);
    QCOMPARE (observations.at (1).path, Path::Rx);

    // A late refusal must not detach the next keyed dial from its TX request.
    state.rx_frequency_command (false);
    state.frequency_request (Path::Rx, {});
    state.ptt (true);
    transceiver.set (state, 5);
    QVERIFY (same_operation (fake->last_state.frequency_request (Path::Rx), tx));
    fake->send_result (refusal);
    fake->send_result ({tx, Outcome::Established, Basis::Readback, tx.target});
    fake->send_observation ({1, 3, Path::Rx, tx.target + 100, Basis::Readback, {}});
    QCOMPARE (observations.size (), 3);
    QCOMPARE (observations.last ().path, Path::Tx);
  }

  Q_SLOT void untaggedKeyDownRequiresDialEvidence_data ()
  {
    QTest::addColumn<quint64> ("target");
    QTest::addColumn<quint64> ("observed");
    QTest::addColumn<bool> ("setterEcho");
    QTest::newRow ("rounded-rekey") << 14074500ULL << 14074500ULL << true;
    QTest::newRow ("replacement") << 14075504ULL << 14075500ULL << false;
  }

  Q_SLOT void untaggedKeyDownRequiresDialEvidence ()
  {
    using namespace RigFrequency;
    QFETCH (quint64, target);
    QFETCH (quint64, observed);
    QFETCH (bool, setterEcho);
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& report) { observations.append (report); });
    fake->send_resolution (-1);
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (14074000);
    state.split (true);
    Request const tx {1, 1, Path::Tx, 14074505};
    state.tx_frequency (tx.target);
    state.frequency_request (tx);
    state.ptt (true);
    transceiver.set (state, 1);
    fake->send_result ({tx, Outcome::Established, Basis::Readback, 14074500});
    fake->send_observation ({1, 1, Path::Rx, 14074500, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Tx);

    state.frequency_request (Path::Tx, {});
    state.tx_frequency_command (false);
    state.ptt (false);
    transceiver.set (state, 2);
    fake->send_observation ({1, 2, Path::Rx, state.frequency (), Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Rx);

    state.tx_frequency_command (true);
    state.tx_frequency (target);
    state.ptt (true);
    transceiver.set (state, 3);
    QCOMPARE (fake->last_state.frequency (), target);
    QVERIFY (!fake->last_state.frequency_request (Path::Rx));
    fake->send_observation ({1, 3, Path::Rx, target, Basis::Retained, {}});
    QCOMPARE (observations.last ().path, Path::Rx);
    fake->send_observation ({1, 4, Path::Rx, state.frequency (), Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Rx);
    auto const basis = setterEcho ? Basis::BackendOperation : Basis::Readback;
    fake->send_observation ({1, 5, Path::Rx, observed, basis, {}});
    QCOMPARE (observations.size (), 5);
    QCOMPARE (observations.last ().path, Path::Tx);
    QCOMPARE (observations.last ().value, observed);
    QVERIFY (!observations.last ().operation);
  }

  Q_SLOT void manualQsyAcrossTransmitCycle_data ()
  {
    QTest::addColumn<bool> ("delayed");
    QTest::addColumn<bool> ("sameFrequency");
    QTest::newRow ("synchronous-readback") << false << false;
    QTest::newRow ("delayed-readback") << true << false;
    QTest::newRow ("same-frequency-synchronous") << false << true;
    QTest::newRow ("same-frequency-delayed") << true << true;
  }

  Q_SLOT void manualQsyAcrossTransmitCycle ()
  {
    using namespace RigFrequency;
    QFETCH (bool, delayed);
    QFETCH (bool, sameFrequency);
    auto const txFrequency = Radio::Frequency {sameFrequency ? 14076000u : 14074500u};
    Transceiver::logger_type logger;
    auto * rig = new ReadbackTransceiver {&logger};
    rig->delayed = delayed;
    EmulateSplitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {rig}};
    OperatingFrequency frequency;
    frequency.setConnectionGeneration (1);
    OperatingFrequency::Context context {true, true, true, false, false, false, true};
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_result, this,
             [&] (Result const& result) { frequency.handleResult (result); });
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& report) {
               observations.append (report);
               frequency.observe (report, context);
             });
    transceiver.start (1);
    Transceiver::TransceiverState state;
    state.online (true);
    state.split (true);
    unsigned sequence = 1;
    int requests = 0;
    auto dispatch = [&] (Request const& request) {
      ++requests;
      if (request.path == Path::Rx) state.frequency (request.target);
      else state.tx_frequency (request.target);
      state.frequency_request (request);
      transceiver.set (state, ++sequence);
      state.frequency_request (request.path, {});
      return true;
    };
    QVERIFY (frequency.requestNominal (14075000, dispatch));
    if (delayed) rig->readback (rig->commanded);
    QVERIFY (!frequency.snapshot ().pendingRx);

    rig->readback (14076000);
    QCOMPARE (frequency.rx (), Radio::Frequency {14076000});
    state.frequency (frequency.correctedRx ());
    QVERIFY (frequency.requestTx (txFrequency, dispatch));
    auto const requestsBefore = requests;
    QVERIFY (frequency.applyCorrection (Path::Rx, {}, false, dispatch));
    QCOMPARE (requests, requestsBefore);

    context.transmitting = true;
    state.ptt (true);
    transceiver.set (state, ++sequence);
    if (delayed && !sameFrequency) rig->readback (rig->commanded);
    rig->readback (txFrequency);
    QCOMPARE (observations.last ().path, Path::Tx);
    QCOMPARE (frequency.rx (), Radio::Frequency {14076000});

    context.transmitting = false;
    state.ptt (false);
    transceiver.set (state, ++sequence);
    if (!sameFrequency) QCOMPARE (rig->commanded, Radio::Frequency {14076000});
    if (delayed && !sameFrequency)
      {
        rig->readback (txFrequency);
        QCOMPARE (observations.last ().path, Path::Tx);
        QCOMPARE (frequency.rx (), Radio::Frequency {14076000});
      }
    rig->readback (14076000);
    QVERIFY (!observations.last ().operation);
    QCOMPARE (observations.last ().path, Path::Rx);
    auto const commandsBefore = rig->commands;
    QVERIFY (frequency.applyCorrection (Path::Rx, {}, false, dispatch));
    QCOMPARE (rig->commands, commandsBefore);

    rig->readback (14077000);
    QCOMPARE (frequency.rx (), Radio::Frequency {14077000});
    QCOMPARE (frequency.remembered (), frequency.rx ());
    rig->readback (txFrequency);
    QCOMPARE (observations.last ().path, Path::Rx);
    QCOMPARE (frequency.rx (), txFrequency);
    rig->readback (14078000);
    QCOMPARE (frequency.rx (), Radio::Frequency {14078000});
    QVERIFY (!frequency.recoveryRequired ());
  }

  Q_SLOT void keyedVolumeLeavesPhysicalDialAlone_data ()
  {
    QTest::addColumn<quint64> ("dial");
    QTest::newRow ("quantized") << quint64 {14076000};
    QTest::newRow ("manually-tuned") << quint64 {14079000};
  }

  Q_SLOT void keyedVolumeLeavesPhysicalDialAlone ()
  {
    using namespace RigFrequency;
    QFETCH (quint64, dial);
    Transceiver::logger_type logger;
    auto * rig = new ReadbackTransceiver {&logger};
    rig->delayed = true;
    rig->resolution = -1;
    EmulateSplitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {rig}};
    QVector<Result> results;
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_result, this,
             [&] (Result const& r) { results.append (r); });
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& e) { observations.append (e); });
    transceiver.start (1);
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (14074000);
    state.split (true);
    Request const tx {1, 1, Path::Tx, 14076004};
    state.tx_frequency (tx.target);
    state.frequency_request (tx);
    transceiver.set (state, 2);
    state.frequency_request (Path::Tx, {});
    // An unkeyed volume command was queued before the GUI received the
    // emulated acknowledgement and still carries its former simplex state.
    auto unkeyed_volume = state;
    unkeyed_volume.tx_frequency_command (false);
    unkeyed_volume.tx_frequency (0);
    unkeyed_volume.split (false);
    unkeyed_volume.txvolume (0.125);
    transceiver.set (unkeyed_volume, 3);
    QCOMPARE (rig->tx_volume, qreal {0.125});
    state.ptt (true);
    transceiver.set (state, 4);
    QCOMPARE (rig->commanded, tx.target);
    auto const keyed_writes = rig->commands;
    state.tx_frequency_command (false);
    state.txvolume (0.25);
    transceiver.set (state, 5);
    QCOMPARE (rig->commands, keyed_writes);
    rig->readback (14076000);
    QCOMPARE (results.last ().outcome, Outcome::Established);
    QCOMPARE (results.last ().basis, Basis::Readback);
    QVERIFY (same_operation (results.last ().request, tx));
    rig->readback (dial);
    QCOMPARE (observations.last ().path, Path::Tx);
    QVERIFY (!observations.last ().operation);

    // The queued volume command carries the pre-readback TX frequency.
    state.txvolume (0.5);
    transceiver.set (state, 6);
    QCOMPARE (rig->tx_volume, qreal {0.5});
    QCOMPARE (rig->commands, keyed_writes);

    Request const rx {1, 2, Path::Rx, 14075000};
    state.frequency_request (rx);
    state.frequency (rx.target);
    transceiver.set (state, 7);
    QCOMPARE (results.last ().outcome, Outcome::Deferred);
    QVERIFY (same_operation (results.last ().request, rx));
    QCOMPARE (rig->commands, keyed_writes);
    state.frequency_request (Path::Rx, {});
    state.ptt (false);
    transceiver.set (state, 8);
    QCOMPARE (rig->commanded, rx.target);
    rig->readback (rx.target);
    QCOMPARE (results.last ().outcome, Outcome::Established);
    QVERIFY (same_operation (results.last ().request, rx));
  }

  Q_SLOT void logicalFrequencyEvidenceFollowsPhysicalPath ()
  {
    using namespace RigFrequency;
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<Result> results;
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_result, this,
             [&] (Result const& result) { results.append (result); });
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& report) { observations.append (report); });
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (144200100);
    state.tx_frequency (144199900);
    state.split (true);
    Request const rx {7, 1, Path::Rx, state.frequency ()};
    Request const tx {7, 2, Path::Tx, state.tx_frequency ()};
    state.frequency_request (rx);
    state.frequency_request (tx);
    transceiver.set (state, 1);
    QCOMPARE (results.size (), 1);
    QCOMPARE (results.last ().request.path, Path::Tx);
    QCOMPARE (results.last ().basis, Basis::Emulated);
    QVERIFY (!results.last ().start_serial);
    QVERIFY (!fake->last_state.frequency_request (Path::Tx));
    fake->send_result ({rx, Outcome::Established, Basis::Readback, rx.target});
    state.frequency_request (Path::Rx, {});
    state.frequency_request (Path::Tx, {});
    state.ptt (true);
    transceiver.set (state, 2);
    auto const physical = fake->last_state.frequency_request (Path::Rx);
    QVERIFY (same_operation (physical, tx));
    QCOMPARE (physical.target, tx.target);
    QCOMPARE (results.last ().request.path, Path::Rx);
    fake->send_result ({tx, Outcome::Established, Basis::Readback, tx.target, 0});
    QVERIFY (same_operation (results.last ().request, tx));
    QVERIFY (results.last ().start_serial && *results.last ().start_serial == 0);
    fake->send_observation ({7, 1, Path::Rx, tx.target, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Tx);
    QCOMPARE (observations.last ().value, tx.target);
    state.ptt (false);
    transceiver.set (state, 3);
    fake->send_result ({rx, Outcome::Established, Basis::Readback, rx.target, 1});
    QVERIFY (same_operation (results.last ().request, rx));
    QVERIFY (results.last ().start_serial && *results.last ().start_serial == 1);
    fake->send_observation ({7, 2, Path::Rx, rx.target + 1000, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Rx);
    QCOMPARE (observations.last ().value, rx.target + 1000);
    // A delayed command result retains the operation's logical path.
    fake->send_result ({tx, Outcome::Established, Basis::Readback, tx.target});
    QCOMPARE (results.last ().request.id, tx.id);
    QCOMPARE (results.last ().request.path, Path::Tx);
    fake->send_observation ({7, 3, Path::Rx, rx.target + 2000, Basis::Readback, {}});
    QCOMPARE (observations.last ().path, Path::Rx);
  }

  Q_SLOT void forwardsReceiveAudio ()
  {
    auto * raw_fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {raw_fake}};
    ReceiveAudio observed;
    connect (&transceiver, &Transceiver::receiveAudio,
             this, [&observed] (ReceiveAudio audio) { observed = std::move (audio); });
    auto block = std::make_shared<ReceiveAudioBlock> ();

    raw_fake->send_receive_audio (block);

    QCOMPARE (observed, ReceiveAudio {block});
  }

  Q_SLOT void forwardsReportedAntennas ()
  {
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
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
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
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

  Q_SLOT void fakeSplitDoesNotPublishTransientTxDialAsRxDial ()
  {
    auto * raw_fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {raw_fake}};
    QSignalSpy updates {&transceiver, &Transceiver::update};

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.frequency (7074000);
    requested.tx_frequency (7072500);
    requested.split (true);
    requested.ptt (true);

    transceiver.set (requested, 17);

    QCOMPARE (raw_fake->last_state.frequency (), requested.tx_frequency ());
    QCOMPARE (raw_fake->last_state.tx_frequency (), Transceiver::Frequency {0});
    QVERIFY (!raw_fake->last_state.tx_frequency_command ());
    QVERIFY (!raw_fake->last_state.split ());

    Transceiver::TransceiverState wrapped_update;
    wrapped_update.online (true);
    wrapped_update.frequency (requested.tx_frequency ());
    wrapped_update.split (false);
    wrapped_update.ptt (false);

    raw_fake->send_update (wrapped_update, 17);

    QCOMPARE (updates.size (), 1);
    auto const published = qvariant_cast<Transceiver::TransceiverState> (updates.takeFirst ().at (0));
    QCOMPARE (published.frequency (), requested.frequency ());
    QCOMPARE (published.tx_frequency (), requested.tx_frequency ());
    QVERIFY (published.split ());
    QVERIFY (!published.ptt ());
  }

  Q_SLOT void receiveModeStillFollowsManualRigQsy ()
  {
    auto * raw_fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {raw_fake}};
    QSignalSpy updates {&transceiver, &Transceiver::update};

    Transceiver::TransceiverState requested;
    requested.online (true);
    requested.frequency (7074000);
    requested.tx_frequency (7072500);
    requested.split (true);
    requested.ptt (false);

    transceiver.set (requested, 18);

    Transceiver::TransceiverState wrapped_update;
    wrapped_update.online (true);
    wrapped_update.frequency (14074000);
    wrapped_update.split (false);
    wrapped_update.ptt (false);

    raw_fake->send_update (wrapped_update, 18);

    QCOMPARE (updates.size (), 1);
    auto const published = qvariant_cast<Transceiver::TransceiverState> (updates.takeFirst ().at (0));
    QCOMPARE (published.frequency (), wrapped_update.frequency ());
    QCOMPARE (published.tx_frequency (), requested.tx_frequency ());
    QVERIFY (published.split ());
    QVERIFY (!published.ptt ());
  }

  Q_SLOT void ignoresUnsolicitedWrappedTxObservations ()
  {
    using namespace RigFrequency;
    auto * fake = new FakeTransceiver;
    EmulateSplitTransceiver transceiver {nullptr, std::unique_ptr<Transceiver> {fake}};
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence const& report) { observations.append (report); });

    // Passive parked physical VFO B from the wrapped rig is ignored by Fake It.
    fake->send_observation ({1, 1, Path::Tx, 147040000, Basis::Readback, {}});
    QVERIFY (observations.isEmpty ());

    // Operation-associated TX confirmations and RX reports still flow through.
    Request const tx {1, 2, Path::Tx, 14076000};
    fake->send_observation ({1, 2, Path::Tx, 14076000, Basis::Readback, tx});
    QCOMPARE (observations.size (), 1);
    QCOMPARE (observations.last ().path, Path::Tx);
    QVERIFY (same_operation (observations.last ().operation, tx));

    fake->send_observation ({1, 3, Path::Rx, 14074000, Basis::Readback, {}});
    QCOMPARE (observations.size (), 2);
    QCOMPARE (observations.last ().path, Path::Rx);
    QCOMPARE (observations.last ().value, Radio::Frequency {14074000});
  }

  Q_SLOT void unkeyedSettingsPreserveRxAcrossKeyCycle_data ()
  {
    QTest::addColumn<int> ("resolution");
    QTest::addColumn<quint64> ("requested");
    QTest::addColumn<quint64> ("observed");
    QTest::newRow ("manual-qsy") << 0 << 14075000ULL << 14079000ULL;
    QTest::newRow ("rounded-readback") << 1 << 14075003ULL << 14075000ULL;
  }

  Q_SLOT void unkeyedSettingsPreserveRxAcrossKeyCycle ()
  {
    using namespace RigFrequency;
    QFETCH (int, resolution);
    QFETCH (quint64, requested);
    QFETCH (quint64, observed);
    Transceiver::logger_type logger;
    auto * rig = new ReadbackTransceiver {&logger};
    rig->delayed = true;
    rig->resolution = resolution;
    EmulateSplitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {rig}};
    QVector<Result> results;
    connect (&transceiver, &Transceiver::frequency_result, this,
             [&] (Result const& r) { results.append (r); });
    transceiver.start (1);

    // Issue a tagged RX QSY and leave its readback pending.
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (requested);
    Request const rx {1, 1, Path::Rx, requested};
    state.frequency_request (rx);
    state.tx_frequency_command (false);
    transceiver.set (state, 2);
    QCOMPARE (rig->commands, 1);
    QCOMPARE (rig->commanded, rx.target);

    // Unkeyed volume and period updates without RX authority must neither write
    // the physical dial nor overwrite Pending with Deferred.
    Transceiver::TransceiverState settings;
    settings.online (true);
    settings.frequency (14074000); // stale pre-confirmation dial
    settings.rx_frequency_command (false);
    settings.tx_frequency_command (false);
    settings.txvolume (0.4);
    transceiver.set (settings, 3);
    settings.period (15.0);
    transceiver.set (settings, 4);
    QCOMPARE (rig->commands, 1);
    for (auto const& r : results)
      QVERIFY (r.outcome != Outcome::Deferred);

    rig->readback (14075000);
    QCOMPARE (results.last ().outcome, Outcome::Established);
    QVERIFY (same_operation (results.last ().request, rx));

    // A poll after confirmation can report a manual QSY or the rounded dial again.
    rig->readback (observed);
    settings.txvolume (0.5);
    transceiver.set (settings, 5);
    QCOMPARE (rig->commands, 1);

    Transceiver::TransceiverState tx_cmd;
    tx_cmd.online (true);
    tx_cmd.frequency (observed);
    tx_cmd.rx_frequency_command (false);
    tx_cmd.tx_frequency (14077500);
    tx_cmd.split (true);
    tx_cmd.frequency_request ({1, 2, Path::Tx, 14077500});
    transceiver.set (tx_cmd, 6);
    QCOMPARE (rig->commands, 1);

    Transceiver::TransceiverState key_on = tx_cmd;
    key_on.frequency_request (Path::Tx, {});
    key_on.ptt (true);
    transceiver.set (key_on, 7);
    QCOMPARE (rig->commands, 2);
    QCOMPARE (rig->commanded, Radio::Frequency {14077500});
    rig->readback (14077500);

    Transceiver::TransceiverState key_off = key_on;
    key_off.tx_frequency_command (false);
    key_off.ptt (false);
    transceiver.set (key_off, 8);
    QCOMPARE (rig->commands, 3);
    QCOMPARE (rig->commanded, observed);
  }

  Q_SLOT void untaggedKeyUpWithoutTxReadback_data ()
  {
    QTest::addColumn<quint64> ("firstFreshDial");
    QTest::newRow ("restored") << quint64 {14074000};
    QTest::newRow ("retuned-before-first-fresh-poll") << quint64 {14075000};
  }

  Q_SLOT void untaggedKeyUpWithoutTxReadback ()
  {
    QFETCH (quint64, firstFreshDial);
    using namespace RigFrequency;
    Transceiver::logger_type logger;
    auto * rig = new ReadbackTransceiver {&logger};
    rig->delayed = true;
    rig->readback_while_ptt = false;
    EmulateSplitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {rig}};
    OperatingFrequency frequency;
    frequency.setConnectionGeneration (1);
    OperatingFrequency::Context context {true, true, true, false, false, false, true};
    QVector<Result> results;
    QVector<Evidence> observations;
    connect (&transceiver, &Transceiver::frequency_result, this,
             [&] (Result const& result) {
               results.append (result);
               frequency.handleResult (result);
             });
    connect (&transceiver, &Transceiver::frequency_observation, this,
             [&] (Evidence report) {
               if (!report.generation && !report.operation) report.generation = 1;
               observations.append (report);
               frequency.observe (report, context);
             });
    transceiver.start (1);
    QCOMPARE (frequency.rx (), Radio::Frequency {14074000});

    // Establish emulated TX split without any prior tagged RX request.
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (14074000);
    state.tx_frequency (14074500);
    state.split (true);
    state.rx_frequency_command (false);
    unsigned sequence = 1;
    QVERIFY (frequency.requestTx (14074500, [&] (Request const& req) {
      state.frequency_request (req);
      transceiver.set (state, ++sequence);
      state.frequency_request (Path::Tx, {});
      return true;
    }));

    // Key down: wrapped rig does not read back frequency while PTT is asserted.
    context.transmitting = true;
    state.ptt (true);
    transceiver.set (state, ++sequence);
    QCOMPARE (rig->commanded, Radio::Frequency {14074500});
    rig->poll_complete ();

    // Key up: untagged RX restore must clear the pending TX request and keep
    // a stale post-key-up TX poll from overwriting the RX dial.
    context.transmitting = false;
    state.tx_frequency_command (false);
    state.ptt (false);
    transceiver.set (state, ++sequence);
    QCOMPARE (rig->commanded, Radio::Frequency {14074000});

    // The next TX request may arrive while the old TX dial is still cached.
    state.tx_frequency_command (true);
    state.tx_frequency (14075500);
    transceiver.set (state, ++sequence);
    rig->readback (14074500); // stale cached TX frequency on first poll
    rig->poll_complete ();
    QCOMPARE (observations.last ().path, Path::Tx);
    QCOMPARE (frequency.rx (), Radio::Frequency {14074000});

    for (int poll = 0; poll < 4; ++poll)
      {
        rig->readback (firstFreshDial);
        rig->poll_complete ();
      }
    QCOMPARE (observations.last ().path, Path::Rx);
    QCOMPARE (frequency.rx (), firstFreshDial);
    QVERIFY (!frequency.recoveryRequired ());
    for (auto const& r : results)
      QVERIFY (r.outcome != Outcome::Failed);
  }
};

QTEST_GUILESS_MAIN (TestEmulateSplitTransceiver)
#include "test_emulate_split_transceiver.moc"
