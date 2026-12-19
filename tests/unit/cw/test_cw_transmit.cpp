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

  // The log and the 30 m WSPR guard both need the RF actually transmitted.
  // With the Rx VFO in CW the carrier is on the Rx dial; adding the tone again
  // logged split-CW QSOs a tone too high.
  void transmittedFrequencyFollowsTheRxVfoMode ()
  {
    QCOMPARE (Cw::transmittedFrequency (144100000u, 1500, true), quint64 (144100000u));
    QCOMPARE (Cw::transmittedFrequency (144100000u, 1500, false), quint64 (144101500u));
    // Below the 30 m WSPR sub-band in CW, inside it with the tone added.
    QCOMPARE (Cw::transmittedFrequency (10138500u, 1500, true), quint64 (10138500u));
    QCOMPARE (Cw::transmittedFrequency (10138500u, 1500, false), quint64 (10140000u));
  }

  // "CQ" flushed by a pause, then " DE " committed while it plays: the
  // leading space is the word gap and must survive into the second commit.
  void wordGapSurvivesACommitBoundary ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    bool afterSpace = true;
    auto const first = Cw::segmentText (gen, QStringLiteral ("CQ"), 1500, afterSpace);
    QCOMPARE (first.size (), 2);
    QVERIFY (!afterSpace);
    auto const second = Cw::segmentText (gen, QStringLiteral (" DE "), 1500, afterSpace);
    QCOMPARE (second.size (), 4);
    QCOMPARE (second.at (0).text, QStringLiteral (" "));
    QVERIFY (afterSpace);
    // The next word after a trailing space gets no second gap.
    auto const third = Cw::segmentText (gen, QStringLiteral (" K"), 1500, afterSpace);
    QCOMPARE (third.size (), 1);
    QCOMPARE (third.at (0).text, QStringLiteral ("K"));
  }

  // F6 puts "55N", not "%R", in the Tx box, and an operator may type the
  // report: the commit has to recognize the report itself for the log.
  void reportSentIsRecognized_data ()
  {
    QTest::addColumn<QString> ("text");
    QTest::addColumn<QString> ("configured");
    QTest::addColumn<QString> ("expected");
    QTest::newRow ("Rpt macro") << QStringLiteral ("55N 55N ") << QStringLiteral ("55N") << QStringLiteral ("55N");
    QTest::newRow ("typed, Rpt: empty") << QStringLiteral ("UR 559 559") << QStringLiteral ("55N") << QStringLiteral ("559");
    QTest::newRow ("lower case") << QStringLiteral ("ur 5nn") << QStringLiteral ("55N") << QStringLiteral ("5NN");
    QTest::newRow ("Rpt: box wins") << QStringLiteral ("559 O") << QStringLiteral ("O") << QStringLiteral ("O");
    QTest::newRow ("last RST wins") << QStringLiteral ("339 449") << QStringLiteral ("55N") << QStringLiteral ("449");
    QTest::newRow ("inside a word") << QStringLiteral ("1559 KHZ") << QStringLiteral ("55N") << QString {};
    QTest::newRow ("band names") << QStringLiteral ("144 222 432 1296") << QStringLiteral ("55N") << QString {};
    QTest::newRow ("T not 9") << QStringLiteral ("558 575") << QStringLiteral ("55N") << QString {};
    QTest::newRow ("no report") << QStringLiteral ("CQ DE K1JT 73") << QStringLiteral ("55N") << QString {};
  }

  void reportSentIsRecognized ()
  {
    QFETCH (QString, text);
    QFETCH (QString, configured);
    QFETCH (QString, expected);
    QCOMPARE (Cw::reportSent (text, configured), expected);
  }

  void textWithNothingToKeyIsNotSendable_data ()
  {
    QTest::addColumn<QString> ("text");
    QTest::addColumn<bool> ("expected");
    QTest::newRow ("bang") << QStringLiteral ("!") << false;
    QTest::newRow ("ampersands") << QStringLiteral ("&&") << false;
    QTest::newRow ("empty macro expansion") << QString {} << false;
    QTest::newRow ("word") << QStringLiteral ("CQ") << true;
    QTest::newRow ("word with bang") << QStringLiteral ("TNX!") << true;
    QTest::newRow ("punctuation only") << QStringLiteral ("?") << true;
  }

  // A span with nothing to key must not reach the queue: it would be rejected,
  // reopened and retried at every refill, holding PTT up with nothing sent.
  void textWithNothingToKeyIsNotSendable ()
  {
    QFETCH (QString, text);
    QFETCH (bool, expected);
    QCOMPARE (Cw::hasSendable (text), expected);
    Cw::Generator gen;
    gen.setWpm (20.0);
    QCOMPARE (!Cw::segmentText (gen, text, 1500).isEmpty (), expected);
  }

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

  void repeatedSpacesBecomeOneWordGap ()
  {
    // A macro token expanding to nothing leaves its spaces adjacent; Morse
    // has one word gap, not several.
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const collapsed = Cw::segmentText (gen, QStringLiteral ("A  B"), 1500);
    Cw::Generator plain;
    plain.setWpm (20.0);
    auto const single = Cw::segmentText (plain, QStringLiteral ("A B"), 1500);
    QCOMPARE (collapsed.size (), single.size ());
    QCOMPARE (Cw::sendableCount (QStringLiteral ("A  B")), 3);
    // A leading space has nothing to separate from and is dropped too.
    QCOMPARE (Cw::segmentText (gen, QStringLiteral (" E"), 1500).size (), 1);
  }

  void aDroppedCharacterBetweenSpacesLeavesOneWordGap ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    auto const segments = Cw::segmentText (gen, QStringLiteral ("A # B"), 1500);
    QCOMPARE (segments.size (), 3);
    QCOMPARE (segments.at (1).text, QStringLiteral (" "));
    QCOMPARE (Cw::sendableCount (QStringLiteral ("A # B")), 3);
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
