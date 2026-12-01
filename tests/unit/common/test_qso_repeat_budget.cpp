#include <QtTest>

#include "QsoRepeatBudget.hpp"

class TestQsoRepeatBudget final : public QObject
{
  Q_OBJECT

private slots:
  void minutesBecomeMilliseconds_data ();
  void minutesBecomeMilliseconds ();
  void outOfRangeIsBroughtIntoRange_data ();
  void outOfRangeIsBroughtIntoRange ();
  void defaultIsThirtyMaximumIsSixty ();
};

void TestQsoRepeatBudget::minutesBecomeMilliseconds_data ()
{
  QTest::addColumn<int> ("minutes");
  QTest::addColumn<int> ("expectedMs");

  QTest::newRow ("shortest") << 1 << 60000;
  QTest::newRow ("ten minutes") << 10 << 600000;
  QTest::newRow ("default") << qsoRepeatLimitDefaultMinutes << 1800000;
  QTest::newRow ("longest") << 60 << 3600000;
}

void TestQsoRepeatBudget::minutesBecomeMilliseconds ()
{
  QFETCH (int, minutes);
  QFETCH (int, expectedMs);
  QCOMPARE (qsoRepeatBudgetMs (minutes), expectedMs);
}

void TestQsoRepeatBudget::outOfRangeIsBroughtIntoRange_data ()
{
  QTest::addColumn<int> ("minutes");
  QTest::addColumn<int> ("expectedMs");

  QTest::newRow ("zero") << 0 << 60000;
  QTest::newRow ("negative") << -5 << 60000;
  QTest::newRow ("too long") << 600 << 3600000;
}

void TestQsoRepeatBudget::outOfRangeIsBroughtIntoRange ()
{
  QFETCH (int, minutes);
  QFETCH (int, expectedMs);
  QCOMPARE (qsoRepeatBudgetMs (minutes), expectedMs);
}

void TestQsoRepeatBudget::defaultIsThirtyMaximumIsSixty ()
{
  QCOMPARE (qsoRepeatLimitDefaultMinutes, 30);
  QCOMPARE (qsoRepeatLimitMaxMinutes, 60);
  QCOMPARE (qsoRepeatLimitMinMinutes, 1);
}

QTEST_GUILESS_MAIN (TestQsoRepeatBudget)

#include "test_qso_repeat_budget.moc"
