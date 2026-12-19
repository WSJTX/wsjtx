// The CW generator's timing, envelope and table. Pure logic: no sound device
// and no main window, so a failure here is the generator's own.

#include <QtTest>

#include <cmath>

#include "Modulator/CwGenerator.hpp"

namespace
{
  // Runs of non-zero samples and the gaps between them, in samples.
  struct Keying
  {
    QVector<qint64> marks;
    QVector<qint64> gaps;
  };

  // A tone crosses zero twice per cycle, so only a run of silence longer than
  // a tone period counts as key-up. minGap is well under the shortest gap
  // this mode sends and well over one period at any tone it uses.
  Keying keying (QVector<qint16> const& pcm, qint64 minGap = 400)
  {
    Keying k;
    qint64 i = 0;
    qint64 const n = pcm.size ();
    while (i < n)
      {
        qint64 z = i;
        while (z < n && pcm.at (int (z)) == 0) ++z;
        if (z - i >= minGap) {k.gaps.append (z - i); i = z; continue;}
        qint64 const start = i;
        qint64 j = i;
        while (j < n)
          {
            if (pcm.at (int (j)) != 0) {++j; continue;}
            qint64 z2 = j;
            while (z2 < n && pcm.at (int (z2)) == 0) ++z2;
            if (z2 - j >= minGap) break;
            j = z2;
          }
        k.marks.append (j - start);
        i = j;
      }
    return k;
  }

  // An element may begin or end on a zero crossing, so lengths are compared
  // to within a sample or two rather than exactly.
  bool near (qint64 actual, double expected, qint64 slack = 2)
  {
    return std::llabs (actual - qint64 (std::llround (expected))) <= slack;
  }

  qint16 peak (QVector<qint16> const& pcm)
  {
    qint16 top = 0;
    for (auto const s : pcm) top = std::max<qint16> (top, std::abs (s));
    return top;
  }
}

