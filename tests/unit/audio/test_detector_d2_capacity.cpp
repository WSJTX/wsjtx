#include <QtTest>
#include <QVector>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "Audio/AudioDevice.hpp"
#include "Audio/AudioStreamDescriptor.hpp"
#include "DecDataMutex.hpp"
#include "Detector/Detector.hpp"
#include "ReceiveAudio.hpp"
#include "commons.h"

namespace
{
  // Keep overflow writes in the same period so rollover cannot reset the producer.
  constexpr int capacityPeriodSeconds = NTMAX + 1;
  constexpr qint64 captureAnchorMs = capacityPeriodSeconds * 1000;
  constexpr qint64 d2Capacity = NTMAX * RX_SAMPLE_RATE;
  static_assert (d2Capacity == static_cast<qint64> (sizeof (dec_data_t::d2)
                                                    / sizeof (dec_data_t::d2[0])),
                 "d2 capacity must match dec_data_t::d2");

  struct Fil4Probe
  {
    qint16 * d2Base = nullptr;
    qint64 callCount = 0;
    qint64 invalidAlignmentCalls = 0;
    qint64 outOfBoundsCalls = 0;
    qint64 maxEndOffset = 0;
    qint64 lastOffset = -1;
    qint32 lastInputFrames = 0;
    qint32 lastOutputFrames = 0;
    bool trackD2Base = true;

    void reset (bool trackBase = true)
    {
      d2Base = nullptr;
      callCount = 0;
      invalidAlignmentCalls = 0;
      outOfBoundsCalls = 0;
      maxEndOffset = 0;
      lastOffset = -1;
      lastInputFrames = 0;
      lastOutputFrames = 0;
      trackD2Base = trackBase;
    }
  };

  Fil4Probe g_fil4Probe;

  AudioStreamDescriptor makeDescriptor (int sampleRateHz)
  {
    AudioStreamDescriptor desc;
    desc.sample_rate_hz = sampleRateHz;
    desc.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
    desc.sample_size_bits = 16;
    desc.byte_order = AudioStreamDescriptor::ByteOrder::LittleEndian;
    desc.channel_count = 1;
    desc.channel_layout = AudioStreamDescriptor::ChannelLayout::Mono;
    desc.clock_domain = AudioStreamDescriptor::ClockDomain::SystemClock;
    desc.timing_evidence = AudioStreamDescriptor::TimingEvidence::CaptureTimeAnchored;
    desc.capture_anchor_utc_ms = captureAnchorMs;
    return desc;
  }

  bool writeRepeatedSamples (Detector& detector, qint64 totalFrames, short value,
                             qint64 chunkFrames = 65536)
  {
    auto const count = static_cast<std::size_t> (std::min (totalFrames, chunkFrames));
    std::vector<short> buffer (count, value);
    qint64 remaining = totalFrames;
    while (remaining > 0)
      {
        auto const frames = std::min<qint64> (remaining, static_cast<qint64> (buffer.size ()));
        auto const bytes = frames * static_cast<qint64> (sizeof (short));
        if (detector.write (reinterpret_cast<char const *> (buffer.data ()), bytes) != bytes)
          return false;
        remaining -= frames;
      }
    return true;
  }
}

