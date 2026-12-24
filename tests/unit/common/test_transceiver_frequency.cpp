#include <functional>
#include <stdexcept>

#include <QtTest>
#include <QTimer>

#include "Transceiver/TransceiverBase.hpp"
#include "FrequencyAdapter.hpp"
#include "RadioModePolicy.hpp"

namespace
{
  using namespace RigFrequency;
  using State = Transceiver::TransceiverState;

  class FrequencyRig final : public TransceiverBase
  {
  public:
    explicit FrequencyRig (logger_type * logger) : TransceiverBase {logger, nullptr} {}
    std::function<void (Frequency)> rx_operation;
    std::function<void (Frequency)> tx_operation;
    std::function<void ()> mode_refresh;
    int rx_commands = 0;
    Frequency last_rx_written = 0;
    int tx_commands = 0;
    MODE last_tx_mode = UNK;
    int mode_commands = 0;
    bool readback_expected = false;
    bool mode_readable = false;
    bool readable = true;
    int resolution_code = 0;
    unsigned stabilize_polls = polls_to_stabilize;
    int mode_timeout_ms = static_cast<int> (polls_to_stabilize * 500);
    void observe_rx (Frequency value) {update_rx_frequency (value, Basis::Readback);}
    void observe_tx (Frequency value) {update_other_frequency (value, Basis::Readback);}
    void observe_split (bool value) {update_split (value);}
    void defer_rx () {defer_frequency (Path::Rx);}
    void defer_tx () {defer_frequency (Path::Tx);}
    void expire () {fail_pending_frequencies ();}
    void poll_complete () {frequency_poll_complete ();}
    void fail () {offline (QStringLiteral ("CAT disconnected"));}
    void meters () {update_level (42); update_PTT (false); update_complete (true);}
    void report_mode (MODE mode, bool transmitting = false)
    {
      update_PTT (transmitting);
      observe_mode (mode);
      update_complete (true);
    }

  private:
    int do_start () override {observe_rx (14074000); observe_tx (0); return resolution_code;}
    void do_stop () override {}
    void do_frequency (Frequency value, MODE, bool) override
    {
      last_rx_written = value;
      ++rx_commands;
      if (rx_operation) rx_operation (value);
      else update_rx_frequency (value);
    }
    void do_tx_frequency (Frequency value, MODE mode, bool) override
    {
      last_tx_mode = mode;
      ++tx_commands;
      if (tx_operation) tx_operation (value);
      else {update_other_frequency (value); update_split (value != 0);}
    }
    void do_mode (MODE mode) override {++mode_commands; update_mode (mode);}
    void do_ptt (bool value) override {update_PTT (value);}
    bool frequency_readback_expected (Path, Frequency) const override
    {return readback_expected && readable;}
    unsigned frequency_stabilize_polls () const override {return stabilize_polls;}
    bool mode_readback_expected () const override {return mode_readable;}
    int mode_stabilize_ms () const override {return mode_timeout_ms;}
    void refresh_mode_observation () override {if (mode_refresh) mode_refresh ();}
  };

  State request (quint64 id, Transceiver::Frequency rx, Transceiver::Frequency tx)
  {
    State state;
    state.online (true);
    state.frequency (rx);
    state.tx_frequency (tx);
    state.frequency_request ({1, id, Path::Rx, rx});
    state.frequency_request ({1, id + 1, Path::Tx, tx});
    return state;
  }
}

