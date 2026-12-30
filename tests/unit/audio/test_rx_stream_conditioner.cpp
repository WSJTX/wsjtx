#include <QtTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Audio/AudioStreamDescriptor.hpp"
#include "Audio/RxStreamConditioner.hpp"

extern "C" {
  void fil4_state_ (qint16 *, qint32 *, qint16 *, qint32 *, float *);
}

namespace
{
  AudioStreamDescriptor makeDescriptor (int sampleRateHz, bool captureAnchored = false,
                                        qint64 captureAnchorUtcMs = 90000)
  {
    AudioStreamDescriptor desc;
    desc.sample_rate_hz = sampleRateHz;
    desc.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
    desc.sample_size_bits = 16;
    desc.byte_order = AudioStreamDescriptor::ByteOrder::LittleEndian;
    desc.channel_count = 1;
    desc.channel_layout = AudioStreamDescriptor::ChannelLayout::Mono;
    desc.clock_domain = captureAnchored
      ? AudioStreamDescriptor::ClockDomain::SystemClock
      : AudioStreamDescriptor::ClockDomain::DeviceClock;
    desc.timing_evidence = captureAnchored
      ? AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored
      : AudioStreamDescriptor::TimingEvidence::PositionCountable;
    desc.capture_anchor_utc_ms = captureAnchored ? captureAnchorUtcMs : 0;
    return desc;
  }

  AudioInputBlockTiming makeArrivalTiming (qint64 elapsedNs, bool drained = true)
  {
    AudioInputBlockTiming timing;
    timing.sourcePositionValid = true;
    timing.arrivalUtcMs = 90000 + elapsedNs / 1000000;
    timing.arrivalMonotonicNs = 1000000000LL + elapsedNs;
    timing.locallyDrained = drained;
    return timing;
  }

  struct RecordingSink final : RxStreamSink
  {
    struct SessionRecord
    {
      quint32 receiverId {0};
      quint64 sessionId {0};
      quint64 contextToken {0};
      RxTimingAnchor anchor;
      std::vector<qint16> samples;
      std::vector<RxGapEvent> gaps;
      bool ended {false};
      qint64 endSample {0};
      RxStreamReason endReason {RxStreamReason::Started};
    };

    std::vector<SessionRecord> sessions;
    std::vector<RxDiscontinuityEvent> discontinuities;
    std::vector<QString> statusMessages;
    std::vector<AudioInputTimingStatistics> statsUpdates;
    std::vector<qint16> flattenedSamples;

    void onSessionBegin (RxSessionBegin const& begin) override
    {
      SessionRecord record;
      record.receiverId = begin.receiverId;
      record.sessionId = begin.sessionId;
      record.contextToken = begin.contextToken;
      record.anchor = begin.anchor;
      sessions.push_back (std::move (record));
    }

    void onSamples (RxSamplesView const& view) override
    {
      if (!sessions.empty () && sessions.back ().sessionId == view.sessionId)
        {
          sessions.back ().samples.insert (sessions.back ().samples.end (),
                                           view.samples, view.samples + view.count);
        }
      flattenedSamples.insert (flattenedSamples.end (),
                               view.samples, view.samples + view.count);
    }

    void onGap (RxGapEvent const& gap) override
    {
      if (!sessions.empty () && sessions.back ().sessionId == gap.sessionId)
        sessions.back ().gaps.push_back (gap);
    }

    void onDiscontinuity (RxDiscontinuityEvent const& disc) override
    {
      discontinuities.push_back (disc);
    }

    void onSessionEnd (RxSessionEnd const& end) override
    {
      if (!sessions.empty () && sessions.back ().sessionId == end.sessionId)
        {
          sessions.back ().ended = true;
          sessions.back ().endSample = end.endSample;
          sessions.back ().endReason = end.reason;
        }
    }

    void onTimingStatus (QString const& msg) override
    {
      statusMessages.push_back (msg);
    }

    void onTimingStatistics (AudioInputTimingStatistics const& stats) override
    {
      statsUpdates.push_back (stats);
    }
  };
}

