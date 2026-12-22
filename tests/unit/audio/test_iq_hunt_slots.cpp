#include <QtTest>

#include "Audio/IqHuntSlots.hpp"
#include "Audio/IqMultiChannelRx.hpp"

using namespace IqHuntSlots;

class TestIqHuntSlots : public QObject
{
  Q_OBJECT
private slots:
  void picksPreferredOverEarlierEntry ()
  {
    // 40 m FT8: the DXpedition row is listed first but is not preferred
    std::vector<Entry> t {{7056000, 1, 0, false, true}, {7074000, 1, 0, true, true},
                          {7047500, 2, 0, true, true}};
    QCOMPARE (*pickFrequency (t, 1, 1), 7074000.0);
    QCOMPARE (*pickFrequency (t, 2, 0), 7047500.0);
  }
  void regionBeatsAllRegions ()
  {
    std::vector<Entry> t {{7074000, 1, 0, true, true}, {7078000, 1, 2, false, true}};
    QCOMPARE (*pickFrequency (t, 1, 2), 7078000.0);   // region 2 row, though not preferred
    QCOMPARE (*pickFrequency (t, 1, 1), 7074000.0);   // no region 1 row: all-regions
    QCOMPARE (*pickFrequency (t, 1, 0), 7074000.0);
  }
  void firstWhenNonePreferredAndOtherBandIgnored ()
  {
    std::vector<Entry> t {{14074000, 1, 0, true, false}, {7038600, 3, 0, false, true},
                          {7039000, 3, 0, false, true}};
    QCOMPARE (*pickFrequency (t, 3, 0), 7038600.0);
    QVERIFY (!pickFrequency (t, 1, 0));
    QVERIFY (!pickFrequency (t, 9, 0));
  }
  void channelsStepUpward ()
  {
    auto z = slotZeroOffsets (7074000.0, 7070000.0, 3, 96000, 0.42);
    QCOMPARE (z.size (), size_t (3));
    QCOMPARE (z[0], 4000.0);
    QCOMPARE (z[1], 7000.0);
    QCOMPARE (z[2], 10000.0);
  }
  void outsideTheStreamIsUnavailable ()
  {
    // usable span is +-40320 Hz; a slot 60 kHz away cannot be cut
    QVERIFY (slotZeroOffsets (7130000.0, 7070000.0, 1, 96000, 0.42).empty ());
    // the first channel fits, the second and third run past the top edge: only the first is listed
    auto const first = slotZeroOffsets (7070000.0 + 33000.0, 7070000.0, 3, 96000, 0.42);
    QCOMPARE (first.size (), size_t (1));
    QCOMPARE (first[0], 33000.0);
    QVERIFY (slotZeroOffsets (7074000.0, 7070000.0, 0, 96000, 0.42).empty ());
    QVERIFY (!slotZeroOffsets (7070000.0 - 30000.0, 7070000.0, 1, 96000, 0.42).empty ());
  }
  // 48 kHz stream: usable +-20160 Hz, so a channel (200 to 4800 Hz above its zero, 100 Hz taper, 12 Hz
  // margin) has its zero between -20248 and +15248 Hz of the centre.
  void aChannelPastTheTopEdgeSlidesDownToFit ()
  {
    double slide = 0.0;
    // 7.074000 with the IQ center at 7.057780: the natural zero is +16220
    auto const z = slotZeroOffsets (7074000.0, 7057780.0, 1, 48000, 0.42, max_slide_hz, &slide);
    QCOMPARE (z.size (), size_t (1));
    QCOMPARE (z[0], 15248.0);
    QCOMPARE (slide, 972.0);
    // without a slide allowed the slot is unavailable, as for WSPR
    QVERIFY (slotZeroOffsets (7074000.0, 7057780.0, 1, 48000, 0.42).empty ());
  }
  void aChannelPastTheBottomEdgeSlidesUpToFit ()
  {
    double slide = 0.0;
    auto const z = slotZeroOffsets (7038600.0, 7060000.0, 1, 48000, 0.42, max_slide_hz, &slide);
    QCOMPARE (z.size (), size_t (1));
    QCOMPARE (z[0], -20248.0);
    QCOMPARE (slide, 1152.0);
  }
  void aSlideOfMoreThanTheLimitLeavesTheChannelOut ()
  {
    // natural zero +19000: needs 3752 Hz, which would leave under 2000 Hz of the band in the stream
    QVERIFY (slotZeroOffsets (7076000.0, 7057000.0, 1, 48000, 0.42, max_slide_hz).empty ());
    // +17800 needs 2552: still listed
    QCOMPARE (slotZeroOffsets (7074800.0, 7057000.0, 1, 48000, 0.42, max_slide_hz).size (), size_t (1));
    // a channel that would need more than the limit is left out and the others are kept
    auto const z = slotZeroOffsets (7069000.0, 7057000.0, 3, 48000, 0.42, max_slide_hz);   // +12000, +15000, +18000
    QCOMPARE (z.size (), size_t (2));
    QCOMPARE (z[0], 12000.0);
    QCOMPARE (z[1], 15000.0);
  }
  void channelsSlidOntoTheSameZeroAreListedOnce ()
  {
    double slide = 0.0;
    // +15200 fits, +18200 and +21200 both slide to +15248 (a larger limit, to reach the case)
    auto const z = slotZeroOffsets (7072200.0, 7057000.0, 3, 48000, 0.42, 6000.0, &slide);
    QCOMPARE (z.size (), size_t (2));
    QCOMPARE (z[0], 15200.0);
    QCOMPARE (z[1], 15248.0);
    QCOMPARE (slide, 2952.0);
  }
  void aSlidChannelKeepsItsRadioFrequencyWhileTheCentreMovesAndItStillFits ()
  {
    // first plan: centre 7.057780, natural zero +16220, slid to +15248 = 7.073028 MHz
    auto const first = slotZeroOffsets (7074000.0, 7057780.0, 1, 48000, 0.42, max_slide_hz);
    QCOMPARE (first.size (), size_t (1));
    double const radio = 7057780.0 + first[0];
    // the centre moves 40 Hz up: the plan stays on the same radio frequency
    auto const again = slotZeroOffsets (7074000.0, 7057820.0, 1, 48000, 0.42, max_slide_hz, nullptr, {radio});
    QCOMPARE (again.size (), size_t (1));
    QCOMPARE (7057820.0 + again[0], radio);
    // without the previous plan it follows the centre
    QCOMPARE (slotZeroOffsets (7074000.0, 7057820.0, 1, 48000, 0.42, max_slide_hz)[0], 15248.0);
    // a centre move that puts the old frequency out of the stream's reach is not kept
    auto const gone = slotZeroOffsets (7074000.0, 7057000.0, 1, 48000, 0.42, max_slide_hz, nullptr, {radio});
    QCOMPARE (7057000.0 + gone[0], 7057000.0 + 15248.0);
    // nor one that would now be slid more than the limit allows
    QVERIFY (slotZeroOffsets (7074000.0, 7054000.0, 1, 48000, 0.42, max_slide_hz, nullptr, {radio}).empty ());
  }
  void theLimitItselfIsAllowedAndANegativeOneMeansNoSlide ()
  {
    // natural +17848: needs exactly 2600 to reach +15248
    QCOMPARE (slotZeroOffsets (7074848.0, 7057000.0, 1, 48000, 0.42, 2600.0).size (), size_t (1));
    // a negative limit does not drop a channel that fits
    QCOMPARE (slotZeroOffsets (7070000.0, 7057000.0, 1, 48000, 0.42, -5.0).size (), size_t (1));
  }
  void aSlidPlacementKeepsTheTableFrequencyAndReportsTheSlide ()
  {
    std::vector<Entry> t {{7074000, 1, 0, true, true}};
    auto const p = place (t, 1, 0, 7057780.0, 1, 48000, 0.42, max_slide_hz);
    QVERIFY (p);
    QCOMPARE (p->table_hz, 7074000.0);
    QCOMPARE (p->zero_offsets.size (), size_t (1));
    QCOMPARE (p->slide_hz, 972.0);
    // the same placement without a slide (WSPR): unavailable
    QVERIFY (place (t, 1, 0, 7057780.0, 1, 48000, 0.42)->zero_offsets.empty ());
  }
  void placeCombinesThePickAndTheOffsets ()
  {
    std::vector<Entry> t {{7056000, 1, 0, false, true}, {7074000, 1, 0, true, true},
                          {7130000, 2, 0, true, true}};
    auto p = place (t, 1, 0, 7070000.0, 2, 96000, 0.42);
    QVERIFY (p);
    QCOMPARE (p->table_hz, 7074000.0);
    QCOMPARE (p->zero_offsets.size (), size_t (2));
    QCOMPARE (p->zero_offsets[1], 7000.0);
    // an entry that is outside the stream: found, but unavailable
    auto q = place (t, 2, 0, 7070000.0, 1, 96000, 0.42);
    QVERIFY (q);
    QCOMPARE (q->table_hz, 7130000.0);
    QVERIFY (q->zero_offsets.empty ());
    // no entry for the mode on this band
    QVERIFY (!place (t, 3, 0, 7070000.0, 1, 96000, 0.42));
  }

