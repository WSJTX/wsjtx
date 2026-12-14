#include <QtTest>

#include "ModeSpectrumProfile.hpp"

class TestModeSpectrumProfile final : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void profile_data ();
  void profile ();
};

void TestModeSpectrumProfile::profile_data ()
{
  QTest::addColumn<QString> ("mode");
  QTest::addColumn<bool> ("fastRequested");
  QTest::addColumn<bool> ("vhfFeatures");
  QTest::addColumn<int> ("submode");
  QTest::addColumn<int> ("primary");
  QTest::addColumn<bool> ("echoSupplement");
  QTest::addColumn<bool> ("jt9Fast");

  auto const wide = int (PrimarySpectrum::Wide);
  auto const fast = int (PrimarySpectrum::Fast);
  auto const row = [wide] (char const * name, QString const& mode,
                           bool requested = true, bool vhf = true, int submode = 4) {
    QTest::newRow (name) << mode << requested << vhf << submode
                         << wide << false << false;
  };

  row ("fst4", "FST4");
  row ("fst4w", "FST4W");
  row ("ft4", "FT4");
  row ("ft8", "FT8");
  row ("jt4", "JT4");
  row ("jt65", "JT65");
  row ("q65", "Q65");
  row ("jtty", "JTTY");
  row ("wspr", "WSPR");
  row ("freqcal-ignores-jt9-fast", "FreqCal");
  QTest::newRow ("echo") << QString {"Echo"} << true << true << 4
                          << wide << true << false;
  QTest::newRow ("msk144") << QString {"MSK144"} << false << false << 0
                            << fast << false << false;
  QTest::newRow ("jt9-slow-request") << QString {"JT9"} << false << true << 4
                                     << wide << false << false;
  QTest::newRow ("jt9-without-vhf") << QString {"JT9"} << true << false << 4
                                    << wide << false << false;
  QTest::newRow ("jt9-submode-d") << QString {"JT9"} << true << true << 3
                                  << wide << false << false;
  QTest::newRow ("jt9-submode-e") << QString {"JT9"} << true << true << 4
                                  << fast << false << true;
  QTest::newRow ("jt9-submode-h") << QString {"JT9"} << true << true << 7
                                  << fast << false << true;
  QTest::newRow ("jt9-negative-submode") << QString {"JT9"} << true << true << -1
                                         << wide << false << false;
  QTest::newRow ("jt9-submode-out-of-range") << QString {"JT9"} << true << true << 8
                                             << wide << false << false;
}

void TestModeSpectrumProfile::profile ()
{
  QFETCH (QString, mode);
  QFETCH (bool, fastRequested);
  QFETCH (bool, vhfFeatures);
  QFETCH (int, submode);
  QFETCH (int, primary);
  QFETCH (bool, echoSupplement);
  QFETCH (bool, jt9Fast);

  auto const result = modeSpectrumProfile (mode, fastRequested, vhfFeatures, submode);
  QCOMPARE (int (result.primary), primary);
  QCOMPARE (result.echoSupplement, echoSupplement);
  QCOMPARE (result.jt9Fast, jt9Fast);
  QCOMPARE (result.fastProcessing (), result.primary == PrimarySpectrum::Fast);
  QVERIFY (!result.jt9Fast || (mode == "JT9" && vhfFeatures
                              && submode >= 4 && submode <= 7));
}

QTEST_GUILESS_MAIN (TestModeSpectrumProfile)

#include "test_mode_spectrum_profile.moc"