class TestRxStreamConditioner : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void channel_deinterleaving_selects_expected_channels ()
  {
    // Interleaved stereo pairs: Left = +(i + 1), Right = -(i + 1).
    constexpr int frames = 16;
    std::vector<qint16> stereo (frames * 2);
    for (int i = 0; i < frames; ++i)
      {
        stereo[2 * i] = qint16 (i + 1);
        stereo[2 * i + 1] = qint16 (-(i + 1));
      }

    auto run = [&] (AudioDevice::Channel ch, std::vector<qint16>& out) {
      RxStreamConditioner cond {12000, 1, 7};
      RecordingSink sink;
      cond.setBlockSize (frames, false, false, sink);
      cond.setStreamDescriptor (makeDescriptor (12000, true, 90000), false, sink);
      auto const bytes = qint64 (stereo.size () * sizeof (qint16));
      auto const written = cond.processUnpositionedBlock (
        reinterpret_cast<char const *> (stereo.data ()), bytes, ch, 90000, false, sink);
      QCOMPARE (written, bytes);
      out = std::move (sink.flattenedSamples);
    };

    std::vector<qint16> left, right, both;
    run (AudioDevice::Left, left);
    run (AudioDevice::Right, right);
    run (AudioDevice::Both, both);
    QCOMPARE (left.size (), std::size_t {frames});
    QCOMPARE (right.size (), std::size_t {frames});
    QCOMPARE (both.size (), std::size_t {frames});
    for (int i = 0; i < frames; ++i)
      {
        QCOMPARE (left[i], qint16 (i + 1));
        QCOMPARE (right[i], qint16 (-(i + 1)));
        QCOMPARE (both[i], qint16 (i + 1));
      }
  }

  void downsampling_is_invariant_across_unaligned_chunk_splits ()
  {
    constexpr int totalIn = 1024;
    std::vector<qint16> input (totalIn);
    for (int i = 0; i < totalIn; ++i)
      input[i] = qint16 (std::lround (14000.0 * std::sin (2.0 * std::acos (-1.0) * 1234.0 * i / 48000.0)));

    std::vector<qint16> expected (totalIn / 4);
    std::array<float, 49> refState {};
    qint32 n1 = totalIn, n2 = totalIn / 4;
    fil4_state_ (input.data (), &n1, expected.data (), &n2, refState.data ());

    RxStreamConditioner cond {48000, 4, 1};
    RecordingSink sink;
    cond.setBlockSize (64, false, false, sink);
    cond.setStreamDescriptor (makeDescriptor (48000, false), false, sink);

    // Deliberately feed non-multiple-of-4 chunk sizes (1, 3, 5, 7, 11, 13...)
    // to prove residual 0..3 sample carryover and FIR state continuity.
    AudioInputBlockTiming timing;
    timing.arrivalUtcMs = 90000;
    std::array<int, 7> const chunks {1, 3, 5, 7, 11, 13, 19};
    int offset = 0;
    int idx = 0;
    while (offset < totalIn)
      {
        int const n = std::min (chunks[idx++ % chunks.size ()], totalIn - offset);
        auto const bytes = qint64 (n * sizeof (qint16));
        QCOMPARE (cond.processInputBlock (
                    reinterpret_cast<char const *> (input.data () + offset),
                    bytes, AudioDevice::Mono, timing, 90000, false, sink),
                  bytes);
        offset += n;
      }

    QCOMPARE (sink.sessions.size (), std::size_t {1});
    QCOMPARE (sink.flattenedSamples, expected);
  }

  void timeline_gap_preserves_48khz_ringout_phase_and_large_o1_gaps ()
  {
    // Part A: Short 48 kHz gap with 2 residual input samples before gap and
    // non-multiple-of-4 gap length (73 zeros) + post-gap audio must match
    // explicit concatenated zero-insertion through fil4_state_ bit-for-bit.
    constexpr int preFrames = 26;   // 6 * 4 + 2 residual
    constexpr int gapFrames = 73;   // > 52 zeros so O(1) interior gap + trailing residual runs
    constexpr int postFrames = 37;  // total = 136 = 34 * 4 exact
    std::vector<qint16> full (preFrames + gapFrames + postFrames, 0);
    for (int i = 0; i < preFrames; ++i) full[i] = qint16 (3000 + i * 50);
    for (int i = 0; i < postFrames; ++i) full[preFrames + gapFrames + i] = qint16 (-4000 + i * 70);

    std::vector<qint16> expected (full.size () / 4);
    std::array<float, 49> refState {};
    qint32 n1 = int (full.size ()), n2 = int (expected.size ());
    fil4_state_ (full.data (), &n1, expected.data (), &n2, refState.data ());

    RxStreamConditioner cond {48000, 4, 2};
    RecordingSink sink;
    cond.setBlockSize (64, false, false, sink);
    cond.setGapPolicy (RxStreamGapPolicy::PreserveTimeline);
    cond.setStreamDescriptor (makeDescriptor (48000, false), false, sink);

    AudioInputBlockTiming t1;
    t1.arrivalUtcMs = 90000;
    QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (full.data ()),
                                      preFrames * 2, AudioDevice::Mono, t1, 90000, false, sink),
              qint64 (preFrames * 2));

    AudioInputBlockTiming t2;
    t2.arrivalUtcMs = 90003;
    t2.omittedFrames = gapFrames;
    QCOMPARE (cond.processInputBlock (
                reinterpret_cast<char const *> (full.data () + preFrames + gapFrames),
                postFrames * 2, AudioDevice::Mono, t2, 90003, false, sink),
              qint64 (postFrames * 2));

    QCOMPARE (sink.sessions.size (), std::size_t {1});
    QVERIFY (!sink.sessions[0].gaps.empty ());
    // Reconstruct timeline from emitted samples + explicit O(1) gap zeros.
    std::vector<qint16> reconstructed;
    auto const& s = sink.sessions[0];
    // Pre-gap + ringout samples appear before gap.firstSample, post-gap after.
    auto const gapFirst = static_cast<std::size_t> (s.gaps[0].firstSample);
    auto const gapLen = static_cast<std::size_t> (s.gaps[0].omittedSamples12k);
    reconstructed.insert (reconstructed.end (), s.samples.begin (),
                          s.samples.begin () + gapFirst);
    reconstructed.insert (reconstructed.end (), gapLen, qint16 {0});
    reconstructed.insert (reconstructed.end (), s.samples.begin () + gapFirst,
                          s.samples.end ());
    QCOMPARE (reconstructed, expected);

    // Part B: 1,000,000-second O(1) gap at 48 kHz must finish instantaneously
    // and report the exact remaining 12 kHz gap count.
    AudioInputBlockTiming tHuge;
    tHuge.omittedFrames = quint64 {48000} * 1000000ULL;
    tHuge.arrivalUtcMs = 1000090005;
    std::array<qint16, 16> tail {};
    tail.fill (1234);
    QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (tail.data ()),
                                      qint64 (tail.size () * 2), AudioDevice::Mono,
                                      tHuge, tHuge.arrivalUtcMs, false, sink),
              qint64 (tail.size () * 2));
    QCOMPARE (sink.sessions[0].gaps.size (), std::size_t {2});
    QCOMPARE (sink.sessions[0].gaps[1].sourceOmittedFrames, tHuge.omittedFrames);
    // 64 zeros flushed FIR (=16 samples), remaining (48e9 - 64)/4 = 12e9 - 16.
    QCOMPARE (sink.sessions[0].gaps[1].omittedSamples12k,
              quint64 {12000} * 1000000ULL - 16ULL);
  }

  void same_rate_descriptor_preserves_fir_history_while_rate_change_resets ()
  {
    std::vector<qint16> input (64, 5000);
    std::vector<qint16> expectedFirst (16), expectedSecond (16);
    std::array<float, 49> refFilter {};
    qint32 inFrames = 64, outFrames = 16;
    fil4_state_ (input.data (), &inFrames, expectedFirst.data (), &outFrames, refFilter.data ());
    fil4_state_ (input.data (), &inFrames, expectedSecond.data (), &outFrames, refFilter.data ());

    RxStreamConditioner cond {12000, 1, 3};
    RecordingSink sink;
    cond.setBlockSize (16, false, false, sink);
    auto desc48 = makeDescriptor (48000, true, 90000);
    cond.setStreamDescriptor (desc48, false, sink);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (input.data ()),
                                             128, AudioDevice::Mono, 90000, false, sink),
              qint64 {128});
    QCOMPARE (sink.flattenedSamples, expectedFirst);

    // Same rate 48000 must preserve FIR history.
    sink.flattenedSamples.clear ();
    cond.setStreamDescriptor (desc48, false, sink);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (input.data ()),
                                             128, AudioDevice::Mono, 90001, false, sink),
              qint64 {128});
    QCOMPARE (sink.flattenedSamples, expectedSecond);

    // Rate switch 48000 -> 12000 -> 48000 must reset FIR history back to expectedFirst.
    cond.setStreamDescriptor (makeDescriptor (12000, true, 90002), false, sink);
    sink.flattenedSamples.clear ();
    cond.setStreamDescriptor (desc48, false, sink);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (input.data ()),
                                             128, AudioDevice::Mono, 90003, false, sink),
              qint64 {128});
    QCOMPARE (sink.flattenedSamples, expectedFirst);

    // Unsupported rate 44100 rejects input; empty descriptor restores acceptance.
    cond.setStreamDescriptor (makeDescriptor (44100, false), false, sink);
    qint16 one = 100;
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (&one),
                                             2, AudioDevice::Mono, 90004, false, sink),
              qint64 {-1});
    cond.setStreamDescriptor ({}, false, sink);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (&one),
                                             2, AudioDevice::Mono, 90005, false, sink),
              qint64 {2});
  }

  void break_session_disciplined_gap_flushes_lookahead_and_rebases ()
  {
    RxStreamConditioner cond {12000, 1, 4};
    RecordingSink sink;
    cond.setBlockSize (240, false, false, sink);
    cond.setGapPolicy (RxStreamGapPolicy::BreakSession);
    cond.setContextToken (7, false, sink);
    cond.setStreamDescriptor (makeDescriptor (12000, false), false, sink);

    std::array<qint16, 240> samples;
    samples.fill (1234);
    for (int i = 0; i < 120; ++i)
      {
        auto const completion = i == 0 ? 50000000LL : i == 1 ? 51000000LL : (i + 1) * 20000000LL;
        auto timing = makeArrivalTiming (completion, i != 1);
        QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                          480, AudioDevice::Mono, timing, timing.arrivalUtcMs,
                                          false, sink),
                  qint64 {480});
      }
    QVERIFY (cond.timingStatistics ().clockCorrectionPpm > 100.0);

    samples.fill (0);
    auto timing = makeArrivalTiming (2420000000LL + std::llround (10 * 1.e9 / 12000));
    timing.omittedFrames = 10;
    QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                      480, AudioDevice::Mono, timing, timing.arrivalUtcMs,
                                      false, sink),
              qint64 {480});
    cond.finishInput (RxStreamReason::MonitorStopped, false, sink);

    QCOMPARE (sink.sessions.size (), std::size_t {2});
    QVERIFY (sink.sessions[0].ended);
    QCOMPARE (sink.sessions[0].endReason, RxStreamReason::Overrun);
    QVERIFY (sink.sessions[0].samples.size () >= 28790 && sink.sessions[0].samples.size () <= 28800);
    QVERIFY (sink.sessions[0].samples.back () != 0);
    QVERIFY (sink.sessions[1].ended);
    QCOMPARE (sink.sessions[1].endReason, RxStreamReason::MonitorStopped);
    QVERIFY (std::all_of (sink.sessions[1].samples.begin (), sink.sessions[1].samples.end (),
                          [] (qint16 s) { return s == 0; }));
    QCOMPARE (cond.timingStatistics ().discontinuities, quint64 {0});
    QCOMPARE (cond.timingStatistics ().countedOmittedFrames, quint64 {10});
  }

  void quarantine_policies_immediate_vs_utc_boundary_and_blocked_fallthrough ()
  {
    std::array<qint16, 64> samples;
    samples.fill (4321);

    // Immediate recovery resumes mid-period on first locally-drained clean block.
    {
      RxStreamConditioner cond {12000, 1, 5};
      RecordingSink sink;
      cond.setBlockSize (64, false, false, sink);
      cond.setRecoveryPolicy ({RxStreamRecoveryPolicy::Mode::Immediate, 0}, false, false, sink);
      cond.setStreamDescriptor (makeDescriptor (12000, false), false, sink);

      AudioInputBlockTiming t;
      t.arrivalUtcMs = 90000;
      t.locallyDrained = true;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      // Unplaceable while inputBlocked == true MUST still quarantine.
      t.arrivalUtcMs = 93000;
      t.unplaceable = true;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, true, sink),
                qint64 {128});
      QVERIFY (cond.quarantined ());

      // Not locally drained stays quarantined.
      t.unplaceable = false;
      t.locallyDrained = false;
      t.arrivalUtcMs = 94000;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      QVERIFY (cond.quarantined ());

      // Clean locally-drained mid-period block resumes immediately.
      t.locallyDrained = true;
      t.arrivalUtcMs = 94200;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      QVERIFY (!cond.quarantined ());
      QCOMPARE (sink.sessions.size (), std::size_t {2});
      QCOMPARE (sink.sessions[1].anchor.utcMs, qint64 {94200});
      QVERIFY (sink.sessions[1].anchor.estimatedTiming);
      QCOMPARE (cond.timingStatistics ().estimatedRecoveries, quint64 {1});
    }

    // UtcBoundary policy holds quarantine until a clean drained boundary block.
    {
      RxStreamConditioner cond {12000, 1, 6};
      RecordingSink sink;
      cond.setBlockSize (64, false, false, sink);
      cond.setRecoveryPolicy ({RxStreamRecoveryPolicy::Mode::UtcBoundary, 15000}, false, false, sink);
      cond.setStreamDescriptor (makeDescriptor (12000, false), false, sink);

      AudioInputBlockTiming t;
      t.arrivalUtcMs = 90000;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      t.arrivalUtcMs = 94000;
      t.unplaceable = true;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      QVERIFY (cond.quarantined ());

      // Arm boundary at 105000.
      t.unplaceable = false;
      t.locallyDrained = true;
      t.arrivalUtcMs = 95000;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      QVERIFY (cond.quarantined ());

      // Not drained at boundary stays quarantined.
      t.locallyDrained = false;
      t.arrivalUtcMs = 105000;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      QVERIFY (cond.quarantined ());

      // Drained at boundary recovers.
      t.locallyDrained = true;
      QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                        128, AudioDevice::Mono, t, t.arrivalUtcMs, false, sink),
                qint64 {128});
      QVERIFY (!cond.quarantined ());
      QCOMPARE (sink.sessions.size (), std::size_t {2});
      QCOMPARE (sink.sessions[1].anchor.utcMs, qint64 {105000});
    }
  }

  void multi_receiver_instances_remain_completely_isolated ()
  {
    RxStreamConditioner rxA {48000, 4, 101};
    RxStreamConditioner rxB {12000, 1, 202};
    RecordingSink sinkA, sinkB;
    rxA.setBlockSize (16, false, false, sinkA);
    rxB.setBlockSize (16, false, false, sinkB);
    rxA.setStreamDescriptor (makeDescriptor (48000, true, 90000), false, sinkA);
    rxB.setStreamDescriptor (makeDescriptor (12000, true, 90000), false, sinkB);

    std::vector<qint16> inA (64, 2000);
    std::vector<qint16> inB (16, -3000);
    std::vector<qint16> expA (16);
    std::array<float, 49> refA {};
    qint32 n1 = 64, n2 = 16;
    fil4_state_ (inA.data (), &n1, expA.data (), &n2, refA.data ());

    // Interleave writes between the two conditioners.
    QCOMPARE (rxA.processUnpositionedBlock (reinterpret_cast<char const *> (inA.data ()),
                                            64, AudioDevice::Mono, 90000, false, sinkA),
              qint64 {64});
    QCOMPARE (rxB.processUnpositionedBlock (reinterpret_cast<char const *> (inB.data ()),
                                            32, AudioDevice::Mono, 90000, false, sinkB),
              qint64 {32});
    QCOMPARE (rxA.processUnpositionedBlock (reinterpret_cast<char const *> (inA.data () + 32),
                                            64, AudioDevice::Mono, 90000, false, sinkA),
              qint64 {64});

    QCOMPARE (sinkA.sessions.size (), std::size_t {1});
    QCOMPARE (sinkB.sessions.size (), std::size_t {1});
    QCOMPARE (sinkA.sessions[0].receiverId, quint32 {101});
    QCOMPARE (sinkB.sessions[0].receiverId, quint32 {202});
    QVERIFY (sinkA.sessions[0].sessionId != sinkB.sessions[0].sessionId);
    QCOMPARE (sinkA.flattenedSamples, expA);
    QCOMPARE (sinkB.flattenedSamples, inB);
  }

  void catchup_hold_recovers_and_rejects_packet_cap ()
  {
    RxStreamConditioner cond {12000, 1, 8};
    RecordingSink sink;
    cond.setBlockSize (240, false, false, sink);
    cond.setStreamDescriptor (makeDescriptor (12000, false), false, sink);

    std::array<qint16, 240> samples;
    samples.fill (1000);
    auto write = [&] (qint64 elapsedNs, bool drained, qint16 value, int frames = 240) {
      samples.fill (value);
      auto timing = makeArrivalTiming (elapsedNs, drained);
      return cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                     frames * 2, AudioDevice::Mono, timing,
                                     timing.arrivalUtcMs, false, sink);
    };

    QCOMPARE (write (20000000LL, true, 1001), qint64 {480});
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {240});

    // 320 ms stall enters catch-up without publishing held samples yet.
    QCOMPARE (write (340000000LL, true, 2001), qint64 {480});
    QVERIFY (cond.hasPendingCatchup ());
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {240});
    for (int i = 2; i < 16; ++i)
      QCOMPARE (write (340000000LL, false, qint16 (2000 + i)), qint64 {480});
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {240});

    // Drained final backlog block catches up and releases all held samples in order.
    QCOMPARE (write (340000000LL, true, 2016), qint64 {480});
    QVERIFY (!cond.hasPendingCatchup ());
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {17 * 240});
    QCOMPARE (cond.timingStatistics ().catchupRecoveries, quint64 {1});
    QCOMPARE (cond.timingStatistics ().discontinuities, quint64 {0});

    // Overflowing the 1,024-block catch-up holding cap rejects and quarantines.
    QCOMPARE (write (10000000000LL, true, 3000), qint64 {480});
    for (int i = 0; i < 1024; ++i)
      QCOMPARE (write (10000000000LL, false, 3001, 1), qint64 {2});
    QVERIFY (cond.quarantined ());
    QCOMPARE (cond.timingStatistics ().catchupRejected, quint64 {1});
    QCOMPARE (cond.timingStatistics ().discontinuities, quint64 {1});
    QCOMPARE (cond.timingStatistics ().catchupLastReason,
              QStringLiteral ("holding capacity exhausted"));
  }

  void capture_anchor_advances_while_input_blocked ()
  {
    RxStreamConditioner cond {12000, 1, 9};
    RecordingSink sink;
    cond.setBlockSize (1200, false, false, sink);
    cond.setStreamDescriptor (makeDescriptor (12000, true, 100500), false, sink);

    std::vector<qint16> accepted (1200, 10);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (accepted.data ()),
                                             2400, AudioDevice::Mono, 0, false, sink),
              qint64 {2400});
    QCOMPARE (cond.peekUnpositionedTimestamp (0), qint64 {100600});

    std::vector<qint16> blocked (7200, 20);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (blocked.data ()),
                                             14400, AudioDevice::Mono, 0, true, sink),
              qint64 {14400});
    QCOMPARE (cond.peekUnpositionedTimestamp (0), qint64 {101200});
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {1200});
  }

  void flush_aligned_and_padded_respect_bounds ()
  {
    RxStreamConditioner cond {48000, 4, 10};
    RecordingSink sink;
    cond.setBlockSize (64, false, false, sink);
    cond.setStreamDescriptor (makeDescriptor (48000, true, 90000), false, sink);

    // Buffer 103 input frames (= 25 complete 4-sample groups + 3 residual).
    std::vector<qint16> partial (103, 1234);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (partial.data ()),
                                             206, AudioDevice::Mono, 90000, false, sink),
              qint64 {206});
    QVERIFY (sink.flattenedSamples.empty ());

    // flushAligned must emit only the 25 aligned downsampled frames without padding.
    cond.flushAligned (false, 90000, sink);
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {25});

    // Legacy flushPaddedUpTo caps output at maxOutputFrames (16 <= 25 buffered).
    sink.flattenedSamples.clear ();
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (partial.data ()),
                                             206, AudioDevice::Mono, 90001, false, sink),
              qint64 {206});
    cond.flushPaddedUpTo (16, 90001, sink);
    QCOMPARE (sink.flattenedSamples.size (), std::size_t {16});
    QCOMPARE (sink.sessions.size (), std::size_t {2});
    QVERIFY (sink.sessions[0].ended);
    QVERIFY (sink.sessions[1].ended);
  }

  void set_block_size_mid_stream_preserves_buffered_audio_at_12khz_and_48khz ()
  {
    // Native 12 kHz: partial block buffered under FT8 block size (3456) must be
    // emitted before shrinking to MSK144-15 block size (512).
    {
      RxStreamConditioner cond {12000, 1, 11};
      RecordingSink sink;
      cond.setBlockSize (3456, false, false, sink);
      cond.setStreamDescriptor (makeDescriptor (12000, true, 90000), false, sink);

      std::vector<qint16> part1 (1000);
      std::vector<qint16> part2 (512);
      for (std::size_t i = 0; i < part1.size (); ++i) part1[i] = static_cast<qint16> (i + 1);
      for (std::size_t i = 0; i < part2.size (); ++i) part2[i] = static_cast<qint16> (1001 + i);

      QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (part1.data ()),
                                               qint64 (part1.size () * 2), AudioDevice::Mono,
                                               90000, false, sink),
                qint64 (part1.size () * 2));
      QVERIFY (sink.flattenedSamples.empty ());

      cond.setBlockSize (512, false, false, sink);
      QCOMPARE (sink.flattenedSamples, part1);
      QCOMPARE (sink.sessions.size (), std::size_t {1});
      QVERIFY (!sink.sessions[0].ended);

      QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (part2.data ()),
                                               qint64 (part2.size () * 2), AudioDevice::Mono,
                                               90083, false, sink),
                qint64 (part2.size () * 2));
      QCOMPARE (sink.flattenedSamples.size (), std::size_t {1512});
      QCOMPARE (sink.flattenedSamples[999], qint16 {1000});
      QCOMPARE (sink.flattenedSamples[1000], qint16 {1001});
      QCOMPARE (sink.flattenedSamples[1511], qint16 {1512});
    }

    // 48 kHz: partial block with non-multiple-of-4 length must preserve both
    // complete groups and the 0..3 residual samples across setBlockSize.
    {
      constexpr int part1In = 103; // 25 * 4 + 3 residual
      constexpr int part2In = 2045; // 3 + 2045 = 2048 = 512 * 4 exact
      std::vector<qint16> full (part1In + part2In);
      for (std::size_t i = 0; i < full.size (); ++i)
        full[i] = qint16 (std::lround (12000.0 * std::sin (2.0 * std::acos (-1.0) * 900.0 * i / 48000.0)));

      std::vector<qint16> expected (full.size () / 4);
      std::array<float, 49> refState {};
      qint32 n1 = int (full.size ()), n2 = int (expected.size ());
      fil4_state_ (full.data (), &n1, expected.data (), &n2, refState.data ());

      RxStreamConditioner cond {48000, 4, 12};
      RecordingSink sink;
      cond.setBlockSize (3456, false, false, sink);
      cond.setStreamDescriptor (makeDescriptor (48000, true, 90000), false, sink);

      QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (full.data ()),
                                               part1In * 2, AudioDevice::Mono, 90000, false, sink),
                qint64 {part1In * 2});
      cond.setBlockSize (512, false, false, sink);
      QCOMPARE (sink.flattenedSamples.size (), std::size_t {25});

      QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (full.data () + part1In),
                                               part2In * 2, AudioDevice::Mono, 90002, false, sink),
                qint64 {part2In * 2});
      QCOMPARE (sink.flattenedSamples, expected);
      QCOMPARE (sink.sessions.size (), std::size_t {1});
      QVERIFY (!sink.sessions[0].ended);
    }
  }

  void unpositioned_discard_and_replay_block_reanchor_session ()
  {
    RxStreamConditioner cond {12000, 1, 13};
    RecordingSink sink;
    cond.setBlockSize (64, false, false, sink);
    cond.setStreamDescriptor (makeDescriptor (12000, true, 90000), false, sink);

    std::vector<qint16> full (64, 100);
    std::vector<qint16> partial (24, 200);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (full.data ()),
                                             128, AudioDevice::Mono, 0, false, sink),
              qint64 {128});
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (partial.data ()),
                                             48, AudioDevice::Mono, 0, false, sink),
              qint64 {48});
    // Discarding buffered partial input ends the active unpositioned session.
    cond.discardPartialBuffer (sink, RxStreamReason::SourceChanged);
    QCOMPARE (sink.sessions.size (), std::size_t {1});
    QVERIFY (sink.sessions[0].ended);
    QCOMPARE (sink.sessions[0].endSample, qint64 {64});

    // Next block opens a fresh session anchored after the 88 consumed frames (~7 ms).
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (full.data ()),
                                             128, AudioDevice::Mono, 0, false, sink),
              qint64 {128});
    QCOMPARE (sink.sessions.size (), std::size_t {2});
    QCOMPARE (sink.sessions[1].anchor.utcMs, qint64 {90007});

    // Replay blocking during PreserveTimeline also ends the active unpositioned session.
    std::vector<qint16> duringReplay (1200, 300);
    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (duringReplay.data ()),
                                             2400, AudioDevice::Mono, 0, true, sink),
              qint64 {2400});
    QVERIFY (sink.sessions[1].ended);
    QCOMPARE (sink.sessions[1].endReason, RxStreamReason::Replay);

    QCOMPARE (cond.processUnpositionedBlock (reinterpret_cast<char const *> (full.data ()),
                                             128, AudioDevice::Mono, 0, false, sink),
              qint64 {128});
    QCOMPARE (sink.sessions.size (), std::size_t {3});
    QCOMPARE (sink.sessions[2].anchor.utcMs, qint64 {90112});
  }

  void positioned_reset_during_sink_callback_aborts_remaining_emissions ()
  {
    RxStreamConditioner cond {12000, 1, 14};
    struct AbortingSink final : RxStreamSink
    {
      RxStreamConditioner& owner;
      int sampleCalls {0};
      explicit AbortingSink (RxStreamConditioner& c) : owner {c} {}
      void onSamples (RxSamplesView const&) override
      {
        ++sampleCalls;
        owner.resetPositionedState ();
      }
    } sink {cond};

    cond.setBlockSize (64, false, false, sink);
    cond.setStreamDescriptor (makeDescriptor (12000, false), false, sink);

    std::vector<qint16> samples (256, 777);
    AudioInputBlockTiming t;
    t.arrivalUtcMs = 90000;
    QCOMPARE (cond.processInputBlock (reinterpret_cast<char const *> (samples.data ()),
                                      qint64 (samples.size () * 2), AudioDevice::Mono,
                                      t, 90000, false, sink),
              qint64 (samples.size () * 2));
    QCOMPARE (sink.sampleCalls, 1);
    QVERIFY (!cond.positionedStarted ());
    QVERIFY (!cond.sessionActive ());
  }
};

QTEST_GUILESS_MAIN (TestRxStreamConditioner)
#include "test_rx_stream_conditioner.moc"