class TestTransceiverFrequency : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void split_frequency_mode_only_prepares_the_tx_vfo ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto state = rig.state ();
    state.tx_frequency (14074500);
    state.frequency_request ({1, 1, Path::Tx, 14074500});
    state.tx_mode (Transceiver::DIG_U);
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    rig.set (state, 2);
    QCOMPARE (rig.tx_commands, 1);
    QCOMPARE (rig.last_tx_mode, Transceiver::DIG_U);
    QCOMPARE (rig.rx_commands, 0);
    QCOMPARE (rig.mode_commands, 0);
    QVERIFY (statuses.isEmpty ());
  }

  void mode_preparation_is_not_lost_when_audio_changes ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto state = rig.state ();
    state.mode (Transceiver::DIG_U);
    state.audio (true);
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    rig.set (state, 2);
    QCOMPARE (rig.mode_commands, 1);
    QCOMPARE (statuses.size (), 2);
    QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).kind,
              Transceiver::ModeStatusKind::Applied);
  }

  void unchanged_mode_preparation_uses_existing_backend_observation ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.mode_readable = true;
    rig.report_mode (Transceiver::DIG_U);
    auto state = rig.state ();
    state.mode (Transceiver::DIG_U);
    rig.mode_refresh = [&] {rig.report_mode (Transceiver::DIG_U);};
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    rig.set (state, 2);
    QCOMPARE (rig.rx_commands, 0);
    QCOMPARE (rig.mode_commands, 0);
    QCOMPARE (statuses.size (), 2);
    auto const result = qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0));
    QCOMPARE (result.kind, Transceiver::ModeStatusKind::Observed);
    QCOMPARE (result.mode, Transceiver::DIG_U);
  }

  void frequency_mode_preparation_requires_observation_when_readable ()
  {
    using Kind = Transceiver::ModeStatusKind;
    using Status = Transceiver::ModeStatus;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.mode_readable = true;
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074000, 0);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    QCOMPARE (statuses.size (), 1);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Preparing);
    rig.report_mode (Transceiver::CW);
    QCOMPARE (statuses.size (), 1);
    rig.report_mode (Transceiver::DIG_U);
    QCOMPARE (statuses.size (), 2);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Observed);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).mode, Transceiver::DIG_U);
    QCOMPARE (statuses.last ().at (1).toUInt (), 2u);
  }

  void frequency_mode_preparation_uses_completion_without_readback ()
  {
    using Kind = Transceiver::ModeStatusKind;
    using Status = Transceiver::ModeStatus;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074000, 0);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    QCOMPARE (statuses.size (), 2);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Applied);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).mode, Transceiver::DIG_U);
  }

  void repeated_frequency_commands_do_not_extend_mode_settlement ()
  {
    using Kind = Transceiver::ModeStatusKind;
    using Status = Transceiver::ModeStatus;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    qint64 now = 0;
    rig.mode_now_ = [&] {return now;};
    rig.start (1);
    rig.mode_readable = true;
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074000, 0);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    rig.report_mode (Transceiver::CW);
    auto const started = rig.mode_settling_started_;
    QVERIFY (rig.mode_timer_->isActive ());
    QCOMPARE (rig.mode_timer_->interval (), 1500);
    rig.mode_timer_->setInterval (1200);
    now = 900;
    rig.set (state, 3);
    rig.report_mode (Transceiver::CW);
    QVERIFY (rig.mode_settling_started_ == started);
    QCOMPARE (rig.mode_timer_->interval (), 1200);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Preparing);
    QVERIFY (rig.mode_timer_->isActive ());
    rig.mode_timer_->stop ();
    QVERIFY (QMetaObject::invokeMethod (rig.mode_timer_, "timeout", Qt::DirectConnection));
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Observed);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).mode, Transceiver::CW);
    QCOMPARE (statuses.last ().at (1).toUInt (), 3u);
  }

  void mode_confirmation_waits_for_slow_command_completion_data ()
  {
    QTest::addColumn<bool> ("replace_frequency");
    QTest::addColumn<bool> ("replace_mode");
    QTest::addColumn<bool> ("slow_refresh");
    QTest::newRow ("initial-frequency-command") << false << false << false;
    QTest::newRow ("replacement-frequency") << true << false << false;
    QTest::newRow ("replacement-mode") << false << true << false;
    QTest::newRow ("initial-mode-refresh") << false << false << true;
  }

  void mode_confirmation_waits_for_slow_command_completion ()
  {
    using Kind = Transceiver::ModeStatusKind;
    using Status = Transceiver::ModeStatus;
    QFETCH (bool, replace_frequency);
    QFETCH (bool, replace_mode);
    QFETCH (bool, slow_refresh);
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    qint64 now = 0;
    rig.mode_now_ = [&] {return now;};
    rig.start (1);
    rig.mode_readable = true;
    RadioModePolicy policy;
    policy.configure (Transceiver::DIG_U);
    connect (&rig, &Transceiver::mode_status, &rig,
      [&] (Status const& status, unsigned sequence) {policy.observe (status, sequence);});
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 7074000, 0);
    state.mode (Transceiver::DIG_U);
    unsigned sequence = 2;
    if (replace_frequency || replace_mode)
      {
        rig.set (state, sequence++);
        QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
        state = request (20, replace_frequency ? 10136000 : 7074000, 0);
        state.mode (replace_mode ? Transceiver::USB : Transceiver::DIG_U);
        policy.configure (state.mode ());
      }
    int completed_operations = 0;
    auto slow_operation = [&] {
      now += 1600;
      ++completed_operations;
    };
    if (slow_refresh) rig.mode_refresh = slow_operation;
    else rig.rx_operation = [&] (Transceiver::Frequency value) {
      slow_operation ();
      rig.observe_rx (value);
    };

    rig.set (state, sequence);
    QCOMPARE (completed_operations, 1);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Preparing);
    QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
    QVERIFY (!policy.preparation_failed ());

    rig.report_mode (state.mode ());
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Observed);
    QCOMPARE (statuses.last ().at (1).toUInt (), sequence);
    QVERIFY (policy.ready ());
    QVERIFY (!policy.preparation_failed ());
  }

  void slow_repeated_mode_preparation_keeps_original_deadline ()
  {
    using Kind = Transceiver::ModeStatusKind;
    using Status = Transceiver::ModeStatus;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    qint64 now = 0;
    rig.mode_now_ = [&] {return now;};
    rig.start (1);
    rig.mode_readable = true;
    RadioModePolicy policy;
    policy.configure (Transceiver::DIG_U);
    connect (&rig, &Transceiver::mode_status, &rig,
      [&] (Status const& status, unsigned sequence) {policy.observe (status, sequence);});
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 7074000, 0);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);

    bool refresh_completed = false;
    rig.mode_refresh = [&] {
      now += 1600;
      refresh_completed = true;
    };
    rig.set (state, 3);
    QVERIFY (refresh_completed);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).kind, Kind::Unavailable);
    QCOMPARE (statuses.last ().at (1).toUInt (), 3u);
    QVERIFY (policy.yielded ());
    QVERIFY (policy.preparation_failed ());
    rig.report_mode (Transceiver::DIG_U);
    QVERIFY (policy.yielded ());
  }

  void unknown_or_transmitting_mode_is_not_an_override ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    rig.report_mode (Transceiver::UNK);
    rig.report_mode (Transceiver::CW, true);
    rig.meters ();
    QVERIFY (statuses.isEmpty ());
    rig.report_mode (Transceiver::CW);
    QCOMPARE (statuses.size (), 1);
    rig.report_mode (Transceiver::CW);
    QCOMPARE (statuses.size (), 1);
  }

  void unreadable_mode_during_preparation_reports_unavailable ()
  {
    using Kind = Transceiver::ModeStatusKind;
    using Status = Transceiver::ModeStatus;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.mode_readable = true;
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074000, 0);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    rig.report_mode (Transceiver::UNK);
    QTRY_COMPARE_WITH_TIMEOUT (qvariant_cast<Status> (statuses.last ().at (0)).kind,
                              Kind::Unavailable, 10000);
    QCOMPARE (qvariant_cast<Status> (statuses.last ().at (0)).mode, Transceiver::UNK);
  }

  void quantized_readback_completes_only_within_negotiated_resolution_data ()
  {
    QTest::addColumn<int> ("code");
    QTest::addColumn<int> ("delta");
    QTest::addColumn<bool> ("tx");
    QTest::addColumn<bool> ("established");
    for (auto code : {0, -1, 1, -2, 2, -3, 3})
      {
        auto const hz = code == 0 ? 1 : std::abs (code) == 1 ? 10 : std::abs (code) == 2 ? 20 : 100;
        QList<int> const deltas = code ? QList<int> {0, hz - 1, -(hz - 1), hz, -hz, hz + 1, -(hz + 1)}
                                      : QList<int> {0, 1, -1, 2, -2};
        for (auto tx : {false, true})
          for (auto delta : deltas)
            {
              auto name = QString {"code%1-%2-delta%3"}.arg (code).arg (tx ? "TX" : "RX").arg (delta);
              QTest::newRow (qPrintable (name)) << code << delta << tx << (std::abs (delta) < hz);
            }
      }
  }

  void quantized_readback_completes_only_within_negotiated_resolution ()
  {
    QFETCH (int, code);
    QFETCH (int, delta);
    QFETCH (bool, tx);
    QFETCH (bool, established);
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.resolution_code = code;
    rig.start (1);
    rig.readback_expected = true;
    auto const target = Radio::Frequency {144200003};
    auto state = request (10, target, target);
    state.frequency_request (tx ? Path::Rx : Path::Tx, {});
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (state, 2);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);
    auto const observed = static_cast<Radio::Frequency> (static_cast<Radio::FrequencyDelta> (target) + delta);
    if (tx) rig.observe_tx (observed);
    else rig.observe_rx (observed);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome,
              established ? Outcome::Established : Outcome::Pending);
    rig.readable = false;
    for (int i = 0; i < 10; ++i) rig.poll_complete ();
    rig.readable = true;
    for (int i = 0; i < 2; ++i)
      {
        rig.poll_complete ();
        QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome,
                  established ? Outcome::Established : Outcome::Pending);
      }
    rig.poll_complete ();
    auto const result = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (result.outcome, established ? Outcome::Established : Outcome::Failed);
    QCOMPARE (result.request.generation, quint64 {1});
    QCOMPARE (result.request.id, quint64 {tx ? 11u : 10u});
    QCOMPARE (result.request.path, tx ? Path::Tx : Path::Rx);
    QCOMPARE (result.request.target, target);
    if (established)
      {
        QCOMPARE (result.basis, Basis::Readback);
        QCOMPARE (result.applied, observed);
      }
  }

  void calibrated_quantized_readback_preserves_nominal_mapping_data ()
  {
    QTest::addColumn<int> ("code");
    QTest::addColumn<bool> ("tx");
    QTest::addColumn<double> ("intercept");
    for (auto code : {-1, 1, -2, 2, -3, 3})
      for (auto tx : {false, true})
        for (auto intercept : {-3., 3.})
          {
            auto name = QString {"code%1-%2-intercept%3"}.arg (code).arg (tx ? "TX" : "RX").arg (intercept);
            QTest::newRow (qPrintable (name)) << code << tx << intercept;
          }
  }

  void calibrated_quantized_readback_preserves_nominal_mapping ()
  {
    QFETCH (int, code);
    QFETCH (bool, tx);
    QFETCH (double, intercept);
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.resolution_code = code;
    rig.readback_expected = true;
    FrequencyAdapter adapter;
    adapter.new_connection ();
    std::optional<Result> completion;
    std::optional<Evidence> observation;
    connect (&rig, &Transceiver::resolution, [&] (int value) {
      adapter.resolution (FrequencyAdapter::resolution_hz (value));
    });
    connect (&rig, &Transceiver::frequency_observation, [&] (Evidence const& evidence) {
      if (auto translated = adapter.observe (evidence)) observation = *translated;
    });
    connect (&rig, &Transceiver::frequency_result, [&] (Result const& result) {
      if (auto translated = adapter.complete (result)) completion = *translated;
    });
    rig.start (1);
    FrequencyAdapter::Projection projection;
    projection.intercept = intercept;
    auto const nominal = Radio::Frequency {144200000};
    auto const path = tx ? Path::Tx : Path::Rx;
    Request intent {adapter.generation (), 10, path, nominal};
    QVERIFY (adapter.submit (intent, projection));
    auto command = adapter.take_dispatch (path);
    QVERIFY (command);
    QCOMPARE (command->target, static_cast<Radio::Frequency> (nominal + intercept));
    auto state = request (10, command->target, command->target);
    state.frequency_request (tx ? Path::Rx : Path::Tx, {});
    state.frequency_request (path, *command);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (state, 2);
    QVERIFY (completion);
    QCOMPARE (completion->outcome, Outcome::Pending);
    QVERIFY (!observation);
    if (tx) rig.observe_tx (nominal);
    else rig.observe_rx (nominal);
    QVERIFY (observation);
    QCOMPARE (observation->value, nominal);
    QVERIFY (same_operation (observation->operation, intent));
    QCOMPARE (observation->operation.target, intent.target);
    for (int i = 0; i < 3; ++i) rig.poll_complete ();
    auto const physical = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (physical.outcome, Outcome::Established);
    QCOMPARE (physical.basis, Basis::Readback);
    QCOMPARE (physical.applied, nominal);
    QVERIFY (same_operation (physical.request, *command));
    QCOMPARE (physical.request.target, command->target);
    QCOMPARE (completion->outcome, Outcome::Established);
    QCOMPARE (completion->applied, nominal);
    QCOMPARE (completion->request.target, intent.target);
    QCOMPARE (adapter.decode (path, nominal), nominal);
    QVERIFY (!adapter.snapshot (path).pending);
    QVERIFY (!adapter.snapshot (tx ? Path::Rx : Path::Tx).established);
  }

  void quantized_paths_complete_independently ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.resolution_code = -1;
    rig.readback_expected = true;
    rig.start (1);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    auto const state = request (10, 144200003, 144201003);
    rig.set (state, 2);
    rig.observe_rx (144200000);
    auto const rx = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (rx.request.id, quint64 {10});
    QCOMPARE (rx.request.path, Path::Rx);
    QCOMPARE (rx.outcome, Outcome::Established);
    rig.observe_tx (144201013);
    for (int i = 0; i < 2; ++i) rig.poll_complete ();
    for (auto const& arguments : results)
      {
        auto const result = qvariant_cast<Result> (arguments.at (0));
        if (result.request.path == Path::Tx) QCOMPARE (result.outcome, Outcome::Pending);
      }
    rig.poll_complete ();
    auto const tx = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (tx.request.id, quint64 {11});
    QCOMPARE (tx.request.path, Path::Tx);
    QCOMPARE (tx.request.target, state.tx_frequency ());
    QCOMPARE (tx.outcome, Outcome::Failed);
  }

  void restart_renegotiates_readback_resolution ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.resolution_code = -3;
    rig.readback_expected = true;
    rig.start (1);
    auto state = request (10, 144200003, 0);
    state.frequency_request (Path::Tx, {});
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (state, 2);
    rig.observe_rx (144199904);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Established);
    rig.resolution_code = 0;
    rig.start (3);
    rig.set (state, 4);
    rig.observe_rx (144200002);
    for (int i = 0; i < 2; ++i) rig.poll_complete ();
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);
    rig.poll_complete ();
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Failed);
  }

  void first_qsy_accepts_a_setter_after_passive_discovery_data ()
  {
    QTest::addColumn<bool> ("deliverBeforeSubmission");
    QTest::newRow ("discovery-before-submit") << true;
    QTest::newRow ("discovery-queued-at-submit") << false;
  }

  void first_qsy_accepts_a_setter_after_passive_discovery ()
  {
    QFETCH (bool, deliverBeforeSubmission);
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    FrequencyAdapter adapter;
    QObject receiver;
    std::optional<Result> completion;
    int oldReports = 0;
    connect (&rig, &Transceiver::frequency_observation, &receiver, [&] (Evidence const& report) {
      if (report.path == Path::Rx && !report.operation && report.value == 14074000) ++oldReports;
      adapter.observe (report);
    }, Qt::QueuedConnection);
    connect (&rig, &Transceiver::frequency_result, &receiver, [&] (Result const& result) {
      completion = adapter.complete (result);
    }, Qt::QueuedConnection);

    rig.start (1);
    if (deliverBeforeSubmission) QCoreApplication::sendPostedEvents (&receiver, QEvent::MetaCall);
    QCOMPARE (oldReports, deliverBeforeSubmission ? 1 : 0);
    Request const intent {adapter.generation (), 10, Path::Rx, 7074000};
    QVERIFY (adapter.submit (intent, {}));
    auto const command = adapter.take_dispatch (Path::Rx);
    QVERIFY (command);
    State state = rig.state ();
    state.frequency (command->target);
    state.frequency_request (*command);
    rig.set (state, 2);
    QCoreApplication::sendPostedEvents (&receiver, QEvent::MetaCall);
    QCOMPARE (oldReports, 1);
    QCOMPARE (rig.rx_commands, 1);
    QVERIFY (completion);
    QCOMPARE (completion->outcome, Outcome::Established);
    QCOMPARE (completion->basis, Basis::BackendOperation);
    QCOMPARE (completion->applied, intent.target);
    QVERIFY (adapter.snapshot (Path::Rx).established);
  }

  void both_paths_have_independent_results ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (request (10, 14074100, 14075200), 2);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (rig.tx_commands, 1);
    QCOMPARE (results.size (), 4);
    auto rx = qvariant_cast<Result> (results.at (1).at (0));
    auto tx = qvariant_cast<Result> (results.at (3).at (0));
    QCOMPARE (rx.request.path, Path::Rx);
    QCOMPARE (tx.request.path, Path::Tx);
    QCOMPARE (rx.outcome, Outcome::Established);
    QCOMPARE (tx.outcome, Outcome::Established);
    QCOMPARE (rx.basis, Basis::BackendOperation);
    QCOMPARE (tx.applied, Radio::Frequency {14075200});
  }

  void retained_reports_and_duplicate_commands_do_not_make_evidence ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto state = request (10, 14074100, 14075200);
    rig.set (state, 2);
    QSignalSpy observations {&rig, &Transceiver::frequency_observation};
    rig.meters ();
    rig.set (state, 3);
    QCOMPARE (observations.size (), 0);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (rig.tx_commands, 1);
  }

  void partial_application_and_transmit_deferral ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.tx_operation = [&] (Radio::Frequency) {rig.defer_tx ();};
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    auto state = request (10, 14074100, 14075200);
    rig.set (state, 2);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Deferred);
    QCOMPARE (rig.state ().frequency (), Radio::Frequency {14074100});
    QCOMPARE (rig.state ().tx_frequency (), Radio::Frequency {0});
    auto const deferred = qvariant_cast<Result> (results.last ().at (0));
    QVERIFY (deferred.start_serial);
    auto const firstRx = qvariant_cast<Result> (results.at (1).at (0));
    QVERIFY (firstRx.start_serial);
    rig.observe_tx (14075000);
    rig.tx_operation = {};
    results.clear ();
    rig.set (state, 3);
    auto const cachedRx = qvariant_cast<Result> (results.first ().at (0));
    QVERIFY (same_operation (cachedRx.request, firstRx.request));
    QVERIFY (cachedRx.start_serial == firstRx.start_serial);
    auto const retry = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (retry.outcome, Outcome::Established);
    QVERIFY (retry.start_serial);
    QVERIFY (*retry.start_serial > *deferred.start_serial);
    QCOMPARE (rig.state ().tx_frequency (), Radio::Frequency {14075200});
    QCOMPARE (rig.rx_commands, 1);
  }

  void mode_is_applied_while_a_transmit_request_stays_deferred ()
  {
    using Kind = Transceiver::ModeStatusKind;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.tx_operation = [&] (Radio::Frequency) {rig.defer_tx ();};
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074100, 14075200);
    state.mode (Transceiver::DIG_U);
    for (unsigned sequence = 2; sequence < 5; ++sequence)
      {
        statuses.clear ();
        rig.set (state, sequence);
        QVERIFY2 (!statuses.isEmpty (), "no mode status after the command");
        auto const kind = qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).kind;
        QVERIFY2 (kind == Kind::Applied,
                  qPrintable (QStringLiteral ("set %1: mode status kind %2, mode commands %3")
                              .arg (sequence).arg (static_cast<int> (kind)).arg (rig.mode_commands)));
      }
    QCOMPARE (rig.mode_commands, 1);
  }

  void mode_waits_while_an_rx_request_is_deferred ()
  {
    using Kind = Transceiver::ModeStatusKind;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.rx_operation = [&] (Radio::Frequency) {rig.defer_rx ();};
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074100, 14075200);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    QCOMPARE (rig.mode_commands, 0);
    QVERIFY (!statuses.isEmpty ());
    QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).kind, Kind::Preparing);
    rig.rx_operation = {};
    statuses.clear ();
    rig.set (state, 3);
    QCOMPARE (rig.mode_commands, 1);
    QVERIFY (!statuses.isEmpty ());
    QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).kind, Kind::Applied);
  }

  void held_mode_is_not_observed_from_the_old_frequency ()
  {
    using Kind = Transceiver::ModeStatusKind;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.mode_readable = true;
    rig.mode_refresh = [&] {rig.report_mode (Transceiver::DIG_U);};
    rig.rx_operation = [&] (Radio::Frequency) {rig.defer_rx ();};
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074100, 14075200);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    // The radio is still on the old band and reports the mode that is wanted.
    rig.report_mode (Transceiver::DIG_U);
    rig.report_mode (Transceiver::DIG_U);
    for (auto const& status : statuses)
      QVERIFY2 (qvariant_cast<Transceiver::ModeStatus> (status.at (0)).kind == Kind::Preparing,
                "a mode was published while the QSY waited");
  }

  void retried_mode_does_not_reuse_a_readback_taken_while_held ()
  {
    using Kind = Transceiver::ModeStatusKind;
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.mode_readable = true;
    rig.rx_operation = [&] (Radio::Frequency) {rig.defer_rx ();};
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    auto state = request (10, 14074100, 14075200);
    state.mode (Transceiver::DIG_U);
    rig.set (state, 2);
    // The radio is still on the old band and reports the mode that is wanted.
    rig.report_mode (Transceiver::DIG_U);
    // The retry goes through, but nothing has been read back from the new
    // frequency yet.
    rig.rx_operation = [] (Radio::Frequency) {};
    statuses.clear ();
    rig.set (state, 3);
    QVERIFY (!statuses.isEmpty ());
    for (auto const& status : statuses)
      QVERIFY2 (qvariant_cast<Transceiver::ModeStatus> (status.at (0)).kind != Kind::Observed,
                "the retry was answered by the readback taken while held");
  }

  void pending_readback_and_terminal_failure_are_distinct ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.rx_operation = [] (Radio::Frequency) {};
    rig.tx_operation = [] (Radio::Frequency) {};
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (request (10, 14074100, 14075200), 2);
    rig.observe_rx (14074100);
    auto const established = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (established.outcome, Outcome::Established);
    QCOMPARE (established.basis, Basis::Readback);
    rig.expire ();
    auto const failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (failed.request.path, Path::Tx);
    QCOMPARE (failed.outcome, Outcome::Failed);
  }

  void tx_can_establish_while_rx_is_deferred ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.rx_operation = [&] (Radio::Frequency) {rig.defer_rx ();};
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (request (10, 14074100, 14075200), 2);
    QCOMPARE (qvariant_cast<Result> (results.at (1).at (0)).outcome, Outcome::Deferred);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Established);
    QCOMPARE (rig.state ().frequency (), Radio::Frequency {14074000});
    QCOMPARE (rig.state ().tx_frequency (), Radio::Frequency {14075200});
  }

  void failed_tx_does_not_revoke_established_rx ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.tx_operation = [] (Radio::Frequency) {throw std::runtime_error {"TX unavailable"};};
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (request (10, 14074100, 14075200), 2);
    QCOMPARE (qvariant_cast<Result> (results.at (1).at (0)).outcome, Outcome::Established);
    auto const failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (failed.outcome, Outcome::Failed);
    QCOMPARE (failed.request.path, Path::Tx);
    QCOMPARE (failed.failure_reason, QStringLiteral ("TX unavailable"));
  }

  void unchanged_frequency_still_applies_a_mode_change ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto state = request (10, 14074100, 14075200);
    state.mode (Transceiver::USB);
    rig.set (state, 2);
    state.mode (Transceiver::LSB);
    rig.set (state, 3);
    QCOMPARE (rig.state ().mode (), Transceiver::LSB);
    QCOMPARE (rig.mode_commands, 2);
  }

  void nested_requests_keep_their_immutable_identity ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto first = request (10, 14074100, 0);
    auto second = request (20, 14074200, 0);
    bool nested = false;
    rig.rx_operation = [&] (Radio::Frequency value)
      {
        if (!nested)
          {
            nested = true;
            rig.set (second, 99);
            rig.observe_rx (value);
          }
        else rig.defer_rx ();
      };
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (first, 2);
    bool first_established = false;
    bool second_deferred = false;
    for (auto const& arguments : results)
      {
        auto const result = qvariant_cast<Result> (arguments.at (0));
        first_established |= result.request.id == 10 && result.outcome == Outcome::Established;
        second_deferred |= result.request.id == 20 && result.outcome == Outcome::Deferred;
      }
    QVERIFY (first_established);
    QVERIFY (second_deferred);
  }

  void logical_tx_provenance_survives_physical_rx_and_restore ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto rx = request (10, 14074100, 0);
    rig.set (rx, 2);
    auto tx = rx;
    tx.frequency (14075200);
    tx.frequency_request (Path::Rx, {1, 20, Path::Tx, 14075200});
    QSignalSpy observations {&rig, &Transceiver::frequency_observation};
    rig.set (tx, 3);
    auto evidence = qvariant_cast<Evidence> (observations.last ().at (0));
    QCOMPARE (evidence.path, Path::Tx);
    QCOMPARE (evidence.operation.id, quint64 {20});
    rig.set (rx, 4);
    QCOMPARE (rig.state ().frequency (), Radio::Frequency {14074100});
    QCOMPARE (rig.rx_commands, 3);
  }

  void readable_path_waits_for_actual_application_after_command_acceptance ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.readback_expected = true;
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    QSignalSpy evidence {&rig, &Transceiver::frequency_observation};
    auto state = request (10, 14074100, 0);
    rig.set (state, 2);
    QCOMPARE (qvariant_cast<Result> (results.at (1).at (0)).outcome, Outcome::Pending);
    QCOMPARE (evidence.size (), 0);
    rig.set (state, 3);
    QCOMPARE (rig.rx_commands, 1);
    rig.observe_rx (14074000);
    rig.poll_complete ();
    auto const old = qvariant_cast<Evidence> (evidence.last ().at (0));
    QCOMPARE (old.operation.id, quint64 {10});
    QCOMPARE (old.value, Radio::Frequency {14074000});
    for (auto const& arguments : results)
      {
        auto const result = qvariant_cast<Result> (arguments.at (0));
        if (result.request.path == Path::Rx) QVERIFY (result.outcome != Outcome::Established);
      }
    rig.observe_rx (14074100);
    auto const established = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (established.request.id, quint64 {10});
    QCOMPARE (established.outcome, Outcome::Established);
    QCOMPARE (established.basis, Basis::Readback);
  }

  void readable_path_mismatch_expires_after_three_eligible_polls ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.readback_expected = true;
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (request (10, 14074100, 0), 2);
    rig.readable = false;
    for (int i = 0; i < 10; ++i) rig.poll_complete ();
    for (int i = 0; i < 2; ++i)
      {
        rig.readable = true;
        rig.observe_rx (14074000);
        rig.poll_complete ();
        for (auto const& arguments : results)
          QVERIFY (qvariant_cast<Result> (arguments.at (0)).outcome != Outcome::Failed);
      }
    rig.observe_rx (14074000);
    rig.poll_complete ();
    auto const failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (failed.request.id, quint64 {10});
    QCOMPARE (failed.outcome, Outcome::Failed);
  }

  void optimistic_current_value_does_not_establish_a_new_request ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.readback_expected = true;
    rig.set (request (10, 14074100, 0), 2);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (request (20, 14074100, 0), 3);
    QCOMPARE (rig.rx_commands, 2);
    for (auto const& arguments : results)
      {
        auto const result = qvariant_cast<Result> (arguments.at (0));
        if (result.request.path == Path::Rx) QCOMPARE (result.outcome, Outcome::Pending);
      }
  }

  void physical_rx_restore_defers_its_pending_logical_tx ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    auto rx = request (10, 14074100, 0);
    rig.set (rx, 2);
    rig.readback_expected = true;
    auto tx = rx;
    tx.frequency (14075200);
    tx.frequency_request (Path::Rx, {1, 20, Path::Tx, 14075200});
    rig.set (tx, 3);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.set (rx, 4);
    QVERIFY (!results.isEmpty ());
    auto const deferred = qvariant_cast<Result> (results.first ().at (0));
    QCOMPARE (deferred.request.id, quint64 {20});
    QCOMPARE (deferred.request.path, Path::Tx);
    QCOMPARE (deferred.outcome, Outcome::Deferred);
    rig.observe_rx (14074100);
    auto const restored = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (restored.request.id, quint64 {10});
    QCOMPARE (restored.request.path, Path::Rx);
    QCOMPARE (restored.outcome, Outcome::Established);
  }

  void rx_only_request_does_not_leak_observed_other_vfo_into_subsequent_ptt ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.observe_tx (147040000);
    rig.observe_split (false);
    QCOMPARE (rig.tx_commands, 0);

    State rx_qsy;
    rx_qsy.online (true);
    rx_qsy.frequency (144174000);
    rx_qsy.frequency_request ({1, 10, Path::Rx, 144174000});
    rig.set (rx_qsy, 2);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (rig.tx_commands, 0);

    State housekeeping;
    housekeeping.online (true);
    housekeeping.frequency (144174000);
    housekeeping.txvolume (0.5);
    rig.set (housekeeping, 3);
    QCOMPARE (rig.tx_commands, 0);

    State key_down;
    key_down.online (true);
    key_down.frequency (144174000);
    key_down.ptt (true);
    rig.set (key_down, 4);
    QCOMPARE (rig.tx_commands, 0);
    QVERIFY (rig.state ().ptt ());
    QVERIFY (!rig.state ().split ());

    key_down.ptt (false);
    rig.set (key_down, 5);
    QCOMPARE (rig.tx_commands, 0);
    QVERIFY (!rig.state ().ptt ());
  }

  void rx_only_request_preserves_external_manual_split_across_ptt_and_shutdown ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.observe_split (true);
    rig.observe_tx (14079000);

    State rx_qsy;
    rx_qsy.online (true);
    rx_qsy.frequency (14074500);
    rx_qsy.frequency_request ({1, 10, Path::Rx, 14074500});
    rig.set (rx_qsy, 2);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (rig.tx_commands, 0);

    State key_down;
    key_down.online (true);
    key_down.frequency (14074500);
    key_down.tx_frequency_command (false);
    key_down.ptt (true);
    rig.set (key_down, 3);
    QCOMPARE (rig.tx_commands, 0);
    QVERIFY (rig.state ().ptt ());
    QVERIFY (rig.state ().split ());

    key_down.ptt (false);
    rig.set (key_down, 4);
    rig.stop ();
    QCOMPARE (rig.tx_commands, 0);
  }

  void deferred_tx_request_does_not_leak_observed_other_vfo_into_requested_tx ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.observe_tx (147040000);
    rig.tx_operation = [&] (Radio::Frequency) {rig.defer_tx ();};

    State tx_req;
    tx_req.online (true);
    tx_req.frequency (14074000);
    tx_req.tx_frequency (14075000);
    tx_req.split (true);
    tx_req.frequency_request ({1, 10, Path::Tx, 14075000});
    rig.set (tx_req, 2);
    QCOMPARE (rig.tx_commands, 1);

    // An untagged simplex update after cancelling the deferred request must not
    // compare 0 against the passive 147.040 MHz observation and call do_tx_frequency(0).
    State simplex;
    simplex.online (true);
    simplex.frequency (14074000);
    rig.set (simplex, 3);
    QCOMPARE (rig.tx_commands, 1);
  }

  void non_tx_authority_command_never_writes_or_retries_tx_frequency ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.readback_expected = true;
    rig.resolution_code = 1;
    rig.start (1);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    rig.observe_tx (147040000);

    rig.tx_operation = [&] (Radio::Frequency value) {
      rig.update_split (true);
      rig.update_other_frequency (value - 4, Basis::Readback);
    };
    State first;
    first.online (true);
    first.frequency (14074000);
    first.tx_frequency (14075000);
    first.split (true);
    first.frequency_request ({1, 1, Path::Tx, 14075000});
    rig.set (first, 2);
    QCOMPARE (rig.tx_commands, 1);
    QVERIFY (!results.isEmpty ());
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Established);

    rig.tx_operation = [&] (Radio::Frequency) {
      rig.update_split (true);
      rig.defer_tx ();
    };
    State second;
    second.online (true);
    second.frequency (14074000);
    second.tx_frequency (14076000);
    second.split (true);
    second.frequency_request ({1, 2, Path::Tx, 14076000});
    rig.set (second, 3);
    QCOMPARE (rig.tx_commands, 2);

    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Deferred);
    State vol_with_tag = second;
    vol_with_tag.txvolume (0.5);
    vol_with_tag.tx_frequency_command (false);
    rig.set (vol_with_tag, 4);
    QCOMPARE (rig.tx_commands, 2);

    State vol_rolled_back;
    vol_rolled_back.online (true);
    vol_rolled_back.frequency (14074000);
    vol_rolled_back.tx_frequency (14075000); // differs from rounded 14074996 in requested_
    vol_rolled_back.split (true);
    vol_rolled_back.txvolume (0.6);
    vol_rolled_back.tx_frequency_command (false);
    rig.set (vol_rolled_back, 5);
    QCOMPARE (rig.tx_commands, 2);

    State vol_simplex;
    vol_simplex.online (true);
    vol_simplex.frequency (14074000);
    vol_simplex.txvolume (0.7);
    vol_simplex.tx_frequency_command (false);
    rig.set (vol_simplex, 6);
    QCOMPARE (rig.tx_commands, 2);
  }

  void key_down_prepares_tx_after_rx_change_data ()
  {
    QTest::addColumn<bool> ("tagged_rx");
    QTest::newRow ("tagged RX request") << true;
    QTest::newRow ("untagged RX change") << false;
  }

  void key_down_prepares_tx_after_rx_change ()
  {
    QFETCH (bool, tagged_rx);
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    State key_down;
    key_down.online (true);
    key_down.frequency (14074500);
    key_down.tx_frequency (14076500);
    key_down.split (true);
    key_down.ptt (true);
    if (tagged_rx) key_down.frequency_request ({1, 10, Path::Rx, key_down.frequency ()});
    rig.tx_operation = [&] (Radio::Frequency target) {
      QCOMPARE (rig.state ().frequency (), key_down.frequency ());
      QVERIFY (!rig.state ().ptt ());
      rig.observe_tx (target);
      rig.observe_split (true);
    };
    rig.set (key_down, 2);
    QCOMPARE (rig.tx_commands, 1);
    QCOMPARE (rig.state ().tx_frequency (), key_down.tx_frequency ());
    QVERIFY (rig.state ().ptt ());
  }

  void explicit_simplex_key_down_clears_split_enabled_by_deferred_tx ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.observe_tx (147040000);
    State split;
    split.online (true);
    split.frequency (14074000);
    split.tx_frequency (14075000);
    split.frequency_request ({1, 10, Path::Tx, split.tx_frequency ()});
    rig.tx_operation = [&] (Radio::Frequency) {
      rig.observe_split (true);
      rig.defer_tx ();
    };
    rig.set (split, 2);
    QCOMPARE (rig.tx_commands, 1);
    QVERIFY (rig.state ().split ());

    State simplex;
    simplex.online (true);
    simplex.frequency (14074000);
    simplex.tx_frequency_command (true);
    simplex.ptt (true);
    rig.tx_operation = [&] (Radio::Frequency target) {
      QCOMPARE (target, Radio::Frequency {0});
      QVERIFY (!rig.state ().ptt ());
      rig.observe_split (false);
    };
    rig.set (simplex, 3);
    QCOMPARE (rig.tx_commands, 2);
    QVERIFY (!rig.state ().split ());
    QVERIFY (rig.state ().ptt ());
  }

  void non_rx_authority_command_never_writes_defers_or_retries_rx_frequency ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.readback_expected = true;
    rig.resolution_code = 1;
    rig.start (1);
    QSignalSpy results {&rig, &Transceiver::frequency_result};

    // Issue a tagged RX QSY and withhold its readback so the request stays Pending.
    State qsy;
    qsy.online (true);
    qsy.frequency (14075000);
    qsy.frequency_request ({1, 1, Path::Rx, 14075000});
    rig.set (qsy, 2);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);

    // An audio update (period/blocksize) carrying no RX authority must not overwrite
    // Pending with Deferred or touch the dial, even if a stale tag is present.
    auto const results_before_audio = results.size ();
    State audio_update = qsy;
    audio_update.rx_frequency_command (false);
    audio_update.period (15.0);
    rig.set (audio_update, 3);
    audio_update.blocksize (1024);
    rig.set (audio_update, 4);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (results.size (), results_before_audio);

    // A volume update with a stale or quantized target and no RX authority issues zero writes.
    State vol_update;
    vol_update.online (true);
    vol_update.frequency (14074000);
    vol_update.rx_frequency_command (false);
    vol_update.txvolume (0.5);
    rig.set (vol_update, 5);
    QCOMPARE (rig.rx_commands, 1);

    // Delivering the quantized readback establishes the original Pending request.
    rig.observe_rx (14074996);
    auto const established = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (established.request.id, quint64 {1});
    QCOMPARE (established.outcome, Outcome::Established);
    QCOMPARE (established.basis, Basis::Readback);
    QCOMPARE (established.applied, Radio::Frequency {14074996});

    // Follow-up volume update carrying the unrounded nominal target still issues zero writes.
    State post_vol;
    post_vol.online (true);
    post_vol.frequency (14075000); // differs from rounded 14074996 in requested_
    post_vol.rx_frequency_command (false);
    post_vol.txvolume (0.6);
    rig.set (post_vol, 6);
    QCOMPARE (rig.rx_commands, 1);
  }

  void untagged_setter_echo_reports_backend_operation_and_requires_readback ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.readback_expected = true;
    rig.start (1);
    QSignalSpy observations {&rig, &Transceiver::frequency_observation};
    QSignalSpy results {&rig, &Transceiver::frequency_result};

    // Untagged RX and TX setter echoes must be labeled BackendOperation, never Readback.
    State untagged_rx;
    untagged_rx.online (true);
    untagged_rx.frequency (14075000);
    untagged_rx.tx_frequency_command (false);
    rig.set (untagged_rx, 2);
    QCOMPARE (rig.rx_commands, 1);
    QVERIFY (!observations.isEmpty ());
    auto const rx_ev = qvariant_cast<Evidence> (observations.last ().at (0));
    QCOMPARE (rx_ev.path, Path::Rx);
    QCOMPARE (rx_ev.basis, Basis::BackendOperation);

    // A subsequent tagged RX request for the same frequency must NOT short-circuit on the
    // untagged setter echo; it must run the setter and wait for genuine Readback.
    State tagged_rx;
    tagged_rx.online (true);
    tagged_rx.frequency (14075000);
    tagged_rx.frequency_request ({1, 10, Path::Rx, 14075000});
    tagged_rx.tx_frequency_command (false);
    rig.set (tagged_rx, 3);
    QCOMPARE (rig.rx_commands, 2);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);

    // Untagged TX setter echo while a tagged TX request is Pending must NOT establish it.
    State tagged_tx;
    tagged_tx.online (true);
    tagged_tx.frequency (14075000);
    tagged_tx.rx_frequency_command (false);
    tagged_tx.tx_frequency (14076000);
    tagged_tx.split (true);
    tagged_tx.frequency_request ({1, 11, Path::Tx, 14076000});
    rig.set (tagged_tx, 4);
    QCOMPARE (rig.tx_commands, 1);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);

    State key_down;
    key_down.online (true);
    key_down.frequency (14075000);
    key_down.rx_frequency_command (false);
    key_down.tx_frequency (14076000);
    key_down.split (true);
    key_down.ptt (true);
    rig.set (key_down, 5);
    QCOMPARE (rig.tx_commands, 2);
    // Still Pending until real Readback arrives.
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);

    rig.observe_rx (14075000);
    rig.observe_tx (14076000);
    bool rx_established = false;
    bool tx_established = false;
    for (auto const& args : results)
      {
        auto const r = qvariant_cast<Result> (args.at (0));
        if (r.request.id == 10 && r.outcome == Outcome::Established && r.basis == Basis::Readback)
          rx_established = true;
        if (r.request.id == 11 && r.outcome == Outcome::Established && r.basis == Basis::Readback)
          tx_established = true;
      }
    QVERIFY (rx_established);
    QVERIFY (tx_established);
  }

  void mode_only_command_without_rx_authority_preserves_actual_dial ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    // Operator manually tuned the dial to 14.079 MHz before a stale mode-only command arrived.
    rig.observe_rx (14079000);
    State mode_only;
    mode_only.online (true);
    mode_only.frequency (14074000); // stale GUI cache
    mode_only.rx_frequency_command (false);
    mode_only.tx_frequency_command (false);
    mode_only.mode (Transceiver::DIG_U);
    rig.set (mode_only, 2);
    QCOMPARE (rig.rx_commands, 1);
    QCOMPARE (rig.last_rx_written, Radio::Frequency {14079000});
  }

  void custom_stabilize_budgets_govern_frequency_and_mode_confirmation ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.readback_expected = true;
    rig.mode_readable = true;
    rig.stabilize_polls = 6;
    rig.mode_timeout_ms = 5000;
    qint64 clock = 1000;
    rig.mode_now_ = [&] {return clock;};
    rig.start (1);

    QSignalSpy results {&rig, &Transceiver::frequency_result};
    QSignalSpy statuses {&rig, &Transceiver::mode_status};
    State qsy;
    qsy.online (true);
    qsy.frequency (14075000);
    qsy.mode (Transceiver::DIG_U);
    qsy.frequency_request ({1, 1, Path::Rx, 14075000});
    qsy.tx_frequency_command (false);
    rig.set (qsy, 2);

    // Survives past the default 3-poll and 1500 ms windows.
    for (int poll = 0; poll < 5; ++poll)
      {
        rig.observe_rx (14074000);
        rig.poll_complete ();
      }
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);

    clock += 4000;
    rig.set (qsy, 3);
    QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).kind,
              Transceiver::ModeStatusKind::Preparing);

    // Readback on the final poll confirms both frequency and mode.
    rig.observe_rx (14075000);
    rig.poll_complete ();
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Established);
    rig.report_mode (Transceiver::DIG_U);
    QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).kind,
              Transceiver::ModeStatusKind::Observed);
    QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0)).mode,
              Transceiver::DIG_U);
  }

  void untagged_rx_write_supersedes_pending_tx_request_on_rx_slot ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.readback_expected = true;
    rig.start (1);

    QSignalSpy results {&rig, &Transceiver::frequency_result};
    // Simulate Fake It key-down placing a Path::Tx request onto the physical RX slot.
    State key_down;
    key_down.online (true);
    key_down.frequency (14074500);
    key_down.frequency_request (Path::Rx, {1, 7, Path::Tx, 14074500});
    key_down.tx_frequency_command (false);
    key_down.ptt (true);
    rig.set (key_down, 2);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Pending);

    // Key-up restores the RX dial without a tagged RX request (e.g. startup or manual dial).
    State key_up;
    key_up.online (true);
    key_up.frequency (14074000);
    key_up.rx_frequency_command (true);
    key_up.tx_frequency_command (false);
    key_up.ptt (false);
    rig.set (key_up, 3);
    auto const superseded = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (superseded.request.id, quint64 {7});
    QCOMPARE (superseded.request.path, Path::Tx);
    QCOMPARE (superseded.outcome, Outcome::Deferred);

    // Subsequent RX polls must not fail the superseded TX request.
    auto const before_polls = results.size ();
    for (int poll = 0; poll < 5; ++poll)
      {
        rig.observe_rx (14074000);
        rig.poll_complete ();
      }
    QCOMPARE (results.size (), before_polls);
  }

  void poll_timeout_reports_only_fresh_readback ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    rig.readback_expected = true;
    QSignalSpy results {&rig, &Transceiver::frequency_result};

    // Fresh mismatching RX readback must be reported with Basis::Readback.
    auto rx_only = request (10, 14075000, 0);
    rx_only.frequency_request (Path::Tx, {});
    rig.set (rx_only, 2);
    rig.observe_rx (14074500);
    for (int i = 0; i < 3; ++i) rig.poll_complete ();
    auto const rx_failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (rx_failed.request.id, quint64 {10});
    QCOMPARE (rx_failed.outcome, Outcome::Failed);
    QCOMPARE (rx_failed.basis, Basis::Readback);
    QCOMPARE (rx_failed.applied, Radio::Frequency {14074500});

    // Optimistic TX update with no subsequent TX readback (even while RX polls
    // continue and report split still OFF) must keep the pre-write value,
    // Basis::Retained, and the polled split state (not optimistic split ON).
    rig.start (3);
    rig.observe_tx (14074100);
    State tx_only;
    tx_only.online (true);
    tx_only.frequency (14074000);
    tx_only.rx_frequency_command (false);
    tx_only.tx_frequency (14074500);
    tx_only.split (true);
    tx_only.frequency_request ({1, 20, Path::Tx, 14074500});
    rig.set (tx_only, 4);
    for (int i = 0; i < 3; ++i)
      {
        rig.observe_rx (14074000);
        rig.observe_split (false);
        rig.poll_complete ();
      }
    auto const tx_failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (tx_failed.request.id, quint64 {20});
    QCOMPARE (tx_failed.outcome, Outcome::Failed);
    QCOMPARE (tx_failed.basis, Basis::Retained);
    QCOMPARE (tx_failed.applied, Radio::Frequency {14074100});
    QCOMPARE (tx_failed.observed_split, std::optional<bool> {false});

    // A zero TX readback (e.g. VFO B reported as 0) must not count as a fresh
    // readback, and omitting split polls after the TX write leaves observed_split empty.
    rig.start (5);
    rig.observe_tx (14074100);
    tx_only.frequency_request ({1, 21, Path::Tx, 14074600});
    tx_only.tx_frequency (14074600);
    rig.set (tx_only, 6);
    for (int i = 0; i < 3; ++i)
      {
        rig.observe_tx (0);
        rig.poll_complete ();
      }
    auto const zero_tx_failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (zero_tx_failed.request.id, quint64 {21});
    QCOMPARE (zero_tx_failed.outcome, Outcome::Failed);
    QCOMPARE (zero_tx_failed.basis, Basis::Retained);
    QCOMPARE (zero_tx_failed.applied, Radio::Frequency {14074100});
    QVERIFY (!zero_tx_failed.observed_split.has_value ());

    // A setter that leaves prior Basis::Readback untouched without a fresh poll
    // must still report Basis::Retained on timeout.
    rig.start (7);
    rig.rx_operation = [] (Radio::Frequency) {};
    auto silent_rx = request (30, 14076000, 0);
    silent_rx.frequency_request (Path::Tx, {});
    rig.set (silent_rx, 8);
    for (int i = 0; i < 3; ++i) rig.poll_complete ();
    auto const silent_failed = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (silent_failed.request.id, quint64 {30});
    QCOMPARE (silent_failed.outcome, Outcome::Failed);
    QCOMPARE (silent_failed.basis, Basis::Retained);
    QCOMPARE (silent_failed.applied, Radio::Frequency {14074000});
  }

  void repeated_nested_failure_is_reported_once_per_connection ()
  {
    Transceiver::logger_type logger;
    FrequencyRig rig {&logger};
    rig.start (1);
    QSignalSpy failures {&rig, &Transceiver::failure};
    rig.fail ();
    rig.fail ();
    QCOMPARE (failures.size (), 1);
    rig.start (2);
    rig.fail ();
    QCOMPARE (failures.size (), 2);
  }
};

QTEST_GUILESS_MAIN (TestTransceiverFrequency)
#include "test_transceiver_frequency.moc"
