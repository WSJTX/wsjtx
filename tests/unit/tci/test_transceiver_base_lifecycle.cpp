#include "Transceiver/TransceiverBase.hpp"

#include <stdexcept>
#include <boost/log/keywords/channel.hpp>
#include <QtTest>

namespace
{
  class FailingStopTransceiver final : public TransceiverBase
  {
  public:
    explicit FailingStopTransceiver (logger_type * logger)
      : TransceiverBase {logger, nullptr} {}
    int stops {0};

  private:
    int do_start () override {return 0;}
    void do_stop () override
    {
      ++stops;
      throw std::runtime_error {"backend close failed"};
    }
    void do_frequency (Frequency, MODE, bool) override {}
    void do_tx_frequency (Frequency, MODE, bool) override {}
    void do_mode (MODE) override {}
    void do_ptt (bool) override {}
  };

  // Refuses a PTT-on the way the Hamlib backend does for a radio interlock:
  // do_ptt returns normally, reports PTT off and says it was a refusal.
  class RefusingKeyTransceiver final : public TransceiverBase
  {
  public:
    explicit RefusingKeyTransceiver (logger_type * logger)
      : TransceiverBase {logger, nullptr} {}
    int key_downs {0};
    int key_ups {0};
    bool refuse {true};
    bool announce_refusal {true};

  private:
    int do_start () override {return 0;}
    void do_stop () override {}
    void do_frequency (Frequency, MODE, bool) override {}
    void do_tx_frequency (Frequency, MODE, bool) override {}
    void do_mode (MODE) override {}
    void do_ptt (bool on) override
    {
      if (on) ++key_downs; else ++key_ups;
      update_PTT (on && !refuse);
      if (on && refuse && announce_refusal) key_down_refused ();
    }
  };

  Transceiver::TransceiverState keyed_state ()
  {
    Transceiver::TransceiverState state;
    state.online (true);
    state.frequency (14074000);
    state.ptt (true);
    return state;
  }
}

class TestTransceiverBaseLifecycle final : public QObject
{
  Q_OBJECT

private slots:
  void failedStopStillCompletesForDestruction ()
  {
    Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    FailingStopTransceiver rig {&logger};
    QSignalSpy failures {&rig, &Transceiver::failure};
    QSignalSpy finished {&rig, &Transceiver::finished};
    connect (&rig, &Transceiver::finished, this, [&] {
      QVERIFY (rig.stops > 0);
      QCOMPARE (failures.count (), 1);
    });
    rig.stop ();
    QCOMPARE (failures.count (), 1);
    QCOMPARE (finished.count (), 1);
  }

  void refusedKeyDownIsNotRepeatedByAResendOfTheSameState ()
  {
    Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    RefusingKeyTransceiver rig {&logger};
    unsigned sequence {0};

    rig.set (keyed_state (), ++sequence);
    QCOMPARE (rig.key_downs, 1);

    // The application re-sends its state, which still says PTT on, while the
    // radio is not transmitting.
    rig.set (keyed_state (), ++sequence);
    auto moved = keyed_state ();
    moved.frequency (14074500);
    rig.set (moved, ++sequence);
    QCOMPARE (rig.key_downs, 1);

    // Even with the interlock cleared, a resend of the same state does not key.
    rig.refuse = false;
    rig.set (keyed_state (), ++sequence);
    QCOMPARE (rig.key_downs, 1);
    QVERIFY (!rig.state ().ptt ());

    // The next period's PTT-on (after the PTT-off that ends this one) tries again.
    auto off = keyed_state ();
    off.ptt (false);
    rig.set (off, ++sequence);
    rig.set (keyed_state (), ++sequence);
    QCOMPARE (rig.key_downs, 2);
    QVERIFY (rig.state ().ptt ());
  }

  void aPttOffWithAnAudioChangeEndsTheRefusal ()
  {
    Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    RefusingKeyTransceiver rig {&logger};
    unsigned sequence {0};
    rig.set (keyed_state (), ++sequence);
    QCOMPARE (rig.key_downs, 1);

    rig.refuse = false;
    auto off = keyed_state ();
    off.ptt (false);
    off.tune (true);
    rig.set (off, ++sequence);
    auto next = keyed_state ();
    next.tune (true);
    rig.set (next, ++sequence);
    QCOMPARE (rig.key_downs, 2);
    QVERIFY (rig.state ().ptt ());
  }

  void aKeyDownThatIsNotARefusalIsRetriedByAResend ()
  {
    Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    RefusingKeyTransceiver rig {&logger};
    rig.announce_refusal = false;
    unsigned sequence {0};
    rig.set (keyed_state (), ++sequence);
    QCOMPARE (rig.key_downs, 1);

    rig.refuse = false;
    rig.set (keyed_state (), ++sequence);
    QCOMPARE (rig.key_downs, 2);
    QVERIFY (rig.state ().ptt ());
  }
};

QTEST_GUILESS_MAIN (TestTransceiverBaseLifecycle)
#include "test_transceiver_base_lifecycle.moc"
