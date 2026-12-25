#include <QtTest>
#include <QSignalSpy>

#include <cstdio>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "Audio/IqDecodeText.hpp"
#include "Audio/IqMultiDecoder.hpp"

namespace
{
  // jt9's JT65 layout (format 1010): time snr dt freq, 1x, sync a2, 1x, message a22, 1x, flags a3
  QString jt65_line (QString const& message, QString const& flags, QString const& sync = "# ", int audio = 1480)
  {
    return QString {"0235 -24  0.9%1 %2 %3 %4"}.arg (QString::number (audio).rightJustified (5), sync,
                                                      message.leftJustified (22), flags.leftJustified (3));
  }

  // The test program is its own jt9: it is started as `--jt65|--ft8|--q65 ... wav` and prints what a
  // jt9 would for the channel in the wav's directory. A command line other than the one Wide decode
  // is meant to give for the mode decodes nothing.
  int run_as_jt9 (QStringList const& a)
  {
    auto const has = [&a] (QString const& option, QString const& value) {
      int const i = a.indexOf (option);
      return i >= 0 && i + 1 < a.size () && a.at (i + 1) == value;
    };
    QStringList lines;
    if (a.first () == "--ft8" && has ("-r", "FAIL"))
      {
        // one channel prints a decode and then fails, the other is fine
        std::puts ("0235 -12  0.3 1480 ~  CQ K1ABC FN42");
        return QDir::fromNativeSeparators (a.last ()).contains ("/ch0/") ? 2 : 0;
      }
    if (a.first () == "--ft8")
      {
        if (!has ("-d", "3") || !has ("-p", "15") || a.contains ("-c") || a.contains ("-X")) return 0;
        lines << "0235 -12  0.3 1480 ~  CQ K1ABC FN42";
      }
    else if (a.first () == "--q65")
      {
        if (!has ("-d", "3") || !has ("-b", "B") || !has ("-X", "64") || a.contains ("-c")) return 0;
        lines << "0235   3 -0.4  907 :  W1AW K1ABC -03   q0";
      }
    else
      {
        if (!has ("-d", "35") || !has ("-c", "W3SZ") || !has ("-X", "64") || !has ("-f", "2500")) return 0;
        // with the VHF profile jt9 narrows the search to -f +- -F when -F is under 1000
        int const f = a.indexOf ("-F");
        if (f < 0 || f + 1 >= a.size () || a.at (f + 1).toInt () < 1000) return 0;
        // the deep search reads the known calls from the data directory, the one given by -a
        int const ad = a.indexOf ("-a");
        if (ad < 0 || ad + 1 >= a.size () || !QFile::exists (QDir {a.at (ad + 1)}.filePath ("CALL3.TXT"))) return 0;
        if (QDir::fromNativeSeparators (a.last ()).contains ("/ch0/"))
          lines << jt65_line ("CQ K1ABC FN42", "f", "# ", 4000) << jt65_line ("W1AW K1ABC OOO", "", "##", 2000);
        else
          lines << jt65_line ("CQ K1ABC FN42", "d3", "# ", 1000) << jt65_line ("K9ZZZ W8YYY EN82", "d1", "# ", 2500)
                << jt65_line ("K7AAA W6BBB DM13", "a2", "# ", 3500);
      }
    for (auto const& l : lines) std::puts (qPrintable (l));
    return 0;
  }
}

