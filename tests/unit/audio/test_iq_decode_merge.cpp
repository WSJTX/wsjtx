#include <QtTest>

#include <vector>

#include "Audio/IqDecodeMerge.hpp"

namespace
{
  IqChannelDecode dec (int channel, double rf, int snr, char const * msg, double dt = 0.1)
  {
    return {channel, rf, dt, snr, msg};
  }
}

class TestIqDecodeMerge : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void rf_offset_adds_channel_zero_and_audio_frequency ()
  {
    QCOMPARE (iqRfOffsetHz (-26000.0, 1500.0), -24500.0);
    QCOMPARE (iqRfOffsetHz (-25998.046875, 360.0), -25638.046875);
  }

  Q_SLOT void empty_input_gives_empty_output ()
  {
    QVERIFY (mergeChannelDecodes ({}).empty ());
  }

  Q_SLOT void the_same_signal_heard_in_two_channels_is_kept_once_with_the_better_snr ()
  {
    auto const out = mergeChannelDecodes ({dec (0, -24500.0, -14, "K1ABC W9XYZ EN52"),
                                           dec (1, -24498.0, -11, "K1ABC W9XYZ EN52", 0.3)});
    QCOMPARE (out.size (), std::size_t {1});
    QCOMPARE (out[0].channel, 1);
    QCOMPARE (out[0].snr, -11);
    QCOMPARE (out[0].dt, 0.3);
  }

  Q_SLOT void an_inverted_sync_marker_does_not_make_two_decodes ()
  {
    // channels can differ in whether jt9 found the sync inverted, which adds " OOO"
    auto const out = mergeChannelDecodes ({dec (0, -24500.0, -14, "W1AW K1ABC"),
                                           dec (1, -24499.0, -11, "W1AW K1ABC OOO")});
    QCOMPARE (out.size (), std::size_t {1});
    QCOMPARE (out[0].snr, -11);
    QCOMPARE (out[0].message, std::string {"W1AW K1ABC OOO"});
    // the better copy without the mark still says it was inverted when another copy had it
    auto const plain_wins = mergeChannelDecodes ({dec (0, -24500.0, -14, "W1AW  K1ABC OOO"),
                                                  dec (1, -24499.0, -11, "W1AW K1ABC")});
    QCOMPARE (plain_wins.size (), std::size_t {1});
    QCOMPARE (plain_wins[0].snr, -11);
    QCOMPARE (plain_wins[0].channel, 1);
    QCOMPARE (plain_wins[0].message, std::string {"W1AW K1ABC OOO"});
    auto const plain_first = mergeChannelDecodes ({dec (1, -24499.0, -11, "W1AW K1ABC"),
                                                   dec (0, -24500.0, -14, "W1AW  K1ABC OOO")});
    QCOMPARE (plain_first.size (), std::size_t {1});
    QCOMPARE (plain_first[0].channel, 1);
    QCOMPARE (plain_first[0].message, std::string {"W1AW K1ABC OOO"});
    // another message that merely ends in OOO elsewhere is its own signal
    QCOMPARE (mergeChannelDecodes ({dec (0, -24500.0, -14, "W1AW K1ABC"),
                                    dec (1, -24500.0, -14, "W1AW K9ZZZ OOO")}).size (), std::size_t {2});
  }

  Q_SLOT void a_tie_goes_to_the_lower_channel_in_either_order ()
  {
    auto const a = mergeChannelDecodes ({dec (0, -24500.0, -12, "CQ K1ABC FN42"),
                                         dec (1, -24500.0, -12, "CQ K1ABC FN42")});
    auto const b = mergeChannelDecodes ({dec (1, -24500.0, -12, "CQ K1ABC FN42"),
                                         dec (0, -24500.0, -12, "CQ K1ABC FN42")});
    QCOMPARE (a.size (), std::size_t {1});
    QCOMPARE (b.size (), std::size_t {1});
    QCOMPARE (a[0].channel, 0);
    QCOMPARE (b[0].channel, 0);
  }

  Q_SLOT void whitespace_differences_do_not_hide_a_duplicate ()
  {
    auto const out = mergeChannelDecodes ({dec (0, -24500.0, -9, "CQ  K1ABC FN42"),
                                           dec (1, -24500.0, -9, " CQ K1ABC FN42 ")});
    QCOMPARE (out.size (), std::size_t {1});
  }

  Q_SLOT void the_same_text_on_different_frequencies_stays_two_signals ()
  {
    auto const out = mergeChannelDecodes ({dec (0, -24500.0, -9, "CQ K1ABC FN42"),
                                           dec (1, -24300.0, -9, "CQ K1ABC FN42")});
    QCOMPARE (out.size (), std::size_t {2});
  }

  Q_SLOT void different_messages_on_the_same_frequency_stay_separate ()
  {
    auto const out = mergeChannelDecodes ({dec (0, -24500.0, -9, "K1ABC W9XYZ EN52"),
                                           dec (1, -24500.0, -9, "K1ABC W9XYZ R-10")});
    QCOMPARE (out.size (), std::size_t {2});
  }

  Q_SLOT void the_tolerance_is_exclusive_and_adjustable ()
  {
    std::vector<IqChannelDecode> const in {dec (0, -24500.0, -9, "CQ K1ABC FN42"),
                                           dec (1, -24490.0, -9, "CQ K1ABC FN42")};
    QCOMPARE (mergeChannelDecodes (in).size (), std::size_t {2});          // exactly 10 Hz apart
    QCOMPARE (mergeChannelDecodes (in, 10.5).size (), std::size_t {1});
  }

  Q_SLOT void entries_are_compared_with_the_kept_copy_not_with_each_other ()
  {
    // 0 and 1 are 8 Hz apart, 1 and 2 are 8 Hz apart, 0 and 2 are 16 Hz apart:
    // the third is a separate signal from the kept first copy.
    auto const out = mergeChannelDecodes ({dec (0, -24500.0, -9, "CQ K1ABC FN42"),
                                           dec (1, -24492.0, -9, "CQ K1ABC FN42"),
                                           dec (2, -24484.0, -9, "CQ K1ABC FN42")});
    QCOMPARE (out.size (), std::size_t {2});
  }

  Q_SLOT void kept_entries_follow_the_input_order ()
  {
    auto const out = mergeChannelDecodes ({dec (0, -24000.0, -5, "A1AA B2BB"),
                                           dec (0, -25000.0, -6, "C3CC D4DD"),
                                           dec (1, -24001.0, -3, "A1AA B2BB")});
    QCOMPARE (out.size (), std::size_t {2});
    QCOMPARE (out[0].message, std::string {"A1AA B2BB"});
    QCOMPARE (out[0].snr, -3);
    QCOMPARE (out[1].message, std::string {"C3CC D4DD"});
  }
};

QTEST_GUILESS_MAIN (TestIqDecodeMerge)

#include "test_iq_decode_merge.moc"
