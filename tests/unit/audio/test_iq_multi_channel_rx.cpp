#include <QtTest>

#include <array>
#include <cmath>
#include <cstdint>
#include <complex>
#include <vector>

#include "Audio/IqChannelizer.hpp"
#include "Audio/IqMultiChannelRx.hpp"

namespace
{
  constexpr double pi = 3.14159265358979323846;
  constexpr int rate = 96000;
  constexpr double centre = 14100000.0;
  constexpr double dial = 14074000.0;
  constexpr double base_utc = 1796147040.0;     // a multiple of 15 s
  using cf = std::complex<float>;

  // magnitude of the audio at `hz` over the whole period (single-bin DFT)
  double level_at (std::vector<short> const& x, double hz)
  {
    std::complex<double> s;
    for (std::size_t i = 0; i < x.size (); ++i)
      {
        double const ph = -2.0 * pi * std::fmod (hz * static_cast<double> (i) / 12000.0, 1.0);
        s += static_cast<double> (x[i]) * std::complex<double> {std::cos (ph), std::sin (ph)};
      }
    return std::abs (s) / static_cast<double> (x.size ());
  }
}

class TestIqMultiChannelRx : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void each_channel_hears_its_own_part_of_the_band ()
  {
    IqMultiChannelRx rx {rate};
    rx.setPeriod (2.0);
    // the application gives the channels as radio frequencies, with the dial left at 0
    rx.setOffsets ({dial, dial + 3000.0, dial + 6000.0});
    // tones at dial+1000 (channel 0, audio 1000) and dial+5000 (channel 1, audio 2000); channel 2
    // has no tone of its own, and neither tone is inside its flat band
    double const f1 = dial + 1000.0 - centre, f2 = dial + 5000.0 - centre;
    std::vector<IqMultiChannelRx::Period> periods;
    std::uint64_t index = 0;
    std::vector<cf> x (16384);
    while (index < static_cast<std::uint64_t> (rate * 43 / 10))
      {
        for (std::size_t i = 0; i < x.size (); ++i)
          {
            double const t = static_cast<double> (index + i) / rate;
            x[i] = std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (f1 * t, 1.0)))
                 + std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (f2 * t, 1.0)));
          }
        IqReceivePipeline::Read r;
        r.sample_index = index;
        r.centre_hz = centre;
        r.time_valid = true;
        r.host_utc_s = base_utc + 0.1 + static_cast<double> (index) / rate;
        rx.push (x.data (), x.size (), r);
        index += x.size ();
        for (auto& p : rx.takePeriods ()) periods.push_back (std::move (p));
      }
    QVERIFY (periods.size () >= 1);
    auto const& p = periods.front ();
    QCOMPARE (static_cast<int> (p.audio.size ()), 3);
    for (auto const& a : p.audio) QCOMPARE (static_cast<int> (a.size ()), 2 * 12000);
    // the stream began 0.1 s into a period: the first period reported is the next whole one
    QCOMPARE (p.start_utc_s, base_utc + 2.0);
    double const l0 = level_at (p.audio[0], 1000.0);
    double const l1 = level_at (p.audio[1], 2000.0);
    QVERIFY2 (l0 > 200.0, "channel 0 lacks its tone");
    QVERIFY2 (l1 > 200.0, "channel 1 lacks its tone");
    // each channel hears only its own tone, so two channels cannot have swapped places
    QVERIFY2 (l0 > 3.0 * level_at (p.audio[1], 1000.0), "channel 1 must not hear the tone of channel 0");
    QVERIFY2 (l1 > 3.0 * level_at (p.audio[0], 2000.0), "channel 0 must not hear the tone of channel 1");
    QVERIFY2 (l0 > 3.0 * level_at (p.audio[2], 1000.0), "channel 2 must not hear the tone of channel 0");
  }

  void the_user_gain_scales_every_channel ()
  {
    // level of a tone in each of two channels, in the first period they deliver, with the gain set in
    // dB (NaN: never set)
    auto level = [] (double gain_db) {
      IqMultiChannelRx rx {rate};
      rx.setPeriod (2.0);
      rx.setOffsets ({dial, dial + 3000.0});
      if (!std::isnan (gain_db)) rx.setGainDb (gain_db);
      double const f = dial + 1000.0 - centre;
      double const g = dial + 3000.0 + 1000.0 - centre;
      std::vector<IqMultiChannelRx::Period> periods;
      std::uint64_t index = 0;
      std::vector<cf> x (16384);
      while (index < static_cast<std::uint64_t> (rate * 43 / 10))
        {
          for (std::size_t i = 0; i < x.size (); ++i)
            {
              double const t = static_cast<double> (index + i) / rate;
              x[i] = std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (f * t, 1.0)))
                + std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (g * t, 1.0)));
            }
          IqReceivePipeline::Read r;
          r.sample_index = index;
          r.centre_hz = centre;
          r.time_valid = true;
          r.host_utc_s = base_utc + 0.1 + static_cast<double> (index) / rate;
          rx.push (x.data (), x.size (), r);
          index += x.size ();
          for (auto& p : rx.takePeriods ()) periods.push_back (std::move (p));
        }
      if (periods.empty () || periods.front ().audio.size () != 2) return std::array<double, 2> {-1.0, -1.0};
      return std::array<double, 2> {level_at (periods.front ().audio[0], 1000.0),
                                    level_at (periods.front ().audio[1], 1000.0)};
    };
    auto const unset = level (std::nan (""));
    for (double const tone : unset) QVERIFY2 (tone > 200.0, "a channel lacks its tone");
    // 0 dB is the level the channels were always set to
    QCOMPARE (level (0.0), unset);
    // 20 dB of attenuation scales every sample of every channel by a tenth
    auto const attenuated = level (-20.0);
    for (std::size_t c = 0; c < 2; ++c)
      QVERIFY2 (std::abs (attenuated[c] / unset[c] - 0.1) < 0.005,
                qPrintable (QString::number (attenuated[c] / unset[c])));
  }

  void our_own_transmission_leaves_every_channel_at_its_level ()
  {
    // a steady tone in each of two channels, 40 dB stronger from 3 s to 5 s; its level in the last period
    auto level = [] (bool transmission, bool marked) {
      IqMultiChannelRx rx {rate};
      rx.setPeriod (2.0);
      rx.setOffsets ({dial, dial + 3000.0});
      double const f = dial + 1000.0 - centre, g = f + 3000.0;
      std::array<double, 2> last {-1.0, -1.0};
      std::vector<cf> x (9600);
      for (int block = 0; block < 85; ++block)
        {
          double const start = 0.1 * block;
          float const a = transmission && start >= 3.0 && start < 5.0 ? 0.5f : 0.005f;
          for (std::size_t i = 0; i < x.size (); ++i)
            {
              double const t = start + static_cast<double> (i) / rate;
              x[i] = std::polar (a, static_cast<float> (2 * pi * std::fmod (f * t, 1.0)))
                + std::polar (a, static_cast<float> (2 * pi * std::fmod (g * t, 1.0)));
            }
          IqReceivePipeline::Read r;
          r.sample_index = static_cast<std::uint64_t> (block) * x.size ();
          r.centre_hz = centre;
          r.time_valid = true;
          r.host_utc_s = base_utc + 0.1 + start;
          r.own_tx = marked && start >= 2.9 && start < 5.5;
          rx.push (x.data (), x.size (), r);
          for (auto const& p : rx.takePeriods ())
            last = {level_at (p.audio[0], 1000.0), level_at (p.audio[1], 1000.0)};
        }
      return last;
    };
    auto const quiet = level (false, false), held = level (true, true), pulled = level (true, false);
    for (std::size_t c = 0; c < 2; ++c)
      {
        QVERIFY (quiet[c] > 200.0);
        QVERIFY2 (std::abs (held[c] / quiet[c] - 1.0) < 0.1, "the transmission changed the level");
        QVERIFY (pulled[c] < 0.2 * quiet[c]);        // what the hold prevents
      }
  }

  void a_signal_keeps_its_time_within_the_period ()
  {
    IqMultiChannelRx rx {rate};
    rx.setPeriod (2.0);
    rx.setOffsets ({dial});
    // the stream begins 0.1 s into a period; a tone starts 1.0 s into the next whole period
    double const f = dial + 1000.0 - centre;
    std::uint64_t const on = static_cast<std::uint64_t> ((3.0 - 0.1) * rate);
    std::vector<IqMultiChannelRx::Period> periods;
    std::uint64_t index = 0;
    std::vector<cf> x (16384);
    while (index < static_cast<std::uint64_t> (rate * 43 / 10) && periods.empty ())
      {
        for (std::size_t i = 0; i < x.size (); ++i)
          {
            double const t = static_cast<double> (index + i) / rate;
            x[i] = index + i < on ? cf {} : std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (f * t, 1.0)));
          }
        IqReceivePipeline::Read r;
        r.sample_index = index;
        r.centre_hz = centre;
        r.time_valid = true;
        r.host_utc_s = base_utc + 0.1 + static_cast<double> (index) / rate;
        rx.push (x.data (), x.size (), r);
        index += x.size ();
        for (auto& p : rx.takePeriods ()) periods.push_back (std::move (p));
      }
    QVERIFY (!periods.empty ());
    auto const& a = periods.front ().audio[0];
    QCOMPARE (static_cast<int> (a.size ()), 2 * 12000);
    // the first sample (of the 2 ms windows) where the tone is at half its level: 1.0 s into the period
    int peak = 0;
    for (short v : a) peak = std::max (peak, static_cast<int> (std::abs (v)));
    QVERIFY (peak > 1000);
    int first = -1;
    for (std::size_t i = 0; i + 24 <= a.size () && first < 0; ++i)
      {
        int window = 0;
        for (std::size_t k = 0; k < 24; ++k) window = std::max (window, static_cast<int> (std::abs (a[i + k])));
        if (window > peak / 2) first = static_cast<int> (i);
      }
    // 0.02 s allows for the channel filter; a start 0.5 s early or late is 6000 samples away
    QVERIFY2 (first > 12000 - 240 && first < 12000 + 240, qPrintable (QString {"tone starts at sample %1"}.arg (first)));
  }

  void the_plan_covers_the_span_with_overlap_and_respects_the_limits ()
  {
    // +-46.8 kHz at a usable fraction of 0.495: every channel inside the stream (the channelizer
    // check below uses 0.42)
    auto const d0 = IqMultiChannelRx::planZeroOffsets (-46800, 46800, 3000, 64, rate, 0.42);
    auto z = IqMultiChannelRx::planZeroOffsets (-46800, 46800, 3000, 64, rate, 0.495);
    QVERIFY (z.size () > 25);
    QVERIFY (z.front () + 200.0 <= -46800.0 + 1.0);                  // the first channel starts at the span
    QVERIFY (z.back () + 4800.0 >= 46800.0 - 1.0);                   // and the last reaches its end
    for (std::size_t i = 1; i < z.size (); ++i) QVERIFY (z[i] - z[i - 1] <= 3000.0 + 1e-9);
    for (double v : z)
      {
        QVERIFY (v + 200.0 >= -0.495 * rate);
        QVERIFY (v + 4800.0 <= 0.495 * rate);
      }
    // every planned channel is one the channelizer accepts (its taper and bin rounding included)
    {
      IqChannelizer::Config cfg;
      cfg.flat_hi_hz = 4800.0;
      cfg.zero_offsets_hz = {0.0};
      cfg.usable_fraction = 0.42;
      IqChannelizer const channelizer {cfg};
      QCOMPARE (static_cast<int> (d0.size ()), 27);   // the whole usable stream, with its top-edge channel
      for (double v : d0) QVERIFY2 (channelizer.fits (v), "a planned channel the channelizer rejects");
    }
    // the channel limit
    QCOMPARE (static_cast<int> (IqMultiChannelRx::planZeroOffsets (-46800, 46800, 3000, 5, rate, 0.495).size ()), 5);
    // a span inside one channel needs one channel
    QCOMPARE (static_cast<int> (IqMultiChannelRx::planZeroOffsets (1000, 4000, 3000, 24, rate, 0.42).size ()), 1);
    // a span wholly beyond the top edge of the usable stream has no channel; one beyond the
    // bottom edge gets none outside the stream
    QVERIFY (IqMultiChannelRx::planZeroOffsets (43000, 48000, 3000, 24, rate, 0.42).empty ());
    for (double v : IqMultiChannelRx::planZeroOffsets (-48000, -43000, 3000, 24, rate, 0.42))
      QVERIFY (v + 200.0 >= -0.42 * rate);
    // nothing fits an empty span or no channels
    QVERIFY (IqMultiChannelRx::planZeroOffsets (5000, 1000, 3000, 24, rate, 0.42).empty ());
    QVERIFY (IqMultiChannelRx::planZeroOffsets (-1000, 1000, 3000, 0, rate, 0.42).empty ());
  }
};

QTEST_GUILESS_MAIN (TestIqMultiChannelRx)
#include "test_iq_multi_channel_rx.moc"
