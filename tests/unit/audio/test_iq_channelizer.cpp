#include <QtTest>

#include <cmath>
#include <complex>
#include <vector>

#include "Audio/IqChannelizer.hpp"

namespace
{
  constexpr double pi = 3.14159265358979323846;
  using cf = std::complex<float>;

  // Complex tone of unit amplitude at `freq_hz` (relative to the IQ center).
  std::vector<cf> tone (double freq_hz, int rate, std::size_t count,
                        std::size_t first = 0)
  {
    std::vector<cf> x (count);
    for (std::size_t i = 0; i < count; ++i)
      {
        double const ph = 2.0 * pi * std::fmod (freq_hz * static_cast<double> (first + i)
                                                / rate, 1.0);
        x[i] = cf {static_cast<float> (std::cos (ph)), static_cast<float> (std::sin (ph))};
      }
    return x;
  }

  std::vector<float> drain (IqChannelizer& c, int channel)
  {
    std::vector<float> out (c.available (channel));
    out.resize (c.read (channel, out.data (), out.size ()));
    return out;
  }

  // Amplitude of the cosine at `freq_hz` in x[first, first + count).
  double amplitude (std::vector<float> const& x, double freq_hz,
                    std::size_t first, std::size_t count)
  {
    std::complex<double> sum {};
    for (std::size_t i = first; i < first + count; ++i)
      {
        double const ph = 2.0 * pi * std::fmod (freq_hz * static_cast<double> (i)
                                                / IqChannelizer::output_rate_hz, 1.0);
        sum += static_cast<double> (x[i]) * std::complex<double> {std::cos (ph), -std::sin (ph)};
      }
    return 2.0 * std::abs (sum) / static_cast<double> (count);
  }

  IqChannelizer::Config one_channel (double zero_hz, int rate = 96000)
  {
    IqChannelizer::Config c;
    c.input_rate_hz = rate;
    c.zero_offsets_hz = {zero_hz};
    return c;
  }
}

