#include <QtTest>

#include <cmath>
#include <complex>
#include <vector>

#include "Audio/IqReceivePipeline.hpp"

namespace
{
  constexpr double pi = 3.14159265358979323846;
  constexpr int rate = 96000;
  constexpr double centre0 = 14100000.0;
  constexpr double dial0 = 14074000.0;
  constexpr double base_utc = 1796147000.0;
  using cf = std::complex<float>;

  // Unit-amplitude tone at an RF frequency, seen from an IQ stream centred at
  // `centre`, samples [first, first + count).
  std::vector<cf> rf_tone (double rf_hz, double centre, std::uint64_t first, std::size_t count)
  {
    std::vector<cf> x (count);
    double const f = rf_hz - centre;
    for (std::size_t i = 0; i < count; ++i)
      {
        double const ph = 2.0 * pi * std::fmod (f * static_cast<double> (first + i) / rate, 1.0);
        x[i] = cf {static_cast<float> (std::cos (ph)), static_cast<float> (std::sin (ph))};
      }
    return x;
  }

  IqReceivePipeline::Read read_at (std::uint64_t index, double centre = centre0, bool stamped = true)
  {
    IqReceivePipeline::Read r;
    r.sample_index = index;
    r.centre_hz = centre;
    r.time_valid = stamped;
    r.host_utc_s = base_utc + static_cast<double> (index) / rate;
    return r;
  }

  // Feed `n` samples of a fixed RF tone in reads of 16384.
  void feed (IqReceivePipeline& p, double rf_hz, std::uint64_t first, std::size_t n,
             double centre = centre0)
  {
    for (std::size_t done = 0; done < n; done += 16384)
      {
        std::size_t const m = std::min<std::size_t> (16384, n - done);
        auto const x = rf_tone (rf_hz, centre, first + done, m);
        p.push (x.data (), m, read_at (first + done, centre));
      }
  }

  std::vector<float> drain (IqReceivePipeline& p, long long * first = nullptr)
  {
    std::vector<float> out (p.available ());
    long long f0 = 0;
    out.resize (p.take (out.data (), out.size (), &f0));
    if (first) *first = f0;
    return out;
  }

  double amplitude (std::vector<float> const& x, double freq_hz, std::size_t first, std::size_t count)
  {
    std::complex<double> sum {};
    for (std::size_t i = first; i < first + count; ++i)
      {
        double const ph = 2.0 * pi * std::fmod (freq_hz * static_cast<double> (i) / 12000.0, 1.0);
        sum += static_cast<double> (x[i]) * std::complex<double> {std::cos (ph), -std::sin (ph)};
      }
    return 2.0 * std::abs (sum) / static_cast<double> (count);
  }

  double peak (std::vector<float> const& x, std::size_t first, std::size_t count)
  {
    double m = 0.0;
    for (std::size_t i = first; i < first + count; ++i) m = std::max (m, std::abs (double {x[i]}));
    return m;
  }
}

