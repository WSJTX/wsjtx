#include <QtTest>
#include <QMouseEvent>
#include <QSignalSpy>

#include "commons.h"
#include "widgets/plotter.h"

namespace {
dec_data_t storage;
}
dec_data_t& dec_data = storage;
QVector<QColor> g_ColorTbl (256, Qt::black);

class TestablePlotter final : public CPlotter
{
public:
  TestablePlotter ()
  {
    setMode ("JTTY");
    setNsps (0, 6912);
    setCurrent (false);
    setPlot2dGain (0);
    setPlot2dZero (0);
    setCumulative (true);
    setLinearAvg (false);
    setReference (false);
    setQ65_Sync (false);
    setVHF (false);
    setSingleDecode (false);
    setFlatten (false, false);
    setWaterfallAvg (2);
    setBars (false);
    setTimestamp (1);
    setDiskUTC (-1);
    setDataFromDisk (false);
    setTol (100);
    // A native desktop can cap the plot width and put test signals off screen.
    setAttribute (Qt::WA_DontShowOnScreen);
    resize (700, 350);
    show ();
    QCoreApplication::processEvents ();
  }

  void push (JttyWaterfallRow const& row)
  {
    std::array<float, 2048> values {};
    if (row.gap) values.fill (1.e30f);
    setJttyRow (row);
    draw (values.data (), true, false);
  }

  void releaseAt (QPoint position, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
  {
    QMouseEvent event {QEvent::MouseButtonRelease, position, mapToGlobal (position),
                       Qt::LeftButton, Qt::LeftButton, modifiers};
    mouseReleaseEvent (&event);
  }

  void doubleClickAt (QPoint position)
  {
    QMouseEvent event {QEvent::MouseButtonDblClick, position, mapToGlobal (position),
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier};
    mouseDoubleClickEvent (&event);
  }

  void clickRow (int row)
  {
    doubleClickAt ({100, waterfallTop () + row});
  }
};

class TestJttyWaterfall final : public QObject
{
  Q_OBJECT
private slots:
  void rowIdentitySurvivesAverageResizeAndReplot ()
  {
    TestablePlotter plotter;
    QSignalSpy selected (&plotter, &CPlotter::jttyDecodeAgainAtSample);
    qint64 const start = qint64 (1) << 34;
    plotter.push ({12, start, start + 6912, 180000, false});
    plotter.setWaterfallAvg (11);
    plotter.push ({12, start + 6912, start + 6912 + 38016, 183168, false});
    plotter.resize (1000, 450);
    QCoreApplication::processEvents ();
    plotter.replot ();
    plotter.clickRow (1);
    QCOMPARE (selected.size (), 1);
    QCOMPARE (selected[0][0].toULongLong (), quint64 (12));
    QCOMPARE (selected[0][1].toLongLong (), start + 6912);
    plotter.clickRow (0);
    QCOMPARE (selected.size (), 2);
    QCOMPARE (selected[1][1].toLongLong (), start + 6912 + 38016);
  }

  void gapsAndUnpopulatedRowsDoNotSelectUnrelatedAudio ()
  {
    TestablePlotter plotter;
    QSignalSpy selected (&plotter, &CPlotter::jttyDecodeAgainAtSample);
    plotter.push ({4, 0, 3456, 288, false});
    plotter.push ({4, 3456, 3456, 288, true});
    plotter.push ({5, 0, 3456, 190000, false});
    plotter.clickRow (1);
    plotter.clickRow (10);
    QCOMPARE (selected.size (), 0);
    plotter.clickRow (2);
    QCOMPARE (selected.size (), 1);
    QCOMPARE (selected[0][0].toULongLong (), quint64 (4));
    plotter.clickRow (0);
    QCOMPARE (selected.size (), 2);
    QCOMPARE (selected[1][0].toULongLong (), quint64 (5));
  }

  static WaterfallCalls::Label label (QString const& call, float freq,
                                      WaterfallCalls::Kind kind = WaterfallCalls::Kind::Cq)
  {
    WaterfallCalls::Label l;
    l.call = call;
    l.freq = freq;
    l.width = WaterfallCalls::jttySignalWidth;
    l.kind = kind;
    return l;
  }

