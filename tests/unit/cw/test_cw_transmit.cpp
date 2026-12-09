// Segmentation of typed text into per-character CW transmit segments, and the
// live-entry thresholds that decide how far ahead of the air it runs. Pure
// logic: no main window and no audio device.

#include <QtTest>

#include "widgets/CwTransmit.hpp"

class TestCwTransmit final
  : public QObject
{
  Q_OBJECT

private slots:

  void oneSegmentPerCharacter ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const segments = Cw::segmentText (gen, QStringLiteral ("CQ K"), 1500);
    QCOMPARE (segments.size (), 4);
    QCOMPARE (segments.at (0).text, QStringLiteral ("C"));
    QCOMPARE (segments.at (2).text, QStringLiteral (" "));
    QCOMPARE (segments.at (3).text, QStringLiteral ("K"));
  }

  void everySegmentCarriesItsOwnLength ()
  {
    Cw::Generator gen;
    gen.setWpm (18.0);
    auto const segments = Cw::segmentText (gen, QStringLiteral ("K1JT"), 1500);
    for (auto const& segment : segments)
      {
        QVERIFY (!segment.pcm.isEmpty ());
        // sampleCount () must not fall back to the tone derivation: there are
        // no tones, and 0 * 1536 would silently report a zero-length segment.
        QCOMPARE (segment.samples, qint64 (segment.pcm.size ()));
        QCOMPARE (segment.sampleCount (), qint64 (segment.pcm.size ()));
        QCOMPARE (segment.frequency, 1500);
      }
  }

  void segmentsConcatenateToOneUnbrokenOver ()
  {
    // Splitting per character must not change a sample of what goes out.
    Cw::Generator split, whole;
    split.setWpm (22.0);
    whole.setWpm (22.0);
    QString const text {"CQ DE K1JT"};
    QVector<qint16> joined;
    for (auto const& segment : Cw::segmentText (split, text, 1500))
      joined.append (segment.pcm);
    QVector<qint16> expected;
    for (auto const c : text) whole.appendCharacter (c, expected);
    QCOMPARE (joined, expected);
  }

  void anUnsendableCharacterCostsOnlyItsOwnSegment ()
  {
    Cw::Generator gen;
    auto const segments = Cw::segmentText (gen, QStringLiteral ("K#1"), 1500);
    QCOMPARE (segments.size (), 2);
    QCOMPARE (segments.at (0).text, QStringLiteral ("K"));
    QCOMPARE (segments.at (1).text, QStringLiteral ("1"));
  }

  void textWithNothingSendableYieldsNoSegments ()
  {
    Cw::Generator gen;
    QVERIFY (Cw::segmentText (gen, QStringLiteral ("###"), 1500).isEmpty ());
    QVERIFY (Cw::segmentText (gen, QString {}, 1500).isEmpty ());
  }

  void fillerIsSilenceThatStillCountsAsFiller ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const filler = Cw::fillerSegment (gen, 1500);
    QVERIFY (!filler.pcm.isEmpty ());
    for (auto const s : filler.pcm) QCOMPARE (s, qint16 (0));
    // Everything that hides JTTY filler from the display must hide this too.
    QVERIFY (Jtty::isJttyFillerText (filler.text));
    QCOMPARE (filler.samples, qint64 (filler.pcm.size ()));
  }

  void thresholdsScaleWithSpeed ()
  {
    Cw::Generator slow, fast;
    slow.setWpm (10.0);
    fast.setWpm (20.0);
    // Twice the speed, half the samples, same number of characters of lead.
    QCOMPARE (slow.silenceSamples (Cw::commitUnits),
              2 * fast.silenceSamples (Cw::commitUnits));
    // Filler tops up at half the commit depth, as JTTY's does.
    QCOMPARE (fast.silenceSamples (Cw::fillerUnits) * 2,
              fast.silenceSamples (Cw::commitUnits));
  }

  void theCommitThresholdHoldsRoughlyTwoCharacters ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const threshold = gen.silenceSamples (Cw::commitUnits);
    qint64 average = 0;
    QString const sample {"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"};
    for (auto const c : sample) average += gen.characterSamples (c);
    average /= sample.size ();
    QVERIFY2 (threshold > 3 * average / 2 && threshold < 5 * average / 2,
              qPrintable (QString ("threshold %1, average character %2")
                          .arg (threshold).arg (average)));
    // And it stays well inside the queue at the slowest speed.
    gen.setWpm (5.0);
    QVERIFY (gen.silenceSamples (Cw::commitUnits) < 60 * 48000 / 4);
  }

  void onlySendableCharactersAreCounted ()
  {
    QCOMPARE (Cw::sendableCount (QStringLiteral ("CQ K1JT")), 7);
    QCOMPARE (Cw::sendableCount (QStringLiteral ("K#1")), 2);
    QCOMPARE (Cw::sendableCount (QString {}), 0);
  }

  // A committed request, with the end samples the queue would have stamped.
  static Jtty::TransmitQueue::Request committed (Cw::Generator& gen,
                                                 QString const& text)
  {
    Jtty::TransmitQueue::Request request {1, Cw::segmentText (gen, text, 1500), 0};
    qint64 end = 0;
    for (auto& segment : request.segments)
      {
        end += segment.sampleCount ();
        segment.endSample = end;
      }
    request.committed = request.segments.size ();
    return request;
  }

  void aCharacterCountsOnlyOnceItHasBeenHeard ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const request = committed (gen, QStringLiteral ("CQ"));
    auto const first = request.segments.at (0).sampleCount ();
    QCOMPARE (Cw::sentCharacters (request, 0), 0);
    // Most of the way through the first character is still none of it.
    QCOMPARE (Cw::sentCharacters (request, first - 1), 0);
    QCOMPARE (Cw::sentCharacters (request, first), 1);
    QCOMPARE (Cw::sentCharacters (request, request.segments.at (1).endSample), 2);
  }

  void fillerDoesNotCountAsProgress ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    Jtty::TransmitQueue::Request request {1, {}, 0};
    request.segments.append (Cw::fillerSegment (gen, 1500));
    request.segments.append (Cw::segmentText (gen, QStringLiteral ("E"), 1500).at (0));
    qint64 end = 0;
    for (auto& segment : request.segments)
      {
        end += segment.sampleCount ();
        segment.endSample = end;
      }
    // All of it played, but only the one real character is progress.
    QCOMPARE (Cw::sentCharacters (request, end), 1);
  }

  void anUncommittedSegmentIsNotProgress ()
  {
    Cw::Generator gen;
    auto request = committed (gen, QStringLiteral ("EE"));
    // endSample 0 means the backend has not accepted it yet.
    request.segments[1].endSample = 0;
    QCOMPARE (Cw::sentCharacters (request, 1 << 30), 1);
  }

  void stoppingFallsInTheGapAfterTheCharacterBeingSent ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const request = committed (gen, QStringLiteral ("CQ"));
    auto const halfGap =
      gen.silenceSamples (Cw::unitsBetweenCharacters / 2.0);
    auto const first = request.segments.at (0);
    // Sounding the first character: the cut waits for its trailing gap.
    auto const at = Cw::abortPoint ({request}, first.endSample / 2, halfGap);
    QCOMPARE (at, first.endSample - halfGap);
    // Past the elements, which end a whole gap before the segment does.
    QVERIFY (at > first.endSample - gen.silenceSamples (Cw::unitsBetweenCharacters));
    // And before the next character's first mark.
    QVERIFY (at < first.endSample);
  }

  void stoppingDuringSilenceStopsAtOnce ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const halfGap =
      gen.silenceSamples (Cw::unitsBetweenCharacters / 2.0);
    Jtty::TransmitQueue::Request filler {1, {Cw::fillerSegment (gen, 1500)}, 1};
    filler.segments[0].endSample = filler.segments.at (0).sampleCount ();
    QCOMPARE (Cw::abortPoint ({filler}, 10, halfGap), qint64 (0));
    // Nothing sounding at all, likewise.
    auto const sent = committed (gen, QStringLiteral ("E"));
    QCOMPARE (Cw::abortPoint ({sent}, sent.segments.at (0).endSample, halfGap),
              qint64 (0));
    QCOMPARE (Cw::abortPoint ({}, 0, halfGap), qint64 (0));
  }

  void stoppingIgnoresCharactersNotYetSounding ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const halfGap =
      gen.silenceSamples (Cw::unitsBetweenCharacters / 2.0);
    auto const request = committed (gen, QStringLiteral ("CQK"));
    // Sounding the second character: the cut belongs to it, not the third.
    auto const served = request.segments.at (0).endSample + 10;
    QCOMPARE (Cw::abortPoint ({request}, served, halfGap),
              request.segments.at (1).endSample - halfGap);
  }

  void aLongOverDoesNotDriftAcrossSegmentBoundaries ()
  {
    // 13 WPM gives a fractional unit; the residue has to survive the split.
    Cw::Generator gen;
    gen.setWpm (13.0);
    QString const text {"CQ CQ CQ DE K1JT K1JT K1JT K"};
    qint64 total = 0;
    for (auto const& segment : Cw::segmentText (gen, text, 1500))
      total += segment.sampleCount ();
    Cw::Generator reference;
    reference.setWpm (13.0);
    qint64 nominal = 0;
    for (auto const c : text) nominal += reference.characterSamples (c);
    QVERIFY2 (std::abs (total - nominal) <= 2,
              qPrintable (QString ("%1 samples, nominal %2")
                          .arg (total).arg (nominal)));
  }
};

QTEST_MAIN (TestCwTransmit)
#include "test_cw_transmit.moc"
