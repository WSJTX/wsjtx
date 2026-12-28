#include <QtTest>

#include "Decoder/decodedtext.h"
#include "widgets/WaterfallCalls.hpp"

using namespace WaterfallCalls;

namespace {
// What the Wide Graph is fed for a decoded FT8 message
JttyCall callOf (QString const& message, QString const& myCall = "DL3WDG")
{
  auto const f = parseDecodedMessage (message);
  return messageCall (f.destination, f.sender, f.cq, myCall);
}
}

class TestWaterfallCallsFt8 final : public QObject
{
  Q_OBJECT
private slots:
  void theSenderIsLabelled_data ()
  {
    QTest::addColumn<QString> ("message");
    QTest::addColumn<QString> ("call");
    QTest::addColumn<int> ("kind");
    int const cq = int (Kind::Cq), me = int (Kind::Me), own = int (Kind::Own),
      other = int (Kind::Other);
    QTest::newRow ("cq") << "CQ K1ABC FN42" << "K1ABC" << cq;
    QTest::newRow ("cq-dx") << "CQ DX K1ABC FN42" << "K1ABC" << cq;
    QTest::newRow ("cq-region") << "CQ POTA W1AW FN31" << "W1AW" << cq;
    QTest::newRow ("cq-zone") << "CQ 123 K1ABC FN42" << "K1ABC" << cq;
    QTest::newRow ("cq-portable") << "CQ K1ABC/P FN42" << "K1ABC/P" << cq;
    QTest::newRow ("cq-hashed") << "CQ <PJ4/KA1ABC> FK52" << "PJ4/KA1ABC" << cq;
    // a call to somebody else: the station on the air is the SECOND call
    QTest::newRow ("to-other") << "K1ABC W1AW -10" << "W1AW" << other;
    QTest::newRow ("to-other-grid") << "K1ABC W1AW FN31" << "W1AW" << other;
    QTest::newRow ("to-other-rrr") << "K1ABC W1AW RR73" << "W1AW" << other;
    // addressed to us
    QTest::newRow ("to-me") << "DL3WDG K1ABC -12" << "K1ABC" << me;
    QTest::newRow ("to-me-report") << "DL3WDG K1ABC R-05" << "K1ABC" << me;
    QTest::newRow ("to-me-73") << "DL3WDG K1ABC 73" << "K1ABC" << me;
    QTest::newRow ("to-me-portable") << "DL3WDG/P K1ABC -12" << "K1ABC" << me;
    // our own message (heard through Duplex or the Moon)
    QTest::newRow ("own-cq") << "CQ DL3WDG JN68" << "DL3WDG" << own;
    QTest::newRow ("own-reply") << "K1ABC DL3WDG JN68" << "DL3WDG" << own;
    // a Fox's signing off and report: the Fox is the sender
    QTest::newRow ("fox") << "K1ABC RR73; W2XX <KH1/KH7Z> -10" << "KH1/KH7Z" << other;
    QTest::newRow ("fox-to-me") << "DL3WDG RR73; W2XX <KH1/KH7Z> -10" << "KH1/KH7Z" << other;
  }

  void theSenderIsLabelled ()
  {
    QFETCH (QString, message);
    QFETCH (QString, call);
    QFETCH (int, kind);
    auto const found = callOf (message);
    QVERIFY (found.valid ());
    QCOMPARE (found.call, call);
    QCOMPARE (int (found.kind), kind);
  }

  void nothingToLabel_data ()
  {
    QTest::addColumn<QString> ("message");
    QTest::newRow ("unresolved-sender") << "K1ABC <...> RR73";
    QTest::newRow ("unresolved-both") << "<...> <...> 590001 FN20QI";
    QTest::newRow ("free-text") << "HELLO WORLD";
    QTest::newRow ("free-text-73") << "TNX QSO 73";
    QTest::newRow ("empty") << "";
    QTest::newRow ("cq-no-call") << "CQ TEST";
  }

  void nothingToLabel ()
  {
    QFETCH (QString, message);
    QVERIFY (!callOf (message).valid ());
  }

