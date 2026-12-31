// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include "logbook/QsoPower.hpp"

class TestQsoPower : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void peak_survives_receive ()
  {
    QsoPower power;
    power.observe (20000, true, false);
    power.observe (50000, true, false);
    power.observe (30000, true, false);
    power.observe (0, false, false);
    QCOMPARE (power.watts (), QStringLiteral ("50"));
    power.clear ();
    QVERIFY (power.watts ().isEmpty ());
  }

  void ignore_tune_receive_and_missing_readings ()
  {
    QsoPower power;
    power.observe (100000, true, true);
    power.observe (100000, false, false);
    power.observe (0, true, false);
    QVERIFY (power.watts ().isEmpty ());
    power.observe (125, true, false);
    QCOMPARE (power.watts (), QStringLiteral ("0.125"));
  }
};

QTEST_GUILESS_MAIN (TestQsoPower)
#include "test_qso_power.moc"