  void callStripSitsOnTheDividerAboveTheSpectrum ()
  {
    TestablePlotter plotter;
    plotter.resize (1500, 400);
    plotter.SetPercent2DScreen (30);               // WSJT-X's default: spectrum = 30 %
    QCoreApplication::processEvents ();
    QCOMPARE (plotter.waterfallTop (), 30);        // the strip does not move the waterfall
    int const spectrumTop = 400 - 400 * 30 / 100;
    QCOMPARE (plotter.callStripTop () + CPlotter::callStripHeight, spectrumTop);
    plotter.SetPercent2DScreen (0);                // no spectrum: just above the controls
    QCoreApplication::processEvents ();
    QVERIFY (plotter.callStripTop () + CPlotter::callStripHeight >= 400 - 2);
    QVERIFY (plotter.callStripTop () + CPlotter::callStripHeight <= 400);
  }

  void aDoubleClickOnALabelDoesNotDecodeTheRowUnderIt ()
  {
    TestablePlotter plotter;
    plotter.setMode ("JTTY");
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    plotter.setCallLabels ({label ("K1ABC", 500)});
    QSignalSpy again (&plotter, &CPlotter::jttyDecodeAgainAtSample);
    auto const position = plotter.callLabelRect ("K1ABC").center ();
    QVERIFY (plotter.isOnCallLabel (position));
    plotter.doubleClickAt (position);
    QCOMPARE (again.size (), 0);
  }

  void autoBinsMoveCallTargetsWithoutMovingAudioRows ()
  {
    TestablePlotter plotter;
    plotter.setBinsPerPixel (4);
    plotter.setAutoBins (plotter.Fmax (), 1000);
    plotter.setCallLabels ({label ("K1ABC", 1000)});
    plotter.push ({12, 0, 6912, 180000, false});
    auto const original = plotter.callLabelRect ("K1ABC");
    QVERIFY (!original.isNull ());
    plotter.resize (350, 350);
    QCOMPARE (plotter.binsPerPixel (), 8);
    plotter.push ({12, 6912, 13824, 180576, false});
    auto const moved = plotter.callLabelRect ("K1ABC");
    QVERIFY (!moved.isNull () && !moved.intersects (original));
    QSignalSpy clicked (&plotter, &CPlotter::callClicked);
    plotter.releaseAt (moved.center ());
    QCOMPARE (clicked.size (), 1);
    QCOMPARE (clicked[0][1].toInt (), 1000);
    QSignalSpy selected (&plotter, &CPlotter::jttyDecodeAgainAtSample);
    plotter.clickRow (1);
    QCOMPARE (selected.size (), 1);
    QCOMPARE (selected[0][1].toLongLong (), 6912);
    plotter.resize (700, 350);
    QCOMPARE (plotter.callLabelRect ("K1ABC"), original);
  }

  void theStripBetweenLabelsIsNotACoveredArea ()
  {
    TestablePlotter plotter;
    plotter.setMode ("JTTY");
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    plotter.setCallLabels ({label ("K1ABC", 500)});
    auto const rect = plotter.callLabelRect ("K1ABC");
    // same height as the label, but well to the side of it: the waterfall is
    // visible there and a double click works as anywhere else on it
    QPoint const beside {rect.right () + 60, rect.center ().y ()};
    QVERIFY (!plotter.isOnCallLabel (beside));
    plotter.setCallLabels ({});
    QVERIFY (!plotter.isOnCallLabel (rect.center ()));   // no label: no covered area
  }

  void labelsAreShownInTheStripAndClickSelectsTheirSignal ()
  {
    TestablePlotter plotter;
    plotter.setMode ("JTTY");
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    plotter.setCallLabels ({label ("DL3WDG", 200), label ("K1ABC", 500),
                            label ("K2DEF", 800)});
    // Which labels fit depends on the font's metrics (they differ between
    // platforms), so only what is placed is checked here; the placement rules
    // are tested with fixed widths in test_jtty_waterfall_calls.
    auto const shown = plotter.shownCallLabels ();
    QVERIFY (!shown.isEmpty ());
    for (auto const& call : shown) {
      auto const rect = plotter.callLabelRect (call);
      QVERIFY (rect.top () >= plotter.callStripTop ());
      QVERIFY (rect.bottom () < plotter.callStripTop () + CPlotter::callStripHeight);
    }
    QHash<QString, int> const freqOf {{"DL3WDG", 200}, {"K1ABC", 500}, {"K2DEF", 800}};
    auto const call = shown.first ();
    QVERIFY (freqOf.contains (call));
    QSignalSpy freq (&plotter, &CPlotter::setFreq1);
    QSignalSpy clicked (&plotter, &CPlotter::callClicked);
    auto const position = plotter.callLabelRect (call).center ();
    plotter.releaseAt (position);
    QCOMPARE (freq.size (), 1);
    QCOMPARE (freq[0][0].toInt (), freqOf[call]); // that signal's frequency, not the pixel
    QCOMPARE (clicked.size (), 1);                 // the call goes with it, for DX Call
    QCOMPARE (clicked[0][0].toString (), call);
    QCOMPARE (clicked[0][1].toInt (), freqOf[call]);
    plotter.setCallLabels ({});
    QVERIFY (plotter.shownCallLabels ().isEmpty ());
  }