extern "C" void fil4_state_ (qint16 * id1, qint32 * n1, qint16 * id2, qint32 * n2, float *)
{
  ++g_fil4Probe.callCount;
  auto const inputFrames = *n1;
  if (inputFrames < 0 || (inputFrames % 4) != 0)
    {
      ++g_fil4Probe.invalidAlignmentCalls;
      *n2 = 0;
      return;
    }
  auto const outputFrames = inputFrames / 4;
  *n2 = outputFrames;
  g_fil4Probe.lastInputFrames = inputFrames;
  g_fil4Probe.lastOutputFrames = outputFrames;

  if (g_fil4Probe.trackD2Base)
    {
      if (!g_fil4Probe.d2Base)
        g_fil4Probe.d2Base = id2;
      auto const offset = static_cast<qint64> (id2 - g_fil4Probe.d2Base);
      g_fil4Probe.lastOffset = offset;
      auto const endOffset = offset + outputFrames;
      if (endOffset > g_fil4Probe.maxEndOffset)
        g_fil4Probe.maxEndOffset = endOffset;
      if (offset < 0 || endOffset > d2Capacity)
        {
          ++g_fil4Probe.outOfBoundsCalls;
          // Clamp actual writes to valid d2 bounds so baseline reproduction
          // fails via probe assertions instead of corrupting adjacent fields.
          auto const safeStart = std::max<qint64> (0, offset);
          auto const safeEnd = std::min<qint64> (d2Capacity, endOffset);
          for (qint64 pos = safeStart; pos < safeEnd; ++pos)
            {
              auto const i = pos - offset;
              id2[i] = id1[4 * i];
            }
          return;
        }
    }

  for (qint32 i = 0; i < outputFrames; ++i)
    id2[i] = id1[4 * i];
}

