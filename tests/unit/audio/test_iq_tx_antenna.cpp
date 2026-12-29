#include <QtTest>

#include "Audio/IqTxAntenna.hpp"

class TestIqTxAntenna : public QObject
{
  Q_OBJECT

private:
  using Hold = IqTxAntennaView::Hold;

  Q_SLOT void no_hold_without_radio_iq_or_outside_every_band ()
  {
    auto v = iq_tx_antenna_view (false, true, std::nullopt, 0);
    QCOMPARE (v.hold, Hold::None);
    QVERIFY (v.settled);
    v = iq_tx_antenna_view (true, false, std::nullopt, 3);
    QCOMPARE (v.hold, Hold::None);
    QCOMPARE (v.shown_port, 3);
    QVERIFY (v.settled);
  }

  Q_SLOT void unconfirmed_band_is_held_and_shows_what_the_radio_reports ()
  {
    auto const v = iq_tx_antenna_view (true, true, std::nullopt, 2);
    QCOMPARE (v.hold, Hold::Unconfirmed);
    QCOMPARE (v.shown_port, 2);
    QVERIFY (!v.settled);
  }

  Q_SLOT void confirmed_band_with_unknown_report_is_held ()
  {
    auto const v = iq_tx_antenna_view (true, true, 4, 0);
    QCOMPARE (v.hold, Hold::Unknown);
    QCOMPARE (v.shown_port, 4);
    QVERIFY (!v.settled);
  }

  Q_SLOT void confirmed_band_with_a_different_report_is_held ()
  {
    auto const v = iq_tx_antenna_view (true, true, 1, 6);
    QCOMPARE (v.hold, Hold::Mismatch);
    QCOMPARE (v.shown_port, 6);
    QVERIFY (!v.settled);
  }

  Q_SLOT void confirmed_band_matching_the_report_is_not_held ()
  {
    auto const v = iq_tx_antenna_view (true, true, 6, 6);
    QCOMPARE (v.hold, Hold::None);
    QCOMPARE (v.shown_port, 6);
    QVERIFY (v.settled);
  }
};

QTEST_GUILESS_MAIN (TestIqTxAntenna)

#include "test_iq_tx_antenna.moc"
