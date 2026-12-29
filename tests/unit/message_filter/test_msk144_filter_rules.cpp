#include <QtTest>

#include "MessageFilterRules.hpp"

class TestMSK144FilterRules : public QObject
{
    Q_OBJECT

private slots:
    void testLiteralKeywords_data()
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
        QTest::newRow("payload prefix") << "CQ W1AW FN31" << "W1" << true << true;
        QTest::newRow("payload leading space") << "CQ W1AW FN31" << " W1" << true << false;
        QTest::newRow("payload trailing space") << "CQ W1AW FN31" << "W1 " << true << false;
    }

    void testLiteralKeywords()
    {
        QFETCH(QString, message);
        QFETCH(QString, keyword);
        QFETCH(bool, payloadOnly);
        QFETCH(bool, matched);

        MessageFilterLogic::FilterContext ctx;
        ctx.filtersForWord2 = payloadOnly;
        ctx.blacklisted = true;
        ctx.blacklistKeywords = QStringList {QString {}, keyword};
        auto evaluation = MessageFilterRules::evaluateMSK144Text(message, "W1AW", ctx);
        QCOMPARE(evaluation.result.filtered, matched);
        QCOMPARE(evaluation.result.shouldReturn, matched);
        QCOMPARE(evaluation.result.ruleKey, matched ? QStringLiteral("Blacklisted") : QString {});

        ctx.blacklisted = false;
        ctx.whitelisted = true;
        ctx.whitelistKeywords = ctx.blacklistKeywords;
        evaluation = MessageFilterRules::evaluateMSK144Text(message, "W1AW", ctx);
        QCOMPARE(evaluation.result.filtered, !matched);
        QCOMPARE(evaluation.result.shouldReturn, !matched);
        QCOMPARE(evaluation.result.whitelistMatched, matched);
        QCOMPARE(evaluation.result.ruleKey, matched ? QString {} : QStringLiteral("Whitelisted"));

        ctx.alwaysPass = true;
        ctx.passKeywords = ctx.blacklistKeywords;
        evaluation = MessageFilterRules::evaluateMSK144Text(message, "W1AW", ctx);
        QCOMPARE(evaluation.filtersApplied, !matched);
        QCOMPARE(evaluation.result.filtered, !matched);
        QCOMPARE(evaluation.result.alwaysPassed, matched);
    }

    void testSpecialModesAndDisabledLists()
    {
        auto const message = QStringLiteral("CQ K1ABC FN20");
        MessageFilterLogic::FilterContext ctx;
        ctx.passKeywords = QStringList {"K1ABC"};
        ctx.blacklistKeywords = QStringList {"K1ABC"};
        ctx.whitelistKeywords = QStringList {"N0ONE"};
        auto evaluation = MessageFilterRules::evaluateMSK144Text(message, "K1ABC", ctx);
        QVERIFY(evaluation.filtersApplied);
        QVERIFY(!evaluation.result.filtered);

        ctx.alwaysPass = true;
        ctx.blacklisted = true;
        ctx.whitelisted = true;
        for (auto mode : {SpecialOperatingActivity::HOUND, SpecialOperatingActivity::FOX}) {
            ctx.specOp = mode;
            evaluation = MessageFilterRules::evaluateMSK144Text(message, "K1ABC", ctx);
            QVERIFY(evaluation.filtersApplied);
            QVERIFY(!evaluation.result.filtered);
            QVERIFY(!evaluation.result.shouldReturn);
        }
    }

    void testBlacklist()
    {
        MessageFilterLogic::FilterContext ctx;
        ctx.filtersForWord2 = true;
        ctx.blacklisted = true;
        ctx.blacklistKeywords = QStringList() << "K1ABC";

        auto result = MessageFilterRules::evaluateMSK144Text("CQ K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(result.filtered);
        QVERIFY(result.shouldReturn);
    }

    void testWhitelist()
    {
        MessageFilterLogic::FilterContext ctx;
        ctx.filtersForWord2 = true;
        ctx.whitelisted = true;
        ctx.whitelistKeywords = QStringList() << "K1ABC";

        auto result1 = MessageFilterRules::evaluateMSK144Text("CQ K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(!result1.filtered);
        QVERIFY(!result1.shouldReturn);

        auto result2 = MessageFilterRules::evaluateMSK144Text("CQ W1AW FN20", "W1AW", ctx).result;
        QVERIFY(result2.filtered);
        QVERIFY(result2.shouldReturn);
    }

    void testBypass()
    {
        MessageFilterLogic::FilterContext ctx;
        ctx.bypass = true;
        ctx.filtersForWord2 = true;
        ctx.blacklisted = true;
        ctx.blacklistKeywords = QStringList() << "K1ABC";

        auto result = MessageFilterRules::evaluateMSK144Text("CQ K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(!result.filtered);
        QVERIFY(!result.shouldReturn);
    }

    void testDirectionalCQ()
    {
        MessageFilterLogic::FilterContext ctx;
        ctx.filtersForWord2 = true;
        ctx.blacklisted = true;
        ctx.blacklistKeywords = QStringList() << "K1ABC";

        auto result = MessageFilterRules::evaluateMSK144Text("CQ DX K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(result.filtered);
        QVERIFY(result.shouldReturn);
    }

    void testAlwaysPass()
    {
        MessageFilterLogic::FilterContext ctx;
        ctx.filtersForWord2 = true;
        ctx.alwaysPass = true;
        ctx.blacklisted = true;
        ctx.passKeywords = QStringList() << "K1ABC";
        ctx.blacklistKeywords = QStringList() << "K1ABC";

        auto result = MessageFilterRules::evaluateMSK144Text("CQ K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(!result.filtered);
        QVERIFY(!result.shouldReturn);
    }

    void testScoringPounceResetsScores()
    {
        MessageFilterLogic::FilterContext ctx;
        ctx.filtersForWord2 = true;
        ctx.filtersForWaitAndPounceOnly = true;
        ctx.blacklisted = true;
        ctx.blacklistKeywords = QStringList() << "K1ABC";
        ctx.pounce = true;
        ctx.respondPolicy = AutoRespondPolicy::MaxDistance;

        auto result = MessageFilterRules::evaluateMSK144Text(
          "CQ K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(result.resetPoints);

        ctx.respondPolicy = AutoRespondPolicy::First;
        result = MessageFilterRules::evaluateMSK144Text(
          "CQ K1ABC FN20", "K1ABC", ctx).result;
        QVERIFY(!result.resetPoints);
    }
};

QTEST_GUILESS_MAIN(TestMSK144FilterRules)
#include "test_msk144_filter_rules.moc"