  void myCallMayBeCompoundOrMissing ()
  {
    QCOMPARE (int (callOf ("DL3WDG K1ABC -12", "DL3WDG/P").kind), int (Kind::Me));
    QCOMPARE (int (callOf ("DL3WDG/P K1ABC -12", "dl3wdg").kind), int (Kind::Me));
    QCOMPARE (int (callOf ("DL3WDG K1ABC -12", "").kind), int (Kind::Other));
    QCOMPARE (int (callOf ("CQ K1ABC FN42", "").kind), int (Kind::Cq));
    // our own call as the sender wins over a CQ
    QCOMPARE (int (callOf ("CQ DL3WDG JN68", "DL3WDG").kind), int (Kind::Own));
    // another station on the same base call is not us when the call differs
    QCOMPARE (int (callOf ("K1ABC DL3WD -12", "DL3WDG").kind), int (Kind::Other));
  }

  void labelsAreKeptPerCallAndExpireAfterTwoPeriods ()
  {
    Board board;
    qint64 const hold = holdForPeriod (15.0);
    QCOMPARE (hold, qint64 (35000));
    QVERIFY (board.updateCall (callOf ("CQ K1ABC FN42"), 1000, 0, hold));
    QVERIFY (board.updateCall (callOf ("K1ABC W1AW -10"), 1500, 0, hold));
    QVERIFY (!board.updateCall (callOf ("HELLO WORLD"), 2000, 0, hold));
    QCOMPARE (board.labels (1000).size (), 2);
    // the same station again, now somewhere else: one label, the newest
    QVERIFY (board.updateCall (callOf ("CQ K1ABC FN42"), 1100, 15000, hold));
    auto labels = board.labels (16000);
    QCOMPARE (labels.size (), 2);
    QCOMPARE (labels[0].call, QString ("K1ABC"));
    QCOMPARE (labels[0].freq, 1100.0f);
    QCOMPARE (labels[0].width, ft8SignalWidth);
    // W1AW was last heard at 0: still there at 35 s, gone after
    QCOMPARE (board.labels (35000).size (), 2);
    labels = board.labels (36000);
    QCOMPARE (labels.size (), 1);
    QCOMPARE (labels[0].call, QString ("K1ABC"));
    QCOMPARE (board.labels (15000 + hold + 1).size (), 0);
    QVERIFY (board.isEmpty ());
  }

  void ft4LabelsHoldTwoShortPeriodsAndKeepTheDecodedLine ()
  {
    Board board;
    qint64 const hold = holdForPeriod (7.5);
    QCOMPARE (hold, qint64 (20000));
    QString const line = "103045 -10  0.3 1000 ~  CQ K1ABC FN42";
    QVERIFY (board.updateCall (callOf ("CQ K1ABC FN42"), 1000, 0, hold, ft4SignalWidth, line));
    auto const labels = board.labels (1000);
    QCOMPARE (labels.size (), 1);
    QCOMPARE (labels[0].width, ft4SignalWidth);
    QCOMPARE (labels[0].line, line);
    QCOMPARE (board.labels (20000).size (), 1);
    QCOMPARE (board.labels (20001).size (), 0);
  }

  void removingOneStationKeepsOtherLabels ()
  {
    Board board;
    qint64 const hold = holdForPeriod (15.0);
    QVERIFY (board.updateCall (callOf ("CQ K1ABC/P FN42"), 1000, 0, hold));
    QVERIFY (board.updateCall (callOf ("DL3WDG W1AW -10"), 1500, 0, hold));
    auto const drop = [] (QString const& call, Kind kind) {
      return call == QLatin1String ("K1ABC/P") && kind == Kind::Cq;
    };
    QVERIFY (board.removeCalls (drop));
    QVERIFY (!board.removeCalls (drop));
    auto const labels = board.labels (1000);
    QCOMPARE (labels.size (), 1);
    QCOMPARE (labels[0].call, QStringLiteral ("W1AW"));
    QVERIFY (board.updateCall (callOf ("CQ K1ABC/P FN42"), 1200, 15000, hold));
    QCOMPARE (board.labels (15000).size (), 2);
  }