class TestIqReceivePipeline : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void a_signal_above_the_dial_appears_at_its_offset_in_audio ()
  {
    IqReceivePipeline p;
    QVERIFY (p.valid ());
    p.setDialHz (dial0);
    feed (p, dial0 + 1500.3, 0, rate * 3);
    auto const a = drain (p);
    QVERIFY (a.size () > 30000);
    QVERIFY (p.inRange ());
    double const amp = amplitude (a, 1500.3, 12000, 12000);
    QVERIFY2 (std::abs (amp - 1.0) < 0.01, qPrintable (QString::number (amp)));
  }

  Q_SLOT void output_indices_are_contiguous_across_takes ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    long long expect = 0;
    for (int k = 0; k < 6; ++k)
      {
        feed (p, dial0 + 1000.0, static_cast<std::uint64_t> (k) * rate, rate);
        long long first = -1;
        auto const a = drain (p, &first);
        QCOMPARE (first, expect);
        expect += static_cast<long long> (a.size ());
      }
    QVERIFY (expect > 5 * 12000 - 4000);
  }

  Q_SLOT void utc_of_output_follows_the_stream_stamps ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    QVERIFY (!p.anchorValid ());
    feed (p, dial0 + 1000.0, 0, rate * 2);
    QVERIFY (p.anchorValid ());
    QVERIFY (std::abs (p.utcOfOutputIndex (0) - base_utc) < 1e-6);
    QVERIFY (std::abs (p.utcOfOutputIndex (36000) - (base_utc + 3.0)) < 1e-6);
  }

  Q_SLOT void lost_samples_are_filled_so_later_audio_stays_in_place ()
  {
    std::uint64_t const n = rate * 3, lost_at = rate, lost = 2120;

    IqReceivePipeline ref;
    ref.setDialHz (dial0);
    feed (ref, dial0 + 1500.3, 0, n);
    auto const want = drain (ref);

    IqReceivePipeline p;
    p.setDialHz (dial0);
    feed (p, dial0 + 1500.3, 0, lost_at);
    feed (p, dial0 + 1500.3, lost_at + lost, n - lost_at - lost);   // index jumps by `lost`
    auto const got = drain (p);

    QCOMPARE (p.lostInputSamples (), std::uint64_t {lost});
    std::size_t const settled = (lost_at + lost) / 8 + 3000;
    std::size_t const m = std::min (want.size (), got.size ());
    QVERIFY (m > settled + 6000);
    double worst = 0.0;
    for (std::size_t i = settled; i + 3000 < m; ++i)
      worst = std::max (worst, std::abs (double {got[i]} - want[i]));
    QVERIFY2 (worst < 1e-3, qPrintable (QString::number (worst)));
  }

  Q_SLOT void a_repeated_read_is_dropped ()
  {
    std::size_t const n = rate * 2;
    IqReceivePipeline once, twice;
    once.setDialHz (dial0);
    twice.setDialHz (dial0);
    feed (once, dial0 + 1000.0, 0, n);
    feed (twice, dial0 + 1000.0, 0, n);
    // the stream hands the last 16384 samples out again
    auto const again = rf_tone (dial0 + 1000.0, centre0, n - 16384, 16384);
    twice.push (again.data (), again.size (), read_at (n - 16384));
    QCOMPARE (twice.lostInputSamples (), std::uint64_t {0});
    auto const a = drain (once);
    auto const b = drain (twice);
    QCOMPARE (b.size (), a.size ());
    QVERIFY (a == b);
  }

  Q_SLOT void a_moved_centre_moves_the_audio_of_a_fixed_signal ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    double const rf = dial0 + 1500.3;
    feed (p, rf, 0, rate * 3, centre0);
    auto const first = drain (p);
    QVERIFY (std::abs (amplitude (first, 1500.3, 12000, 12000) - 1.0) < 0.01);

    // the radio recentres 10 kHz up; the same RF signal is now 10 kHz lower
    // in the IQ, and the dial is still the same
    double const centre1 = centre0 + 10000.0;
    feed (p, rf, rate * 3, rate * 4, centre1);
    auto const second = drain (p);
    QVERIFY (p.inRange ());
    QVERIFY (second.size () > 36000);
    std::size_t const tail = second.size () - 12000;
    QVERIFY (std::abs (amplitude (second, 1500.3, tail, 12000) - 1.0) < 0.01);
  }

  Q_SLOT void a_dial_outside_the_stream_gives_silence_until_it_is_back ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    feed (p, dial0 + 1000.0, 0, rate * 2);
    auto const loud = drain (p);
    QVERIFY (peak (loud, 12000, 6000) > 0.5);

    p.setDialHz (centre0 + 50000.0);                 // beyond the usable band
    feed (p, dial0 + 1000.0, rate * 2, rate * 3);
    QVERIFY (!p.inRange ());
    auto const quiet = drain (p);
    QVERIFY (quiet.size () > 24000);
    QCOMPARE (peak (quiet, 12000, quiet.size () - 12000), 0.0);

    p.setDialHz (dial0);
    feed (p, dial0 + 1000.0, rate * 5, rate * 3);
    QVERIFY (p.inRange ());
    auto const back = drain (p);
    QVERIFY (peak (back, back.size () - 6000, 6000) > 0.5);
  }

  Q_SLOT void unstamped_reads_leave_the_anchor_alone ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    auto const x = rf_tone (dial0 + 1000.0, centre0, 0, 16384);
    p.push (x.data (), x.size (), read_at (0, centre0, false));
    QVERIFY (!p.anchorValid ());
    QVERIFY (p.available () <= 16384 / 8);
  }
};

QTEST_GUILESS_MAIN (TestIqReceivePipeline)

#include "test_iq_receive_pipeline.moc"