class TestIqMultiDecoder : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void parses_a_jt9_line ()
  {
    int snr = 0, audio = 0;
    double dt = 0.0;
    QString message, utc;
    QVERIFY (IqMultiDecoder::parseLine ("023515 -12  0.3 1480 ~  CQ K1ABC FN42", &snr, &dt, &audio, &message, &utc));
    QCOMPARE (utc, QString {"023515"});
    QCOMPARE (snr, -12);
    QCOMPARE (dt, 0.3);
    QCOMPARE (audio, 1480);
    QCOMPARE (message, QString {"CQ K1ABC FN42"});
  }

  void strips_the_q65_trailer_and_rejects_other_lines ()
  {
    int snr = 0, audio = 0;
    double dt = 0.0;
    QString message, utc;
    QVERIFY (IqMultiDecoder::parseLine ("0235   3 -0.4  907 :  W1AW K1ABC -03   q0",
                                        &snr, &dt, &audio, &message, &utc));
    QCOMPARE (message, QString {"W1AW K1ABC -03"});
    QVERIFY (!IqMultiDecoder::parseLine ("<DecodeFinished>   0   0", &snr, &dt, &audio, &message, &utc));
    QVERIFY (!IqMultiDecoder::parseLine ("", &snr, &dt, &audio, &message, &utc));
  }

  void strips_the_q65_copy_marker ()
  {
    int snr = 0, audio = 0;
    double dt = 0.0;
    QString message, utc;
    QVERIFY (IqMultiDecoder::parseLine ("0235   3 -0.4  907 :  W1AW K1ABC -03   q0#",
                                        &snr, &dt, &audio, &message, &utc));
    QCOMPARE (message, QString {"W1AW K1ABC -03"});
  }

  void jt65_flags_are_not_part_of_the_message ()
  {
    int snr = 0, audio = 0;
    double dt = 0.0;
    QString message, utc, flags;
    QVERIFY (IqMultiDecoder::parseLine (jt65_line ("CQ K1ABC FN42", "d1"), &snr, &dt, &audio, &message, &utc,
                                        true, &flags));
    QCOMPARE (message, QString {"CQ K1ABC FN42"});
    QCOMPARE (flags, QString {"d1"});
    QVERIFY (IqMultiDecoder::jt65FlagsMarkNoise (flags));
    // the same signal heard by a second channel with other flags has the same message
    QString message2, flags2;
    QVERIFY (IqMultiDecoder::parseLine (jt65_line ("CQ K1ABC FN42", "f"), &snr, &dt, &audio, &message2, &utc,
                                        true, &flags2));
    QCOMPARE (message2, message);
    QVERIFY (!IqMultiDecoder::jt65FlagsMarkNoise (flags2));
    // inverted sync: the "OOO" jt9 puts in the 22 characters is part of the message
    QVERIFY (IqMultiDecoder::parseLine (jt65_line ("W1AW K1ABC OOO", "", "##"), &snr, &dt, &audio, &message, &utc,
                                        true, &flags));
    QCOMPARE (message, QString {"W1AW K1ABC OOO"});
    QVERIFY (flags.isEmpty ());
  }

  void a_jt9_run_is_parsed_filtered_and_merged ()
  {
    QTemporaryDir data;
    QVERIFY (data.isValid ());
    QFile call3 {data.filePath ("CALL3.TXT")};
    QVERIFY (call3.open (QIODevice::WriteOnly));
    call3.write ("W1AW\n");
    call3.close ();
    IqMultiDecoder decoder;
    IqMultiDecoder::Params params;
    params.jt9_path = QCoreApplication::applicationFilePath ();
    params.mode = "JT65";
    params.call3_path = call3.fileName ();
    params.my_call = "W3SZ";               // JT65 gets the VHF profile whatever params.vhf says
    params.period_s = 60.0;
    params.maxParallel = 2;
    decoder.setParams (params);
    IqMultiChannelRx::Period period;
    period.id = 1;
    period.start_utc_s = 60.0;
    period.audio.assign (2, std::vector<short> (1200, 0));
    QSignalSpy spy {&decoder, &IqMultiDecoder::decoded};
    // channel 1 is 3 kHz above channel 0, so audio 4000 of channel 0 is audio 1000 of channel 1
    decoder.decode (period, {14074000.0, 14077000.0});
    QVERIFY (spy.wait (8000));
    auto const list = spy.at (0).at (0).value<QList<IqMultiDecoder::Decode>> ();
    // the signal both channels heard is listed once (flags differ); the guesses of channel 1 are dropped;
    // the inverted-sync message keeps its "OOO"
    QCOMPARE (list.size (), 2);
    QStringList messages;
    for (auto const& d : list)
      {
        messages << d.message;
        QCOMPARE (d.mode, QString {"JT65"});
        QCOMPARE (d.utc, QString {"0001"});        // start 60 s, a 60 s period: HHmm
        if (d.message == "CQ K1ABC FN42") QCOMPARE (d.offset_hz, 14078000.0);
      }
    messages.sort ();
    QCOMPARE (messages, (QStringList {"CQ K1ABC FN42", "W1AW K1ABC OOO"}));
  }

  void jt65_flags_that_mark_a_guess ()
  {
    QVERIFY (IqMultiDecoder::jt65FlagsMarkNoise ("d0"));
    QVERIFY (IqMultiDecoder::jt65FlagsMarkNoise ("d2"));
    QVERIFY (IqMultiDecoder::jt65FlagsMarkNoise ("a3"));
    QVERIFY (IqMultiDecoder::jt65FlagsMarkNoise ("a32"));
    QVERIFY (!IqMultiDecoder::jt65FlagsMarkNoise ("d3"));
    QVERIFY (!IqMultiDecoder::jt65FlagsMarkNoise ("d*"));
    QVERIFY (!IqMultiDecoder::jt65FlagsMarkNoise ("f"));
    QVERIFY (!IqMultiDecoder::jt65FlagsMarkNoise ("f2"));
    QVERIFY (!IqMultiDecoder::jt65FlagsMarkNoise (""));
  }

  void ft8_and_q65_runs_get_their_own_options ()
  {
    for (char const * name : {"FT8", "Q65"})
      {
        QString const mode {name};
        IqMultiDecoder decoder;
        IqMultiDecoder::Params params;
        params.jt9_path = QCoreApplication::applicationFilePath ();
        params.mode = mode;
        params.vhf = true;
        params.my_call = "W3SZ";               // only JT65 is given it
        params.period_s = mode == "FT8" ? 15.0 : 60.0;
        decoder.setParams (params);
        IqMultiChannelRx::Period period;
        period.id = 1;
        period.start_utc_s = 60.0;
        period.audio.assign (1, std::vector<short> (1200, 0));
        QSignalSpy spy {&decoder, &IqMultiDecoder::decoded};
        decoder.decode (period, {14074000.0});
        QVERIFY (spy.wait (8000));
        auto const list = spy.at (0).at (0).value<QList<IqMultiDecoder::Decode>> ();
        QVERIFY2 (list.size () == 1, qPrintable (mode));
        QCOMPARE (list.at (0).message, mode == "FT8" ? QString {"CQ K1ABC FN42"} : QString {"W1AW K1ABC -03"});
        QCOMPARE (list.at (0).utc, mode == "FT8" ? QString {"000100"} : QString {"0001"});   // HHmmss under 60 s
      }
  }

  void a_jt9_that_cannot_start_ends_the_period_with_no_decodes ()
  {
    IqMultiDecoder decoder;
    IqMultiDecoder::Params params;
    params.jt9_path = "no_such_dir/no_such_jt9";
    params.mode = "FT8";
    params.period_s = 15.0;
    params.maxParallel = 1;           // the second channel starts only when the first has ended
    decoder.setParams (params);
    IqMultiChannelRx::Period period;
    period.id = 1;
    period.start_utc_s = 15.0;
    period.audio.assign (2, std::vector<short> (1200, 0));
    QSignalSpy spy {&decoder, &IqMultiDecoder::decoded};
    QSignalSpy failed {&decoder, &IqMultiDecoder::decodersFailed};
    decoder.decode (period, {-10000.0, 10000.0});
    QVERIFY (spy.wait (3000));
    QCOMPARE (failed.count (), 1);
    QCOMPARE (failed.at (0).at (0).toInt (), 2);
    QCOMPARE (spy.count (), 1);
    QVERIFY (spy.at (0).at (0).value<QList<IqMultiDecoder::Decode>> ().isEmpty ());
  }

  void a_jt9_that_reports_an_error_is_counted_and_its_output_not_used ()
  {
    IqMultiDecoder decoder;
    IqMultiDecoder::Params params;
    params.jt9_path = QCoreApplication::applicationFilePath ();
    params.mode = "FT8";
    params.share_dir = "FAIL";
    params.period_s = 15.0;
    decoder.setParams (params);
    IqMultiChannelRx::Period period;
    period.id = 1;
    period.start_utc_s = 15.0;
    period.audio.assign (2, std::vector<short> (1200, 0));
    QSignalSpy spy {&decoder, &IqMultiDecoder::decoded};
    QSignalSpy failed {&decoder, &IqMultiDecoder::decodersFailed};
    decoder.decode (period, {14074000.0, 14084000.0});
    QVERIFY (spy.wait (8000));
    auto const list = spy.at (0).at (0).value<QList<IqMultiDecoder::Decode>> ();
    QCOMPARE (list.size (), 1);
    QCOMPARE (list.at (0).channel, 1);
    QCOMPARE (failed.count (), 1);
    QCOMPARE (failed.at (0).at (0).toInt (), 1);
    QCOMPARE (failed.at (0).at (1).toInt (), 2);
    // ended on purpose: not a failure
    decoder.decode (period, {14074000.0, 14084000.0});
    decoder.cancel ();
    QCoreApplication::processEvents ();
    QCOMPARE (failed.count (), 1);
  }

  void keeps_real_messages_and_drops_noise ()
  {
    QVERIFY (IqMultiDecoder::plausible ("CQ K1ABC FN42"));
    QVERIFY (IqMultiDecoder::plausible ("W1AW K1ABC RR73"));
    QVERIFY (IqMultiDecoder::plausible ("CQ K1ABC"));                // two words are enough
    QVERIFY (IqMultiDecoder::plausible ("<K1ABC> W1AW -08"));
    QVERIFY (!IqMultiDecoder::plausible ("K1ABC W1AW -08 ?"));       // a-priori guess
    QVERIFY (!IqMultiDecoder::plausible ("K1ABC W1AW -08 a2"));      // a-priori type
    QVERIFY (!IqMultiDecoder::plausible ("<...> <...> 540623"));     // unresolved hashes
    QVERIFY (!IqMultiDecoder::plausible ("6243C02A56D84B41D7"));     // one long word
    QVERIFY (!IqMultiDecoder::plausible (""));
    QVERIFY (!IqMultiDecoder::plausible ("<...> KE9BPC EN61"));      // Wide decode stays strict
  }

  void a_wide_line_has_the_columns_of_a_main_line ()
  {
    // the line MainWindow hands the main decoder's layout: time, snr 4, dt 5, audio 5, 1x, marker, 2x, message
    QString const main_line = QString {"%1%2%3%4 %5  %6"}.arg ("231245").arg (-15, 4).arg (0.2, 5, 'f', 1)
      .arg (1305, 5).arg ("~", "CQ KF0YWB EN13");
    for (auto const offset : {187.0, -5223.0, -12345.0, -48000.0, 99999.0, -100000.0})
      {
        QString const wide = IqDecodeText::wideLine ("231245", -15, 0.2, offset, "CQ KF0YWB EN13");
        QCOMPARE (wide.left (15), main_line.left (15));                                // time, dB, DT
        QCOMPARE (wide.indexOf ("CQ KF0YWB"), main_line.indexOf ("CQ KF0YWB"));        // message column
        QVERIFY (!wide.contains ("Hz"));
        QVERIFY (wide.mid (15, 7).trimmed () == QString::number (static_cast<long> (offset)));
      }
    QCOMPARE (IqDecodeText::wideLine ("231245", -24, 0.3, -5223.4, "IF8SD Z20RSL LR25"),
              QString {"231245 -24  0.3  -5223  IF8SD Z20RSL LR25"});
    QCOMPARE (IqDecodeText::wideLine ("0235", 1, -0.4, 0.0, "X"), QString {"0235   1 -0.4      0  X"});
  }

  void a_q65_wide_line_of_a_60_second_period_has_the_seconds_of_its_main_line ()
  {
    // the main decoder prints Q65 with seconds at every period length; Wide decode times are HHMM from 60 s
    QCOMPARE (IqDecodeText::mainTime ("2312", "Q65"), QString {"231200"});
    QCOMPARE (IqDecodeText::mainTime ("2312", "JT65"), QString {"2312"});         // JT65 has no seconds in either
    QCOMPARE (IqDecodeText::mainTime ("231245", "Q65"), QString {"231245"});
    QCOMPARE (IqDecodeText::mainTime ("231245", "FT8"), QString {"231245"});
    QString const main_line = QString {"%1%2%3%4 %5  %6"}.arg ("231200").arg (-24, 4).arg (0.3, 5, 'f', 1)
      .arg (1234, 5).arg (":", "CQ K1ABC FN42");
    QString const wide = IqDecodeText::wideLine (IqDecodeText::mainTime ("2312", "Q65"), -24, 0.3, -5223.0,
                                                 "CQ K1ABC FN42");
    QCOMPARE (wide.left (15), main_line.left (15));
    QCOMPARE (wide.indexOf ("CQ K1ABC"), main_line.indexOf ("CQ K1ABC"));
  }

  void a_period_replaced_while_one_waits_is_reported ()
  {
    IqMultiDecoder decoder;
    IqMultiDecoder::Params params;
    params.jt9_path = QCoreApplication::applicationFilePath ();
    params.mode = "JT65";
    params.period_s = 60.0;
    params.maxParallel = 1;
    decoder.setParams (params);
    auto const period = [] (int id) {
      IqMultiChannelRx::Period p;
      p.id = id;
      p.start_utc_s = 60.0 * id;
      p.audio.assign (1, std::vector<short> (1200, 0));
      return p;
    };
    QSignalSpy decoded {&decoder, &IqMultiDecoder::decoded};
    QSignalSpy skipped {&decoder, &IqMultiDecoder::periodSkipped};
    decoder.decode (period (1), {14074000.0});          // running
    decoder.decode (period (2), {14074000.0});          // waits: nothing is lost
    QCOMPARE (skipped.count (), 0);
    decoder.decode (period (3), {14074000.0});          // replaces 2
    QCOMPARE (skipped.count (), 1);
    QTRY_COMPARE_WITH_TIMEOUT (decoded.count (), 2, 8000);
    QCOMPARE (decoded.at (0).at (1).toLongLong (), 60LL);
    QCOMPARE (decoded.at (1).at (1).toLongLong (), 180LL);   // period 2 was never decoded
  }

  void stale_decoder_directories_are_removed_and_current_ones_kept ()
  {
    QTemporaryDir root;
    QVERIFY (root.isValid ());
    QDir const r {root.path ()};
    QVERIFY (r.mkpath ("wsjtx_iq_channels_111/ch0"));
    QVERIFY (r.mkpath ("wsjtx_iq_hunt_222"));
    QVERIFY (r.mkpath ("some_other_dir"));
    QFile f {r.filePath ("wsjtx_iq_channels_111/ch0/a.wav")};
    QVERIFY (f.open (QIODevice::WriteOnly));
    f.close ();
    QStringList const filters {"wsjtx_iq_channels_*", "wsjtx_iq_hunt_*"};
    QDateTime const now = QDateTime::currentDateTime ();
    QCOMPARE (IqDecodeText::removeStaleDirs (r, filters, 24 * 3600, now), 0);       // just made
    QVERIFY (r.exists ("wsjtx_iq_channels_111") && r.exists ("wsjtx_iq_hunt_222"));
    QCOMPARE (IqDecodeText::removeStaleDirs (r, filters, 24 * 3600, now.addDays (2)), 2);
    QVERIFY (!r.exists ("wsjtx_iq_channels_111") && !r.exists ("wsjtx_iq_hunt_222"));
    QVERIFY (r.exists ("some_other_dir"));                                           // not one of ours
  }

  void a_fresh_decoder_prints_an_unresolved_hashed_call_and_the_message_is_kept_when_allowed ()
  {
    using IqDecodeText::plausible;
    QVERIFY (!plausible ("<...> KE9BPC EN61"));                      // the default stays strict
    QVERIFY (plausible ("<...> KE9BPC EN61", true));
    QVERIFY (plausible ("W4LUF <...> RR73", true));
    QVERIFY (!plausible ("<...> <...> 540623", true));               // two hashes, only a number is left
    QVERIFY (!plausible ("<...> <...> R 570123 IO91NP", true));      // two hashes name no station (a type 5 shape)
    QVERIFY (!plausible ("<...> RR73 73", true));                    // no callsign among the other words
    QVERIFY (plausible ("<...> PJ4/K1ABC RR73", true));
    QVERIFY (!plausible ("<...> PJ4/K1ABC", true));                  // one word is left
    QVERIFY (!plausible ("CQ <...>", true));                         // one word is left
    QVERIFY (!plausible ("<...> KE9BPC EN61 a2", true));             // a-priori type
    QVERIFY (!plausible ("<...>", true));
  }
};

int main (int argc, char * argv[])
{
  if (argc > 1 && (QByteArray {argv[1]} == "--jt65" || QByteArray {argv[1]} == "--ft8" || QByteArray {argv[1]} == "--q65"))
    {
      QStringList args;
      for (int i = 1; i < argc; ++i) args << QString::fromLocal8Bit (argv[i]);
      return run_as_jt9 (args);
    }
  QCoreApplication app {argc, argv};
  TestIqMultiDecoder test;
  return QTest::qExec (&test, argc, argv);
}
#include "test_iq_multi_decoder.moc"
