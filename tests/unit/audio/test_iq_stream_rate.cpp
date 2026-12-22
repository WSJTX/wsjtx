#include <QtTest>

#include <vector>

#include "Audio/IqChannelizer.hpp"
#include "Audio/IqMultiChannelRx.hpp"
#include "Audio/IqSpectrum.hpp"
#include "Audio/IqStreamRate.hpp"

class TestIqStreamRate : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void only_the_offered_rates_are_valid ()
  {
    for (int r : {24000, 48000, 96000}) QVERIFY (IqStreamRate::valid (r));
    for (int r : {0, 12000, 192000, -96000}) QVERIFY (!IqStreamRate::valid (r));
    QCOMPARE (IqStreamRate::validOrDefault (192000), 96000);
    QCOMPARE (IqStreamRate::validOrDefault (48000), 48000);
  }

  void the_spectrum_keeps_its_bin_widths_at_every_rate ()
  {
    for (int r : IqStreamRate::rates_hz)
      for (std::size_t at_default : {16384u, 32768u, 196608u})
        {
          std::size_t const n = IqStreamRate::fftSizeFor (r, at_default);
          QVERIFY (IqSpectrum::supportedSize (n));
          QCOMPARE (static_cast<double> (r) / static_cast<double> (n),
                    96000.0 / static_cast<double> (at_default));
          QCOMPARE (IqStreamRate::rateOfRow (static_cast<double> (r) / static_cast<double> (n), n), r);
        }
    QCOMPARE (IqStreamRate::rateOfRow (5.0, 100), 0);
  }

  void the_default_rate_holds_27_channels ()
  {
    QCOMPARE (IqStreamRate::default_hz, 96000);
    QCOMPARE (IqStreamRate::maxChannels (96000), 27);
  }

  void the_channel_limit_is_what_the_planner_places ()
  {
    // an unlimited span fills the usable band: the helper must agree with the planner's own count
    for (int r : IqStreamRate::rates_hz)
      {
        double const wide = 10.0 * r;
        auto const plan = IqMultiChannelRx::planZeroOffsets (-wide, wide, IqStreamRate::channel_pitch_hz, 1000, r,
                                                             IqStreamRate::usable_fraction);
        QCOMPARE (static_cast<int> (plan.size ()), IqStreamRate::maxChannels (r));
      }
  }

  void every_planned_channel_fits_the_channelizer_at_its_rate ()
  {
    for (int r : IqStreamRate::rates_hz)
      {
        double const wide = 10.0 * r;
        IqChannelizer::Config cfg;
        cfg.input_rate_hz = r;
        cfg.usable_fraction = IqStreamRate::usable_fraction;
        cfg.flat_hi_hz = 4800.0;                   // the channel width the planner and IqMultiChannelRx use
        cfg.zero_offsets_hz = IqMultiChannelRx::planZeroOffsets (-wide, wide, IqStreamRate::channel_pitch_hz,
                                                                 IqStreamRate::maxChannels (r), r,
                                                                 IqStreamRate::usable_fraction);
        IqChannelizer channelizer {cfg};
        QVERIFY2 (channelizer.valid (), channelizer.error ().c_str ());
        QCOMPARE (channelizer.channelCount (), IqStreamRate::maxChannels (r));
      }
  }

  void the_lower_rates_carry_fewer_channels ()
  {
    QVERIFY (IqStreamRate::maxChannels (24000) < IqStreamRate::maxChannels (48000));
    QVERIFY (IqStreamRate::maxChannels (48000) < IqStreamRate::maxChannels (96000));
    QVERIFY (IqStreamRate::maxChannels (24000) >= 1);
  }

  void the_spans_offered_fit_the_usable_band ()
  {
    for (int r : IqStreamRate::rates_hz)
      {
        auto const spans = IqStreamRate::spansHz (r);
        QVERIFY (!spans.empty ());
        for (std::size_t i = 0; i < spans.size (); ++i)
          {
            QVERIFY (spans[i] <= 2.0 * IqStreamRate::usableHz (r) || i + 1 == spans.size ());
            if (i) QVERIFY (spans[i] < spans[i - 1]);
          }
      }
    QCOMPARE (IqStreamRate::spansHz (24000).front (), 20000.0);
    QCOMPARE (IqStreamRate::spansHz (48000).front (), 40000.0);
    QCOMPARE (IqStreamRate::spansHz (96000).front (), 80000.0);
    QCOMPARE (IqStreamRate::spansHz (96000).back (), 5000.0);
  }
};

QTEST_GUILESS_MAIN (TestIqStreamRate)
#include "test_iq_stream_rate.moc"
