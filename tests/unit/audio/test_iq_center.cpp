#include <QtTest>

#include "Audio/IqCenter.hpp"

// 48 kHz stream: usable +-20160 Hz. The main channel (200 to 5800 Hz above the dial, 100 Hz taper,
// 12 Hz margin) has its zero between -20248 and +14248 Hz of the center, so the center may be at
// most 14248 Hz below the dial and 20248 Hz above it.
class TestIqCenter : public QObject
{
  Q_OBJECT
private:
  Q_SLOT void theAllowedRangeKeepsTheMainChannelInsideTheStream ()
  {
    double lo = 0.0, hi = 0.0;
    QVERIFY (IqCenter::allowedRange (7074000.0, 48000, 0.42, lo, hi));
    QCOMPARE (lo, 7074000.0 - 14248.0);
    QCOMPARE (hi, 7074000.0 + 20248.0);
    QVERIFY (!IqCenter::allowedRange (0.0, 48000, 0.42, lo, hi));
  }
  Q_SLOT void aRequestIsBroughtIntoTheRangeAndZeroStaysZero ()
  {
    QCOMPARE (IqCenter::clampRequest (7057800.0, 7074000.0, 48000, 0.42), 7059752.0);   // 16.2 kHz below the dial: too far
    QCOMPARE (IqCenter::clampRequest (7062000.0, 7074000.0, 48000, 0.42), 7062000.0);   // 12 kHz below: fine
    QCOMPARE (IqCenter::clampRequest (7099000.0, 7074000.0, 48000, 0.42), 7094248.0);   // above the dial by too much
    QCOMPARE (IqCenter::clampRequest (0.0, 7074000.0, 48000, 0.42), 0.0);
  }
  Q_SLOT void aBandReturnsToItsStoredCenterWhileTheDialIsCovered ()
  {
    auto const r = IqCenter::onBandReturn (7062000.0, 7074000.0, 48000, 0.42);
    QCOMPARE (r.held_hz, 7062000.0);
    QCOMPARE (r.store_hz, 7062000.0);
  }
  Q_SLOT void aBandWhoseDialIsTooFarFromItsStoredCenterTakesTheDialAndStoresIt ()
  {
    auto const r = IqCenter::onBandReturn (7040000.0, 7074000.0, 48000, 0.42);   // 34 kHz away
    QCOMPARE (r.held_hz, 7074000.0);
    QCOMPARE (r.store_hz, 7074000.0);
  }
  Q_SLOT void aDialMoveWithinTheBandKeepsTheCenterWhileCoveredAndTakesTheDialWhenNot ()
  {
    auto const in_range = IqCenter::onDialMove (7057800.0, "40m", "40m", 7044500.0, 48000, 0.42);
    QVERIFY (!in_range.changed);
    QCOMPARE (in_range.held_hz, 7057800.0);
    auto const too_far = IqCenter::onDialMove (7057800.0, "40m", "40m", 7036408.0, 48000, 0.42);
    QVERIFY (too_far.changed);
    QCOMPARE (too_far.held_hz, 7036408.0);
    QCOMPARE (too_far.store_hz, 7036408.0);
  }

  Q_SLOT void aDialInAnotherBandNeverReplacesTheCenterOfTheBandBeingLeft ()
  {
    // a band change reaches the code as a dial move before the band is noticed
    auto const left = IqCenter::onDialMove (7057800.0, "40m", "20m", 14077000.0, 48000, 0.42);
    QVERIFY (!left.changed);
    QCOMPARE (left.held_hz, 7057800.0);
    // the dial of a frequency outside every band is another "band" as well
    QVERIFY (!IqCenter::onDialMove (7057800.0, "40m", "", 10000000.0, 48000, 0.42).changed);
  }

  Q_SLOT void nothingHeldMeansNothingToMove ()
  {
    QVERIFY (!IqCenter::onDialMove (0.0, "40m", "40m", 7036408.0, 48000, 0.42).changed);
  }

  Q_SLOT void aCenterSetOutsideEveryBandIsReleasedLikeAnyOther ()
  {
    // FreqCal: 10.000 MHz and 15.000 MHz are in no band, so both names are empty
    auto const far = IqCenter::onDialMove (10010000.0, "", "", 15000000.0, 48000, 0.42);
    QVERIFY (far.changed);
    QCOMPARE (far.held_hz, 15000000.0);
    QVERIFY (!IqCenter::onDialMove (10010000.0, "", "", 9998500.0, 48000, 0.42).changed);   // still covered
    // a dial that moves into a real band leaves the center held outside every band alone
    QVERIFY (!IqCenter::onDialMove (10010000.0, "", "40m", 7074000.0, 48000, 0.42).changed);
    // and one held in a band is left alone by a dial that moves outside every band
    QVERIFY (!IqCenter::onDialMove (7057800.0, "40m", "", 10000000.0, 48000, 0.42).changed);
  }

  Q_SLOT void theRangeAndTheEdgesAtAnotherRate ()
  {
    double lo = 0.0, hi = 0.0;
    QVERIFY (IqCenter::allowedRange (7074000.0, 96000, 0.42, lo, hi));
    QCOMPARE (lo, 7074000.0 - 34408.0);
    QCOMPARE (hi, 7074000.0 + 40408.0);
    // a stored center exactly at the edge still covers the dial, one Hz beyond does not
    QCOMPARE (IqCenter::onBandReturn (7059752.0, 7074000.0, 48000, 0.42).held_hz, 7059752.0);
    QCOMPARE (IqCenter::onBandReturn (7059751.0, 7074000.0, 48000, 0.42).held_hz, 7074000.0);
    QCOMPARE (IqCenter::onBandReturn (7094248.0, 7074000.0, 48000, 0.42).held_hz, 7094248.0);
    QCOMPARE (IqCenter::onBandReturn (7094249.0, 7074000.0, 48000, 0.42).held_hz, 7074000.0);
  }

  Q_SLOT void aBandWithNothingStoredHoldsNothing ()
  {
    auto const r = IqCenter::onBandReturn (0.0, 7074000.0, 48000, 0.42);
    QCOMPARE (r.held_hz, 0.0);
    QCOMPARE (r.store_hz, 0.0);
  }
};

QTEST_GUILESS_MAIN (TestIqCenter)
#include "test_iq_center.moc"
