#include <QtTest>
#include <QSignalSpy>

#include <cstdio>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

#include "Audio/IqHuntScheduler.hpp"

using IqHuntRun::Mode;

namespace
{
  constexpr double t0 = 1796147040.0;           // a multiple of 15 s

  // The test program is its own jt9 and wsprd. As jt9 (`--ft8 ... wav`) it echoes the period's
  // time from the wav name, so the order in which periods ran can be read from the results; a
  // command line other than the one the scheduler is meant to give decodes nothing. As wsprd
  // (`-a dir -f MHz wav`) it writes ALL_WSPR.TXT into the directory given by -a.
  int run_as_jt9 (QStringList const& a)
  {
    auto const has = [&a] (QString const& option, QString const& value) {
      int const i = a.indexOf (option);
      return i >= 0 && i + 1 < a.size () && a.at (i + 1) == value;
    };
    if (has ("-c", "FAIL"))
      {
        std::puts ("174400 -12  0.3 1480 ~  CQ K1ABC FN42");
        return 2;
      }
    if (a.first () == "--ft8")
      {
        if (!has ("-d", "3") || !has ("-p", "15") || !has ("-c", "W3SZ") || !has ("-r", "SHARE")
            || a.contains ("-X") || !a.last ().endsWith (".wav")) return 0;
      }
    else if (a.first () == "--ft4")
      {
        // two different stations 2 Hz apart
        QString const name = QFileInfo {a.last ()}.fileName ();
        std::puts (qPrintable (QString {"%1 -10  0.2 1480 +  CQ K1ABC FN42"}.arg (name.mid (7, 6))));
        std::puts (qPrintable (QString {"%1 -11  0.2 1482 +  CQ K2DEF FN43"}.arg (name.mid (7, 6))));
        return 0;
      }
    else if (a.first () == "--jt65")
      {
        // deep search (-d 35) with the own call and CALL3.TXT in the -a directory, the whole band
        // (-F 1000, -X 64); anything else decodes nothing
        int const d = a.indexOf ("-a");
        if (!has ("-d", "35") || !has ("-X", "64") || !has ("-F", "1000") || !has ("-b", "B")
            || !has ("-c", "W3SZ") || d < 0 || d + 1 >= a.size ()
            || !QFile::exists (QDir {a.at (d + 1)}.filePath ("CALL3.TXT"))) return 0;
        QString const hhmm = QFileInfo {a.last ()}.fileName ().mid (7, 4);       // 000101_HHmm.wav
        // a 22 character message, then the flags
        std::puts (qPrintable (QString {"%1 -12  0.3 1480 # %2"}.arg (hhmm).arg (QString {"CQ K1ABC FN42"}.leftJustified (22))));
        std::puts (qPrintable (QString {"%1 -25  0.4 1100 # %2 d2"}.arg (hhmm).arg (QString {"K2DEF W3SZ -10"}.leftJustified (22))));
        return 0;
      }
    else
      {
        return 0;
      }
    QString const name = QFileInfo {a.last ()}.fileName ();   // 000101_HHmmss.wav
    std::puts (qPrintable (QString {"%1 -12  0.3 1480 ~  CQ K1ABC FN42"}.arg (name.mid (7, 6))));
    std::puts (qPrintable (QString {"%1  -5  0.1  900 ~  a1"}.arg (name.mid (7, 6))));   // not a message
    // a fresh jt9 prints a hashed call it cannot resolve as "<...>": kept with one hash and a call,
    // dropped with two
    std::puts (qPrintable (QString {"%1 -13  0.2 1620 ~  <...> KE9BPC EN61"}.arg (name.mid (7, 6))));
    std::puts (qPrintable (QString {"%1 -14  0.2 1700 ~  <...> <...> 540623 JO21XK"}.arg (name.mid (7, 6))));
    return 0;
  }

  int run_as_wsprd (QStringList const& a)
  {
    int const f = a.indexOf ("-f"), d = a.indexOf ("-a");
    if (f < 0 || d < 0 || a.at (f + 1) != "14.095600" || !a.last ().endsWith ("_0918.wav")) return 0;
    QFile out {QDir {a.at (d + 1)}.filePath ("ALL_WSPR.TXT")};
    if (!out.open (QIODevice::WriteOnly | QIODevice::Text)) return 1;
    QTextStream s {&out};
    s << "150426 0918  -9  1.13  14.0970463  ND6P DM04 30            0  0.68  1  1    0  0   0     1   612\n";
    s << "150426 0918 -12  0.50  14.0970000  <...> FN42AB 37   0  0.68  1  1    0  0   0     1   612\n";
    return 0;
  }
}

class TestIqHuntScheduler : public QObject
{
  Q_OBJECT

