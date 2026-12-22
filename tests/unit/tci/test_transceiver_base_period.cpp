#include "Transceiver/TransceiverBase.hpp"

#include <stdexcept>

#include <boost/log/keywords/channel.hpp>

#include <QSignalSpy>
#include <QtTest>

namespace
{
  class PeriodRecordingTransceiver final
    : public TransceiverBase
  {
  public:
    explicit PeriodRecordingTransceiver (logger_type * logger)
      : TransceiverBase {logger, nullptr}
    {
    }

    QVector<double> applied_periods;
    QStringList events;
    QVector<int> rx_antennas;
    QVector<int> tx_antennas;
    QVector<double> iq_centers;
    QVector<bool> ptt_calls;
    double backend_period {15.0};
    bool fail_next_period {false};
    bool accept_iq_center {true};

  protected:
    int do_start () override {return 0;}
    void do_stop () override {backend_period = 15.0;}
    void do_frequency (Frequency, MODE, bool) override {}
    void do_tx_frequency (Frequency, MODE, bool) override {}
    void do_mode (MODE) override {}
    void do_ptt (bool on) override {ptt_calls.append (on); update_PTT (on);}

    void do_period (double period) override
    {
      events.append (QStringLiteral ("period"));
      if (fail_next_period)
        {
          fail_next_period = false;
          throw std::runtime_error {"period rejected"};
        }
      backend_period = period;
      applied_periods.append (period);
    }

    void do_modulator_start (TxEvidence::TxRequest const&) override
    {
      events.append (QStringLiteral ("modulator"));
    }

    void do_rx_antenna (int antenna) override {rx_antennas.append (antenna);}
    void do_tx_antenna (int antenna) override {tx_antennas.append (antenna);}
    bool do_iq_center (double hz) override {iq_centers.append (hz); return accept_iq_center;}
  };

  Transceiver::TransceiverState online_state ()
  {
    Transceiver::TransceiverState state;
    state.online (true);
    return state;
  }
}

class TestTransceiverBasePeriod final
  : public QObject
{
  Q_OBJECT

private slots:
  void initial_period_is_applied_even_when_it_matches_state_default ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    QVector<double> expected {120.0};

    rig.set (online_state (), 1);

    QCOMPARE (rig.applied_periods, expected);
    QCOMPARE (rig.backend_period, 120.0);
  }

  void unchanged_period_is_not_reapplied ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    QVector<double> expected {120.0};

    rig.set (state, 1);
    rig.set (state, 2);

    QCOMPARE (rig.applied_periods, expected);
  }

  void changed_period_is_applied_once ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    QVector<double> expected {120.0, 15.0};

    rig.set (state, 1);
    state.period (15.0);
    rig.set (state, 2);
    rig.set (state, 3);

    QCOMPARE (rig.applied_periods, expected);
    QCOMPARE (rig.backend_period, 15.0);
  }

  void period_is_reapplied_after_restart ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    QVector<double> expected {120.0, 120.0};

    rig.set (state, 1);
    rig.stop ();
    rig.start (2);
    state = online_state ();
    rig.set (state, 3);

    QCOMPARE (rig.applied_periods, expected);
    QCOMPARE (rig.backend_period, 120.0);
  }

  void period_is_applied_before_modulator_start ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    QStringList expected {QStringLiteral ("period"),
                          QStringLiteral ("modulator")};
    state.tx_audio (true);

    rig.set (state, 1);

    QCOMPARE (rig.events, expected);
  }

  void failed_period_is_retried ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    QSignalSpy failures {&rig, &Transceiver::failure};
    auto state = online_state ();
    QVector<double> expected {120.0};
    rig.fail_next_period = true;

    rig.set (state, 1);
    rig.set (state, 2);

    QCOMPARE (failures.count (), 1);
    QCOMPARE (rig.applied_periods, expected);
    QCOMPARE (rig.backend_period, 120.0);
  }

  void receive_antenna_never_sends_a_transmit_antenna ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    rig.set (state, 1);
    state.rx_antenna (6);
    rig.set (state, 2);
    state.rx_antenna (2);
    rig.set (state, 3);

    QVector<int> const rx {6, 2};
    QCOMPARE (rig.rx_antennas, rx);
    QVERIFY (rig.tx_antennas.isEmpty ());
  }

  void transmit_antenna_is_sent_only_when_it_changes ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    rig.set (state, 1);
    state.tx_antenna (4);
    rig.set (state, 2);
    rig.set (state, 3);
    state.rx_antenna (5);
    rig.set (state, 4);
    state.tx_antenna (0);
    rig.set (state, 5);

    QVector<int> const tx {4, 0};
    QCOMPARE (rig.tx_antennas, tx);
    QVector<int> const rx {5};
    QCOMPARE (rig.rx_antennas, rx);
  }

  void the_iq_center_is_sent_only_when_it_changes ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    auto state = online_state ();
    rig.set (state, 1);
    state.iq_center (7057800.0);
    rig.set (state, 2);
    rig.set (state, 3);
    state.rx_antenna (3);
    rig.set (state, 4);
    state.iq_center (0.0);
    rig.set (state, 5);

    QVector<double> const centers {7057800.0, 0.0};
    QCOMPARE (rig.iq_centers, centers);
  }

  void a_refused_iq_center_is_sent_again_until_the_radio_takes_it ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    rig.accept_iq_center = false;
    auto state = online_state ();
    rig.set (state, 1);
    state.iq_center (7057800.0);
    rig.set (state, 2);
    rig.set (state, 3);
    rig.accept_iq_center = true;
    rig.set (state, 4);
    rig.set (state, 5);

    QVector<double> const centers {7057800.0, 7057800.0, 7057800.0};
    QCOMPARE (rig.iq_centers, centers);
  }

  void a_refused_iq_center_does_not_hold_back_the_ptt ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    rig.accept_iq_center = false;
    auto state = online_state ();
    rig.set (state, 1);
    state.iq_center (7057800.0);
    rig.set (state, 2);

    // the center is still refused: the key-down and the key-up of the period are sent
    state.ptt (true);
    rig.set (state, 3);
    state.ptt (false);
    rig.set (state, 4);

    QVector<bool> const ptt {true, false};
    QCOMPARE (rig.ptt_calls, ptt);
  }

  void an_iq_center_taken_on_the_key_up_state_does_not_hold_back_the_key_up ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    rig.accept_iq_center = false;
    auto state = online_state ();
    rig.set (state, 1);
    state.iq_center (7057800.0);
    rig.set (state, 2);

    state.ptt (true);
    rig.set (state, 3);

    // the radio takes the center again with the state that ends the transmission
    rig.accept_iq_center = true;
    state.ptt (false);
    rig.set (state, 4);

    QVector<double> const centers {7057800.0, 7057800.0, 7057800.0};
    QCOMPARE (rig.iq_centers, centers);
    QVector<bool> const ptt {true, false};
    QCOMPARE (rig.ptt_calls, ptt);
  }

  void an_iq_center_taken_on_the_key_down_state_does_not_hold_back_the_key_down ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    PeriodRecordingTransceiver rig {&logger};
    rig.accept_iq_center = false;
    auto state = online_state ();
    rig.set (state, 1);
    state.iq_center (7057800.0);
    rig.set (state, 2);

    rig.accept_iq_center = true;
    state.ptt (true);
    rig.set (state, 3);

    QVector<bool> const ptt {true};
    QCOMPARE (rig.ptt_calls, ptt);
  }
};

QTEST_GUILESS_MAIN (TestTransceiverBasePeriod)

#include "test_transceiver_base_period.moc"