  void noStripLabelsOutsideJtty ()
  {
    TestablePlotter plotter;
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    plotter.setCallLabels ({label ("DL3WDG", 1000)});
    QCOMPARE (plotter.shownCallLabels ().size (), 1);
    plotter.setMode ("FT8");
    // in any other mode nothing is shown and nothing is a label to click
    QVERIFY (plotter.shownCallLabels ().isEmpty ());
    QVERIFY (!plotter.isOnCallLabel (plotter.callLabelRect ("DL3WDG").center ()));
    plotter.setMode ("JTTY");                       // and they are back in JTTY
    QCOMPARE (plotter.shownCallLabels ().size (), 1);
  }

  void ft8StripFollowsTheCallsBox ()
  {
    TestablePlotter plotter;
    plotter.setMode ("FT8");
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    QCOMPARE (plotter.waterfallTop (), 30);        // the waterfall never moves in FT8
    QVERIFY (plotter.shownCallLabels ().isEmpty ());
    plotter.setCallLabels ({label ("K1ABC", 1000)});
    plotter.setCallsEnabled (true);
    QCOMPARE (plotter.waterfallTop (), 30);
    QCOMPARE (plotter.shownCallLabels ().size (), 1);
    plotter.setMode ("Q65");                       // only JTTY, FT8 and FT4 have the strip
    QCOMPARE (plotter.waterfallTop (), 30);
    plotter.setMode ("MSK144");
    plotter.setMode ("FT4");
    plotter.setMode ("JTTY");                      // JTTY ignores the box
    QCOMPARE (plotter.waterfallTop (), 30);
    QCOMPARE (plotter.callStripTop () + CPlotter::callStripHeight, 400 - 400 * 30 / 100);
  }

  void ft8StripSitsOnTheDividerAboveTheSpectrum ()
  {
    for (char const * mode : {"FT8", "FT4"}) {
      TestablePlotter plotter;
      plotter.setMode (mode);
      plotter.setCallsEnabled (true);
      plotter.resize (1500, 400);
      plotter.SetPercent2DScreen (30);              // WSJT-X's default: spectrum = 30 %
      QCoreApplication::processEvents ();
      plotter.setCallLabels ({label ("K1ABC", 1000), label ("W1AW", 1030)});
      QCOMPARE (plotter.shownCallLabels ().size (), 2);
      int const spectrumTop = 400 - 400 * 30 / 100;
      QCOMPARE (plotter.callStripTop () + CPlotter::callStripHeight, spectrumTop);
      for (auto const& call : plotter.shownCallLabels ()) {
        auto const rect = plotter.callLabelRect (call);
        QVERIFY (rect.top () >= plotter.callStripTop ());
        QVERIFY (rect.bottom () < spectrumTop);     // never over the spectrum
      }
      // the spectrum at 0 %: just above the controls, at the bottom of the widget
      plotter.SetPercent2DScreen (0);
      QCoreApplication::processEvents ();
      plotter.setCallLabels ({label ("K1ABC", 1000), label ("W1AW", 1031)});   // a new list
      QVERIFY (plotter.callStripTop () + CPlotter::callStripHeight >= 400 - 2);
      QVERIFY (plotter.callStripTop () + CPlotter::callStripHeight <= 400);
      QCOMPARE (plotter.waterfallTop (), 30);
    }
  }
  void ft8ClickOnALabelSelectsItsSignalAndAnyOtherClickStaysAsBefore ()
  {
    TestablePlotter plotter;
    plotter.setMode ("FT8");
    plotter.setCallsEnabled (true);
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    auto l = label ("K1ABC", 1000);
    l.width = WaterfallCalls::ft8SignalWidth;
    plotter.setCallLabels ({l});
    QCOMPARE (plotter.shownCallLabels (), (QStringList {"K1ABC"}));
    QSignalSpy freq (&plotter, &CPlotter::setFreq1);
    QSignalSpy clicked (&plotter, &CPlotter::callClicked);
    auto const rect = plotter.callLabelRect ("K1ABC");
    // the label is centred on the signal, so its middle is off the lowest tone
    plotter.releaseAt (rect.center ());
    QCOMPARE (freq.size (), 1);
    QCOMPARE (freq[0][0].toInt (), 1000);
    QCOMPARE (clicked.size (), 1);
    QCOMPARE (clicked[0][0].toString (), QString ("K1ABC"));
    // Shift-click on the label: Tx frequency to the signal, no call signal
    plotter.releaseAt (rect.center (), Qt::ShiftModifier);
    QCOMPARE (freq.size (), 2);
    QCOMPARE (freq[1][1].toInt (), 1000);
    QCOMPARE (clicked.size (), 1);
    // a click anywhere else (the waterfall) takes the frequency under the pointer
    QPoint const elsewhere {rect.center ().x () + 300, plotter.waterfallTop () + 100};
    plotter.releaseAt (elsewhere);
    QCOMPARE (freq.size (), 3);
    QVERIFY (freq[2][0].toInt () != 1000);
    QCOMPARE (clicked.size (), 1);
  }

