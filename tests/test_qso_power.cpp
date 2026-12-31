// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include "logbook/QsoPower.hpp"

/** Check how rig meter readings are collected and formatted for logging. */
class TestQsoPower : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  /** Verify that receive preserves the peak until the contact is cleared. */
  void peakSurvivesReceive ()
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

  /** Check that only valid transmit readings contribute, even below one watt. */
  void ignoreTuneReceiveAndMissingReadings ()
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
