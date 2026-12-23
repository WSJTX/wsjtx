#include <QtTest>

#include <atomic>
#include <cmath>
#include <complex>
#include <thread>
#include <vector>

#include "Audio/IqReceiveWriter.hpp"

namespace
{
  constexpr double pi = 3.14159265358979323846;
  constexpr int rate = 96000;
  constexpr double centre0 = 14100000.0;
  constexpr double dial0 = 14074000.0;
  constexpr double base_utc = 1796147000.0;    // 10 s before a 15 s boundary
  constexpr double boundary = base_utc + 10.0;
  using cf = std::complex<float>;

  // Noise, plus a unit tone at dial0 + 1000 Hz during [burst_lo, burst_hi) s of UTC.
  class Stream
  {
  public:
    Stream (double burst_lo, double burst_hi) : lo_ {burst_lo}, hi_ {burst_hi} {}

    void feed (IqReceivePipeline& p, std::uint64_t first, std::size_t n)
    {
      for (std::size_t done = 0; done < n; done += 16384)
        {
          std::size_t const m = std::min<std::size_t> (16384, n - done);
          std::vector<cf> x (m);
          for (std::size_t i = 0; i < m; ++i)
            {
              std::uint64_t const k = first + done + i;
              double const t = base_utc + static_cast<double> (k) / rate;
              float re = 1e-3f * noise (), im = 1e-3f * noise ();
              if (t >= lo_ && t < hi_)
                {
                  double const ph = 2.0 * pi * std::fmod ((dial0 + 1000.0 - centre0)
                                                          * static_cast<double> (k) / rate, 1.0);
                  re += static_cast<float> (std::cos (ph));
                  im += static_cast<float> (std::sin (ph));
                }
              x[i] = cf {re, im};
            }
          IqReceivePipeline::Read r;
          r.sample_index = first + done;
          r.centre_hz = centre0;
          r.time_valid = true;
          r.host_utc_s = base_utc + static_cast<double> (first + done) / rate;
          p.push (x.data (), m, r);
        }
    }

  private:
    float noise ()
    {
      state_ = state_ * 6364136223846793005ULL + 1442695040888963407ULL;
      return static_cast<float> (static_cast<double> (state_ >> 11) / 9007199254740992.0 - 0.5);
    }
    double lo_, hi_;
    std::uint64_t state_ {12345};
  };

  struct Period
  {
    quint64 epoch;
    std::vector<short> frames;
    bool contiguous {true};
    bool starts_at_zero {true};
    qint64 start_ms {0};
    bool timing_consistent {true};
  };

  std::vector<Period> assemble (std::vector<ReceiveAudio> const& blocks)
  {
    std::vector<Period> out;
    for (auto const& b : blocks)
      {
        if (out.empty () || out.back ().epoch != b->epoch)
          {
            out.push_back ({b->epoch, {}, true, b->start == 0, b->periodStartUtcMs, true});
          }
        auto& p = out.back ();
        if (b->periodStartUtcMs != p.start_ms) p.timing_consistent = false;
        if (b->start != static_cast<int> (p.frames.size ())) p.contiguous = false;
        p.frames.insert (p.frames.end (), b->samples.begin (), b->samples.end ());
      }
    return out;
  }
}

class TestIqReceiveWriter : public QObject
{
  Q_OBJECT

private:
  Q_SLOT void periods_start_on_the_utc_boundary_and_are_whole ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    IqReceiveWriter w;
    w.setPeriod (15.0);
    w.setBlockFrames (3456);
    Stream s {boundary + 2.0, boundary + 2.5};
    std::vector<ReceiveAudio> blocks;
    std::uint64_t const total = rate * 42ull;
    for (std::uint64_t k = 0; k < total; k += rate)
      {
        s.feed (p, k, rate);
        auto b = w.process (p);
        blocks.insert (blocks.end (), b.begin (), b.end ());
      }
    auto const periods = assemble (blocks);
    QVERIFY (periods.size () >= 2);
    for (auto const& pr : periods)
      {
        QVERIFY (pr.contiguous);
        QVERIFY (pr.starts_at_zero);
        QVERIFY (pr.frames.size () % 3456 == 0);
      }
    QVERIFY (periods[1].epoch > periods[0].epoch);
    QVERIFY (periods[0].frames.size () > 170000);

    // every block carries its period's start in UTC, from the stream's time base
    for (auto const& pr : periods) QVERIFY (pr.timing_consistent);
    QCOMPARE (periods[0].start_ms, static_cast<qint64> (boundary * 1000.0));
    QCOMPARE (periods[1].start_ms, static_cast<qint64> ((boundary + 15.0) * 1000.0));