class TestCwGenerator final
  : public QObject
{
  Q_OBJECT

private slots:

  void theTableMatchesTheFortranOne ()
  {
    // Every form lib/morse.f90 carries, decoded from its own data statement.
    QCOMPARE (Cw::elements ('A'), QString (".-"));
    QCOMPARE (Cw::elements ('E'), QString ("."));
    QCOMPARE (Cw::elements ('T'), QString ("-"));
    QCOMPARE (Cw::elements ('0'), QString ("-----"));
    QCOMPARE (Cw::elements ('9'), QString ("----."));
    QCOMPARE (Cw::elements ('/'), QString ("-..-."));
    QCOMPARE (Cw::elements ('Q'), QString ("--.-"));
    // Case does not matter.
    QCOMPARE (Cw::elements ('k'), Cw::elements ('K'));
  }

  void punctuationTheFortranLacks ()
  {
    QCOMPARE (Cw::elements ('?'), QString ("..--.."));
    QCOMPARE (Cw::elements ('='), QString ("-...-"));      // BT
    QCOMPARE (Cw::elements ('+'), QString (".-.-."));      // AR
    QCOMPARE (Cw::elements (','), QString ("--..--"));
    QCOMPARE (Cw::elements ('-'), QString ("-....-"));
  }

  void anUnsendableCharacterCostsOnlyItself ()
  {
    Cw::Generator gen;
    QVector<qint16> pcm;
    QVERIFY (gen.appendCharacter ('K', pcm));
    auto const after = pcm.size ();
    // lib/morse.f90 returns n=0 here, dropping the whole message.
    QVERIFY (!gen.appendCharacter ('#', pcm));
    QCOMPARE (pcm.size (), after);                 // nothing appended
    QVERIFY (gen.appendCharacter ('1', pcm));
    QVERIFY (pcm.size () > after);                 // and the rest still sends
    QVERIFY (!Cw::sendable ('#'));
    QVERIFY (Cw::sendable (' '));
  }

  void elementLengthsFollowParis ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    gen.setRiseMs (0.0);                           // square edges, exact runs
    QVector<qint16> pcm;
    QVERIFY (gen.appendCharacter ('A', pcm));      // dit gap dah, then 3 units
    auto const k = keying (pcm);
    auto const unit = gen.unitSamples ();          // 48000 * 1.2 / 20 = 2880
    QCOMPARE (unit, 2880.0);
    QCOMPARE (k.marks.size (), 2);
    QVERIFY (near (k.marks.at (0), unit));             // dit
    QVERIFY (near (k.marks.at (1), 3 * unit));         // dah
    QCOMPARE (k.gaps.size (), 2);
    QVERIFY (near (k.gaps.at (0), unit));              // between elements
    QVERIFY (near (k.gaps.at (1), 3 * unit));          // between characters
  }

  void speedScalesTheUnit ()
  {
    Cw::Generator slow, fast;
    slow.setWpm (10.0);
    fast.setWpm (30.0);
    QCOMPARE (slow.unitSamples (), 5760.0);
    QCOMPARE (fast.unitSamples (), 1920.0);
    // Three times the speed, a third of the samples.
    QCOMPARE (slow.characterSamples ('E'), 3 * fast.characterSamples ('E'));
  }

  void aWordGapIsSevenUnitsFromTheLastElement ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    gen.setRiseMs (0.0);
    QVector<qint16> pcm;
    gen.appendCharacter ('E', pcm);                // one dit, then 3 units off
    gen.appendCharacter (' ', pcm);                // 4 more, making 7
    gen.appendCharacter ('E', pcm);
    auto const k = keying (pcm);
    QCOMPARE (k.marks.size (), 2);
    // The word gap, then the last character's own trailing gap.
    QCOMPARE (k.gaps.size (), 2);
    QVERIFY (near (k.gaps.at (0), 7 * gen.unitSamples ()));
    QVERIFY (near (k.gaps.at (1), 3 * gen.unitSamples ()));
  }

  void characterSamplesMatchesWhatIsGenerated ()
  {
    Cw::Generator gen;
    gen.setWpm (18.0);
    for (auto const c : QString {"K1JT/4 CQ? = 73"})
      {
        Cw::Generator one;
        one.setWpm (18.0);
        QVector<qint16> pcm;
        one.appendCharacter (c, pcm);
        QCOMPARE (qint64 (pcm.size ()), one.characterSamples (c));
      }
  }

  void unitsDoNotDriftOverALongOver ()
  {
    // 13 WPM gives a fractional unit (48000*1.2/13 = 4430.77), so rounding
    // each element on its own would walk away from the clock.
    Cw::Generator gen;
    gen.setWpm (13.0);
    gen.setRiseMs (0.0);
    QVector<qint16> pcm;
    QString const text {"CQ CQ DE K1JT K1JT K"};
    double units = 0.0;
    for (auto const c : text)
      {
        QVERIFY (gen.appendCharacter (c, pcm));
        if (c == QLatin1Char (' ')) {units += 4.0; continue;}
        auto const marks = Cw::elements (c);
        units += 3.0;
        for (int i = 0; i < marks.size (); ++i)
          {
            units += marks.at (i) == QLatin1Char ('-') ? 3.0 : 1.0;
            if (i + 1 < marks.size ()) units += 1.0;
          }
      }
    auto const expected = qint64 (std::llround (units * gen.unitSamples ()));
    QVERIFY2 (std::abs (qint64 (pcm.size ()) - expected) <= 1,
              qPrintable (QString ("%1 samples, expected %2")
                          .arg (pcm.size ()).arg (expected)));
  }

  void theEnvelopeRisesAndFalls ()
  {
    Cw::Generator gen;
    gen.setWpm (20.0);
    gen.setRiseMs (4.0);
    QVector<qint16> pcm;
    gen.appendCharacter ('T', pcm);                // one dah
    auto const ramp = qint64 (std::llround (0.004 * 48000.0));
    QVERIFY (ramp > 0);
    // Starts from nothing, reaches full scale in the middle, ends at nothing.
    QCOMPARE (pcm.at (0), qint16 (0));
    QVERIFY (std::abs (pcm.at (1)) < std::abs (pcm.at (ramp / 2)));
    auto const mid = qint64 (1.5 * gen.unitSamples ());
    QVERIFY (peak (pcm.mid (int (mid - 100), 200)) > 29000);
  }

  void squareEdgesWhenShapingIsOff ()
  {
    Cw::Generator gen;
    gen.setRiseMs (0.0);
    QVector<qint16> pcm;
    gen.appendCharacter ('T', pcm);
    // Without shaping the first sample is already on the tone, which is why
    // the default is not zero.
    QVERIFY (peak (pcm.mid (0, 64)) > 0);
  }

  void phaseCarriesAcrossCharacters ()
  {
    // One generator, two calls, must equal one generator and one call: a
    // restart at zero phase would show up as a discontinuity.
    // 600 Hz at 20 WPM fits exactly 36 cycles in a dit, so phase returns to
    // zero at each edge and continuity cannot be seen. 637 Hz does not.
    Cw::Generator split, whole;
    split.setWpm (20.0);
    whole.setWpm (20.0);
    split.setToneHz (637.0);
    whole.setToneHz (637.0);
    QVector<qint16> a, b;
    split.appendCharacter ('E', a);
    split.appendCharacter ('E', a);
    whole.appendCharacter ('E', b);
    whole.appendCharacter ('E', b);
    QCOMPARE (a, b);
    // And the second dit does not begin at zero, as it would after a reset.
    Cw::Generator reset;
    reset.setWpm (20.0);
    reset.setToneHz (637.0);
    QVector<qint16> c;
    reset.appendCharacter ('E', c);
    reset.reset ();
    QVector<qint16> d;
    reset.appendCharacter ('E', d);
    QVERIFY (a.mid (a.size () - d.size ()) != d);
  }

  void theToneCanBeRetunedBetweenCharacters ()
  {
    Cw::Generator gen;
    gen.setRiseMs (0.0);
    QVector<qint16> low, high;
    gen.setToneHz (600.0);
    gen.appendCharacter ('T', low);
    gen.setToneHz (700.0);
    gen.appendCharacter ('T', high);
    QCOMPARE (low.size (), high.size ());          // timing is unchanged
    QVERIFY (low != high);                         // the tone is not
  }
};

QTEST_MAIN (TestCwGenerator)
#include "test_cw_generator.moc"