  void doubleClickOnALabelStartsAQsoFromItsDecodeLine ()
  {
    for (char const * mode : {"FT8", "FT4"}) {
      TestablePlotter plotter;
      plotter.setMode (mode);
      plotter.setCallsEnabled (true);
      plotter.setBinsPerPixel (3);
      plotter.resize (1500, 400);
      QCoreApplication::processEvents ();
      auto l = label ("K1ABC", 1000);
      l.line = "103045 -10  0.3 1000 ~  CQ K1ABC FN42";
      plotter.setCallLabels ({l, label ("W1AW", 2000)});       // W1AW: no line to act on
      QSignalSpy line (&plotter, &CPlotter::callDoubleClicked);
      QSignalSpy decode (&plotter, &CPlotter::freezeDecode1);
      auto const rect = plotter.callLabelRect ("K1ABC");
      QVERIFY (!rect.isNull ());
      plotter.doubleClickAt (rect.center ());
      QCOMPARE (line.size (), 1);
      QCOMPARE (line[0][0].toString (), l.line);
      QCOMPARE (decode.size (), 0);                 // not the waterfall's "decode here"
      auto const w1awRect = plotter.callLabelRect ("W1AW");
      QVERIFY (!w1awRect.isNull ());
      plotter.doubleClickAt (w1awRect.center ());
      QCOMPARE (line.size (), 1);
      QCOMPARE (decode.size (), 0);
      // a double-click on the waterfall itself is what it always was
      plotter.doubleClickAt ({rect.center ().x () + 300, plotter.waterfallTop () + 100});
      QCOMPARE (line.size (), 1);
      QCOMPARE (decode.size (), 1);
      QCOMPARE (decode[0][0].toInt (), 2);
      // the double-click box is the click box: 3 px beside the text still counts
      // as the label, 5 px beside it is the waterfall's "decode here"
      plotter.doubleClickAt ({rect.left () - 3, rect.center ().y ()});
      QCOMPARE (line.size (), 2);
      QCOMPARE (decode.size (), 1);
      plotter.doubleClickAt ({rect.left () - 5, rect.center ().y ()});
      QCOMPARE (line.size (), 2);
      QCOMPARE (decode.size (), 2);
    }
  }