class TestDetectorD2Capacity : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init ()
  {
    set_dec_data_input_blocked (false);
    g_fil4Probe.reset ();
  }

  void processBufferedFrames_respects_frameLimit ()
  {
    constexpr unsigned blockSize = 3584;
    Detector detector {48000, 15.0, 4};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (48000));

    auto received = std::make_unique<dec_data_t> ();
    ReceiveAudioConsumer consumer;
    int emptyBlocks = 0;
    qint64 maxEnd = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (audio->samples.empty ()) ++emptyBlocks;
      QVERIFY (consumer.accept (audio, *received));
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
    });

    // One full block plus 100 buffered downsampled frames (400 input frames).
    QVERIFY (writeRepeatedSamples (detector, static_cast<qint64> (blockSize) * 4, 1111));
    QVERIFY (writeRepeatedSamples (detector, 100 * 4, 2222));
    QCOMPARE (maxEnd, static_cast<qint64> (blockSize));

    // Flush with only 16 frames of room below frameLimit; fil4_state_ must not
    // write a full 3584-frame block past frameLimit.
    constexpr qint64 frameLimit = blockSize + 16;
    detector.flushBufferedFrames (frameLimit);

    QCOMPARE (g_fil4Probe.invalidAlignmentCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.outOfBoundsCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.lastOffset, static_cast<qint64> (blockSize));
    QCOMPARE (g_fil4Probe.lastOutputFrames, qint32 {16});
    QCOMPARE (g_fil4Probe.maxEndOffset, frameLimit);
    QCOMPARE (emptyBlocks, 0);
    QCOMPARE (maxEnd, frameLimit);
    QCOMPARE (received->params.kin, static_cast<int> (frameLimit));
    QCOMPARE (received->d2[blockSize - 1], short {1111});
    QCOMPARE (received->d2[blockSize], short {2222});
    QCOMPARE (received->d2[frameLimit - 1], short {2222});
  }

  void processBufferedFrames_clamps_at_d2_capacity ()
  {
    constexpr unsigned blockSize = 3584;
    // 21,600,000 = 6026 * 3584 + 2816.
    constexpr qint64 fullBlocks = d2Capacity / blockSize;
    constexpr qint64 fullFrames = fullBlocks * blockSize;
    constexpr qint64 tailFrames = d2Capacity - fullFrames;
    static_assert (tailFrames == 2816, "expected non-zero tail at 3584-frame block size");

    Detector detector {48000, capacityPeriodSeconds, 4};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (48000));

    int emptyBlocks = 0;
    bool contiguous = true;
    qint64 expectedStart = 0;
    qint64 maxEnd = 0;
    ReceiveAudio lastBlock;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (audio->samples.empty ()) ++emptyBlocks;
      if (audio->start != expectedStart) contiguous = false;
      expectedStart = audio->end ();
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
      lastBlock = std::move (audio);
    });

    QVERIFY (writeRepeatedSamples (detector, fullFrames * 4, 1001, blockSize * 4 * 32));
    QCOMPARE (maxEnd, fullFrames);
    QVERIFY (writeRepeatedSamples (detector, tailFrames * 4, 2002, tailFrames * 4));
    QCOMPARE (maxEnd, fullFrames);

    // Oversized frameLimit must still clamp at d2Capacity without overflowing.
    detector.flushBufferedFrames (d2Capacity + 5000);

    QCOMPARE (g_fil4Probe.invalidAlignmentCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.outOfBoundsCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.maxEndOffset, d2Capacity);
    QCOMPARE (g_fil4Probe.lastOffset, fullFrames);
    QCOMPARE (g_fil4Probe.lastOutputFrames, static_cast<qint32> (tailFrames));
    QCOMPARE (emptyBlocks, 0);
    QVERIFY (contiguous);
    QCOMPARE (maxEnd, d2Capacity);
    QVERIFY (lastBlock);
    QCOMPARE (static_cast<qint64> (lastBlock->samples.size ()), tailFrames);
    QCOMPARE (lastBlock->samples.front (), short {2002});
    QCOMPARE (lastBlock->samples.back (), short {2002});

    // Repeated flush after reaching capacity is a no-op.
    auto const callsBefore = g_fil4Probe.callCount;
    detector.flushBufferedFrames (d2Capacity + 5000);
    QCOMPARE (g_fil4Probe.callCount, callsBefore);
    QCOMPARE (emptyBlocks, 0);
  }

  void flushBufferedFrames_handles_non_positive_limit ()
  {
    Detector detector {48000, 15.0, 4};
    detector.setBlockSize (64);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (48000));

    int blocks = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio) { ++blocks; });

    QVERIFY (writeRepeatedSamples (detector, 40, 1234));
    detector.flushBufferedFrames (-100);
    detector.flushBufferedFrames (0);

    QCOMPARE (g_fil4Probe.callCount, qint64 {0});
    QCOMPARE (blocks, 0);
  }

  void writeData_downsampled_exact_end_and_overflow ()
  {
    constexpr unsigned blockSize = 3456;
    static_assert (d2Capacity % blockSize == 0,
                   "3456 must divide NTMAX * RX_SAMPLE_RATE evenly");

    Detector detector {48000, capacityPeriodSeconds, 4};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (48000));

    int emptyBlocks = 0;
    bool contiguous = true;
    qint64 expectedStart = 0;
    qint64 maxEnd = 0;
    ReceiveAudio lastBlock;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (audio->samples.empty ()) ++emptyBlocks;
      if (audio->start != expectedStart) contiguous = false;
      expectedStart = audio->end ();
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
      lastBlock = std::move (audio);
    });

    // Fill up to one block before d2Capacity, then cross exact end in one write.
    constexpr qint64 almostFull = d2Capacity - blockSize;
    QVERIFY (writeRepeatedSamples (detector, almostFull * 4, 3003, blockSize * 4 * 32));
    QCOMPARE (maxEnd, almostFull);

    std::vector<short> finalAndOverflow (blockSize * 4 * 2, 4004);
    std::fill (finalAndOverflow.begin () + blockSize * 4, finalAndOverflow.end (), 5005);
    auto const bytes = static_cast<qint64> (finalAndOverflow.size () * sizeof (short));
    QCOMPARE (detector.write (reinterpret_cast<char const *> (finalAndOverflow.data ()), bytes),
              bytes);

    QCOMPARE (g_fil4Probe.invalidAlignmentCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.outOfBoundsCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.maxEndOffset, d2Capacity);
    QCOMPARE (emptyBlocks, 0);
    QVERIFY (contiguous);
    QCOMPARE (maxEnd, d2Capacity);
    QVERIFY (lastBlock);
    QCOMPARE (lastBlock->start, static_cast<int> (almostFull));
    QCOMPARE (lastBlock->end (), static_cast<int> (d2Capacity));
    QCOMPARE (lastBlock->samples.front (), short {4004});
    QCOMPARE (lastBlock->samples.back (), short {4004});

    // Further overflow writes must not invoke fil4_state_ or emit empty blocks.
    auto const callsBefore = g_fil4Probe.callCount;
    QVERIFY (writeRepeatedSamples (detector, static_cast<qint64> (blockSize) * 4, 6006));
    QCOMPARE (g_fil4Probe.callCount, callsBefore);
    QCOMPARE (emptyBlocks, 0);
    QCOMPARE (maxEnd, d2Capacity);
  }

  void writeData_downsampled_partial_tail_overflow ()
  {
    constexpr unsigned blockSize = 3584;
    constexpr qint64 fullFrames = (d2Capacity / blockSize) * blockSize;
    constexpr qint64 tailFrames = d2Capacity - fullFrames;

    Detector detector {48000, capacityPeriodSeconds, 4};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (48000));

    int emptyBlocks = 0;
    bool contiguous = true;
    qint64 expectedStart = 0;
    qint64 maxEnd = 0;
    ReceiveAudio lastBlock;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (audio->samples.empty ()) ++emptyBlocks;
      if (audio->start != expectedStart) contiguous = false;
      expectedStart = audio->end ();
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
      lastBlock = std::move (audio);
    });

    QVERIFY (writeRepeatedSamples (detector, fullFrames * 4, 1234, blockSize * 4 * 32));
    QCOMPARE (maxEnd, fullFrames);

    // First write buffers the exact tail; second write pushes m_bufferPos to
    // blockSize * 4 while only tailFrames of d2 capacity remain.
    QVERIFY (writeRepeatedSamples (detector, tailFrames * 4, 2345, tailFrames * 4));
    QVERIFY (writeRepeatedSamples (detector, static_cast<qint64> (blockSize) * 4, 3456));

    QCOMPARE (g_fil4Probe.invalidAlignmentCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.outOfBoundsCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.maxEndOffset, d2Capacity);
    QCOMPARE (emptyBlocks, 0);
    QVERIFY (contiguous);
    QCOMPARE (maxEnd, d2Capacity);
    QVERIFY (lastBlock);
    QCOMPARE (lastBlock->start, static_cast<int> (fullFrames));
    QCOMPARE (lastBlock->end (), static_cast<int> (d2Capacity));
    QCOMPARE (static_cast<qint64> (lastBlock->samples.size ()), tailFrames);
    QCOMPARE (lastBlock->samples.front (), short {2345});
    QCOMPARE (lastBlock->samples.back (), short {2345});

    auto const callsBefore = g_fil4Probe.callCount;
    QVERIFY (writeRepeatedSamples (detector, static_cast<qint64> (blockSize) * 4, 4567));
    QCOMPARE (g_fil4Probe.callCount, callsBefore);
    QCOMPARE (emptyBlocks, 0);
  }

  void writeData_native_rate_exact_end_and_overflow ()
  {
    constexpr unsigned blockSize = 3456;
    constexpr qint64 almostFull = d2Capacity - blockSize;

    Detector detector {12000, capacityPeriodSeconds, 1};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (12000));

    int emptyBlocks = 0;
    bool contiguous = true;
    qint64 expectedStart = 0;
    qint64 maxEnd = 0;
    int emissions = 0;
    ReceiveAudio lastBlock;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++emissions;
      if (audio->samples.empty ()) ++emptyBlocks;
      if (audio->start != expectedStart) contiguous = false;
      expectedStart = audio->end ();
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
      lastBlock = std::move (audio);
    });

    QVERIFY (writeRepeatedSamples (detector, almostFull, 111, blockSize * 64));
    QCOMPARE (maxEnd, almostFull);

    std::vector<short> finalAndOverflow (blockSize + 1000, 222);
    std::fill (finalAndOverflow.begin () + blockSize, finalAndOverflow.end (), 333);
    auto const bytes = static_cast<qint64> (finalAndOverflow.size () * sizeof (short));
    QCOMPARE (detector.write (reinterpret_cast<char const *> (finalAndOverflow.data ()), bytes),
              bytes);

    QCOMPARE (emptyBlocks, 0);
    QVERIFY (contiguous);
    QCOMPARE (maxEnd, d2Capacity);
    QVERIFY (lastBlock);
    QCOMPARE (lastBlock->start, static_cast<int> (almostFull));
    QCOMPARE (lastBlock->end (), static_cast<int> (d2Capacity));
    QCOMPARE (lastBlock->samples.back (), short {222});

    auto const emissionsBefore = emissions;
    QVERIFY (writeRepeatedSamples (detector, blockSize * 2, 444));
    QCOMPARE (emissions, emissionsBefore);
    QCOMPARE (emptyBlocks, 0);
    QCOMPARE (maxEnd, d2Capacity);
  }

  void writeData_native_rate_partial_tail_and_flush ()
  {
    constexpr unsigned blockSize = 3584;
    constexpr qint64 fullFrames = (d2Capacity / blockSize) * blockSize;
    constexpr qint64 tailFrames = d2Capacity - fullFrames;

    Detector detector {12000, capacityPeriodSeconds, 1};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (12000));

    int emptyBlocks = 0;
    bool contiguous = true;
    qint64 expectedStart = 0;
    qint64 maxEnd = 0;
    int emissions = 0;
    ReceiveAudio lastBlock;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      ++emissions;
      if (audio->samples.empty ()) ++emptyBlocks;
      if (audio->start != expectedStart) contiguous = false;
      expectedStart = audio->end ();
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
      lastBlock = std::move (audio);
    });

    QVERIFY (writeRepeatedSamples (detector, fullFrames, 555, blockSize * 64));
    QCOMPARE (maxEnd, fullFrames);

    // Cross d2Capacity inside a single block write; extra samples are dropped.
    std::vector<short> tailAndOverflow (blockSize, 666);
    std::fill (tailAndOverflow.begin () + tailFrames, tailAndOverflow.end (), 777);
    auto const bytes = static_cast<qint64> (tailAndOverflow.size () * sizeof (short));
    QCOMPARE (detector.write (reinterpret_cast<char const *> (tailAndOverflow.data ()), bytes),
              bytes);

    auto const emissionsAfterTail = emissions;
    QCOMPARE (maxEnd, fullFrames);

    // Additional overflow writes at full capacity must not emit or corrupt tail.
    QVERIFY (writeRepeatedSamples (detector, blockSize * 2, 888));
    QCOMPARE (emissions, emissionsAfterTail);

    detector.flushBufferedFrames (d2Capacity + 1000);
    QCOMPARE (emptyBlocks, 0);
    QVERIFY (contiguous);
    QCOMPARE (maxEnd, d2Capacity);
    QVERIFY (lastBlock);
    QCOMPARE (lastBlock->start, static_cast<int> (fullFrames));
    QCOMPARE (lastBlock->end (), static_cast<int> (d2Capacity));
    QCOMPARE (static_cast<qint64> (lastBlock->samples.size ()), tailFrames);
    QCOMPARE (lastBlock->samples.front (), short {666});
    QCOMPARE (lastBlock->samples.back (), short {666});
  }

  void continuous_jtty_path_preserved_after_timed_capacity ()
  {
    g_fil4Probe.reset (false);
    Detector detector {12000, capacityPeriodSeconds, 1};
    detector.setBlockSize (256);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (12000));

    qint64 timedEnd = 0;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio audio) { timedEnd = audio->end (); });
    QVERIFY (writeRepeatedSamples (detector, d2Capacity, 900));
    QCOMPARE (timedEnd, d2Capacity);

    detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr source) { mailbox = std::move (source); });

    QVERIFY (writeRepeatedSamples (detector, 512, 901));
    QVERIFY (mailbox);
    JttyReceiveEvent event;
    qint64 receivedNative = 0;
    while (mailbox->take (event))
      {
        if (event.kind == JttyReceiveEvent::Kind::Samples)
          {
            receivedNative += static_cast<qint64> (event.samples.size ());
            QVERIFY (std::all_of (event.samples.begin (), event.samples.end (),
                                  [] (short s) { return s == 901; }));
          }
      }
    QCOMPARE (receivedNative, qint64 {512});

    detector.setStreamDescriptor (makeDescriptor (48000));
    QVERIFY (writeRepeatedSamples (detector, 512 * 4, 902));
    qint64 receivedDownsampled = 0;
    while (mailbox->take (event))
      {
        if (event.kind == JttyReceiveEvent::Kind::Samples)
          {
            receivedDownsampled += static_cast<qint64> (event.samples.size ());
            QVERIFY (std::all_of (event.samples.begin (), event.samples.end (),
                                  [] (short s) { return s == 902; }));
          }
      }
    QCOMPARE (receivedDownsampled, qint64 {512});
  }

  void positioned_write_and_seal_respect_d2_capacity ()
  {
    constexpr unsigned blockSize = 3584;
    // Period exceeds NTMAX (1800 s) so positioned writes cross d2Capacity
    // before the period boundary, exercising both positioned processBufferedFrames
    // and sealPositionedPeriod capacity guards.
    Detector detector {48000, capacityPeriodSeconds, 4};
    detector.setBlockSize (blockSize);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    detector.setStreamDescriptor (makeDescriptor (48000));

    int emptyBlocks = 0;
    bool contiguous = true;
    qint64 expectedStart = 0;
    qint64 maxEnd = 0;
    connect (&detector, &Detector::audioBlock, this, [&] (ReceiveAudio audio) {
      if (audio->samples.empty ()) ++emptyBlocks;
      if (audio->start != expectedStart) contiguous = false;
      expectedStart = audio->end ();
      maxEnd = std::max<qint64> (maxEnd, audio->end ());
    });

    std::vector<short> initial (blockSize * 4, 1111);
    AudioInputBlockTiming startTiming;
    startTiming.arrivalUtcMs = captureAnchorMs;
    auto const initialBytes = static_cast<qint64> (initial.size () * sizeof (short));
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (initial.data ()),
                                        initialBytes, startTiming),
              initialBytes);

    // Advance via counted gap to 100 downsampled frames before d2Capacity,
    // then write 200 downsampled frames across the d2Capacity boundary.
    std::vector<short> crossing (200 * 4, 2222);
    AudioInputBlockTiming crossTiming;
    crossTiming.omittedFrames = static_cast<quint64> (d2Capacity - blockSize - 100) * 4;
    auto const crossBytes = static_cast<qint64> (crossing.size () * sizeof (short));
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (crossing.data ()),
                                        crossBytes, crossTiming),
              crossBytes);

    // Trigger sealPositionedPeriod while m_positionedFrame > d2Capacity * 4.
    AudioInputBlockTiming sealTiming;
    sealTiming.unplaceable = true;
    QCOMPARE (detector.writeInputBlock (reinterpret_cast<char const *> (crossing.data ()),
                                        crossBytes, sealTiming),
              crossBytes);

    QVERIFY (g_fil4Probe.callCount > 0);
    QCOMPARE (g_fil4Probe.invalidAlignmentCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.outOfBoundsCalls, qint64 {0});
    QCOMPARE (g_fil4Probe.maxEndOffset, d2Capacity);
    QCOMPARE (emptyBlocks, 0);
    QVERIFY (contiguous);
    QCOMPARE (maxEnd, d2Capacity);
  }
};

QTEST_GUILESS_MAIN (TestDetectorD2Capacity)
#include "test_detector_d2_capacity.moc"
