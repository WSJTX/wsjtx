#include <QtTest>

#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <mutex>
#include <vector>

#include "Audio/IqMultiChannelHub.hpp"

namespace
{
  constexpr double pi = 3.14159265358979323846;
  constexpr int rate = 96000;
  constexpr double centre = 14100000.0;
  constexpr double base_utc = 1796147040.0;     // a multiple of 15 s
  using cf = std::complex<float>;

  struct Got
  {
    std::mutex m;
    std::vector<IqMultiChannelRx::Period> periods;
    int count () {std::lock_guard<std::mutex> l {m}; return static_cast<int> (periods.size ());}
  };

  IqMultiChannelHub::PeriodSink sinkInto (Got& g)
  {
    return [&g] (IqMultiChannelRx::Period p, std::vector<double>)
      {
        std::lock_guard<std::mutex> l {g.m};
        g.periods.push_back (std::move (p));
      };
  }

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

  // feeds `seconds` of a tone at RF frequency f_rf into the hub, from stream index `from`
  std::uint64_t feed (double f_rf, std::uint64_t from, double seconds, int stream_rate = rate)
  {
    std::vector<cf> x (16384);
    std::uint64_t index = from;
    std::uint64_t const end = from + static_cast<std::uint64_t> (seconds * stream_rate);
    double const f = f_rf - centre;
    while (index < end)
      {
        for (std::size_t i = 0; i < x.size (); ++i)
          {
            double const t = static_cast<double> (index + i) / stream_rate;
            x[i] = std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (f * t, 1.0)));
          }
        IqReceivePipeline::Read r;
        r.sample_index = index;
        r.centre_hz = centre;
        r.time_valid = true;
        r.host_utc_s = base_utc + 0.1 + static_cast<double> (index) / stream_rate;
        IqMultiChannelHub::instance ().feed (x.data (), x.size (), r);
        index += x.size ();
      }
    return index;
  }
}