    // the burst began 2.0 s into the first period
    auto const& f = periods[0].frames;
    std::size_t at = 0;
    while (at < f.size () && std::abs (int {f[at]}) < 20000) ++at;
    QVERIFY (at < f.size ());
    QVERIFY2 (std::abs (static_cast<double> (at) - 24000.0) < 600.0, qPrintable (QString::number (at)));
  }

  Q_SLOT void process_with_a_guard_writes_only_while_it_holds_the_guard ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    IqReceiveWriter w;
    w.setPeriod (15.0);
    w.setBlockFrames (3456);
    Stream s {boundary + 2.0, boundary + 2.5};
    for (std::uint64_t k = 0; k < 10ull * rate; k += rate)
      {
        s.feed (p, k, rate);
        w.process (p);
      }
    s.feed (p, 10ull * rate, 2ull * rate);       // two seconds into the first period

    QMutex guard;
    guard.lock ();
    bool held = true;
    std::atomic<bool> started {false};
    std::atomic<bool> done {false};
    std::size_t made = 0;
    std::thread worker ([&] {
      started = true;
      made = w.process (p, guard).size ();
      done = true;
    });
    // a failed check below must not leave the thread joinable or blocked on the guard
    struct Finish
    {
      std::thread& t;
      QMutex& m;
      bool& held;
      ~Finish ()
      {
        if (held) m.unlock ();
        if (t.joinable ()) t.join ();
      }
    } finish {worker, guard, held};
    QTRY_VERIFY (started);
    QTest::qWait (100);
    QVERIFY2 (!done, "the writer wrote while another thread held the guard");
    guard.unlock ();
    held = false;
    QTRY_VERIFY_WITH_TIMEOUT (done, 10000);
    worker.join ();
    QVERIFY (made > 0);
    QVERIFY2 (guard.tryLock (), "the guard was not released");
    guard.unlock ();
  }

  Q_SLOT void nothing_is_written_before_the_first_boundary ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    IqReceiveWriter w;
    Stream s {1e18, 1e18};
    s.feed (p, 0, rate * 8ull);                // UTC +0..+8 s: before the +10 s boundary
    QVERIFY (w.process (p).empty ());
  }

  Q_SLOT void output_level_is_steady_whatever_the_input_scale ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    IqReceiveWriter w;
    Stream s {1e18, 1e18};
    std::vector<ReceiveAudio> blocks;
    for (std::uint64_t k = 0; k < rate * 42ull; k += rate)
      {
        s.feed (p, k, rate);
        auto b = w.process (p);
        blocks.insert (blocks.end (), b.begin (), b.end ());
      }
    auto const periods = assemble (blocks);
    QVERIFY (!periods.empty ());
    auto const& f = periods[0].frames;
    double sum = 0.0;
    for (std::size_t i = 24000; i < f.size (); ++i) sum += static_cast<double> (f[i]) * f[i];
    double const rms = std::sqrt (sum / static_cast<double> (f.size () - 24000));
    QVERIFY2 (std::abs (rms - 3000.0) < 450.0, qPrintable (QString::number (rms)));
  }

  Q_SLOT void our_own_transmission_leaves_the_level_as_it_was ()
  {
    // level of the noise in the last second, after 12 s with a signal 60 dB above it in between
    auto level = [] (bool transmission, bool held) {
      IqReceivePipeline p;
      p.setDialHz (dial0);
      IqReceiveWriter w;
      w.setPeriod (15.0);
      Stream s {boundary + 2.0, transmission ? boundary + 14.0 : boundary + 2.0};
      std::vector<ReceiveAudio> blocks;
      for (int second = 0; second < 39; ++second)
        {
          s.feed (p, static_cast<std::uint64_t> (second) * rate, rate);
          w.setLevelHeld (held && second >= 12 && second < 26);
          for (auto& b : w.process (p)) blocks.push_back (std::move (b));
        }
      auto const frames = assemble (blocks).back ().frames;
      double sum = 0.0;
      for (auto i = frames.size () - 12000; i < frames.size (); ++i) sum += double (frames[i]) * frames[i];
      return std::sqrt (sum / 12000.0);
    };
    double const quiet = level (false, false);
    QVERIFY (quiet > 1000.0);
    QVERIFY2 (std::abs (level (true, true) / quiet - 1.0) < 0.1, "the transmission changed the level");
    QVERIFY (level (true, false) < 0.1 * quiet);     // what the hold prevents
  }

  Q_SLOT void reset_skips_to_the_next_boundary ()
  {
    IqReceivePipeline p;
    p.setDialHz (dial0);
    IqReceiveWriter w;
    Stream s {1e18, 1e18};
    for (std::uint64_t k = 0; k < rate * 20ull; k += rate)
      {
        s.feed (p, k, rate);
        w.process (p);
      }
    w.reset ();                                 // UTC +20 s, inside the +10..+25 s period
    std::size_t after = 0;
    for (std::uint64_t k = rate * 20ull; k < rate * 24ull; k += rate)
      {
        s.feed (p, k, rate);
        after += w.process (p).size ();
      }
    QCOMPARE (after, std::size_t {0});          // +24 s is still before +25 s
    std::vector<ReceiveAudio> blocks;
    for (std::uint64_t k = rate * 24ull; k < rate * 32ull; k += rate)
      {
        s.feed (p, k, rate);
        auto b = w.process (p);
        blocks.insert (blocks.end (), b.begin (), b.end ());
      }
    QVERIFY (!blocks.empty ());
    QCOMPARE (blocks.front ()->start, 0);
  }
};

QTEST_GUILESS_MAIN (TestIqReceiveWriter)

#include "test_iq_receive_writer.moc"