  void theNewestDecodeLineReplacesTheOld ()
  {
    Board board;
    qint64 const hold = holdForPeriod (15.0);
    board.updateCall (callOf ("CQ K1ABC FN42"), 1000, 0, hold, ft8SignalWidth, "first");
    board.updateCall (callOf ("DL3WDG K1ABC -12"), 1000, 15000, hold, ft8SignalWidth, "second");
    auto const labels = board.labels (16000);
    QCOMPARE (labels.size (), 1);
    QCOMPARE (labels[0].line, QString ("second"));
    QCOMPARE (int (labels[0].kind), int (Kind::Me));
  }

  void competingLabelsKeepTheirOrderWhenDecodedAgain ()
  {
    Board board;
    qint64 const hold = holdForPeriod (15.0);
    board.updateCall (callOf ("CQ DL3ABC FN20"), 1540, 0, hold);
    board.updateCall (callOf ("CQ K1JT FN20"), 1590, 100, hold);
    for (int i = 1; i <= 6; ++i) {                  // each decoded again, newest alternating
      if (i & 1) board.updateCall (callOf ("CQ K1JT FN20"), 1590, 1000 * i, hold);
      else board.updateCall (callOf ("CQ DL3ABC FN20"), 1540, 1000 * i, hold);
      auto const labels = board.labels (1000 * i + 1);
      QCOMPARE (labels.size (), 2);
      QCOMPARE (labels[0].call, QString ("DL3ABC"));
      QCOMPARE (labels[1].call, QString ("K1JT"));
    }
  }

  void priorityIsMyCallThenOwnThenCqThenTheRest ()
  {
    Board board;
    qint64 const hold = holdForPeriod (15.0);
    board.updateCall (callOf ("K1ABC W1AW -10"), 500, 0, hold);          // other
    board.updateCall (callOf ("CQ N2XYZ FN20"), 900, 100, hold);         // cq
    board.updateCall (callOf ("CQ DL3WDG JN68"), 1300, 200, hold);       // own
    board.updateCall (callOf ("DL3WDG K5DEF -12"), 1700, 300, hold);     // me
    auto const labels = board.labels (1000);
    QCOMPARE (labels.size (), 4);
    QCOMPARE (labels[0].call, QString ("K5DEF"));
    QCOMPARE (labels[1].call, QString ("DL3WDG"));
    QCOMPARE (labels[2].call, QString ("N2XYZ"));
    QCOMPARE (labels[3].call, QString ("W1AW"));
  }

  void aCrowdedBandKeepsTheImportantOnes ()
  {
    // FT8 signals 40 Hz apart: the labels (about 45 px) overlap
    Board board;
    qint64 const hold = holdForPeriod (15.0);
    board.updateCall (callOf ("K1ABC W1AW -10"), 1000, 0, hold);         // other
    board.updateCall (callOf ("DL3WDG K5DEF -12"), 1040, 100, hold);     // me
    auto const labels = board.labels (1000);
    auto const placed = place (labels,
                               [] (double f) {return f;},            // 1 px per Hz
                               [] (QString const&) {return 60.0;}, 3000, 1);
    QCOMPARE (placed.size (), 1);                // one row: only one fits
    QCOMPARE (labels[placed[0].index].call, QString ("K5DEF"));
  }

  void signalWidthCentresTheLabelOnTheSignal ()
  {
    Label l;
    l.call = "K1ABC";
    l.freq = 1000;
    l.width = ft8SignalWidth;
    auto const placed = place ({l}, [] (double f) {return f;},
                               [] (QString const&) {return 40.0;}, 3000);
    QCOMPARE (placed.size (), 1);
    QCOMPARE (placed[0].xCentre, 1021.875);      // midway between tones 4 and 5 of 8 (lowest + 3.5 x 6.25 Hz)
  }
};

QTEST_GUILESS_MAIN (TestWaterfallCallsFt8)
#include "test_waterfall_calls_ft8.moc"