  void onlyCompleteCallRowsAboveTheSpectrumAreClickable ()
  {
    TestablePlotter plotter;
    plotter.setMode ("FT8");
    plotter.setCallsEnabled (true);
    plotter.setBinsPerPixel (3);
    plotter.resize (700, 200);
    plotter.SetPercent2DScreen (30);
    auto first = label ("K1ABC", 500);
    first.line = "103045 -10  0.3  500 ~  CQ K1ABC FN42";
    plotter.setCallLabels ({first, label ("W1AW", 500)});
    QCOMPARE (plotter.shownCallLabels ().size (), 2);

    // Only 20 px remain between the scale and the spectrum.
    plotter.SetPercent2DScreen (75);
    QCOMPARE (plotter.shownCallLabels (), (QStringList {"K1ABC"}));
    auto const position = plotter.callLabelRect ("K1ABC").center ();
    QSignalSpy clicked (&plotter, &CPlotter::callClicked);
    QSignalSpy line (&plotter, &CPlotter::callDoubleClicked);
    plotter.releaseAt (position);
    plotter.doubleClickAt (position);
    QCOMPARE (clicked.size (), 1);
    QCOMPARE (line.size (), 1);

    plotter.SetPercent2DScreen (100);
    QVERIFY (plotter.shownCallLabels ().isEmpty ());
    QVERIFY (!plotter.isOnCallLabel (position));
    plotter.releaseAt (position);
    plotter.doubleClickAt (position);
    QCOMPARE (clicked.size (), 1);
    QCOMPARE (line.size (), 1);
  }

  void withTheBoxOffADoubleClickIsTheOldOne ()
  {
    TestablePlotter plotter;
    plotter.setMode ("FT8");
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    auto l = label ("K1ABC", 1000);
    l.line = "103045 -10  0.3 1000 ~  CQ K1ABC FN42";
    plotter.setCallLabels ({l});
    QSignalSpy line (&plotter, &CPlotter::callDoubleClicked);
    QSignalSpy decode (&plotter, &CPlotter::freezeDecode1);
    plotter.doubleClickAt ({400, 40});
    QCOMPARE (line.size (), 0);
    QCOMPARE (decode.size (), 1);
  }

  void withTheBoxOffAFt8ClickIgnoresTheLabels ()
  {
    TestablePlotter plotter;
    plotter.setMode ("FT8");
    plotter.resize (1500, 400);
    QCoreApplication::processEvents ();
    plotter.setCallLabels ({label ("K1ABC", 1000)});
    QSignalSpy clicked (&plotter, &CPlotter::callClicked);
    plotter.releaseAt ({400, 40});
    QCOMPARE (clicked.size (), 0);
  }

  void shrinkingOrShiftingSpanDropsOffscreenCallLabels ()
  {
    TestablePlotter plotter;
    plotter.setMode ("FT8");
    plotter.setCallsEnabled (true);
    plotter.setBinsPerPixel (4);
    plotter.setStartFreq (200);
    plotter.resize (1200, 400);
    QCoreApplication::processEvents ();

    auto makeFt8 = [] (QString const& call, float freq) {
      auto l = label (call, freq);
      l.width = WaterfallCalls::ft8SignalWidth;
      return l;
    };
    plotter.setCallLabels ({
      makeFt8 ("K1ABC", 500.0f),
      makeFt8 ("W1AW", 1000.0f),
      makeFt8 ("K2DEF", 2400.0f),
      makeFt8 ("N3GHI", 2800.0f),
    });

    // All four stations are inside the initial visible span (~200..3715 Hz).
    QCOMPARE (plotter.shownCallLabels (),
              (QStringList {"K1ABC", "W1AW", "K2DEF", "N3GHI"}));

    // Shrink the width so the right edge (~1665 Hz) excludes K2DEF and N3GHI.
    plotter.resize (500, 400);
    QCoreApplication::processEvents ();
    QCOMPARE (plotter.shownCallLabels (), (QStringList {"K1ABC", "W1AW"}));
    QVERIFY (plotter.callLabelRect ("K2DEF").isNull ());
    QVERIFY (plotter.callLabelRect ("N3GHI").isNull ());

    // Raise Start Hz past K1ABC so it leaves on the left while W1AW stays visible.
    plotter.setStartFreq (700);
    QCoreApplication::processEvents ();
    QCOMPARE (plotter.shownCallLabels (), (QStringList {"W1AW"}));
    QVERIFY (plotter.callLabelRect ("K1ABC").isNull ());

    // Restoring Start Hz and width brings all four labels back over their traces.
    plotter.setStartFreq (200);
    plotter.resize (1200, 400);
    QCoreApplication::processEvents ();
    QCOMPARE (plotter.shownCallLabels (),
              (QStringList {"K1ABC", "W1AW", "K2DEF", "N3GHI"}));
  }
};

QTEST_MAIN (TestJttyWaterfall)
#include "test_jtty_waterfall.moc"
