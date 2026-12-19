// What each mode's spectrum feeds: CW has a waterfall but no decoder, so
// nothing may start or feed jt9 while it is selected.

#include <QtTest>

#include "widgets/ModeTraits.hpp"

class TestCwModeTraits final
  : public QObject
{
  Q_OBJECT

private slots:

  void cwHasNoDecoder ()
  {
    QVERIFY (!ModeTraits::hasDecoder (QStringLiteral ("CW")));
    QVERIFY (!ModeTraits::usesJt9Process (QStringLiteral ("CW"), false));
  }

  void liveEntryModes ()
  {
    QVERIFY (ModeTraits::isLiveEntry (QStringLiteral ("CW")));
    QVERIFY (ModeTraits::isLiveEntry (QStringLiteral ("JTTY")));
    QVERIFY (!ModeTraits::isLiveEntry (QStringLiteral ("FT8")));
  }

  void jt9ModesAreUnchanged_data ()
  {
    QTest::addColumn<QString> ("mode");
    QTest::addColumn<bool> ("fast9");
    QTest::addColumn<bool> ("expected");
    QTest::newRow ("FT8") << QStringLiteral ("FT8") << false << true;
    QTest::newRow ("Q65") << QStringLiteral ("Q65") << false << true;
    QTest::newRow ("JT9") << QStringLiteral ("JT9") << false << true;
    QTest::newRow ("fast JT9") << QStringLiteral ("JT9") << true << false;
    QTest::newRow ("WSPR") << QStringLiteral ("WSPR") << false << false;
    QTest::newRow ("MSK144") << QStringLiteral ("MSK144") << false << false;
    QTest::newRow ("JTTY") << QStringLiteral ("JTTY") << false << false;
  }

  void jt9ModesAreUnchanged ()
  {
    QFETCH (QString, mode);
    QFETCH (bool, fast9);
    QFETCH (bool, expected);
    QCOMPARE (ModeTraits::usesJt9Process (mode, fast9), expected);
    QVERIFY (ModeTraits::hasDecoder (mode));
  }
};

QTEST_GUILESS_MAIN (TestCwModeTraits);
#include "test_cw_mode_traits.moc"
