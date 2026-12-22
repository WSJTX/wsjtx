#include <QtTest>

#include <cmath>
#include <complex>
#include <stdexcept>
#include <vector>

#include "Audio/IqSpectrum.hpp"

namespace
{
  constexpr double pi = 3.14159265358979323846;
  using cf = std::complex<float>;

  std::vector<cf> tone (double hz, std::size_t count, int rate = 96000)
  {
    std::vector<cf> x (count);
    for (std::size_t i = 0; i < count; ++i)
      {
        double const ph = 2.0 * pi * std::fmod (hz * static_cast<double> (i) / rate, 1.0);
        x[i] = cf {static_cast<float> (std::cos (ph)), static_cast<float> (std::sin (ph))};
      }
    return x;
  }

  std::size_t peak_index (IqSpectrumRow const& r)
  {
    return static_cast<std::size_t> (std::max_element (r.db.begin (), r.db.end ()) - r.db.begin ());
  }
}

class TestIqSpectrum : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void a_tone_on_a_bin_centre_peaks_there_at_zero_db ()
  {
    IqSpectrum s;
    double const hz = 400 * s.binHz ();                     // 9375 Hz
    auto const x = tone (hz, 4096 * 6);
    s.push (x.data (), x.size ());
    auto const rows = s.takeRows ();
    QCOMPARE (rows.size (), std::size_t {1});
    auto const& r = rows[0];
    QCOMPARE (r.db.size (), std::size_t {4096});
    QCOMPARE (r.bin_hz, 96000.0 / 4096.0);
    QCOMPARE (peak_index (r), std::size_t {2048 + 400});
    QVERIFY2 (std::abs (r.db[2048 + 400]) < 0.05, qPrintable (QString::number (r.db[2048 + 400])));
  }

  Q_SLOT void sizes_of_three_times_a_power_of_two_work_including_the_fine_one_the_program_uses ()
  {
    QVERIFY (IqSpectrum::supportedSize (4096));
    QVERIFY (IqSpectrum::supportedSize (196608));
    QVERIFY (IqSpectrum::supportedSize (12));
    QVERIFY (!IqSpectrum::supportedSize (5000));
    QVERIFY (!IqSpectrum::supportedSize (196609));
#if QT_VERSION >= QT_VERSION_CHECK(6, 3, 0)
    QVERIFY_THROWS_EXCEPTION (std::invalid_argument, IqSpectrum (96000, 5000, 1));
#else
    QVERIFY_EXCEPTION_THROWN (IqSpectrum (96000, 5000, 1), std::invalid_argument);
#endif

    for (std::size_t n : {std::size_t {12}, std::size_t {96}, std::size_t {24576}, std::size_t {196608}})
      {
        IqSpectrum s {96000, n, 1};
        long const k = static_cast<long> (n / 8);               // a bin centre
        auto const x = tone (k * s.binHz (), n);
        s.push (x.data (), x.size ());
        auto const rows = s.takeRows ();
        QCOMPARE (rows.size (), std::size_t {1});
        QCOMPARE (peak_index (rows[0]), n / 2 + static_cast<std::size_t> (k));
        QVERIFY2 (std::abs (rows[0].db[n / 2 + static_cast<std::size_t> (k)]) < 0.05,
                  qPrintable (QString::number (n) + " level " + QString::number (rows[0].db[n / 2 + static_cast<std::size_t> (k)])));
        // a Hann window puts a bin-centred tone in three bins only (the
        // neighbours at -6 dB); everything else is essentially zero
        std::size_t const peak = n / 2 + static_cast<std::size_t> (k);
        QVERIFY (std::abs (rows[0].db[peak - 1] + 6.02f) < 0.1f && std::abs (rows[0].db[peak + 1] + 6.02f) < 0.1f);
        float rest = -1000.0f;
        for (std::size_t i = 0; i < n; ++i)
          if (i + 1 < peak || i > peak + 1) rest = std::max (rest, rows[0].db[i]);
        QVERIFY2 (rest < -60.0f, qPrintable (QString::number (n) + " rest " + QString::number (rest)));
      }
  }

  Q_SLOT void a_negative_frequency_lies_below_the_centre ()
  {
    IqSpectrum s;
    auto const x = tone (-400 * s.binHz (), 4096 * 6);
    s.push (x.data (), x.size ());
    auto const rows = s.takeRows ();
    QCOMPARE (rows.size (), std::size_t {1});
    QCOMPARE (peak_index (rows[0]), std::size_t {2048 - 400});
  }

  Q_SLOT void a_tone_between_bins_loses_at_most_the_window_scalloping ()
  {
    IqSpectrum s;
    auto const x = tone ((400 + 0.5) * s.binHz (), 4096 * 6);
    s.push (x.data (), x.size ());
    auto const r = s.takeRows ().at (0);
    float const level = *std::max_element (r.db.begin (), r.db.end ());
    QVERIFY2 (level < -0.5f && level > -2.0f, qPrintable (QString::number (level)));
  }

  Q_SLOT void rows_come_at_the_stated_rate ()
  {
    IqSpectrum s;
    auto const x = tone (5000.0, 96000 * 2);
    s.push (x.data (), x.size ());
    QCOMPARE (s.takeRows ().size (), std::size_t {7});     // 46 frames of 4096, 6 per row
    QVERIFY (std::abs (s.rowSeconds () - 0.256) < 1e-9);
    QVERIFY (s.takeRows ().empty ());
  }

  Q_SLOT void a_gap_discards_the_partly_filled_row ()
  {
    IqSpectrum s;
    auto const five = tone (5000.0, 4096 * 5 + 100);
    s.push (five.data (), five.size ());
    s.gap ();
    auto const three = tone (5000.0, 4096 * 3);
    s.push (three.data (), three.size ());
    QVERIFY (s.takeRows ().empty ());
    s.push (three.data (), three.size ());                 // six frames since the gap
    QCOMPARE (s.takeRows ().size (), std::size_t {1});
  }

  Q_SLOT void white_noise_has_the_expected_level ()
  {
    IqSpectrum s;
    std::vector<cf> x (4096 * 6 * 4);
    std::uint64_t state = 99;
    auto uniform = [&state] {
      state = state * 6364136223846793005ULL + 1442695040888963407ULL;
      return static_cast<double> (state >> 11) / 9007199254740992.0 - 0.5;
    };
    for (auto& v : x) v = cf {static_cast<float> (uniform ()), static_cast<float> (uniform ())};
    s.push (x.data (), x.size ());
    auto const rows = s.takeRows ();
    QCOMPARE (rows.size (), std::size_t {4});
    // component variance 1/12, so E|x|^2 = 1/6; Hann: sum(w^2) / sum(w)^2 = 3 / (2 N)
    double const expected = 10.0 * std::log10 ((1.0 / 6.0) * 3.0 / (2.0 * 4096.0));
    for (auto const& r : rows)
      {
        double sum = 0.0;
        for (float d : r.db) sum += std::pow (10.0, d / 10.0);
        double const mean_db = 10.0 * std::log10 (sum / static_cast<double> (r.db.size ()));
        QVERIFY2 (std::abs (mean_db - expected) < 0.3, qPrintable (QString::number (mean_db - expected)));
      }
  }

  Q_SLOT void tick_steps_are_round_and_about_a_third_of_an_inch_apart ()
  {
    // 100 pixels per inch: 0.3125 inch is 31.25 pixels
    QCOMPARE (iqTickStepHz (60.0, 100.0), 2000.0);      // 90 kHz over 1500 px
    QCOMPARE (iqTickStepHz (6.0, 100.0), 200.0);
    QCOMPARE (iqTickStepHz (3.33, 100.0), 100.0);       // 5 kHz over 1500 px
    QCOMPARE (iqTickStepHz (0.1, 100.0), 2.0);
    QCOMPARE (iqTickStepHz (0.001, 100.0), 1.0);        // never finer than 1 Hz
    QCOMPARE (iqTickStepHz (1000.0, 100.0), 25000.0);
    QCOMPARE (iqTickStepHz (0.0, 100.0), 1000.0);       // unusable input: a safe value

    // whatever the zoom and screen, the spacing stays within a round-step
    // factor of the target (the steps are at most a factor 2.5 apart)
    for (double dpi : {96.0, 120.0, 192.0})
      for (double hz_per_px : {0.05, 0.3, 1.0, 3.3, 10.0, 30.0, 60.0, 120.0})
        {
          double const px = iqTickStepHz (hz_per_px, dpi) / hz_per_px;
          double const inches = px / dpi;
          QVERIFY2 ((inches > 0.18 && inches < 0.5) || iqTickStepHz (hz_per_px, dpi) == 1.0,
                    qPrintable (QString::number (dpi) + " " + QString::number (hz_per_px) + " -> " + QString::number (inches)));
        }
    // a step from the stated list
    static double const allowed[] = {1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000, 10000, 20000, 25000, 50000};
    for (double hz_per_px : {0.2, 0.7, 2.0, 7.0, 25.0, 70.0})
      {
        double const step = iqTickStepHz (hz_per_px, 110.0);
        bool found = false;
        for (double a : allowed) found = found || a == step;
        QVERIFY2 (found, qPrintable (QString::number (step)));
      }
  }

  Q_SLOT void minor_ticks_divide_every_major_step_into_two_to_five_parts ()
  {
    QCOMPARE (iqMinorTickStepHz (2000.0), 1000.0);
    QCOMPARE (iqMinorTickStepHz (1.0), 0.0);
    QCOMPARE (iqMinorTickStepHz (123.0), 0.0);
    // every step iqTickStepHz can return has an entry that divides it evenly
    for (double hz_per_px : {0.02, 0.05, 0.1, 0.3, 1.0, 3.3, 10.0, 30.0, 60.0, 120.0, 300.0})
      {
        double const major = iqTickStepHz (hz_per_px, 100.0);
        double const minor = iqMinorTickStepHz (major);
        if (major == 1.0) continue;
        QVERIFY2 (minor > 0.0, qPrintable (QString::number (major)));
        double const parts = major / minor;
        QVERIFY2 (parts >= 2.0 && parts <= 5.0 && parts == std::floor (parts),
                  qPrintable (QString::number (major) + " / " + QString::number (minor)));
      }
  }

  Q_SLOT void the_noise_floor_is_a_low_percentile_not_the_peaks ()
  {
    std::vector<float> v;
    for (int i = 0; i < 100; ++i) v.push_back (-100.0f + 0.1f * static_cast<float> (i));   // -100 .. -90.1
    v[50] = -10.0f;                                                                      // a strong signal
    v[51] = -20.0f;
    float const floor20 = iqNoiseFloorDb (v, 0.2);
    QVERIFY (floor20 > -98.5f && floor20 < -97.5f);
    QCOMPARE (iqNoiseFloorDb (v, 0.0), -100.0f);
    QCOMPARE (iqNoiseFloorDb (std::vector<float> {}, 0.2, -77.0f), -77.0f);
    QCOMPARE (iqNoiseFloorDb (std::vector<float> {-42.0f}, 0.9), -42.0f);
  }

  Q_SLOT void column_lookup_finds_the_strongest_bin_in_the_range ()
  {
    IqSpectrumRow r;
    r.bin_hz = 100.0;
    r.db.assign (1000, -100.0f);                            // centre bin is 500
    r.db[500 + 20] = -40.0f;                                // +2000 Hz
    r.db[500 - 35] = -30.0f;                                // -3500 Hz
    QCOMPARE (iqSpectrumColumn (r, 1900.0, 2100.0), -40.0f);
    QCOMPARE (iqSpectrumColumn (r, 0.0, 5000.0), -40.0f);
    QCOMPARE (iqSpectrumColumn (r, -4000.0, 0.0), -30.0f);
    QCOMPARE (iqSpectrumColumn (r, 2005.0, 2040.0), -40.0f);    // no bin centre inside: nearest
    QCOMPARE (iqSpectrumColumn (r, 60000.0, 70000.0, -123.0f), -123.0f);
    QCOMPARE (iqSpectrumColumn (r, -70000.0, -60000.0, -123.0f), -123.0f);
    QCOMPARE (iqSpectrumColumn (IqSpectrumRow {}, 0.0, 100.0, -77.0f), -77.0f);
  }
};

QTEST_GUILESS_MAIN (TestIqSpectrum)

#include "test_iq_spectrum.moc"
