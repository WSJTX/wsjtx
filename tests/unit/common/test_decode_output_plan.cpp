#include <QtTest>

#include <functional>

#include "DecodeOutputPlan.hpp"
#include "TxLog.hpp"
#include "Decoder/decodedtext.h"

class TestDecodeOutputPlan final
  : public QObject
{
  Q_OBJECT

  using ActionKind = DecodeOutputPlan::ActionKind;
  using SpecOp = SpecialOperatingActivity;

  enum FilterOption
  {
    InitiallyFiltered = 1 << 0,
    AlwaysPass = 1 << 1,
    Blacklist = 1 << 2,
    Whitelist = 1 << 3,
    Bypass = 1 << 4,
    WaitAndPounceOnly = 1 << 5,
    ScoringPounce = 1 << 6,
    NonScoringPounce = 1 << 7,
    HideIgnored = 1 << 8,
    HideWorkedToday = 1 << 9
  };

  enum FilterOutcome
  {
    KeywordFiltered = 1 << 0,
    FinallyFiltered = 1 << 1,
    ContinueProcessing = 1 << 2,
    AlwaysPassed = 1 << 3,
    ResetPounceScores = 1 << 4,
    DisplayLeft = 1 << 5
  };

  static QString actionName(ActionKind kind)
  {
    switch (kind) {
    case ActionKind::ShowQsyMessage: return "qsy";
    case ActionKind::AccumulateFoxActivity: return "fox-activity";
    case ActionKind::IncrementDecodeCount: return "count";
    case ActionKind::WriteAll: return "all.txt";
    case ActionKind::UploadWsprSpot: return "wspr";
    case ActionKind::UpdateArrlActivity: return "arrl";
    case ActionKind::FlushFoxActivity: return "flush-fox";
    }
    return "unknown";
  }

  static QStringList actionNames(QVector<DecodeOutputPlan::Action> const& actions)
  {
    QStringList names;
    for (auto const& action : actions) names.append(actionName(action.kind));
    return names;
  }

  static DecodeOutputPlan::PreparationContext preparationContext()
  {
    DecodeOutputPlan::PreparationContext context;
    context.mode = "FT8";
    context.myCall = "K1ABC";
    context.qsyEnabled = true;
    return context;
  }

  static DecodeOutputPlan::RoutingContext routingContext()
  {
    DecodeOutputPlan::RoutingContext context;
    context.mode = "FT8";
    context.myCall = "K1ABC";
    context.baseCall = "K1ABC";
    context.hisCall = "W1AW";
    context.rxFrequency = 1500;
    context.wideGraphRxFrequency = 1500;
    return context;
  }

private slots:
  void hiddenRowsStartPeriodWithoutConsumingSeparator()
  {
    DecodeOutputPlan::BandActivityPeriod period;
    QDate const day {2026, 12, 12};
    QVERIFY(period.begin(day, "120000", "FT8"));
    QVERIFY(!period.begin(day, "120000", "FT8"));
    QVERIFY(period.separatorPending());
    period.separatorInserted();
    QVERIFY(!period.begin(day, "120000", "FT8"));
    QVERIFY(!period.separatorPending());

    // No separator is consumed in an entirely hidden period or with spacers disabled.
    QVERIFY(period.begin(day, "120015", "FT8"));
    QVERIFY(!period.begin(day, "120015", "FT8"));
    QVERIFY(period.begin(day, "120030", "FT8"));
    QVERIFY(period.separatorPending());
    QVERIFY(period.begin(day.addDays(1), "120030", "FT8"));
    QVERIFY(period.begin(day.addDays(1), "120030", "MSK144"));
  }

  void wireFormatRegressionCorpus_data()
  {
    QTest::addColumn<QByteArray>("rawLine");
    QTest::addColumn<QByteArray>("expectedNormalizedLine");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<int>("specOp");
    QTest::addColumn<bool>("activeStationsAvailable");
    QTest::addColumn<int>("expectedDisposition");
    QTest::addColumn<bool>("expectedAveraged");
    QTest::addColumn<int>("expectedAverageCount");
    QTest::addColumn<bool>("expectedFrequencySpread");
    QTest::addColumn<float>("expectedSpread");
    QTest::addColumn<bool>("expectedDecoded");
    QTest::addColumn<int>("expectedSingleDecodes");
    QTest::addColumn<int>("expectedAveragedDecodes");
    QTest::addColumn<QStringList>("expectedActions");

    auto legacyNormalized = [] (QByteArray line) {
      line.insert(qMin(44, line.size()), QByteArray(14, ' '));
      return line;
    };
    auto addRow = [] (char const * name, QByteArray const& rawLine,
                      QByteArray const& normalizedLine, QString const& mode,
                      SpecOp specOp, bool activeStationsAvailable,
                      DecodeOutputPlan::LineDisposition disposition,
                      bool averaged, int averageCount, bool haveSpread, float spread,
                      bool decoded, int singleDecodes, int averagedDecodes,
                      QStringList const& actions) {
      QTest::newRow(name) << rawLine << normalizedLine << mode << static_cast<int>(specOp)
                          << activeStationsAvailable << static_cast<int>(disposition)
                          << averaged << averageCount << haveSpread << spread << decoded
                          << singleDecodes << averagedDecodes << actions;
    };

    using Disposition = DecodeOutputPlan::LineDisposition;
    QStringList const decodeActions {"qsy", "count", "all.txt"};
    QStringList const finishActions {"qsy"};

    QByteArray const ft8 {
      "133430  -2 -0.8 1197 ~  CQ F5RXL IN94                           \r\n"};
    addRow("real FT8", ft8, ft8.left(ft8.size() - 2), "FT8", SpecOp::NONE, false,
           Disposition::Decode, false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const ft8Ap = QByteArray {"060500 -10  0.3 1500 ~  "}
      + QByteArray {"CQ W1AW FN31"}.leftJustified(36, ' ') + "? a7\n";
    addRow("FT8 AP low confidence", ft8Ap, ft8Ap.left(ft8Ap.size() - 1),
           "FT8", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const ft4 {
      "000002 -10 -0.2  296 +  N1TRK N4FKH 569 VA                      \n"};
    addRow("real FT4 contest", ft4, ft4.left(ft4.size() - 1),
           "FT4", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const jt9 {"1742  -5  1.2 1505 @  JA1KAU PD0JAC -23     \n"};
    auto jt9Normalized = jt9.left(jt9.size() - 1);
    addRow("real JT9", jt9, legacyNormalized(jt9Normalized),
           "JT9", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const jt65 = QByteArray {"2343 -11  0.8 1259 #  "}
      + QByteArray {"YV6BFE F6GUU R-08"}.leftJustified(22, ' ') + "    \n";
    auto jt65Normalized = jt65.left(jt65.size() - 1);
    addRow("ordinary JT65", jt65, legacyNormalized(jt65Normalized),
           "JT65", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const jt65Average = QByteArray {"2343 -18  0.3 1500 #  "}
      + QByteArray {"K1ABC W1AW R-10"}.leftJustified(22, ' ') + " d22\n";
    auto jt65AverageNormalized = jt65Average.left(jt65Average.size() - 1);
    addRow("averaged deep JT65", jt65Average, legacyNormalized(jt65AverageNormalized),
           "JT65", SpecOp::NONE, false, Disposition::Decode,
           true, 2, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const jt65NumericOnly {"2343 -20  0.3 1500\n"};
    auto jt65NumericOnlyNormalized = jt65NumericOnly.left(jt65NumericOnly.size() - 1);
    addRow("numeric-only JT65", jt65NumericOnly,
           legacyNormalized(jt65NumericOnlyNormalized),
           "JT65", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const q65 {
      "1621 -24  2.8  697 :  W7GJ N8JX EN73                        q0 \n"};
    addRow("real long-period Q65", q65, q65.left(q65.size() - 1),
           "Q65", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const q65Average = QByteArray {"060500 -20  0.3 1500 :  "}
      + QByteArray {"K1ABC W1AW R-10"}.leftJustified(37, ' ') + " q23\n";
    addRow("short-period averaged Q65", q65Average,
           q65Average.left(q65Average.size() - 1),
           "Q65", SpecOp::NONE, false, Disposition::Decode,
           true, 3, false, 0.0f, false, 0, 0, decodeActions);
    auto q65CopiedAverage = q65Average;
    q65CopiedAverage.replace("q23", "q23#");
    addRow("short-period copied averaged Q65", q65CopiedAverage,
           q65CopiedAverage.left(q65CopiedAverage.size() - 1),
           "Q65", SpecOp::NONE, false, Disposition::Decode,
           true, 3, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const fst4Short = QByteArray {"060500 -18  0.3 1500 `  "}
      .append(QByteArray {"CQ W1AW FN31"}.leftJustified(37, ' '))
      .append("   ").leftJustified(70, ' ');
    addRow("short-period FST4", fst4Short + "\n", fst4Short,
           "FST4", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray fst4Spread = QByteArray {"0058  16  0.4 1331 `  "}
      .append(QByteArray {"CQ K9KFR EN71"}.leftJustified(37, ' '))
      .append("   ").leftJustified(70, ' ');
    fst4Spread.replace(64, 6, " 1.250");
    addRow("long-period FST4 spread", fst4Spread + "\n", fst4Spread.left(64),
           "FST4", SpecOp::NONE, false, Disposition::Decode,
           false, 0, true, 1.25f, false, 0, 0, decodeActions);

    QByteArray const fst4w = QByteArray {"0058 -20  0.4 1500 `  "}
      .append(QByteArray {"CQ W1AW FN31"}.leftJustified(37, ' '))
      .append("   ").leftJustified(70, ' ');
    addRow("accepted FST4W", fst4w + "\n", fst4w,
           "FST4W", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0,
           {"qsy", "count", "all.txt", "wspr"});

    QByteArray const msk144 {
      "120500   8  8.7 1488 &  K1JT WA4CQG EM72                                        \n"};
    auto msk144Normalized = msk144.left(msk144.size() - 1);
    addRow("real MSK144", msk144, legacyNormalized(msk144Normalized),
           "MSK144", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const fox = QByteArray {"060500 -10  0.3 1500 ~  "}
      + QByteArray {"K1ABC RR73; W9XYZ <KH1DX> -12"}.leftJustified(37, ' ') + "   \n";
    addRow("FOX dual reply", fox, fox.left(fox.size() - 1),
           "FT8", SpecOp::FOX, true, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0,
           {"qsy", "fox-activity", "count", "all.txt"});

    QByteArray const hound {"060500 -10  0.3 1500 ~  $VERIFY$ KH1DX 920749\n"};
    addRow("variable-length SuperFox Hound", hound, hound.left(hound.size() - 1),
           "FT8", SpecOp::HOUND, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const completion {"<DecodeFinished>   0  14        0\n"};
    addRow("ordinary completion", completion, completion.left(completion.size() - 1),
           "FT8", SpecOp::NONE, false, Disposition::Finish,
           false, 0, false, 0.0f, true, 0, 0, finishActions);

    QByteArray const q65Completion {"<DecodeFinished>   1   6     2003\n"};
    addRow("packed Q65 completion", q65Completion,
           q65Completion.left(q65Completion.size() - 1),
           "Q65", SpecOp::NONE, false, Disposition::Finish,
           false, 0, false, 0.0f, true, 2, 3, finishActions);

    QByteArray const truncatedRecord {"060500 -20  0.3 1500\n"};
    addRow("truncated decode record", truncatedRecord,
           truncatedRecord.left(truncatedRecord.size() - 1),
           "FT8", SpecOp::NONE, false, Disposition::Decode,
           false, 0, false, 0.0f, false, 0, 0, decodeActions);

    QByteArray const truncatedCompletion {"<DecodeFinished>\n"};
    addRow("truncated completion", truncatedCompletion,
           truncatedCompletion.left(truncatedCompletion.size() - 1),
           "FT8", SpecOp::NONE, false, Disposition::Finish,
           false, 0, false, 0.0f, false, 0, 0, finishActions);
  }

  void wireFormatRegressionCorpus()
  {
    QFETCH(QByteArray, rawLine);
    QFETCH(QByteArray, expectedNormalizedLine);
    QFETCH(QString, mode);
    QFETCH(int, specOp);
    QFETCH(bool, activeStationsAvailable);
    QFETCH(int, expectedDisposition);
    QFETCH(bool, expectedAveraged);
    QFETCH(int, expectedAverageCount);
    QFETCH(bool, expectedFrequencySpread);
    QFETCH(float, expectedSpread);
    QFETCH(bool, expectedDecoded);
    QFETCH(int, expectedSingleDecodes);
    QFETCH(int, expectedAveragedDecodes);
    QFETCH(QStringList, expectedActions);

    auto context = preparationContext();
    context.mode = mode;
    context.specOp = static_cast<SpecOp>(specOp);
    context.activeStationsAvailable = activeStationsAvailable;

    auto const plan = DecodeOutputPlan::prepareLine(rawLine, context);

    QCOMPARE(plan.rawLine, rawLine);
    QCOMPARE(plan.normalizedLine, expectedNormalizedLine);
    QCOMPARE(static_cast<int>(plan.disposition), expectedDisposition);
    QVERIFY(plan.reason.isEmpty());
    if (expectedDisposition == static_cast<int>(DecodeOutputPlan::LineDisposition::Decode)) {
      QCOMPARE(plan.logicMessage.string(), plan.decodedForLogic);
    } else {
      QVERIFY(plan.logicMessage.string().isEmpty());
    }
    QCOMPARE(plan.averaged, expectedAveraged);
    QCOMPARE(plan.averageCount, expectedAverageCount);
    QCOMPARE(plan.haveFrequencySpread, expectedFrequencySpread);
    QCOMPARE(plan.frequencySpread, expectedSpread);
    QCOMPARE(plan.batchHasDecodes, expectedDecoded);
    QCOMPARE(plan.q65SingleDecodes, expectedSingleDecodes);
    QCOMPARE(plan.q65AveragedDecodes, expectedAveragedDecodes);
    QCOMPARE(actionNames(plan.actions), expectedActions);
  }

  void preparedMessageFields_data()
  {
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<int>("kind");
    QTest::addColumn<QString>("destination");
    QTest::addColumn<QString>("sender");
    QTest::addColumn<QString>("grid");
    QTest::addColumn<int>("exchangeKind");
    QTest::addColumn<QString>("exchange");

    QTest::newRow("JT65 shorthand")
      << QByteArray {"2343 -11  0.8 1259 #  73"} << QString {}
      << int(DECODER_MESSAGE_TEXT) << QString {} << QString {} << QString {}
      << int(DECODER_EXCHANGE_SIGNOFF) << QString {"73"};
    auto const spreadLine = QByteArray {"0058 -20  0.4 1500 `  PJ2/W1AW FN42 30"}.leftJustified(64, ' ') + " 1.250";
    QTest::newRow("FST4W beacon with frequency spread")
      << spreadLine << QString {"FST4W"} << int(DECODER_MESSAGE_BEACON)
      << QString {} << QString {"PJ2/W1AW"} << QString {"FN42"}
      << int(DECODER_EXCHANGE_POWER) << QString {"30"};
    QTest::newRow("FST4 directed with frequency spread")
      << spreadLine << QString {"FST4"} << int(DECODER_MESSAGE_DIRECTED)
      << QString {"PJ2/W1AW"} << QString {"FN42"} << QString {}
      << int(DECODER_EXCHANGE_OTHER) << QString {"30"};
  }

  void preparedMessageFields()
  {
    QFETCH(QByteArray, line);
    QFETCH(QString, mode);
    QFETCH(int, kind);
    QFETCH(QString, destination);
    QFETCH(QString, sender);
    QFETCH(QString, grid);
    QFETCH(int, exchangeKind);
    QFETCH(QString, exchange);

    auto context = preparationContext();
    context.mode = mode;
    auto const plan = DecodeOutputPlan::prepareLine(line, context);
    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Decode);
    QCOMPARE(plan.haveFrequencySpread, mode.startsWith("FST4"));
    for (auto const* message : {&plan.originalMessage, &plan.logicMessage}) {
      auto const& fields = message->fields();
      QCOMPARE(fields.kind, kind);
      QCOMPARE(fields.destination, destination);
      QCOMPARE(fields.sender, sender);
      QCOMPARE(fields.grid, grid);
      QCOMPARE(fields.exchangeKind, exchangeKind);
      QCOMPARE(fields.exchange, exchange);
    }
  }

  void validityRejectionMatrix_data()
  {
    QTest::addColumn<QByteArray>("rawLine");
    QTest::addColumn<bool>("reduceFalseDecodes");
    QTest::addColumn<int>("specOp");
    QTest::addColumn<bool>("diskData");
    QTest::addColumn<bool>("noA7Decodes");
    QTest::addColumn<int>("expectedDisposition");
    QTest::addColumn<QString>("expectedReason");
    QTest::addColumn<QStringList>("expectedActions");

    auto const decode = static_cast<int>(DecodeOutputPlan::LineDisposition::Decode);
    auto const ignore = static_cast<int>(DecodeOutputPlan::LineDisposition::Ignore);
    auto const none = static_cast<int>(SpecOp::NONE);
    auto const hound = static_cast<int>(SpecOp::HOUND);
    auto const fox = static_cast<int>(SpecOp::FOX);
    QStringList const acceptedActions {"qsy", "count", "all.txt"};
    QStringList const rejectedActions {"qsy"};

    auto addRow = [&] (char const * name, QByteArray const& line, bool reduce,
                       int operation, bool disk, bool suppressA7, int disposition,
                       QString const& reason, QStringList const& actions) {
      QTest::newRow(name) << line << reduce << operation << disk << suppressA7
                          << disposition << reason << actions;
    };

    QString const suspiciousReason {"suspicious low-SNR decode rejected"};
    addRow("two hashes below -12", "060500 -13  0.3 1500 ~  <W1AW> <K1ABC> R-10",
           false, none, false, false, ignore, suspiciousReason, rejectedActions);
    addRow("two portable calls below -12", "060500 -13  0.3 1500 ~  W1AW/P K1ABC/P R-10",
           false, none, false, false, ignore, suspiciousReason, rejectedActions);
    addRow("two rover calls below -12", "060500 -13  0.3 1500 ~  W1AW/R K1ABC/R R-10",
           false, none, false, false, ignore, suspiciousReason, rejectedActions);
    addRow("rover question below -12", "060500 -13  0.3 1500 ~  W1AW/R K1ABC ?",
           false, none, false, false, ignore, suspiciousReason, rejectedActions);
    addRow("semicolon report below -12", "060500 -13  0.3 1500 ~  W1AW; K1ABC R -10",
           false, none, false, false, ignore, suspiciousReason, rejectedActions);
    addRow("suspicious shape at -12", "060500 -12  0.3 1500 ~  <W1AW> <K1ABC> R-10",
           false, none, false, false, decode, {}, acceptedActions);

    QString const reduceReason {"reduce-false-decodes rule rejected line"};
    addRow("suspicious shape at -16 enabled", "060500 -16  0.3 1500 ~  ABCDEFGH K1ABC -10",
           true, none, false, false, ignore, reduceReason, rejectedActions);
    addRow("suspicious shape at -16 disabled", "060500 -16  0.3 1500 ~  ABCDEFGH K1ABC -10",
           false, none, false, false, decode, {}, acceptedActions);
    addRow("suspicious shape at -15", "060500 -15  0.3 1500 ~  ABCDEFGH K1ABC -10",
           true, none, false, false, decode, {}, acceptedActions);
    addRow("rover report at -18", "060500 -18  0.3 1500 ~  W1AW/R K1ABC -10",
           true, none, false, false, decode, {}, acceptedActions);
    addRow("rover report below -18", "060500 -19  0.3 1500 ~  W1AW/R K1ABC -10",
           true, none, false, false, ignore, reduceReason, rejectedActions);
    addRow("3-dot timing shape at -15", "060500 -15  3.1 1500 ~  CQ W1AW FN31",
           true, none, false, false, decode, {}, acceptedActions);
    addRow("2-dot timing shape below -15", "060500 -16  2.1 1500 ~  CQ W1AW FN31",
           true, none, false, false, ignore, reduceReason, rejectedActions);
    addRow("3-dot timing shape at -20", "060500 -20  3.1 1500 ~  CQ W1AW FN31",
           true, none, false, false, ignore, reduceReason, rejectedActions);
    addRow("2-dot timing shape below -20", "060500 -21  2.1 1500 ~  CQ W1AW FN31",
           true, none, false, false, ignore, reduceReason, rejectedActions);

    addRow("ordinary low-SNR CQ", "060500 -24  0.3 1500 ~  CQ W1AW FN31",
           true, none, false, false, decode, {}, acceptedActions);
    addRow("ordinary low-SNR direct report", "060500 -24  0.3 1500 ~  K1ABC W1AW -10",
           true, none, false, false, decode, {}, acceptedActions);
    addRow("hound bypasses suspicious low-SNR", "060500 -24  0.3 1500 ~  <W1AW> <K1ABC> R-10",
           false, hound, false, false, decode, {}, acceptedActions);
    addRow("hound bypasses reduce false decodes", "060500 -24  0.3 1500 ~  ABCDEFGH K1ABC -10",
           true, hound, false, false, decode, {}, acceptedActions);

    QString const a7Reason {"a7 decode rejected"};
    addRow("a7 suppression", "060500 -10  0.3 1500 ~  W1AW K1ABC -10 a7",
           false, none, false, true, ignore, a7Reason, rejectedActions);
    addRow("disk data bypasses a7 suppression", "060500 -10  0.3 1500 ~  W1AW K1ABC -10 a7",
           false, none, true, true, decode, {}, acceptedActions);
    addRow("special operation CQ a7 exemption", "060500 -10  0.3 1500 ~  CQ W1AW FN31 a7",
           false, fox, false, false, decode, {}, acceptedActions);
    addRow("special operation R a7 exemption", "060500 -10  0.3 1500 ~  W1AW K1ABC R -10 a7",
           false, fox, false, false, decode, {}, acceptedActions);
    addRow("special operation RR73 a7 exemption", "060500 -10  0.3 1500 ~  W1AW K1ABC RR73 a7",
           false, fox, false, false, decode, {}, acceptedActions);
  }

  void validityRejectionMatrix()
  {
    QFETCH(QByteArray, rawLine);
    QFETCH(bool, reduceFalseDecodes);
    QFETCH(int, specOp);
    QFETCH(bool, diskData);
    QFETCH(bool, noA7Decodes);
    QFETCH(int, expectedDisposition);
    QFETCH(QString, expectedReason);
    QFETCH(QStringList, expectedActions);

    auto context = preparationContext();
    context.reduceFalseDecodes = reduceFalseDecodes;
    context.specOp = static_cast<SpecOp>(specOp);
    context.diskData = diskData;
    context.noA7Decodes = noA7Decodes;

    auto const plan = DecodeOutputPlan::prepareLine(rawLine, context);

    QCOMPARE(static_cast<int>(plan.disposition), expectedDisposition);
    QCOMPARE(plan.reason, expectedReason);
    QCOMPARE(actionNames(plan.actions), expectedActions);
  }

  void preparationActionInvariants_data()
  {
    QTest::addColumn<QByteArray>("rawLine");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<int>("specOp");
    QTest::addColumn<bool>("activeStationsAvailable");
    QTest::addColumn<bool>("noA7Decodes");
    QTest::addColumn<bool>("noOwnCall");
    QTest::addColumn<bool>("displayPoints");
    QTest::addColumn<int>("expectedDisposition");
    QTest::addColumn<QStringList>("expectedEarlyActions");
    QTest::addColumn<bool>("expectedUpdate");

    auto addRow = [] (char const * name, QByteArray const& rawLine, QString const& mode,
                      SpecOp specOp, bool activeStationsAvailable, bool noA7Decodes,
                      bool noOwnCall, bool displayPoints,
                      DecodeOutputPlan::LineDisposition disposition,
                      QStringList const& earlyActions, bool update = false) {
      QTest::newRow(name) << rawLine << mode << static_cast<int>(specOp)
                          << activeStationsAvailable << noA7Decodes << noOwnCall
                          << displayPoints << static_cast<int>(disposition)
                          << earlyActions << update;
    };

    using Disposition = DecodeOutputPlan::LineDisposition;
    addRow("ignored false decode", "060500 -13  0.3 1500 ~  <W1AW> <K1ABC> R-10\n",
           "FT8", SpecOp::NONE, false, false, false, false,
           Disposition::Ignore, {"qsy"});
    addRow("rejected FOX a7 retains early actions",
           "060500 -10  0.3 1500 ~  W1AW K1ABC -10 a7\n",
           "FT8", SpecOp::FOX, true, true, false, false,
           Disposition::Ignore, {"qsy", "fox-activity"});
    addRow("decode completion", "<DecodeFinished>   1   6     2003\n",
           "FT8", SpecOp::NONE, false, false, false, false,
           Disposition::Finish, {"qsy"});
    addRow("FST4W completion", "<DecodeFinished>   0   0        0\n",
           "FST4W", SpecOp::NONE, false, false, false, false,
           Disposition::Finish, {"qsy"});
    addRow("ignored FST4W own call", "060500 -10  0.3 1500 `  CQ K1ABC FN31\n",
           "FST4W", SpecOp::NONE, false, false, true, false,
           Disposition::Ignore, {"qsy"});
    addRow("accepted FST4W ordinary decode", "060500 -10  0.3 1500 `  CQ W1AW FN31\n",
           "FST4W", SpecOp::NONE, false, false, false, false,
           Disposition::Decode, {"qsy"});
    addRow("accepted FT8 display-points update", "060500 -10  0.3 1500 ~  CQ W1AW FN31\n",
           "FT8", SpecOp::NONE, false, false, false, true,
           Disposition::Decode, {"qsy"}, true);
  }

  void preparationActionInvariants()
  {
    QFETCH(QByteArray, rawLine);
    QFETCH(QString, mode);
    QFETCH(int, specOp);
    QFETCH(bool, activeStationsAvailable);
    QFETCH(bool, noA7Decodes);
    QFETCH(bool, noOwnCall);
    QFETCH(bool, displayPoints);
    QFETCH(int, expectedDisposition);
    QFETCH(QStringList, expectedEarlyActions);
    QFETCH(bool, expectedUpdate);

    auto context = preparationContext();
    context.mode = mode;
    context.specOp = static_cast<SpecOp>(specOp);
    context.activeStationsAvailable = activeStationsAvailable;
    context.noA7Decodes = noA7Decodes;
    context.noOwnCall = noOwnCall;
    context.displayPoints = displayPoints;

    auto const plan = DecodeOutputPlan::prepareLine(rawLine, context);
    auto const names = actionNames(plan.actions);
    QStringList earlyActions;
    for (auto const& action : plan.actions) {
      if (action.kind == ActionKind::ShowQsyMessage
          || action.kind == ActionKind::AccumulateFoxActivity) {
        earlyActions.append(actionName(action.kind));
        QCOMPARE(action.text, QString {rawLine});
      }
    }

    bool const accepted = expectedDisposition
      == static_cast<int>(DecodeOutputPlan::LineDisposition::Decode);
    QCOMPARE(static_cast<int>(plan.disposition), expectedDisposition);
    QCOMPARE(earlyActions, expectedEarlyActions);
    QCOMPARE(names.count("count"), accepted ? 1 : 0);
    QCOMPARE(names.count("all.txt"), accepted ? 1 : 0);
    QCOMPARE(names.count("wspr"), accepted && mode == "FST4W" ? 1 : 0);
    QCOMPARE(names.count("arrl"), expectedUpdate ? 1 : 0);
    QVERIFY(!names.contains("flush-fox"));
  }

  void retainsRawFoxActivityBeforeRejectedA7Decode()
  {
    auto context = preparationContext();
    context.specOp = SpecOp::FOX;
    context.activeStationsAvailable = true;
    context.noA7Decodes = true;
    QByteArray const rawLine {"060500 -20  0.3 1500 ~  CQ W1AW FN31 a7\n"};

    auto const plan = DecodeOutputPlan::prepareLine(rawLine, context);

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Ignore);
    QCOMPARE(plan.reason, QString {"a7 decode rejected"});
    QCOMPARE(actionNames(plan.actions), QStringList({"qsy", "fox-activity"}));
  }

  void displayPointsRemovesA7BeforeFalseDecodeClassification()
  {
    auto context = preparationContext();
    context.displayPoints = true;
    context.noA7Decodes = true;
    QByteArray const line {"060500 -20  0.3 1500 ~  CQ W1AW FN31 a7"};

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Decode);
    QVERIFY(!plan.normalizedLine.contains("a7"));
  }

  void wantedOnlyFoxActivityRetainsRawNewline()
  {
    auto context = preparationContext();
    context.specOp = SpecOp::FOX;
    context.activeStationsAvailable = true;
    context.activeStationsWantedOnly = true;
    QByteArray const line {"060500 -10  0.3 1500 ~  W1AW K1ABC -10\n"};

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QCOMPARE(actionNames(plan.actions).first(), QString {"qsy"});
    QCOMPARE(actionNames(plan.actions).at(1), QString {"fox-activity"});
    QCOMPARE(plan.actions.at(1).text, QString {line});
  }

  void ignoresFst4wOwnCallAfterQsyInspection()
  {
    auto context = preparationContext();
    context.mode = "FST4W";
    context.noOwnCall = true;
    QByteArray const rawLine {"060500 -10  0.3 1500 `  CQ K1ABC FN31\n"};

    auto const plan = DecodeOutputPlan::prepareLine(rawLine, context);

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Ignore);
    QCOMPARE(actionNames(plan.actions), QStringList({"qsy"}));

  }

  void legacyPaddingDoesNotChangeDecodedRepresentations()
  {
    auto context = preparationContext();
    context.mode = "JT65";
    QByteArray const line {
      "0605 -10  0.3 1500 #  TU; K1ABC W1AW R-10                    "};

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QCOMPARE(plan.normalizedLine.size(), line.size() + 14);
    QCOMPARE(plan.decodedOriginal, QString {line});
    QVERIFY(plan.decodedOriginal.contains("TU; "));
    QVERIFY(!plan.decodedForLogic.contains("TU; "));
    QCOMPARE(plan.logicMessage.string(), plan.decodedForLogic);
  }

  void rejectsEarlyDuplicateBeforeLogging()
  {
    auto context = preparationContext();
    context.nominalFrequency = 50313000;
    QByteArray const line {"060500 -20  0.3 1500 ~  CQ W1AW FN31"};
    context.earlyDecodeKeys.insert(DecodeOutputPlan::duplicateKey(DecodedText {QString::fromUtf8(line)}));

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Ignore);
    QCOMPARE(plan.reason, QString {"early duplicate rejected"});
    QCOMPARE(actionNames(plan.actions), QStringList({"qsy"}));

    auto const annotated = line + QByteArray {" a3"};
    auto const annotatedPlan = DecodeOutputPlan::prepareLine(annotated, context);
    QCOMPARE(annotatedPlan.disposition, DecodeOutputPlan::LineDisposition::Ignore);

    context.earlyDecodeKeys.clear();
    context.earlyDecodeKeys.insert("K1ABC OH6OKSA R-13");
    auto const distinctReport = DecodeOutputPlan::prepareLine(
      "060500 -20  0.3 1500 ~  K1ABC OH6OKSA R-15", context);
    QCOMPARE(distinctReport.disposition, DecodeOutputPlan::LineDisposition::Decode);

    context.earlyDecodeKeys.clear();
    auto const malformed = DecodeOutputPlan::prepareLine(
      "060500 -10  0.3 1500 ~  C8K <<OH6OKSA>> R-13", context);
    auto const malformedKey = DecodeOutputPlan::duplicateKey(malformed.logicMessage);
    QVERIFY(malformedKey.isEmpty());
    context.earlyDecodeKeys.insert(malformedKey);
    auto const validAcknowledgement = DecodeOutputPlan::prepareLine(
      "060500 -10  0.3 1500 ~  C8K <OH6OKSA> R-13", context);
    QCOMPARE(validAcknowledgement.disposition, DecodeOutputPlan::LineDisposition::Decode);
    QCOMPARE(DecodeOutputPlan::duplicateKey(validAcknowledgement.logicMessage),
             QString {"C8K OH6OKSA R-13"});
  }

  void shortLineIsNotAnEarlyDuplicate()
  {
    auto context = preparationContext();
    context.nominalFrequency = 50313000;
    context.earlyDecodeKeys.insert("CQ W1AW FN31");
    QByteArray const line {"060500 -20  0.3 1500"};

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Decode);
  }

  void decodeFinishedIsDetectedBeforeDuplicateRejection()
  {
    auto context = preparationContext();
    context.nominalFrequency = 50313000;
    QByteArray const line {"<DecodeFinished>   1   6     2003"};
    context.earlyDecodeKeys.insert(QString::fromUtf8(line));

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Finish);
    QVERIFY(plan.batchHasDecodes);
  }

  void parsesAveragingMarkers_data()
  {
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<int>("count");
    QTest::newRow("f2") << QByteArray {"0605 -10  0.3 1500 #  K1ABC W1AW R-10 f2"} << 2;
    QTest::newRow("f-star") << QByteArray {"0605 -10  0.3 1500 #  K1ABC W1AW R-10 f*"} << 10;
    QTest::newRow("d2") << QByteArray {"0605 -10  0.3 1500 #  K1ABC W1AW R-10 d 2"} << 2;
    QTest::newRow("a2") << QByteArray {"0605 -10  0.3 1500 #  K1ABC W1AW R-10 a 2"} << 2;
    QTest::newRow("q2") << QByteArray {"0605 -10  0.3 1500 #  K1ABC W1AW R-10 q 2"} << 2;
  }

  void parsesAveragingMarkers()
  {
    QFETCH(QByteArray, line);
    QFETCH(int, count);
    auto context = preparationContext();
    context.mode = "JT65";

    auto const plan = DecodeOutputPlan::prepareLine(line, context);

    QVERIFY(plan.averaged);
    QCOMPARE(plan.averageCount, count);
  }

  void decodeFinishedWireFormats_data()
  {
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<bool>("decoded");
    QTest::addColumn<int>("singleDecodes");
    QTest::addColumn<int>("averagedDecodes");

    QTest::newRow("ft8 fixture")
      << QByteArray {"<DecodeFinished>   0  14        0"} << true << 0 << 0;
    QTest::newRow("jt9 fixture")
      << QByteArray {"<DecodeFinished>   0   6        0"} << true << 0 << 0;
    QTest::newRow("msk144 no messages")
      << QByteArray {"<DecodeFinished>   0   0        0"} << false << 0 << 0;
    QTest::newRow("q65 packed counts")
      << QByteArray {"<DecodeFinished>   1   6     2003"} << true << 2 << 3;
  }

  void decodeFinishedWireFormats()
  {
    QFETCH(QByteArray, line);
    QFETCH(bool, decoded);
    QFETCH(int, singleDecodes);
    QFETCH(int, averagedDecodes);

    auto const plan = DecodeOutputPlan::prepareLine(line, preparationContext());

    QCOMPARE(plan.disposition, DecodeOutputPlan::LineDisposition::Finish);
    QCOMPARE(plan.batchHasDecodes, decoded);
    QCOMPARE(plan.q65SingleDecodes, singleDecodes);
    QCOMPARE(plan.q65AveragedDecodes, averagedDecodes);
    QCOMPARE(actionNames(plan.actions), QStringList({"qsy"}));
  }

  void keywordFiltersPreserveLiteralValues_data()
  {
    QTest::addColumn<QString>("message");
    QTest::addColumn<QString>("keyword");
    QTest::addColumn<bool>("payloadOnly");
    QTest::addColumn<bool>("matched");

    QTest::newRow("space excludes RR73") << "K1ABC W1AW RR73" << " 73" << false << false;
    QTest::newRow("space includes 73") << "K1ABC W1AW 73" << " 73" << false << true;
    QTest::newRow("whitespace is literal") << "CQ W1AW FN31" << " " << false << true;
    QTest::newRow("empty is ignored") << "CQ W1AW FN31" << "" << false << false;
    QTest::newRow("case is significant") << "CQ W1AW FN31" << "w1aw" << false << false;
    QTest::newRow("metacharacters are literal") << "CQ W1AW FN31" << "W1.*" << false << false;
    QTest::newRow("payload prefix") << "CQ W1AW FN31" << "W1" << true << true;
    QTest::newRow("payload leading space") << "CQ W1AW FN31" << " W1" << true << false;
    QTest::newRow("payload trailing space") << "CQ W1AW FN31" << "W1 " << true << false;
    QTest::newRow("payload empty is ignored") << "CQ W1AW FN31" << "" << true << false;
  }

  void keywordFiltersPreserveLiteralValues()
  {
    QFETCH(QString, message);
    QFETCH(QString, keyword);
    QFETCH(bool, payloadOnly);
    QFETCH(bool, matched);

    DecodedText const decoded {QStringLiteral("060500 -10  0.3 1500 ~  ") + message};
    DecodeOutputPlan::KeywordFilterContext context;
    context.mode = "FT8";
    context.filterBySecondWord = payloadOnly;
    context.blacklistEnabled = true;
    context.blacklistKeywords = QStringList {QString {}, keyword};
    auto decision = DecodeOutputPlan::decideKeywordFilter(decoded, context);
    QCOMPARE(decision.filtered, matched);
    QCOMPARE(decision.continueProcessing, !matched);
    QCOMPARE(decision.ruleKey, matched ? QStringLiteral("Blacklisted") : QString {});

    context.blacklistEnabled = false;
    context.whitelistEnabled = true;
    context.whitelistKeywords = context.blacklistKeywords;
    decision = DecodeOutputPlan::decideKeywordFilter(decoded, context);
    QCOMPARE(decision.filtered, !matched);
    QCOMPARE(decision.continueProcessing, matched);
    QCOMPARE(decision.whitelistMatched, matched);
    QCOMPARE(decision.ruleKey, matched ? QString {} : QStringLiteral("Whitelisted"));

    context.alwaysPass = true;
    context.passKeywords = context.blacklistKeywords;
    decision = DecodeOutputPlan::decideKeywordFilter(decoded, context);
    QCOMPARE(decision.alwaysPassed, matched);
    QCOMPARE(decision.filtered, !matched);
  }

  void blacklistCanRejectOrContinueWithScoreReset()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::KeywordFilterContext context;
    context.mode = "FT8";
    context.blacklistEnabled = true;
    context.blacklistKeywords = QStringList {"W1AW"};

    auto decision = DecodeOutputPlan::decideKeywordFilter(message, context);
    QVERIFY(decision.filtered);
    QVERIFY(!decision.continueProcessing);
    QVERIFY(!decision.resetPounceScores);

    context.waitAndPounceOnly = true;
    context.pounce = true;
    context.respondPolicy = AutoRespondPolicy::MaxDistance;
    decision = DecodeOutputPlan::decideKeywordFilter(message, context);
    QVERIFY(decision.filtered);
    QVERIFY(decision.continueProcessing);
    QVERIFY(decision.resetPounceScores);

    context.waitAndPounceOnly = false;
    for (QString const& keyword : {QString {"060500"}, QString {"1500"}, QString {"a3"}}) {
      context.blacklistKeywords = QStringList {keyword};
      DecodedText const annotated {"060500 -10  0.3 1500 ~  CQ W1AW FN31 a3"};
      auto const metadataDecision = DecodeOutputPlan::decideKeywordFilter(annotated, context);
      QVERIFY(!metadataDecision.filtered);
      QVERIFY(metadataDecision.continueProcessing);
    }
  }

  void keywordListsRespectEnablementAndSpecialModes()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::KeywordFilterContext context;
    context.mode = "FT8";
    context.passKeywords = QStringList {"W1AW"};
    context.blacklistKeywords = QStringList {"W1AW"};
    context.whitelistKeywords = QStringList {"N0ONE"};
    auto decision = DecodeOutputPlan::decideKeywordFilter(message, context);
    QVERIFY(!decision.alwaysPassed);
    QVERIFY(!decision.filtered);
    QVERIFY(decision.continueProcessing);

    context.alwaysPass = true;
    context.blacklistEnabled = true;
    context.whitelistEnabled = true;
    decision = DecodeOutputPlan::decideKeywordFilter(message, context);
    QVERIFY(decision.alwaysPassed);
    QVERIFY(!decision.filtered);

    context.specOp = SpecOp::HOUND;
    decision = DecodeOutputPlan::decideKeywordFilter(message, context);
    QVERIFY(!decision.alwaysPassed);
    QVERIFY(decision.filtered);
    QVERIFY(!decision.continueProcessing);
    QCOMPARE(decision.reason, QString {"blacklist matched"});

    context.specOp = SpecOp::FOX;
    decision = DecodeOutputPlan::decideKeywordFilter(message, context);
    QVERIFY(!decision.alwaysPassed);
    QVERIFY(!decision.filtered);
    QVERIFY(decision.continueProcessing);
  }

  void filterPrecedenceMatrix_data()
  {
    QTest::addColumn<int>("options");
    QTest::addColumn<int>("expectedOutcomes");
    QTest::addColumn<QString>("expectedKeywordReason");
    QTest::addColumn<QString>("expectedVisibilityReason");

    auto addRow = [] (char const * name, int options, int outcomes,
                      QString const& keywordReason = {},
                      QString const& visibilityReason = {}) {
      QTest::newRow(name) << options << outcomes << keywordReason << visibilityReason;
    };

    addRow("baseline", 0, ContinueProcessing | DisplayLeft);
    addRow("blacklist rejects message", Blacklist, KeywordFiltered | FinallyFiltered,
           "blacklist matched");
    addRow("whitelist miss rejects message", Whitelist, KeywordFiltered | FinallyFiltered,
           "whitelist did not match");
    addRow("blacklist precedes whitelist", Blacklist | Whitelist,
           KeywordFiltered | FinallyFiltered, "blacklist matched");
    addRow("always-pass precedes keyword lists", AlwaysPass | Blacklist | Whitelist,
           ContinueProcessing | AlwaysPassed | DisplayLeft);
    addRow("always-pass preserves earlier filter", InitiallyFiltered | AlwaysPass | Blacklist,
           KeywordFiltered | FinallyFiltered | ContinueProcessing | AlwaysPassed);
    addRow("always-pass does not bypass ignore list", AlwaysPass | HideIgnored,
           FinallyFiltered | ContinueProcessing | AlwaysPassed, {}, "ignore-list filter");
    addRow("always-pass does not bypass worked-today", AlwaysPass | HideWorkedToday,
           FinallyFiltered | ContinueProcessing | AlwaysPassed, {}, "recently-worked filter");
    addRow("bypass suppresses all filters but resets scoring pounce",
           Blacklist | Whitelist | Bypass | ScoringPounce | HideIgnored | HideWorkedToday,
           ContinueProcessing | ResetPounceScores | DisplayLeft, "blacklist matched");
    addRow("wait-and-pounce filter continues and displays",
           Blacklist | WaitAndPounceOnly | ScoringPounce,
           KeywordFiltered | FinallyFiltered | ContinueProcessing | ResetPounceScores | DisplayLeft,
           "blacklist matched");
    addRow("non-scoring pounce does not reset", Blacklist | WaitAndPounceOnly | NonScoringPounce,
           KeywordFiltered | FinallyFiltered | ContinueProcessing | DisplayLeft,
           "blacklist matched");
    addRow("rejected message does not reset scoring pounce", Blacklist | ScoringPounce,
           KeywordFiltered | FinallyFiltered, "blacklist matched");
  }

  void filterPrecedenceMatrix()
  {
    QFETCH(int, options);
    QFETCH(int, expectedOutcomes);
    QFETCH(QString, expectedKeywordReason);
    QFETCH(QString, expectedVisibilityReason);

    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::KeywordFilterContext keywordContext;
    keywordContext.mode = "FT8";
    keywordContext.alreadyFiltered = options & InitiallyFiltered;
    keywordContext.alwaysPass = options & AlwaysPass;
    keywordContext.passKeywords = QStringList {"W1AW"};
    keywordContext.blacklistEnabled = options & Blacklist;
    keywordContext.blacklistKeywords = QStringList {"W1AW"};
    keywordContext.whitelistEnabled = options & Whitelist;
    keywordContext.whitelistKeywords = QStringList {"K9XYZ"};
    keywordContext.bypass = options & Bypass;
    keywordContext.waitAndPounceOnly = options & WaitAndPounceOnly;
    keywordContext.pounce = options & (ScoringPounce | NonScoringPounce);
    keywordContext.respondPolicy = options & ScoringPounce
      ? AutoRespondPolicy::MaxDistance : AutoRespondPolicy::First;

    auto const keywordDecision = DecodeOutputPlan::decideKeywordFilter(message, keywordContext);
    bool finalFiltered = keywordDecision.filtered;
    QString visibilityReason;
    if (keywordDecision.continueProcessing) {
      DecodeOutputPlan::VisibilityFilterContext visibilityContext;
      visibilityContext.alreadyFiltered = finalFiltered;
      visibilityContext.alwaysPassed = keywordDecision.alwaysPassed;
      visibilityContext.bypass = keywordContext.bypass;
      visibilityContext.hideIgnored = options & HideIgnored;
      visibilityContext.ignoreList = "W1AW,";
      visibilityContext.hideWorkedToday = options & HideWorkedToday;
      visibilityContext.workedRecently = [] (QString const& call) { return call == "W1AW"; };
      auto const visibilityDecision = DecodeOutputPlan::decideVisibilityFilter(message,
                                                                                visibilityContext);
      finalFiltered = visibilityDecision.filtered;
      visibilityReason = visibilityDecision.reason;
    }
    bool const displayLeft = keywordDecision.continueProcessing
      && DecodeOutputPlan::shouldDisplayLeft(false, "FT8", SpecOp::NONE, finalFiltered,
                                             keywordContext.waitAndPounceOnly);

    QCOMPARE(keywordDecision.filtered, bool(expectedOutcomes & KeywordFiltered));
    QCOMPARE(finalFiltered, bool(expectedOutcomes & FinallyFiltered));
    QCOMPARE(keywordDecision.continueProcessing, bool(expectedOutcomes & ContinueProcessing));
    QCOMPARE(keywordDecision.alwaysPassed, bool(expectedOutcomes & AlwaysPassed));
    QCOMPARE(keywordDecision.resetPounceScores, bool(expectedOutcomes & ResetPounceScores));
    QCOMPARE(keywordDecision.reason, expectedKeywordReason);
    QCOMPARE(visibilityReason, expectedVisibilityReason);
    QCOMPARE(displayLeft, bool(expectedOutcomes & DisplayLeft));
  }

  void wordFilterUsesConfiguredSecondPayloadWord()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ DX W1AW FN31"};
    DecodeOutputPlan::KeywordFilterContext context;
    context.mode = "FT8";
    context.filterBySecondWord = true;
    context.blacklistEnabled = true;
    context.blacklistKeywords = QStringList {"W1AW"};

    auto const decision = DecodeOutputPlan::decideKeywordFilter(message, context);

    QCOMPARE(decision.selectedWord, QString {"W1AW"});
    QVERIFY(decision.filtered);
    QVERIFY(!decision.continueProcessing);
  }

  void alwaysPassSkipsGeographyLookupButNotIgnoreList()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.alwaysPassed = true;
    context.hideEurope = true;
    int continentLookups = 0;
    context.continent = [&continentLookups] (QString const&) {
      ++continentLookups;
      return QString {"EU"};
    };

    auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);
    QCOMPARE(continentLookups, 0);

    context.hideIgnored = true;
    context.ignoreList = "W1AW,";
    decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"ignore-list filter"});
    QCOMPARE(continentLookups, 0);
  }

  void territoryFiltersPreserveLiteralWhitespaceAndMetacharacters()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    for (auto const& territory : QStringList {" ", " United", "States ", "United States", "United.*", "[States]", "\\E"}) {
      DecodeOutputPlan::VisibilityFilterContext context;
      context.hideTerritory1 = true;
      context.territory1 = territory;
      QString const country {"United States"};
      context.countryName = [country] (QString const&) { return country; };
      auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
      QCOMPARE(decision.filtered, country.contains(territory));

      context.hideIgnored = true;
      context.ignoreList = "W1AW,";
      decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
      QVERIFY(decision.filtered);
      QCOMPARE(decision.reason, country.contains(territory)
               ? QString {"geography or worked-before filter"} : QString {"ignore-list filter"});
      QCOMPARE(decision.ruleKey, country.contains(territory)
               ? QStringLiteral("HideTerritory1") : QStringLiteral("HideIgnored"));
    }
  }

  void overlongTerritoryDoesNotDisableIgnoreList()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideTerritory1 = true;
    context.territory1 = QString(4097, 'x');
    context.countryName = [] (QString const&) { return QString {"United States"}; };
    QVERIFY(!DecodeOutputPlan::decideVisibilityFilter(message, context).filtered);

    context.hideIgnored = true;
    context.ignoreList = "W1AW,";
    auto const decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"ignore-list filter"});
  }

  void geographyAndRecentLogFiltersAreCharacterized()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideEurope = true;
    context.continent = [] (QString const&) { return QString {"EU"}; };

    auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"geography or worked-before filter"});

    context = DecodeOutputPlan::VisibilityFilterContext {};
    context.hideWorkedToday = true;
    context.workedRecently = [] (QString const& call) { return call == "W1AW"; };
    decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"recently-worked filter"});
  }

  void workedBeforeLookupRunsOnlyWhenEnabled()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    int lookups = 0;
    context.workedBeforeOnBand = [&lookups] (QString const&, QString const&) {
      ++lookups;
      return true;
    };

    auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);
    QCOMPARE(lookups, 0);

    context.hideWorkedBefore = true;
    decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.ruleKey, QStringLiteral("HideB4"));
    QCOMPARE(lookups, 1);
  }

  void knownFalseStatusDoesNotHideDecode()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideWorkedBefore = true;
    context.workedBeforeOnBand = [] (QString const&, QString const&) { return false; };
    context.hideIgnored = true;
    context.ignoreList = "K1ABC,";
    context.hideWorkedToday = true;
    context.workedRecently = [] (QString const& call) { return call == "K1ABC"; };
    QVERIFY(!DecodeOutputPlan::decideVisibilityFilter(message, context).filtered);
  }

  void territoryFiltersHideMatchingCountryNames()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideTerritory1 = true;
    context.territory1 = "United States";
    int lookups = 0;
    context.countryName = [&lookups] (QString const&) {
      ++lookups;
      return QString {"United States"};
    };

    auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"geography or worked-before filter"});
    QCOMPARE(lookups, 1);

    context.hideTerritory2 = true;
    QVERIFY(DecodeOutputPlan::decideVisibilityFilter(message, context).filtered);

    context.territory1 = "Canada";
    decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);
  }

  void eachTerritorySlotHidesItsOwnEntry()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    auto hides = [&message] (int slot) {
      DecodeOutputPlan::VisibilityFilterContext context;
      context.hideTerritory1 = slot == 1;
      context.territory1 = slot == 1 ? QString {"United States"} : QString {};
      context.hideTerritory2 = slot == 2;
      context.territory2 = slot == 2 ? QString {"United States"} : QString {};
      context.hideTerritory3 = slot == 3;
      context.territory3 = slot == 3 ? QString {"United States"} : QString {};
      context.hideTerritory4 = slot == 4;
      context.territory4 = slot == 4 ? QString {"United States"} : QString {};
      context.countryName = [] (QString const&) { return QString {"United States"}; };
      return DecodeOutputPlan::decideVisibilityFilter(message, context).filtered;
    };
    for (int slot = 1; slot <= 4; ++slot) QVERIFY (hides (slot));
  }

  void eachContinentFlagHidesItsOwnCode()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    using Context = DecodeOutputPlan::VisibilityFilterContext;
    using Flag = void (*) (Context&);
    auto hides = [&message] (QString const& continent, Flag set_flag) {
      Context context;
      set_flag (context);
      context.continent = [&continent] (QString const&) { return continent; };
      return DecodeOutputPlan::decideVisibilityFilter(message, context).filtered;
    };

    QVERIFY (hides ("EU", [] (Context& c) { c.hideEurope = true; }));
    QVERIFY (hides ("AS", [] (Context& c) { c.hideAsia = true; }));
    QVERIFY (hides ("NA", [] (Context& c) { c.hideNorthAmerica = true; }));
    QVERIFY (hides ("SA", [] (Context& c) { c.hideSouthAmerica = true; }));
    QVERIFY (hides ("AF", [] (Context& c) { c.hideAfrica = true; }));
    QVERIFY (hides ("OC", [] (Context& c) { c.hideOceania = true; }));
    QVERIFY (hides ("AN", [] (Context& c) { c.hideAntarctica = true; }));

    QVERIFY (!hides ("EU", [] (Context& c) { c.hideAsia = true; }));
    QVERIFY (!hides ("OC", [] (Context& c) { c.hideAfrica = true; }));
  }

  void geographyFlagsWithoutResolversDoNotFilter()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideEurope = true;
    context.hideTerritory1 = true;
    context.territory1 = "United States";

    auto const decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);
  }

  void geographyReasonTakesPrecedenceOverIgnoreList()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideTerritory1 = true;
    context.territory1 = "United States";
    context.countryName = [] (QString const&) { return QString {"United States"}; };
    context.hideIgnored = true;
    context.ignoreList = "W1AW,";

    auto const decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"geography or worked-before filter"});
  }

  void workedTodayRequiresResolvedSender_data()
  {
    QTest::addColumn<QString>("senderToken");
    QTest::addColumn<QString>("loggedCall");
    QTest::addColumn<bool>("filtered");

    QTest::newRow("unrelated station") << QString {"<...>"} << QString {"W1A"} << false;
    QTest::newRow("literal placeholder") << QString {"<...>"} << QString {"..."} << false;
    QTest::newRow("literal sender") << QString {"W1A"} << QString {"W1A"} << true;
    QTest::newRow("resolved hash") << QString {"<W1A>"} << QString {"W1A"} << true;
  }

  void workedTodayRequiresResolvedSender()
  {
    QFETCH(QString, senderToken);
    QFETCH(QString, loggedCall);
    QFETCH(bool, filtered);

    DecodedText const message {QString {"140615 -13  0.1  878 ~  C8K %1 R-13"}.arg(senderToken), "FT8"};
    if (senderToken == "<...>") {
      QCOMPARE(message.fields().sender, QString {"..."});
      QCOMPARE(message.fields().senderState, DecodedCallState::UnresolvedHash);
    }
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideWorkedToday = true;
    TxLog log;
    log.replaceText (QString {"2026-07-10,23:59:45,2026-07-11,00:00:15,%1,FN31,14.074000,FT8,-13,-10,,,,,,,\n"}.arg(loggedCall));
    context.workedRecently = [&log] (QString const& call) { return log.workedRecently (call, {2026, 7, 11}, false); };

    auto const decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QCOMPARE(decision.filtered, filtered);
    QCOMPARE(decision.reason, filtered ? QString {"recently-worked filter"} : QString {});
  }

  void ignoreListRequiresSender()
  {
    DecodedText const message {"2343 -11  0.8 1259 #  RRR", "JT65"};
    QCOMPARE(message.fields().exchangeKind, int(DECODER_EXCHANGE_RRR));
    QCOMPARE(message.fields().senderState, DecodedCallState::Missing);
    QVERIFY(message.fields().sender.isEmpty());

    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideIgnored = true;
    context.ignoreList = "K1ABC,\n";
    auto const decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);
    QVERIFY(decision.reason.isEmpty());
  }

  void ignoreListMatchesWholeEntries()
  {
    DecodedText const message {"140615 -13  0.1  878 ~  C8K <W1A> R-13", "FT8"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideIgnored = true;
    context.ignoreList = "KW1A,\nEA8/W1A,\nw1a,\n";
    auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);
    QVERIFY(decision.reason.isEmpty());

    context.ignoreList = "K1ABC,\nW1A,\n";
    decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"ignore-list filter"});
  }

  void unresolvedSenderStillEvaluatesContinent()
  {
    DecodedText const message {"140615 -13  0.1  878 ~  C8K <...> R-13", "FT8"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideEurope = true;
    context.continent = [] (QString const&) { return QString {"EU"}; };
    context.hideWorkedToday = true;

    auto const decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"geography or worked-before filter"});
  }

  void recentlyWorkedFilterHonorsIncludeYesterday()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    DecodeOutputPlan::VisibilityFilterContext context;
    context.hideWorkedToday = true;
    TxLog log;
    log.replaceText ("2026-07-10,12:33:40,2026-07-10,12:34:56,W1AW,FN31,14.074000,FT8,-13,-10,,,,,,,\n");
    bool includeYesterday = false;
    context.workedRecently = [&] (QString const& call) { return log.workedRecently (call, {2026, 7, 11}, includeYesterday); };

    auto decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(!decision.filtered);

    includeYesterday = true;
    decision = DecodeOutputPlan::decideVisibilityFilter(message, context);
    QVERIFY(decision.filtered);
    QCOMPARE(decision.reason, QString {"recently-worked filter"});
  }

  void recentCallsMatchLiteralCallsigns_data()
  {
    QTest::addColumn<QString>("txLog");
    QTest::addColumn<QString>("call");
    QTest::addColumn<QString>("today");
    QTest::addColumn<bool>("includeYesterday");
    QTest::addColumn<bool>("expected");

    QString const todayLog =
      "2026-07-11,12:34:00,2026-07-11,12:34:56,K8R,FN31,50.260000,MSK144,+05,+02,,,,,,,\n";
    QString const yesterdayCompoundLog =
      "2026-07-10,23:58:00,2026-07-10,23:59:15,K8R/P,FN31,50.260000,MSK144,+05,+02,,,,,,,\n";
    QString const prefixCompoundLog =
      "2026-07-11,12:34:00,2026-07-11,12:34:56,EA8/K8R,IL18,50.260000,MSK144,+05,+02,,,,,,,\n";
    QString const emptyCallLog =
      "2026-07-11,12:34:00,2026-07-11,12:34:56,,FN31,50.260000,MSK144,+05,+02,,,,,,,\n";
    QString const literalPlaceholderLog =
      "2026-07-11,12:34:00,2026-07-11,12:34:56,...,FN31,50.260000,MSK144,+05,+02,,,,,,,\n";

    QTest::newRow("unresolved hash does not match 3-letter call today")
      << todayLog << QString {"..."} << QString {"2026-07-11"} << true << false;
    QTest::newRow("unresolved hash does not match literal placeholder")
      << literalPlaceholderLog << QString {"..."} << QString {"2026-07-11"} << true << false;
    QTest::newRow("regex metacharacter in call does not act as wildcard")
      << todayLog << QString {"K.R"} << QString {"2026-07-11"} << false << false;
    QTest::newRow("empty sender never matches empty csv call field")
      << emptyCallLog << QString {} << QString {"2026-07-11"} << true << false;
    QTest::newRow("literal call matches today")
      << todayLog << QString {"K8R"} << QString {"2026-07-11"} << false << true;
    QTest::newRow("compound call does not match yesterday when disabled")
      << yesterdayCompoundLog << QString {"K8R/P"} << QString {"2026-07-11"} << false << false;
    QTest::newRow("compound call matches yesterday when enabled")
      << yesterdayCompoundLog << QString {"K8R/P"} << QString {"2026-07-11"} << true << true;
    QTest::newRow("base call does not partially match suffix compound")
      << yesterdayCompoundLog << QString {"K8R"} << QString {"2026-07-11"} << true << false;
    QTest::newRow("base call does not partially match prefix compound")
      << prefixCompoundLog << QString {"K8R"} << QString {"2026-07-11"} << false << false;
    QTest::newRow("empty today date does not match arbitrary dates")
      << todayLog << QString {"K8R"} << QString {} << true << false;
  }

  void recentCallsMatchLiteralCallsigns()
  {
    QFETCH(QString, txLog);
    QFETCH(QString, call);
    QFETCH(QString, today);
    QFETCH(bool, includeYesterday);
    QFETCH(bool, expected);

    TxLog log;
    log.replaceText (txLog);
    QCOMPARE (log.workedRecently (call, QDate::fromString (today, Qt::ISODate), includeYesterday), expected);
  }

  void recentCallsFollowLogAndUtcDate ()
  {
    TxLog log;
    QDate const today {2028, 3, 1};
    QString const first {"2028-02-29,23:59:45,2028-03-01,00:00:15,W1AW,FN31,14.074000,FT8,\n"
                         "2028-02-29,23:30:00,K1ABC,FN42,7.047500,FT4,\n"};
    QVERIFY (!log.workedRecently ("W1AW", today, true));
    QVERIFY (log.replaceText (first));
    QVERIFY (log.prepare (today));
    QVERIFY (log.workedRecently ("W1AW", today, false));
    QVERIFY (!log.workedRecently ("K1ABC", today, false));
    QVERIFY (log.workedRecently ("K1ABC", today, true));
    QVERIFY (!log.replaceText (first));
    QVERIFY (!log.prepare (today));

    auto const leapDay = today.addDays (-1);
    QVERIFY (log.prepare (leapDay));
    QVERIFY (!log.workedRecently ("W1AW", leapDay, true));
    QVERIFY (log.workedRecently ("K1ABC", leapDay, false));
    QVERIFY (!log.workedRecently ("W1AW", today.addDays (2), true));
    QVERIFY (log.workedRecently ("W1AW", today.addDays (1), true));
    QVERIFY (!log.prepare (today.addDays (1)));

    auto const appended = first + "2028-03-01,01:00:00,EA8/K8R,FN31,\n";
    QVERIFY (log.replaceText (appended));
    QVERIFY (log.workedRecently ("EA8/K8R", today, false));
    QVERIFY (log.containsText ("K8R"));
    QVERIFY (!log.workedRecently ("K8R", today, false));
    QVERIFY (log.replaceText (first));
    QVERIFY (log.prepare (today));
    QVERIFY (!log.workedRecently ("EA8/K8R", today, true));
    QVERIFY (log.replaceText (QString {first}.replace ("W1AW", "W2AW")));
    QVERIFY (!log.workedRecently ("W1AW", today, true));
    QVERIFY (log.workedRecently ("W2AW", today, false));
    log.clear ();
    QVERIFY (!log.containsText ("W2AW"));
    QVERIFY (!log.workedRecently ("W2AW", today, true));
  }

  void recentCallsAgreeWithTextSearch ()
  {
    QDate const today {2026, 7, 11};
    QString text;
    for (int i = 0; i < 2000; ++i)
      {
        auto const date = today.addDays (-(i % 100)).toString (Qt::ISODate);
        text += QString {"%1,10:01:15,%1,10:02:30,K%2ABC,FN42,14.074000,FT8,-13,-10,,,,,,,\n"}
          .arg (date).arg (i % 10);
      }
    text += "2026-07-11,09:00:00,W1AW/P,FN31,7.047500,FT4,,,,comment2026-07-10,99:99:99,K.R,\n"
            "2026-07-11,1:02:03,K2XX,\n2026-07-11,11:02:0x,K3XX,\n"
            "2026-07-11,11:02:03,K4XX\n2026-07-11,11:02:03,K5XX";
    TxLog log;
    log.replaceText (text);
    for (QString const call : {"K0ABC", "K1ABC", "K2ABC", "k0abc", "W1AW", "W1AW/P",
                               "K.R", "K2XX", "K3XX", "K4XX", "K5XX", "JA1ABC"})
      {
        auto const matches = [&] (QDate date) {
          return text.contains (QRegularExpression {QRegularExpression::escape (date.toString (Qt::ISODate))
            + ",[0-9]{2}:[0-9]{2}:[0-9]{2}," + QRegularExpression::escape (call) + ','});
        };
        auto const worked = matches (today);
        QCOMPARE (log.workedRecently (call, today, false), worked);
        QCOMPARE (log.workedRecently (call, today, true), worked || matches (today.addDays (-1)));
      }
  }

  void recentCallsReusePreparedIndexAcrossSenders ()
  {
    QDate const today {2026, 7, 11};
    TxLog log;
    log.replaceText ("2026-07-10,12:34:56,W1AW,FN31,\n");
    QVERIFY (log.prepare (today));
    DecodeOutputPlan::SelectionFilterContext selection;
    selection.ignoreWorkedToday = [&] (QString const& call) { return log.workedRecently (call, today, true); };
    DecodeOutputPlan::VisibilityFilterContext visibility;
    visibility.hideWorkedToday = true;
    visibility.workedRecently = selection.ignoreWorkedToday;
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    for (int i = 0; i < 2000; ++i)
      {
        auto const call = QString::asprintf ("K%d%c%cA", i % 10, 'A' + i / 10 % 26, 'A' + i / 260);
        QVERIFY (!DecodeOutputPlan::selectionExclusions (call, false, selection).excluded ());
      }
    QVERIFY (DecodeOutputPlan::decideVisibilityFilter (message, visibility).filtered);
    QVERIFY (DecodeOutputPlan::selectionExclusions ("W1AW", false, selection).workedRecently);
    QVERIFY (!log.prepare (today));
  }

  void selectionExclusionsPreserveIndependentRules ()
  {
    DecodeOutputPlan::SelectionFilterContext context;
    context.ignoreList = "W1AW,EA8/W1AW/P,";
    QDate todayUtc {2027, 1, 1};
    TxLog log;
    log.replaceText ("2026-12-31,23:59:59,W1AW,FN31,\n2027-01-01,00:00:01,JA1ABC,PM95,\n2027-01-01,00:00:02,...,FN31,\n");
    auto const decision = [&] (QString const& call, bool worked = false) {
      return DecodeOutputPlan::selectionExclusions (call, worked, context);
    };
    QVERIFY (!decision ("W1AW", true).excluded ());
    context.ignoreWorkedOnBand = true;
    QVERIFY (decision ("W1AW", true).workedOnBand);
    QVERIFY (!decision ("W1AW").excluded ());
    context.ignoreListed = true;
    QVERIFY (decision ("W1AW").listed);
    QVERIFY (!decision ("EA8/W1AW").excluded ());
    bool includeYesterday = false;
    context.ignoreWorkedToday = [&] (QString const& call) { return log.workedRecently (call, todayUtc, includeYesterday); };
    QVERIFY (!decision ("...").workedRecently);
    QVERIFY (decision ("JA1ABC").workedRecently);
    QVERIFY (!decision ("W1AW").workedRecently);
    includeYesterday = true;
    auto const all = decision ("W1AW", true);
    QVERIFY (all.listed && all.workedOnBand && all.workedRecently);
    context.bypass = true;
    auto const bypassed = decision ("W1AW", true);
    QVERIFY (bypassed.listed && !bypassed.workedOnBand && bypassed.workedRecently);
    QVERIFY (!decision ("EA8/W1AW", true).excluded ());
    QVERIFY (!decision ("", true).excluded ());
    todayUtc = todayUtc.addDays (1);
    QVERIFY (!decision ("W1AW").workedRecently);
    QVERIFY (decision ("JA1ABC").workedRecently);

    // Structured hidden stations are always excluded regardless of BP or ignoreListed.
    DecodeOutputPlan::SelectionFilterContext hiddenCtx;
    hiddenCtx.hiddenStation = true;
    hiddenCtx.bypass = false;
    QVERIFY (DecodeOutputPlan::selectionExclusions ("K8WNT", false, hiddenCtx).listed);
    hiddenCtx.bypass = true;
    QVERIFY (DecodeOutputPlan::selectionExclusions ("K8WNT", false, hiddenCtx).listed);
    hiddenCtx.hiddenStation = false;
    QVERIFY (!DecodeOutputPlan::selectionExclusions ("K8WNT", false, hiddenCtx).excluded ());
  }

  void alertMutingMatchesIgnoreListAndSelectionExclusions ()
  {
    DecodeOutputPlan::SelectionExclusions const none;
    QVERIFY (!DecodeOutputPlan::shouldMuteAlerts (none, false, false, false));
    QVERIFY (DecodeOutputPlan::shouldMuteAlerts (none, false, false, true));
    QVERIFY (!DecodeOutputPlan::shouldMuteAlerts (none, false, true, true));

    DecodeOutputPlan::SelectionExclusions listed;
    listed.listed = true;
    QVERIFY (DecodeOutputPlan::shouldMuteAlerts (listed, false, true, true));

    DecodeOutputPlan::SelectionExclusions recent;
    recent.workedRecently = true;
    QVERIFY (DecodeOutputPlan::shouldMuteAlerts (recent, false, false, false));
    QVERIFY (DecodeOutputPlan::shouldMuteAlerts (recent, false, true, false));

    DecodeOutputPlan::SelectionExclusions worked;
    worked.workedOnBand = true;
    QVERIFY (!DecodeOutputPlan::shouldMuteAlerts (worked, false, false, false));
    QVERIFY (DecodeOutputPlan::shouldMuteAlerts (worked, true, false, false));
  }

  void experimentalFilterMarksUnknownLowSnrPayload()
  {
    DecodedText const message {"060500 -24  0.3 1500 ~  BADWORD OTHER TEXT"};
    DecodeOutputPlan::ExperimentalFilterContext context;
    context.mode = "FT8";
    context.reduceFalseDecodes = true;
    context.allCallsigns = "W1AW K1ABC";

    auto const decision = DecodeOutputPlan::decideExperimentalFilter(message, context);

    QVERIFY(decision.filtered);
    QVERIFY(!decision.reason.isEmpty());
  }

  void routesNearDecodeToRightWindow()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    auto context = routingContext();

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QVERIFY(decision.displayRight);
  }

  void farDecodeDoesNotRouteRight()
  {
    DecodedText const message {"060500 -10  0.3 1900 ~  CQ W1AW FN31"};
    auto context = routingContext();

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QVERIFY(!decision.displayRight);
  }

  void currentQsoPairRoutingRequiresConfiguredCalls_data()
  {
    QTest::addColumn<QString>("line");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<QString>("baseCall");
    QTest::addColumn<QString>("hisCall");
    QTest::addColumn<bool>("displayRight");

    QTest::newRow("FT8 with empty calls")
      << QString {"060500 -10  0.3 1900 ~  CQ W9XYZ EN50"} << QString {"FT8"}
      << QString {} << QString {} << false;
    QTest::newRow("FT4 with empty calls")
      << QString {"060500 -10  0.3 1900 +  CQ W9XYZ EN50"} << QString {"FT4"}
      << QString {} << QString {} << false;
    QTest::newRow("empty local call")
      << QString {"060500 -10  0.3 1900 ~  CQ W1AW FN31"} << QString {"FT8"}
      << QString {} << QString {"W1AW"} << false;
    QTest::newRow("empty QSO partner")
      << QString {"060500 -10  0.3 1900 ~  CQ K1ABC FN42"} << QString {"FT8"}
      << QString {"K1ABC"} << QString {} << false;
    QTest::newRow("configured FT8 QSO pair")
      << QString {"060500 -10  0.3 1900 ~  CQ K1ABC W1AW"} << QString {"FT8"}
      << QString {"K1ABC"} << QString {"W1AW"} << true;
    QTest::newRow("configured FT4 QSO pair")
      << QString {"060500 -10  0.3 1900 +  CQ K1ABC W1AW"} << QString {"FT4"}
      << QString {"K1ABC"} << QString {"W1AW"} << true;
  }

  void currentQsoPairRoutingRequiresConfiguredCalls()
  {
    QFETCH(QString, line);
    QFETCH(QString, mode);
    QFETCH(QString, baseCall);
    QFETCH(QString, hisCall);
    QFETCH(bool, displayRight);

    DecodedText const message {line};
    auto context = routingContext();
    context.mode = mode;
    context.baseCall = baseCall;
    context.myCall = baseCall;
    context.hisCall = hisCall;

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QCOMPARE(decision.displayRight, displayRight);
  }

  void routesAveragedQ65ToRight()
  {
    DecodedText const message {"060500 -10  0.3 1500 :  K1ABC W1AW R-10"};
    auto context = routingContext();
    context.mode = "Q65";

    auto const decision = DecodeOutputPlan::decideRouting(message, message, true, context);

    QVERIFY(decision.displayRight);
  }

  void singlePeriodJt65UsesRightPaneOnlyWhenAveragingIsAvailableButOff()
  {
    DecodedText const message {"060500 -10  0.3 1900 #  K1ABC W1AW R-10"};
    auto context = routingContext();
    context.mode = "JT65";
    auto const displayRight = [&] {
      return DecodeOutputPlan::decideRouting(message, message, false, context).displayRight;
    };
    QVERIFY(!displayRight());
    context.enableVhfFeatures = true;
    context.averagingAvailable = true;
    QVERIFY(displayRight());
    context.includeAveraging = true;
    QVERIFY(!displayRight());
  }

  void blockedRightDisplayOverridesRouting()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    auto context = routingContext();
    context.blockRightDisplay = true;

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QVERIFY(!decision.displayRight);
  }

  void houndNotForUsDoesNotRouteRight()
  {
    DecodedText const message {"060500 -10  0.3 1500 ~  CQ W1AW FN31"};
    auto context = routingContext();
    context.specOp = SpecOp::HOUND;
    context.wideGraphRxFrequency = 2000;

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QVERIFY(!decision.displayRight);
  }

  void routingOperatorIntentMatrix_data()
  {
    QTest::addColumn<QString>("line");
    QTest::addColumn<QString>("mode");
    QTest::addColumn<int>("specOp");
    QTest::addColumn<QString>("myCall");
    QTest::addColumn<QString>("baseCall");
    QTest::addColumn<QString>("hisCall");
    QTest::addColumn<int>("rxFrequency");
    QTest::addColumn<int>("wideGraphRxFrequency");
    QTest::addColumn<bool>("averaged");
    QTest::addColumn<bool>("enableVhfFeatures");
    QTest::addColumn<bool>("expectedForUs");
    QTest::addColumn<bool>("expectedDisplayRight");

    auto addRow = [] (char const * name, QString const& line, QString const& mode,
                      SpecOp specOp, QString const& myCall, QString const& baseCall,
                      QString const& hisCall, int rxFrequency, int wideGraphRxFrequency,
                      bool averaged, bool enableVhfFeatures, bool forUs, bool displayRight) {
      QTest::newRow(name) << line << mode << static_cast<int>(specOp) << myCall << baseCall
                          << hisCall << rxFrequency << wideGraphRxFrequency << averaged
                          << enableVhfFeatures << forUs << displayRight;
    };

    addRow("compound local call does not claim base-call match",
           "060500 -10  0.3 1900 ~  K1ABC/R W1AW R-10", "FT8", SpecOp::NONE,
           "K1ABC/P", "K1ABC", "W1AW", 1500, 1500, false, false, false, false);
    addRow("FT8 base-call and DX-call pair routes",
           "060500 -10  0.3 1900 ~  CQ K1ABC W1AW", "FT8", SpecOp::NONE,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, false, true);
    addRow("FT4 base-call and DX-call pair routes",
           "060500 -10  0.3 1900 +  CQ K1ABC W1AW", "FT4", SpecOp::NONE,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, false, true);
    addRow("unaveraged Q65 not for operator stays out",
           "060500 -10  0.3 1500 :  W9XYZ W1AW R-10", "Q65", SpecOp::NONE,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, false, false);
    addRow("near JT65 routes without VHF features",
           "060500 -10  0.3 1505 #  CQ W1AW FN31", "JT65", SpecOp::NONE,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, false, true);
    addRow("near JT65 stays out with VHF features",
           "060500 -10  0.3 1505 #  CQ W1AW FN31", "JT65", SpecOp::NONE,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, true, false, false);
    addRow("FOX treats DE report as for operator",
           "060500 -10  0.3 1900 ~  DE W1AW R-10", "FT8", SpecOp::FOX,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, true, true);
    addRow("Hound suppresses near decode not for operator",
           "060500 -10  0.3 1500 ~  W9XYZ W1AW R-10", "FT8", SpecOp::HOUND,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, false, false);
    addRow("Hound retains decode for operator",
           "060500 -10  0.3 1900 ~  K1ABC W1AW R-10", "FT8", SpecOp::HOUND,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, true, true);
    addRow("Fox does not claim longer callsign prefix",
           "060500 -10  0.3 1900 ~  K1ABCD W1AW R-10", "FT8", SpecOp::FOX,
           "K1ABC", "K1ABC", "W1AW", 1500, 1500, false, false, false, false);
  }

  void routingOperatorIntentMatrix()
  {
    QFETCH(QString, line);
    QFETCH(QString, mode);
    QFETCH(int, specOp);
    QFETCH(QString, myCall);
    QFETCH(QString, baseCall);
    QFETCH(QString, hisCall);
    QFETCH(int, rxFrequency);
    QFETCH(int, wideGraphRxFrequency);
    QFETCH(bool, averaged);
    QFETCH(bool, enableVhfFeatures);
    QFETCH(bool, expectedForUs);
    QFETCH(bool, expectedDisplayRight);

    DecodedText const message {line};
    auto context = routingContext();
    context.mode = mode;
    context.specOp = static_cast<SpecOp>(specOp);
    context.myCall = myCall;
    context.baseCall = baseCall;
    context.hisCall = hisCall;
    context.rxFrequency = rxFrequency;
    context.wideGraphRxFrequency = wideGraphRxFrequency;
    context.enableVhfFeatures = enableVhfFeatures;

    auto const decision = DecodeOutputPlan::decideRouting(message, message, averaged, context);

    QCOMPARE(decision.forUs, expectedForUs);
    QCOMPARE(decision.displayRight, expectedDisplayRight);
  }

  void foxAcknowledgementIdentifiesOneActiveHound_data()
  {
    QTest::addColumn<QString>("line");
    QTest::addColumn<QString>("myCall");
    QTest::addColumn<QStringList>("activeHounds");
    QTest::addColumn<QString>("expectedHound");
    QTest::addColumn<QString>("expectedReport");

    auto addRow = [] (char const* name, QString const& payload, QStringList const& active,
                     QString const& hound = {}, QString const& report = {}, QString const& myCall = "C8K") {
      QTest::newRow(name) << QString {"140615 -13  0.1  878 ~  "} + payload
                          << myCall << active << hound << report;
    };
    QStringList const nonstandard {"OH6OKSA", "EA8/W1ABC"};
    addRow("nonstandard-no-slash", "C8K <OH6OKSA> R-13", nonstandard, "OH6OKSA", "-13");
    addRow("bracketed-fox", "<C8K> <OH6OKSA> R-13", nonstandard, "OH6OKSA", "-13");
    addRow("annotated-padded", QString {"C8K <OH6OKSA> R-13"}.leftJustified(36, ' ') + "? a3",
           nonstandard, "OH6OKSA", "-13");
    addRow("unresolved-sender", "C8K <...> R-13", nonstandard);
    addRow("missing-sender", "C8K <> R-13", nonstandard);
    addRow("malformed-brackets", "C8K <<OH6OKSA>> R-13", nonstandard);
    addRow("unresolved-fox", "<...> OH6OKSA R-13", nonstandard);
    addRow("different-fox", "C8KA <OH6OKSA> R-13", nonstandard);
    addRow("report-junk", "C8K <OH6OKSA> R-13X", nonstandard);
    addRow("report-punctuation", "C8K <OH6OKSA> R-13!", nonstandard);
    addRow("extra-field", "C8K <OH6OKSA> R-13 X", nonstandard);
    addRow("report-without-ack", "C8K <OH6OKSA> -13", nonstandard);
    addRow("inactive-hound", "C8K W9XYZ R-13", nonstandard);
    addRow("unique-base", "C8K W1ABC R-13", {"EA8/W1ABC"}, "EA8/W1ABC", "-13");
    addRow("compound-sender", "C8K <EA8/W1ABC> R-13", {"EA8/W1ABC"}, "EA8/W1ABC", "-13");
    addRow("legacy-de", "DE W1ABC R-13", {"EA8/W1ABC"}, "EA8/W1ABC", "-13");
    addRow("ambiguous-base", "C8K W1ABC R-13", {"EA8/W1ABC", "KH1/W1ABC"});
    addRow("exact-precedes-base", "C8K W1ABC R-13", {"W1ABC", "EA8/W1ABC"}, "W1ABC", "-13");
    addRow("different-compound", "C8K <EA8/W1ABC> R-13", {"KH1/W1ABC"});
    addRow("prefix-collision", "C8K W1ABC R-13", {"EA8/W1ABCD"});
    addRow("minimum-report", "C8K <OH6OKSA> R-50", nonstandard, "OH6OKSA", "-50");
    addRow("maximum-report", "C8K <OH6OKSA> R+49", nonstandard, "OH6OKSA", "+49");
    addRow("report-below-range", "C8K <OH6OKSA> R-51", nonstandard);
    addRow("report-above-range", "C8K <OH6OKSA> R+50", nonstandard);
    addRow("fox-base-form", "C8K <OH6OKSA> R-13", nonstandard, "OH6OKSA", "-13", "C8K/P");
    QTest::newRow("invalid-header") << QString {"C8K <OH6OKSA> R-13"} << QString {"C8K"}
                                    << nonstandard << QString {} << QString {};
  }

  void foxAcknowledgementIdentifiesOneActiveHound()
  {
    QFETCH(QString, line);
    QFETCH(QString, myCall);
    QFETCH(QStringList, activeHounds);
    QFETCH(QString, expectedHound);
    QFETCH(QString, expectedReport);
    DecodedText const message {line};
    DecodeOutputPlan::FoxReportContext context {myCall, activeHounds};

    auto const decision = DecodeOutputPlan::decideFoxReport(message, context);

    QCOMPARE(decision.houndCall, expectedHound);
    QCOMPARE(decision.report, expectedReport);
  }

  void foxReportRequiresStandaloneReportToken_data()
  {
    QTest::addColumn<QString>("line");
    QTest::addColumn<bool>("displayRight");
    QTest::newRow("report")
      << QString {"060500 -10  0.3 1900 ~  K1ABC W1AW R-10"} << true;
    QTest::newRow("embedded-report-shape")
      << QString {"060500 -10  0.3 1900 ~  K1ABC W1AW XR-10"} << false;
    QTest::newRow("report-with-junk")
      << QString {"060500 -10  0.3 1900 ~  K1ABC W1AW R-10X"} << false;
    QTest::newRow("report-with-extra-payload")
      << QString {"060500 -10  0.3 1900 ~  K1ABC W1AW R-10 X"} << false;
  }

  void foxReportRequiresStandaloneReportToken()
  {
    QFETCH(QString, line);
    QFETCH(bool, displayRight);
    DecodedText const message {line};
    auto context = routingContext();
    context.specOp = SpecOp::FOX;

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QCOMPARE(decision.displayRight, displayRight);
  }

  void competingFoxAlertRequiresFullyFormedDecode_data()
  {
    QTest::addColumn<QString>("line");
    QTest::addColumn<bool>("competing");
    QTest::newRow("short-free-text-report")
      << QString {"060500 -10  0.3  950 ~  R-10"} << false;
    QTest::newRow("other-hound-report")
      << QString {"060500 -10  0.3  950 ~  K1XYZ W9AAA R-10"} << true;
    QTest::newRow("for-us-report")
      << QString {"060500 -10  0.3  950 ~  K1ABC W9AAA R-10"} << false;
    QTest::newRow("above-fox-band")
      << QString {"060500 -10  0.3 1500 ~  K1XYZ W9AAA R-10"} << false;
  }

  void competingFoxAlertRequiresFullyFormedDecode()
  {
    QFETCH(QString, line);
    QFETCH(bool, competing);
    DecodedText const message {line};
    auto context = routingContext();
    context.specOp = SpecOp::FOX;

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QCOMPARE(decision.competingFoxReport, competing);
  }

  void safelyMalformedDecodeDoesNotRouteRight()
  {
    DecodedText const message {"malformed"};
    auto context = routingContext();

    auto const decision = DecodeOutputPlan::decideRouting(message, message, false, context);

    QVERIFY(!decision.displayRight);
    QVERIFY(!decision.forUs);
  }

  void displayLeftSkipsAveragedFoxAndFilteredLines()
  {
    using DecodeOutputPlan::shouldDisplayLeft;
    QVERIFY(shouldDisplayLeft(false, "FT8", SpecOp::NONE, false, false));
    QVERIFY(!shouldDisplayLeft(true, "FT8", SpecOp::NONE, false, false));
    QVERIFY(!shouldDisplayLeft(false, "FT8", SpecOp::FOX, false, false));
    QVERIFY(!shouldDisplayLeft(false, "FT8", SpecOp::NONE, true, false));
    QVERIFY(shouldDisplayLeft(false, "FT8", SpecOp::NONE, true, true));
  }

  void pskPostingRequiresStandardMessageOutsideHoundMode()
  {
    using DecodeOutputPlan::shouldPostPsk;
    QVERIFY(shouldPostPsk("FT8", SpecOp::NONE, false, true, true));
    QVERIFY(!shouldPostPsk("FT8", SpecOp::NONE, false, true, false));
    QVERIFY(!shouldPostPsk("FT8", SpecOp::NONE, false, false, true));
    QVERIFY(!shouldPostPsk("FT8", SpecOp::HOUND, false, true, true));
    QVERIFY(shouldPostPsk("FT8", SpecOp::HOUND, true, true, true));
    QVERIFY(shouldPostPsk("FST4W", SpecOp::NONE, false, false, true));
  }

  void flushesFoxActivityOnlyForFoxBatch()
  {
    auto const actions = DecodeOutputPlan::finishBatchActions("FT8", SpecOp::FOX,
                                                              true, "one\ntwo\n");
    QCOMPARE(actionNames(actions), QStringList({"flush-fox"}));
    QCOMPARE(actions[0].text, QString {"one\ntwo\n"});
    QVERIFY(DecodeOutputPlan::finishBatchActions("FT8", SpecOp::NONE,
                                                 true, "one\n").isEmpty());
  }
};

QTEST_MAIN(TestDecodeOutputPlan)
#include "test_decode_output_plan.moc"