  void aSignalInRangeOfTheWorkingFrequencyKeepsTheDialThere ()
  {
    auto const t = slotDial (14077000.0 + 1800.0, 14077000.0, 200.0, 5000.0);
    QVERIFY (t.ok);
    QCOMPARE (t.dial_hz, 14077000.0);
    QCOMPARE (t.audio_hz, 1800);
  }
  void anySignalInRangeKeepsTheDialOnTheWorkingFrequency ()
  {
    // 200 Hz is the row a step formula would move (one step down); the others are in range too
    for (double const offset : {200.0, 4000.0, 5000.0})
      {
        auto const t = slotDial (14077000.0 + offset, 14077000.0, 200.0, 5000.0);
        QVERIFY (t.ok);
        QCOMPARE (t.dial_hz, 14077000.0);
        QCOMPARE (t.audio_hz, static_cast<int> (offset));
      }
  }
  void aSignalBelowTheRangeShiftsTheDialLittleAndNeverStepsDown ()
  {
    // Wide Graph start 500 Hz, signal 300 Hz above the working frequency
    auto const t = slotDial (14077000.0 + 300.0, 14077000.0, 500.0, 5000.0);
    QVERIFY (t.ok);
    QCOMPARE (t.audio_hz, 600);
    QCOMPARE (t.dial_hz, 14077000.0 - 300.0);
  }
  void aHigherChannelMovesTheDialByWholeChannelSteps ()
  {
    // 7.5 kHz above the working frequency: one step puts it at 4500 Hz
    auto const one = slotDial (14077000.0 + 7500.0, 14077000.0, 200.0, 5000.0);
    QVERIFY (one.ok);
    QCOMPARE (one.dial_hz, 14077000.0 + 3000.0);
    QCOMPARE (one.audio_hz, 4500);
    // 10.4 kHz: two steps, 4400 Hz
    auto const two = slotDial (14077000.0 + 10400.0, 14077000.0, 200.0, 5000.0);
    QCOMPARE (two.dial_hz, 14077000.0 + 6000.0);
    QCOMPARE (two.audio_hz, 4400);
  }
  void aRangeThatNoStepFitsFallsBackToTheSmallestShift ()
  {
    // 300..2600 is narrower than a channel step: at 5800 Hz one step gives 2800 and two give -200,
    // neither in range
    auto const t = slotDial (14077000.0 + 5800.0, 14077000.0, 300.0, 2600.0);
    QVERIFY (t.ok);
    QCOMPARE (t.audio_hz, 2500);
    QCOMPARE (t.dial_hz, 14077000.0 + 3300.0);
    // but 3500 Hz does have one: a step puts it at 500 Hz
    auto const s = slotDial (14077000.0 + 3500.0, 14077000.0, 300.0, 2600.0);
    QCOMPARE (s.audio_hz, 500);
    QCOMPARE (s.dial_hz, 14077000.0 + 3000.0);
  }
  void aWideDecodeSignalMovesTheDialJustEnoughToBeInRange ()
  {
    // the main decoder reads 300..2600; the signal is at 3500 Hz
    auto const high = wideDial (14074000.0 + 3500.0, 14074000.0, 300.0, 2600.0);
    QVERIFY (high.ok);
    QCOMPARE (high.audio_hz, 2500);
    QCOMPARE (high.dial_hz, 14074000.0 + 1000.0);
    // and one at 217 Hz
    auto const low = wideDial (14074000.0 + 217.0, 14074000.0, 300.0, 2600.0);
    QCOMPARE (low.audio_hz, 400);
    QCOMPARE (low.dial_hz, 14074000.0 - 183.0);
  }
  void aFarSignalEndsInsideTheRangeAndAnEmptyRangeIsRefused ()
  {
    auto const far = wideDial (14074000.0 + 30000.0, 14074000.0, 200.0, 5000.0);
    QVERIFY (far.ok);
    QCOMPARE (far.audio_hz, 4900);
    QCOMPARE (far.dial_hz, 14074000.0 + 25100.0);
    // a range narrower than twice the margin: its middle
    auto const narrow = wideDial (14074000.0 + 1000.0, 14074000.0, 300.0, 350.0);
    QVERIFY (narrow.ok);
    QCOMPARE (narrow.audio_hz, 325);
    QCOMPARE (narrow.dial_hz, 14074000.0 + 675.0);
    QVERIFY (!wideDial (14074000.0 + 3500.0, 14074000.0, 1000.0, 200.0).ok);
    QVERIFY (!slotDial (14077000.0 + 3500.0, 14077000.0, 1000.0, 200.0).ok);
  }
};

QTEST_APPLESS_MAIN (TestIqHuntSlots)
#include "test_iq_hunt_slots.moc"