class TestIqMultiChannelHub : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void the_hub_applies_the_gain_to_the_channels ()
  {
    auto& hub = IqMultiChannelHub::instance ();
    Got got;                                    // declared first: the sink refers to it
    struct Reset
    {
      IqMultiChannelHub& hub;
      ~Reset ()
      {
        hub.setPlan ({}, 2.0, nullptr);
        hub.setGainDb (0.0);
      }
    } reset {hub};
    double const f0 = 14074000.0;
    double const gains[2] = {0.0, -20.0};
    double levels[2] = {0.0, 0.0};
    for (int k = 0; k < 2; ++k)
      {
        {
          std::lock_guard<std::mutex> l {got.m};
          got.periods.clear ();
        }
        hub.restart ();
        hub.setGainDb (gains[k]);
        hub.setPlan ({f0}, 2.0, sinkInto (got));
        feed (f0 + 1000.0, 0, 4.3);
        QTRY_VERIFY_WITH_TIMEOUT (got.count () >= 1, 5000);
        hub.setPlan ({}, 2.0, nullptr);
        std::lock_guard<std::mutex> l {got.m};
        levels[k] = level_at (got.periods.front ().audio[0], 1000.0);
      }
    QVERIFY2 (levels[0] > 200.0, "the channel lacks its tone");
    QVERIFY2 (std::abs (levels[1] / levels[0] - 0.1) < 0.005, qPrintable (QString::number (levels[1] / levels[0])));
  }

  void groups_keep_their_own_period_and_channels ()
  {
    auto& hub = IqMultiChannelHub::instance ();
    Got primary, hunt;
    // the sinks refer to the locals above: a failed check must not leave them installed
    struct ClearPlans
    {
      IqMultiChannelHub& hub;
      ~ClearPlans ()
      {
        hub.setPlan ({}, 2.0, nullptr);
        hub.setGroupPlan (1, {}, 3.0, nullptr);
      }
    } clear_plans {hub};
    double const f0 = 14074000.0;               // the primary channel's audio 0 Hz
    double const f1 = 14090000.0;               // the hunt channel's audio 0 Hz
    hub.setPlan ({f0}, 2.0, sinkInto (primary));
    hub.setGroupPlan (1, {f1}, 3.0, sinkInto (hunt));
    // one stream carries a tone in each channel's flat band (1000 Hz above the primary's audio
    // 0 Hz, 2000 Hz above the hunt channel's), so each group must cut its own channel from the
    // same samples
    std::uint64_t index = 0;
    std::vector<cf> x (16384);
    double const a = f0 + 1000.0 - centre, b = f1 + 2000.0 - centre;
    std::uint64_t const end = static_cast<std::uint64_t> (9.5 * rate);   // under the hub's 10 s queue cap
    while (index < end)
      {
        for (std::size_t i = 0; i < x.size (); ++i)
          {
            double const t = static_cast<double> (index + i) / rate;
            x[i] = std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (a * t, 1.0)))
                 + std::polar (0.5f, static_cast<float> (2 * pi * std::fmod (b * t, 1.0)));
          }
        IqReceivePipeline::Read r;
        r.sample_index = index;
        r.centre_hz = centre;
        r.time_valid = true;
        r.host_utc_s = base_utc + 0.1 + static_cast<double> (index) / rate;
        hub.feed (x.data (), x.size (), r);
        index += x.size ();
      }
    QTRY_VERIFY_WITH_TIMEOUT (hunt.count () >= 2 && primary.count () >= 3, 5000);
    {
      std::lock_guard<std::mutex> l {primary.m};
      for (auto const& p : primary.periods)
        {
          QCOMPARE (p.audio.size (), size_t (1));
          QCOMPARE (static_cast<int> (p.audio[0].size ()), 2 * 12000);
          QVERIFY2 (level_at (p.audio[0], 1000.0) > 200.0, "primary lacks its tone");
          QVERIFY2 (level_at (p.audio[0], 1000.0) > 3.0 * level_at (p.audio[0], 2000.0),
                    "primary must not hear the hunt channel's tone");
        }
    }
    {
      std::lock_guard<std::mutex> l {hunt.m};
      for (auto const& p : hunt.periods)
        {
          QCOMPARE (p.audio.size (), size_t (1));
          QCOMPARE (static_cast<int> (p.audio[0].size ()), 3 * 12000);
          // periods are UTC aligned to their own length
          QCOMPARE (std::fmod (p.start_utc_s, 3.0), 0.0);
          QVERIFY2 (level_at (p.audio[0], 2000.0) > 200.0, "hunt group lacks its tone");
          QVERIFY2 (level_at (p.audio[0], 2000.0) > 3.0 * level_at (p.audio[0], 1000.0),
                    "hunt group must not hear the primary channel's tone");
        }
    }
    // changing the hunt group leaves the primary one running; emptying it stops its sink
    int const before = primary.count ();
    hub.setGroupPlan (1, {}, 3.0, nullptr);
    int const hunt_stopped = hunt.count ();
    // long enough for at least one more whole period of the emptied group, had it kept running
    feed (f0 + 1000.0, index, 7.0);
    QTRY_VERIFY_WITH_TIMEOUT (primary.count () > before + 1, 5000);
    QCOMPARE (hunt.count (), hunt_stopped);
    {
      // the primary group was not restarted by the change: its periods follow one another
      std::lock_guard<std::mutex> l {primary.m};
      for (std::size_t k = 1; k < primary.periods.size (); ++k)
        QCOMPARE (primary.periods[k].start_utc_s, primary.periods[k - 1].start_utc_s + 2.0);
    }
  }

  void channels_are_cut_at_the_rate_the_stream_restarted_with ()
  {
    auto& hub = IqMultiChannelHub::instance ();
    Got got;
    struct Reset
    {
      IqMultiChannelHub& hub;
      ~Reset ()
      {
        hub.setPlan ({}, 2.0, nullptr);
        hub.restart ();
      }
    } reset {hub};
    double const f0 = 14095000.0;            // 5 kHz below the centre: inside what 48 kHz carries
    hub.setPlan ({f0}, 2.0, sinkInto (got));
    hub.restart (48000);
    feed (f0 + 1000.0, 0, 7.0, 48000);       // periods are UTC aligned: 2 to 4 s and 4 to 6 s are whole
    QTRY_VERIFY_WITH_TIMEOUT (got.count () >= 2, 5000);
    std::lock_guard<std::mutex> l {got.m};
    for (auto const& p : got.periods)
      {
        QCOMPARE (static_cast<int> (p.audio[0].size ()), 2 * 12000);
        QVERIFY2 (level_at (p.audio[0], 1000.0) > 200.0, "the tone is not where the 48 kHz stream puts it");
      }
  }
};

QTEST_APPLESS_MAIN (TestIqMultiChannelHub)
#include "test_iq_multi_channel_hub.moc"
