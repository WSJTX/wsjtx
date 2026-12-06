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
};

QTEST_GUILESS_MAIN (TestTransceiverBaseLifecycle)
#include "test_transceiver_base_lifecycle.moc"
