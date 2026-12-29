#include <limits>

#include <QtTest>

#include "Transceiver/TCIProtocol.hpp"

class TestTciProtocol final
  : public QObject
{
  Q_OBJECT

private slots:
  void parsesFrequency_data ()
  {
    QTest::addColumn<QString> ("text");
    QTest::addColumn<quint64> ("expected");

    QTest::newRow ("ordinary HF") << QString {"14074000"} << quint64 {14074000u};
    QTest::newRow ("below signed 32-bit boundary") << QString {"2147483647"} << quint64 {2147483647u};
    QTest::newRow ("at signed 32-bit boundary") << QString {"2147483648"} << quint64 {2147483648u};
    QTest::newRow ("above signed 32-bit boundary") << QString {"2147483649"} << quint64 {2147483649u};
    QTest::newRow ("10.368 GHz") << QString {"10368000000"} << quint64 {10368000000u};
    QTest::newRow ("upper supported TCI range") << QString {"250000000000"} << quint64 {250000000000u};
    QTest::newRow ("leading zeros") << QString {"00014074000"} << quint64 {14074000u};
    QTest::newRow ("zero") << QString {"0"} << quint64 {0u};
    QTest::newRow ("quint64 maximum")
      << QString {"18446744073709551615"} << (std::numeric_limits<quint64>::max) ();
  }

  void parsesFrequency ()
  {
    QFETCH (QString, text);
    QFETCH (quint64, expected);

    quint64 frequency {99u};
    QVERIFY (TciProtocol::parse_frequency (text, &frequency));
    QCOMPARE (frequency, expected);
  }

  void rejectsMalformedFrequency_data ()
  {
    QTest::addColumn<QString> ("text");

    QTest::newRow ("empty") << QString {};
    QTest::newRow ("negative") << QString {"-14074000"};
    QTest::newRow ("positive sign") << QString {"+14074000"};
    QTest::newRow ("leading whitespace") << QString {" 14074000"};
    QTest::newRow ("trailing whitespace") << QString {"14074000 "};
    QTest::newRow ("group separator") << QString {"14,074,000"};
    QTest::newRow ("decimal") << QString {"14074.000"};
    QTest::newRow ("exponent") << QString {"14074e3"};
    QTest::newRow ("trailing text") << QString {"14074000Hz"};
    QTest::newRow ("unicode digit") << QString::fromUtf8 ("١٤٠٧٤٠٠٠");
    QTest::newRow ("replacement character")
      << QString {"14"} + QChar {QChar::ReplacementCharacter} + QString {"074000"};
    QTest::newRow ("overflow") << QString {"18446744073709551616"};
  }

  void rejectsMalformedFrequency ()
  {
    QFETCH (QString, text);

    quint64 frequency {99u};
    QVERIFY (!TciProtocol::parse_frequency (text, &frequency));
    QCOMPARE (frequency, quint64 {99u});
  }

  void rejectsMissingOutput ()
  {
    QVERIFY (!TciProtocol::parse_frequency (QString {"14074000"}, nullptr));
  }

  void comparesFrequencyDifference_data ()
  {
    QTest::addColumn<quint64> ("lhs");
    QTest::addColumn<quint64> ("rhs");
    QTest::addColumn<bool> ("expected");

    QTest::newRow ("ordinary HF below threshold")
      << quint64 {14074000u} << quint64 {15073999u} << false;
    QTest::newRow ("below threshold")
      << quint64 {10368000000u} << quint64 {10368999999u} << false;
    QTest::newRow ("exact threshold")
      << quint64 {10368000000u} << quint64 {10369000000u} << false;
    QTest::newRow ("above threshold")
      << quint64 {10368000000u} << quint64 {10369000001u} << true;
    QTest::newRow ("above threshold reversed")
      << quint64 {10369000001u} << quint64 {10368000000u} << true;
    QTest::newRow ("signed boundary adjacent")
      << quint64 {2147483647u} << quint64 {2147483648u} << false;
    QTest::newRow ("upper supported range")
      << quint64 {250000000000u} << quint64 {249998999999u} << true;
    QTest::newRow ("quint64 upper edge")
      << (std::numeric_limits<quint64>::max) ()
      << (std::numeric_limits<quint64>::max) () - quint64 {1000001u} << true;
  }

  void comparesFrequencyDifference ()
  {
    QFETCH (quint64, lhs);
    QFETCH (quint64, rhs);
    QFETCH (bool, expected);

    QCOMPARE (TciProtocol::frequency_difference_exceeds (lhs, rhs, quint64 {1000000u}), expected);
  }

  void lowersAsciiTokens_data ()
  {
    QTest::addColumn<QString> ("input");
    QTest::addColumn<QString> ("expected");

    QTest::newRow ("already lower") << QString {"digu"} << QString {"digu"};
    QTest::newRow ("upper") << QString {"DIGU"} << QString {"digu"};
    QTest::newRow ("mixed") << QString {"Split_Enable"} << QString {"split_enable"};
    QTest::newRow ("digits and punctuation") << QString {"VFO_1:0,2"} << QString {"vfo_1:0,2"};
    QTest::newRow ("empty") << QString {} << QString {};
    QTest::newRow ("non-ascii unchanged")
      << QString::fromUtf8 ("\xE2\x84\xAA\xC4\xB0")
      << QString::fromUtf8 ("\xE2\x84\xAA\xC4\xB0");
  }

  void lowersAsciiTokens ()
  {
    QFETCH (QString, input);
    QFETCH (QString, expected);

    QCOMPARE (TciProtocol::to_ascii_lower (input), expected);
  }

  void comparesAsciiCaseInsensitively ()
  {
    QVERIFY (TciProtocol::equals_ascii_case_insensitive (QString {"ExpertSDR3"}, QLatin1String {"ExpertSDR3"}));
    QVERIFY (TciProtocol::equals_ascii_case_insensitive (QString {"EXPERTSDR3"}, QLatin1String {"ExpertSDR3"}));
    QVERIFY (TciProtocol::equals_ascii_case_insensitive (QString {"expertsdr3"}, QLatin1String {"ExpertSDR3"}));
    QVERIFY (TciProtocol::equals_ascii_case_insensitive (QString {"tHeTiS"}, QLatin1String {"Thetis"}));
    QVERIFY (!TciProtocol::equals_ascii_case_insensitive (QString {"ExpertSDR2"}, QLatin1String {"ExpertSDR3"}));
    QVERIFY (!TciProtocol::equals_ascii_case_insensitive (QString {"ExpertSDR3 "}, QLatin1String {"ExpertSDR3"}));
    QVERIFY (!TciProtocol::equals_ascii_case_insensitive (QString::fromUtf8 ("\xE2\x84\xAA"), QLatin1String {"k"}));
  }

  void parsesBool_data ()
  {
    QTest::addColumn<QString> ("text");
    QTest::addColumn<bool> ("expected");

    QTest::newRow ("lower true") << QString {"true"} << true;
    QTest::newRow ("upper TRUE") << QString {"TRUE"} << true;
    QTest::newRow ("mixed True") << QString {"True"} << true;
    QTest::newRow ("lower false") << QString {"false"} << false;
    QTest::newRow ("upper FALSE") << QString {"FALSE"} << false;
    QTest::newRow ("mixed False") << QString {"False"} << false;
  }

  void parsesBool ()
  {
    QFETCH (QString, text);
    QFETCH (bool, expected);

    bool value {!expected};
    QVERIFY (TciProtocol::parse_bool (text, &value));
    QCOMPARE (value, expected);
  }

  void rejectsMalformedBool_data ()
  {
    QTest::addColumn<QString> ("text");

    QTest::newRow ("empty") << QString {};
    QTest::newRow ("numeric 1") << QString {"1"};
    QTest::newRow ("numeric 0") << QString {"0"};
    QTest::newRow ("leading space") << QString {" true"};
    QTest::newRow ("trailing space") << QString {"false "};
    QTest::newRow ("invalid word") << QString {"invalid"};
    QTest::newRow ("prefix") << QString {"tru"};
  }

  void rejectsMalformedBool ()
  {
    QFETCH (QString, text);

    bool value {true};
    QVERIFY (!TciProtocol::parse_bool (text, &value));
    QCOMPARE (value, true);
  }

  void rejectsMissingBoolOutput ()
  {
    QVERIFY (!TciProtocol::parse_bool (QString {"true"}, nullptr));
  }

  void parsesCommand ()
  {
    TciProtocol::Command command {QString {"stale"}, QStringList {"arg"}};

    QVERIFY (TciProtocol::parse_command (QString {"READY"}, &command));
    QCOMPARE (command.name, QString {"ready"});
    QVERIFY (command.args.isEmpty ());

    QVERIFY (TciProtocol::parse_command (QString {"MODULATION:0,DIGU"}, &command));
    QCOMPARE (command.name, QString {"modulation"});
    QCOMPARE (command.args, (QStringList {"0", "DIGU"}));

    // Trailing colon with no arguments yields empty args rather than the verb.
    QVERIFY (TciProtocol::parse_command (QString {"AUDIO_START:"}, &command));
    QCOMPARE (command.name, QString {"audio_start"});
    QVERIFY (command.args.isEmpty ());

    // Empty arguments between commas are discarded per TCI 2.1 section 4.7.
    QVERIFY (TciProtocol::parse_command (QString {"VFO:0,,14074000"}, &command));
    QCOMPARE (command.name, QString {"vfo"});
    QCOMPARE (command.args, (QStringList {"0", "14074000"}));

    // Extra colons remain in the argument payload instead of dropping earlier fields.
    QVERIFY (TciProtocol::parse_command (QString {"VFO:0:0,14074000"}, &command));
    QCOMPARE (command.name, QString {"vfo"});
    QCOMPARE (command.args, (QStringList {"0:0", "14074000"}));
  }

  void rejectsMalformedCommand ()
  {
    TciProtocol::Command command {QString {"kept"}, QStringList {"a"}};

    QVERIFY (!TciProtocol::parse_command (QString {}, &command));
    QCOMPARE (command.name, QString {"kept"});
    QCOMPARE (command.args, QStringList {"a"});

    QVERIFY (!TciProtocol::parse_command (QString {":"}, &command));
    QCOMPARE (command.name, QString {"kept"});
    QCOMPARE (command.args, QStringList {"a"});

    QVERIFY (!TciProtocol::parse_command (QString {":0,14074000"}, &command));
    QCOMPARE (command.name, QString {"kept"});
    QCOMPARE (command.args, QStringList {"a"});

    QVERIFY (!TciProtocol::parse_command (QString {"READY"}, nullptr));
  }

  void parsesBatchedFrame ()
  {
    auto const commands = TciProtocol::parse_frame (
      QString {";PROTOCOL:EXPERTSDR3,2.1;:skip;START;;MODULATION:0,DIGU;SPLIT_ENABLE:0,TRUE;READY;"});

    QCOMPARE (commands.size (), 5);
    QCOMPARE (commands.at (0).name, QString {"protocol"});
    QCOMPARE (commands.at (0).args, (QStringList {"EXPERTSDR3", "2.1"}));
    QCOMPARE (commands.at (1).name, QString {"start"});
    QVERIFY (commands.at (1).args.isEmpty ());
    QCOMPARE (commands.at (2).name, QString {"modulation"});
    QCOMPARE (commands.at (2).args, (QStringList {"0", "DIGU"}));
    QCOMPARE (commands.at (3).name, QString {"split_enable"});
    QCOMPARE (commands.at (3).args, (QStringList {"0", "TRUE"}));
    QCOMPARE (commands.at (4).name, QString {"ready"});
    QVERIFY (commands.at (4).args.isEmpty ());
  }
};

QTEST_MAIN (TestTciProtocol)

#include "test_tci_protocol.moc"