  IqHuntScheduler::Params params (int parallel)
  {
    IqHuntScheduler::Params p;
    p.jt9_path = QCoreApplication::applicationFilePath ();
    p.wsprd_path = QCoreApplication::applicationFilePath ();
    p.my_call = "W3SZ";
    p.share_dir = "SHARE";
    p.maxParallel = parallel;
    return p;
  }

private Q_SLOTS:
  void earliestDeadlineRunsFirstAndAtMostMaxParallel ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000 * 15, 0);
    IqHuntRun::Slot const ft8 {Mode::FT8};
    s.submit (0, ft8, t0, audio, 7074000.0);             // starts at once
    s.submit (1, ft8, t0 + 30.0, audio, 7074000.0);      // deadline later
    s.submit (2, ft8, t0 + 15.0, audio, 7074000.0, 7071000.0);   // deadline earlier: runs before slot 1
    QCOMPARE (s.running (), 1);
    QCOMPARE (s.pending (), 2);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 3, 10000);
    QCOMPARE (spy.at (0).at (1).toLongLong (), qint64 (t0));
    QCOMPARE (spy.at (1).at (1).toLongLong (), qint64 (t0 + 15));
    QCOMPARE (spy.at (2).at (1).toLongLong (), qint64 (t0 + 30));
    auto const r = spy.at (1).at (0).value<QList<IqHuntScheduler::Result>> ();
    QCOMPARE (r.size (), 2);
    QCOMPARE (r.at (1).message, QString ("<...> KE9BPC EN61"));   // a hashed call is kept in a slot
    QCOMPARE (r.at (0).slot, 2);
    QCOMPARE (r.at (0).table_hz, 7071000.0);                // the job's own working frequency and setting
    QVERIFY (r.at (0).what.mode == Mode::FT8);
    QCOMPARE (r.at (0).message, QString ("CQ K1ABC FN42"));
    QCOMPARE (r.at (0).frequency_hz, 7074000.0 + 1480.0);   // the dial plus the audio frequency
    QCOMPARE (r.at (0).utc, QString ("174415"));             // the stand-in echoes the wav's name
    QCOMPARE (s.droppedTotal (), 0);
    QCOMPARE (s.failed (2), 0);
    // the job directories are removed
    QVERIFY (QDir {dir.path ()}.entryList (QDir::Dirs | QDir::NoDotAndDotDot).isEmpty ());
  }

  void aSignalInTheOverlapOfTwoChannelsIsReportedOnce ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000 * 15, 0);
    IqHuntRun::Slot const ft8 {Mode::FT8};
    // the stand-in decodes the same message at audio 1480 Hz in every channel
    s.submit (0, ft8, t0, audio, 7074000.0);            // the signal at 7075480 Hz
    s.submit (0, ft8, t0, audio, 7074005.0);            // the same signal, from the next channel (5 Hz apart)
    s.submit (0, ft8, t0, audio, 7077000.0);            // another signal with the same text, far away
    QTRY_COMPARE_WITH_TIMEOUT (s.pending () + s.running (), 0, 10000);
    QCOMPARE (spy.count (), 2);
    QCOMPARE (spy.at (0).at (0).value<QList<IqHuntScheduler::Result>> ().at (0).frequency_hz, 7075480.0);
    QCOMPARE (spy.at (1).at (0).value<QList<IqHuntScheduler::Result>> ().at (0).frequency_hz, 7078480.0);
    // a slot that was changed starts afresh: the same period reported again is not a repeat
    s.cancelSlot (0);
    s.submit (0, ft8, t0, audio, 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 3, 10000);
    // another slot's identical decode is its own
    s.submit (1, ft8, t0, audio, 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 4, 10000);
  }

  void aDifferentStationOrPeriodIsNotARepeat ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000 * 8, 0);
    IqHuntRun::Slot const ft4 {Mode::FT4};
    // two stations 2 Hz apart in one period: both are kept
    s.submit (0, ft4, t0, audio, 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 1, 10000);
    QCOMPARE (spy.at (0).at (0).value<QList<IqHuntScheduler::Result>> ().size (), 2);
    // the same two from the next channel are both repeats
    s.submit (0, ft4, t0, audio, 7074003.0);
    QTRY_COMPARE_WITH_TIMEOUT (s.pending () + s.running (), 0, 10000);
    QCOMPARE (spy.count (), 1);
    // the same text in the next period is a new report
    s.submit (0, ft4, t0 + 15.0, audio, 7074003.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 2, 10000);
    QCOMPARE (spy.at (1).at (0).value<QList<IqHuntScheduler::Result>> ().size (), 2);
  }

  void expiredPeriodStartsNoProcess ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000 * 15, 0);
    IqHuntRun::Slot const ft8 {Mode::FT8};
    s.submit (0, ft8, t0, audio, 7074000.0);                 // runs
    s.submit (1, ft8, t0 - 100.0, audio, 7074000.0);         // ended 85 s ago: past its 45 s budget
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 1, 10000);
    QTRY_COMPARE_WITH_TIMEOUT (s.pending (), 0, 3000);
    QCOMPARE (s.dropped (1), 1);
    QCOMPARE (s.dropped (0), 0);
    QCOMPARE (spy.count (), 1);
  }

  void resetDroppedZeroesTheCountsReadByTheGui ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    s.setClock ([] {return t0 + 20.0;});
    std::vector<short> const audio (12000 * 15, 0);
    IqHuntRun::Slot const ft8 {Mode::FT8};
    s.submit (1, ft8, t0 - 100.0, audio, 7074000.0);         // past its budget: dropped
    QTRY_COMPARE_WITH_TIMEOUT (s.dropped (1), 1, 3000);
    s.resetDropped ();
    QCOMPARE (s.dropped (1), 0);
    QCOMPARE (s.droppedTotal (), 0);
  }

  void decodeLineKeepsJt9sColumns ()
  {
    IqHuntScheduler::Result r;
    r.table_hz = 14074000.0;
    r.utc = "123000";
    r.snr = -12;
    r.dt = 0.3;
    r.frequency_hz = r.table_hz + 1500.0;
    r.message = "CQ K1ABC FN42";
    r.mode = IqHuntRun::Mode::FT8;
    QCOMPARE (IqHuntScheduler::decodeLine (r), QString {"123000 -12  0.3 1500 ~  CQ K1ABC FN42"});
    r.mode = IqHuntRun::Mode::FT4;
    QCOMPARE (IqHuntScheduler::decodeLine (r), QString {"123000 -12  0.3 1500 +  CQ K1ABC FN42"});
    r.mode = IqHuntRun::Mode::JT65;
    QCOMPARE (IqHuntScheduler::decodeLine (r), QString {"123000 -12  0.3 1500 #  CQ K1ABC FN42"});
    r.mode = IqHuntRun::Mode::Q65;
    r.utc = "1230";
    r.snr = -5;
    r.dt = -0.4;
    r.frequency_hz = r.table_hz + 4000.0;
    r.message = "CQ DX K1ABC";
    QCOMPARE (IqHuntScheduler::decodeLine (r), QString {"1230  -5 -0.4 4000 :  CQ DX K1ABC"});
  }
  void decodeLineClampsTheAudioColumn ()
  {
    IqHuntScheduler::Result r;
    r.mode = IqHuntRun::Mode::FT4;
    r.table_hz = 14080000.0;
    r.utc = "0000";
    r.message = "X";
    r.frequency_hz = r.table_hz - 300.0;
    QCOMPARE (IqHuntScheduler::decodeLine (r), QString {"0000   0  0.0    0 +  X"});
    r.frequency_hz = r.table_hz + 20000.0;
    QCOMPARE (IqHuntScheduler::decodeLine (r), QString {"0000   0  0.0 9999 +  X"});
  }
  void wsprGoesThroughWsprd ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    double const start = 1430039880.0;                       // 2015-04-26 09:18:00 UTC
    s.setClock ([start] {return start + 130.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    s.submit (3, {Mode::WSPR}, start, std::vector<short> (12000 * 120, 0), 14095600.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 1, 10000);
    auto const r = spy.at (0).at (0).value<QList<IqHuntScheduler::Result>> ();
    QCOMPARE (r.size (), 1);
    QCOMPARE (r.at (0).call, QString ("ND6P"));
    QCOMPARE (r.at (0).grid, QString ("DM04"));
    QCOMPARE (r.at (0).power_dbm, 30);
    QCOMPARE (r.at (0).snr, -9);
    QCOMPARE (r.at (0).frequency_hz, 14097046.3);
    QCOMPARE (r.at (0).message, QString ("ND6P DM04 30"));
  }

  void cancelWhileJobsRunEndsThemQuietly ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (2));
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000 * 15, 0);
    for (int k = 0; k < 4; ++k) s.submit (k % 3, {Mode::FT8}, t0 + 15.0 * k, audio, 7074000.0);
    QCOMPARE (s.running (), 2);
    s.cancel ();                                              // two running, two waiting
    QCOMPARE (s.running (), 0);
    QCOMPARE (s.pending (), 0);
    QCoreApplication::processEvents ();                       // a late exit must report nothing
    QCOMPARE (spy.count (), 0);
    QVERIFY (QDir {dir.path ()}.entryList (QDir::Dirs | QDir::NoDotAndDotDot).isEmpty ());
    // and it still works afterwards
    s.submit (0, {Mode::FT8}, t0, audio, 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 1, 10000);
  }

  void jt65GetsTheDeepSearchOptionsAndDropsNoise ()
  {
    QTemporaryDir dir, share;
    QFile call3 {share.filePath ("CALL3.TXT")};
    QVERIFY (call3.open (QIODevice::WriteOnly));
    call3.write ("K1ABC\n");
    call3.close ();
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    auto p = params (1);
    p.call3_path = call3.fileName ();
    s.setParams (p);
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    s.submit (0, {Mode::JT65, 'B'}, t0, std::vector<short> (12000 * 60, 0), 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 1, 10000);
    auto const r = spy.at (0).at (0).value<QList<IqHuntScheduler::Result>> ();
    QCOMPARE (r.size (), 1);                                  // the "d2" line is a noise guess
    QCOMPARE (r.at (0).message, QString ("CQ K1ABC FN42"));
    QCOMPARE (r.at (0).frequency_hz, 7074000.0 + 1480.0);
  }

  void cancelSlotEndsOnlyThatSlotsPeriods ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    s.setParams (params (1));
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000 * 15, 0);
    s.submit (0, {Mode::FT8}, t0, audio, 7074000.0);                // runs
    s.submit (1, {Mode::FT8}, t0 + 15.0, audio, 7074000.0);         // waits
    s.submit (0, {Mode::FT8}, t0 + 30.0, audio, 7074000.0);         // waits
    QCOMPARE (s.running (), 1);
    QCOMPARE (s.pending (), 2);
    s.cancelSlot (0);                                               // the running period and one waiting
    QCOMPARE (s.droppedTotal (), 0);                                // not a lateness drop
    QCoreApplication::processEvents ();
    QTRY_COMPARE_WITH_TIMEOUT (spy.count (), 1, 10000);             // slot 1's period still runs
    auto const r = spy.at (0).at (0).value<QList<IqHuntScheduler::Result>> ();
    QCOMPARE (r.at (0).slot, 1);
    QTRY_COMPARE_WITH_TIMEOUT (s.running () + s.pending (), 0, 5000);
    QCOMPARE (spy.count (), 1);
  }

  void missingProgramIsCountedAsFailed ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    auto p = params (1);
    p.jt9_path = "no_such_dir/no_such_jt9";
    s.setParams (p);
    s.setClock ([] {return t0 + 20.0;});
    s.submit (0, {Mode::FT8}, t0, std::vector<short> (12000, 0), 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (s.failed (0), 1, 5000);
    QCOMPARE (s.running (), 0);
  }

  void aDecoderThatReportsAnErrorIsCountedForItsSlotAndItsOutputNotUsed ()
  {
    QTemporaryDir dir;
    IqHuntScheduler s;
    s.setWorkDir (dir.path ());
    auto p = params (1);
    p.my_call = "FAIL";                       // the stand-in prints a decode, then exits with status 2
    s.setParams (p);
    s.setClock ([] {return t0 + 20.0;});
    QSignalSpy spy {&s, &IqHuntScheduler::decoded};
    std::vector<short> const audio (12000, 0);
    s.submit (1, {Mode::FT8}, t0, audio, 7074000.0);
    QTRY_COMPARE_WITH_TIMEOUT (s.failed (1), 1, 5000);
    QCOMPARE (s.failed (0), 0);
    QCOMPARE (spy.count (), 0);
    s.resetDropped ();
    QCOMPARE (s.failed (1), 0);
    // ended on purpose: not a failure
    s.submit (1, {Mode::FT8}, t0, audio, 7074000.0);
    s.cancelSlot (1);
    QCoreApplication::processEvents ();
    QCOMPARE (s.failed (1), 0);
    s.submit (2, {Mode::FT8}, t0, audio, 7074000.0);
    s.cancel ();
    QCoreApplication::processEvents ();
    QCOMPARE (s.failed (2), 0);
  }
};

int main (int argc, char * argv[])
{
  if (argc > 1 && QByteArray {argv[1]}.startsWith ("--"))
    {
      QStringList args;
      for (int i = 1; i < argc; ++i) args << QString::fromLocal8Bit (argv[i]);
      return run_as_jt9 (args);
    }
  if (argc > 2 && QByteArray {argv[1]} == "-a")
    {
      QStringList args;
      for (int i = 1; i < argc; ++i) args << QString::fromLocal8Bit (argv[i]);
      return run_as_wsprd (args);
    }
  QCoreApplication app {argc, argv};
  TestIqHuntScheduler test;
  return QTest::qExec (&test, argc, argv);
}
#include "test_iq_hunt_scheduler.moc"