class TestIqChannelizer : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void tone_in_the_passband_appears_at_its_audio_frequency ()
  {
    for (int rate : {24000, 96000, 192000})
      {
        IqChannelizer c {one_channel (-0.25 * rate, rate)};
        QVERIFY (c.valid ());
        double const zero = c.zeroOffsetHz (0);
        std::size_t const n = static_cast<std::size_t> (rate) * 3;
        c.push (tone (zero + 1500.0, rate, n).data (), n);
        auto const audio = drain (c, 0);
        QVERIFY (audio.size () > 24000);
        QVERIFY2 (std::abs (amplitude (audio, 1500.0, 12000, 12000) - 1.0) < 0.01,
                  qPrintable (QString::number (rate)));
        QVERIFY (amplitude (audio, 1700.0, 12000, 12000) < 0.01);
      }
  }

  Q_SLOT void audio_phase_is_continuous_across_blocks ()
  {
    // A bin offset that is not a multiple of 4 restarts the mixing phase at
    // every block unless it is corrected.
    for (double zero : {-26000.0, -19200.0, -33333.0})
      {
        IqChannelizer c {one_channel (zero)};
        double const actual = c.zeroOffsetHz (0);
        std::size_t const n = 96000 * 3;
        c.push (tone (actual + 1500.0, 96000, n).data (), n);
        auto const audio = drain (c, 0);
        // 1 s of output spans about eight blocks; a phase step at each block
        // boundary cancels most of a single-bin amplitude estimate
        double const a = amplitude (audio, 1500.0, 12000, 12000);
        QVERIFY2 (std::abs (a - 1.0) < 0.01,
                  qPrintable (QString::number (zero) + " amp " + QString::number (a)));
      }
  }

  Q_SLOT void image_below_the_channel_is_rejected ()
  {
    IqChannelizer c {one_channel (-26000.0)};
    double const zero = c.zeroOffsetHz (0);
    std::size_t const n = 96000 * 3;
    // 1500.3 Hz below the channel zero: would mirror to +1500 Hz if the
    // sideband were not selected.
    c.push (tone (zero - 1500.3, 96000, n).data (), n);
    auto const audio = drain (c, 0);
    double const leak = amplitude (audio, 1500.3, 12000, 12000);
    QVERIFY2 (leak < 1e-3, qPrintable (QString::number (leak)));
  }

  Q_SLOT void chunk_size_does_not_change_the_output ()
  {
    std::size_t const n = 96000 * 2;
    auto const x = tone (-24500.0, 96000, n);
    IqChannelizer whole {one_channel (-26000.0)};
    whole.push (x.data (), n);
    auto const ref = drain (whole, 0);
    for (std::size_t chunk : {std::size_t {1000}, std::size_t {12345}})
      {
        IqChannelizer c {one_channel (-26000.0)};
        for (std::size_t i = 0; i < n; i += chunk)
          {
            c.push (x.data () + i, std::min (chunk, n - i));
          }
        auto const got = drain (c, 0);
        QCOMPARE (got.size (), ref.size ());
        QVERIFY (got == ref);
      }
  }

  Q_SLOT void inserted_gap_keeps_later_samples_in_place ()
  {
    int const rate = 96000;
    double const zero = IqChannelizer {one_channel (-26000.0)}.zeroOffsetHz (0);
    double const f = zero + 1500.3;
    std::size_t const n = rate * 3;
    std::size_t const lost_at = rate;
    // 265 output samples of 1500.3 Hz audio are 33.13 cycles, so a stream
    // that is not told about the loss shows a clear phase step
    std::size_t const lost = 2120;

    IqChannelizer ref {one_channel (-26000.0)};
    ref.push (tone (f, rate, n).data (), n);
    auto const want = drain (ref, 0);

    // Source lost `lost` samples after lost_at; the layer is told.
    IqChannelizer kept {one_channel (-26000.0)};
    kept.push (tone (f, rate, lost_at).data (), lost_at);
    kept.insertGap (lost);
    kept.push (tone (f, rate, n - lost_at - lost, lost_at + lost).data (),
               n - lost_at - lost);
    auto const got = drain (kept, 0);

    // The same samples without telling the layer: everything later shifts.
    IqChannelizer shifted {one_channel (-26000.0)};
    shifted.push (tone (f, rate, lost_at).data (), lost_at);
    shifted.push (tone (f, rate, n - lost_at - lost, lost_at + lost).data (),
                  n - lost_at - lost);
    auto const late = drain (shifted, 0);

    std::size_t const settled = (lost_at + lost) / 8 + 3000;
    std::size_t const m = std::min ({want.size (), got.size (), late.size ()});
    double worst_kept = 0.0;
    double worst_shifted = 0.0;
    for (std::size_t i = settled; i + 3000 < m; ++i)
      {
        worst_kept = std::max (worst_kept, std::abs (double {got[i]} - want[i]));
        worst_shifted = std::max (worst_shifted, std::abs (double {late[i]} - want[i]));
      }
    QVERIFY2 (worst_kept < 1e-3, qPrintable (QString::number (worst_kept)));
    QVERIFY2 (worst_shifted > 0.1, qPrintable (QString::number (worst_shifted)));
  }

  Q_SLOT void an_offset_off_the_bin_grid_gives_the_exact_audio_frequency ()
  {
    // -26000 Hz is 0.3 of a bin from the grid (5.859375 Hz bins). One second
    // of audio resolves 1 Hz, so a residual of the old size would show.
    for (double zero : {-26000.0, -25995.0, -19999.7})
      {
        IqChannelizer c {one_channel (zero)};
        QCOMPARE (c.zeroOffsetHz (0), zero);
        std::size_t const n = 96000 * 3;
        c.push (tone (zero + 1500.3, 96000, n).data (), n);
        auto const audio = drain (c, 0);
        double const a = amplitude (audio, 1500.3, 12000, 12000);
        QVERIFY2 (std::abs (a - 1.0) < 0.01,
                  qPrintable (QString::number (zero) + " amp " + QString::number (a)));
      }
  }

  Q_SLOT void channels_overlap_so_a_border_signal_is_whole_in_one ()
  {
    double const lo = 200.0, hi = 5800.0, overlap = 300.0;
    auto const zeros = IqChannelizer::planZeroOffsets (-40000.0, 40000.0, lo, hi, overlap);
    QCOMPARE (static_cast<int> (zeros.size ()), 16);

    IqChannelizer::Config cfg;
    cfg.zero_offsets_hz = zeros;
    IqChannelizer c {cfg};
    QVERIFY2 (c.valid (), c.error ().c_str ());

    // a 50 Hz wide FT8 signal at every frequency in the span
    for (double f = -40000.0; f + 50.0 <= 40000.0; f += 7.0)
      {
        bool whole = false;
        for (int k = 0; k < c.channelCount () && !whole; ++k)
          {
            double const z = c.zeroOffsetHz (k);
            whole = f - z >= lo && f + 50.0 - z <= hi;
          }
        QVERIFY2 (whole, qPrintable (QString::number (f)));
      }
  }

  Q_SLOT void narrower_channels_use_the_same_overlap_rule ()
  {
    auto const zeros = IqChannelizer::planZeroOffsets (-40000.0, 40000.0, 200.0, 3200.0, 300.0);
    IqChannelizer::Config cfg;
    cfg.flat_hi_hz = 3200.0;
    cfg.zero_offsets_hz = zeros;
    IqChannelizer c {cfg};
    QVERIFY2 (c.valid (), c.error ().c_str ());
    for (double f = -40000.0; f + 50.0 <= 40000.0; f += 7.0)
      {
        bool whole = false;
        for (int k = 0; k < c.channelCount () && !whole; ++k)
          {
            double const z = c.zeroOffsetHz (k);
            whole = f - z >= 200.0 && f + 50.0 - z <= 3200.0;
          }
        QVERIFY2 (whole, qPrintable (QString::number (f)));
      }
  }

  Q_SLOT void fits_agrees_with_what_the_constructor_accepts ()
  {
    IqChannelizer ref {one_channel (-26000.0)};
    for (double zero : {-34000.0, -33000.0, -26000.0, 0.0, 33000.0, 34000.0, 39000.0, -40000.0})
      QCOMPARE (ref.fits (zero), IqChannelizer {one_channel (zero)}.valid ());
  }

  Q_SLOT void retuning_moves_the_audio_of_a_fixed_signal ()
  {
    int const rate = 96000;
    IqChannelizer c {one_channel (-26000.0)};
    double const z1 = c.zeroOffsetHz (0);
    double const f = z1 + 1500.0;                  // fixed RF signal
    std::size_t const n1 = rate * 3;
    c.push (tone (f, rate, n1).data (), n1);
    auto first = drain (c, 0);
    QVERIFY (std::abs (amplitude (first, 1500.0, 12000, 12000) - 1.0) < 0.01);

    QVERIFY (c.setZeroOffsetHz (0, -25000.0));
    double const z2 = c.zeroOffsetHz (0);
    QVERIFY (std::abs (z2 - -25000.0) < 3.0);
    std::size_t const n2 = rate * 4;
    c.push (tone (f, rate, n2, n1).data (), n2);
    auto const second = drain (c, 0);
    // the signal is now at f - z2 in the audio, and no longer at 1500 Hz
    double const f2 = f - z2;
    QVERIFY (second.size () > 36000);
    std::size_t const tail = second.size () - 12000;
    QVERIFY2 (std::abs (amplitude (second, f2, tail, 12000) - 1.0) < 0.01,
              qPrintable (QString::number (f2)));
    QVERIFY (amplitude (second, 1500.0, tail, 12000) < 0.01);
  }

  Q_SLOT void a_refused_retune_changes_nothing ()
  {
    IqChannelizer c {one_channel (-26000.0)};
    double const before = c.zeroOffsetHz (0);
    QVERIFY (!c.setZeroOffsetHz (0, 39000.0));
    QCOMPARE (c.zeroOffsetHz (0), before);
    QVERIFY (c.valid ());
  }

  Q_SLOT void unusable_configurations_are_refused ()
  {
    QVERIFY (!IqChannelizer {one_channel (0.0, 100000)}.valid ());
    QVERIFY (!IqChannelizer {one_channel (0.0, 72000)}.valid ());       // D = 6
    QVERIFY (!IqChannelizer {one_channel (39000.0)}.valid ());          // past the band edge
    QVERIFY (IqChannelizer {one_channel (-34000.0)}.valid ());
  }
};

QTEST_GUILESS_MAIN (TestIqChannelizer)

#include "test_iq_channelizer.moc"
