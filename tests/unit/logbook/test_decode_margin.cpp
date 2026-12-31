#include <cmath>
#include <memory>
#include <random>

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

#include "Decoder/DecodeMargin.hpp"
#include "widgets/DecodeMarginDialog.hpp"

using namespace DecodeMargin;

namespace
{
  Samples white_noise (int count, double rms)
  {
    std::mt19937 generator {7};
    std::normal_distribution<double> normal {0., rms};
    Samples out (count);
    for (auto& x : out) x = static_cast<qint16> (normal (generator));
    return out;
  }

  double rms (Samples const& x)
  {
    double sum {0.};
    for (auto const v : x) sum += double (v) * v;
    return std::sqrt (sum / x.size ());
  }

  // a period of the tone that the stand-in decoder looks for
  Samples tone (int seconds)
  {
    Samples out (seconds * sample_rate);
    for (int i = 0; i < out.size (); ++i)
      out[i] = static_cast<qint16> (3000. * std::sin (2. * std::acos (-1.) * 1500. * i / sample_rate));
    return out;
  }

  Settings defaults ()
  {
    Settings s;
    s.my_call = "K1ABC";
    s.my_grid = "FN42";
    s.dx_call = "G3XYZ";
    s.dx_grid = "IO91";
    return s;
  }
}

class TestDecodeMargin final
  : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void degrade_adds_the_requested_noise ()
  {
    auto const in = white_noise (120000, 1000.);
    QCOMPARE (degrade (in, 0., 2500., 1), in);
    // full band: the level is kept, and signal to total is down by db
    auto const out = degrade (in, 3., 6000., 1);
    QVERIFY (std::abs (rms (out) - rms (in)) < 10.);
    double dot {0.};
    for (int i = 0; i < in.size (); ++i) dot += double (in[i]) * out[i];
    auto const gain = dot / (rms (in) * rms (in) * in.size ());
    QVERIFY (std::abs (20. * std::log10 (gain) + 3.) < 0.1);
    QCOMPARE (degrade (in, 3., 6000., 1), out);
    QVERIFY (degrade (in, 3., 6000., 2) != out);
  }

  void bandwidth_of_white_noise ()
  {
    auto const measured = noise_bandwidth ({white_noise (240000, 1000.)});
    QVERIFY2 (measured > 5900 && measured <= 6000, qPrintable (QString::number (measured)));
    QCOMPARE (noise_bandwidth ({Samples (100, 0)}), 0);
  }

  void wav_round_trip ()
  {
    QTemporaryDir dir;
    auto const path = dir.filePath ("a.wav");
    auto const in = white_noise (1001, 500.);
    QVERIFY (write_wav (path, in));
    Samples out;
    QString error;
    QVERIFY2 (read_wav (path, out, &error), qPrintable (error));
    QCOMPARE (out, in);
    QVERIFY (!read_wav (dir.filePath ("none.wav"), out, &error));

    // an empty recording, and one cut off part way
    QVERIFY (write_wav (dir.filePath ("empty.wav"), {}));
    QVERIFY (!read_wav (dir.filePath ("empty.wav"), out, &error));
    QVERIFY2 (error.contains ("empty or cut off"), qPrintable (error));
    QVERIFY (QFile::resize (path, 44 + 1000));
    QVERIFY (!read_wav (path, out, &error));
    QVERIFY2 (error.contains ("empty or cut off"), qPrintable (error));
  }

  void configure_and_decode_lines ()
  {
    Settings s = defaults ();
    s.submode = 4;
    auto message = configure_message (s, "18:07:00");
    QCOMPARE (message["submode"].toString (), QString {"E"});
    QCOMPARE (message["depth"].toInt (), 3);
    QCOMPARE (message["eme_delay_seconds"].toDouble (), 2.5);
    QVERIFY (!message.contains ("max_drift_hz"));
    Settings other = s;
    other.period = 30;
    other.max_drift = 10;
    auto const thirty = configure_message (other, "18:07:00");
    QCOMPARE (thirty["eme_delay_seconds"].toDouble (), 2.5);
    QCOMPARE (thirty["max_drift_hz"].toInt (), 10);
    QCOMPARE (message["his_call"].toString (), QString {"G3XYZ"});
    QCOMPARE (period_label ("261223_1807.wav"), QString {"18:07:00"});
    QCOMPARE (period_label ("210703_133430.wav"), QString {"13:34:30"});
    QCOMPARE (period_label ("recording.wav"), QString {"00:00:00"});
    QCOMPARE (period_label ("202612_301807.wav"), QString {"00:00:00"});

    Decode decode;
    QVERIFY (parse_decode (QJsonDocument::fromJson (
      R"({"v":1,"t":"decode","snr":-15,"dt":2.3,"freq":712,"message":"K1ABC G3XYZ -23"})").object (), decode));
    QCOMPARE (decode.message, QString {"K1ABC G3XYZ -23"});
    QCOMPARE (decode.snr, -15);
    QCOMPARE (decode.freq, 712);
    QVERIFY (!parse_decode (QJsonDocument::fromJson (R"({"v":1,"t":"decode_finished"})").object (), decode));
  }

  void half_point ()
  {
    std::vector<Level> levels {{0, 20, 20, 0}, {1, 19, 20, 0}, {2, 10, 20, 0}, {3, 1, 20, 0}, {4, 0, 20, 0}};
    double db {0.}, low {0.}, high {0.};
    double width {0.};
    QVERIFY (fit_half (levels, &db, &width));
    QVERIFY (width > 0.);
    QCOMPARE (fitted (db, db, width), 0.5);
    QVERIFY2 (std::abs (db - 2.) < 0.2, qPrintable (QString::number (db)));
    QVERIFY (half_range (levels, &low, &high));
    QVERIFY (low <= db && db <= high && high - low < 1.);
    QVERIFY (!fit_half ({{0, 20, 20, 0}, {1, 20, 20, 0}}, &db));
  }

  void no_range_from_all_or_nothing ()
  {
    double db {0.}, low {0.}, high {0.};
    std::vector<Level> const sharp {{0, 30, 30, 0}, {2.5, 30, 30, 0}, {5, 0, 30, 0}};
    QVERIFY (fit_half (sharp, &db));
    QVERIFY (!half_range (sharp, &low, &high));
    // keeps halving until the gap is small
    QCOMPARE (half_steps ({{2.5, 30, 30, 0}, {5, 0, 30, 0}}, 5.), (std::vector<double> {3.75}));
    QCOMPARE (half_steps ({{2.5, 30, 30, 0}, {3.125, 0, 30, 0}}, 5.), (std::vector<double> {2.8125}));
    QVERIFY (half_steps ({{2.5, 30, 30, 0}, {2.8125, 0, 30, 0}}, 5.).empty ());
  }

  void the_qso_state_follows_the_message ()
  {
    QCOMPARE (progress_for ("CQ K1ABC FN42"), 0);
    QCOMPARE (progress_for ("K1ABC G3XYZ IO91"), 0);
    QCOMPARE (progress_for ("K1ABC G3XYZ -23"), 1);
    QCOMPARE (progress_for ("K1ABC G3XYZ R-15"), 2);
    QCOMPARE (progress_for ("K1ABC G3XYZ RRR"), 3);
    QCOMPARE (progress_for ("K1ABC G3XYZ RR73"), 3);
    QCOMPARE (progress_for ("K1ABC G3XYZ 73"), 4);
  }

  void the_sender_of_a_message ()
  {
    QCOMPARE (sender_of ("CQ DB0QP JN68"), QString {"DB0QP"});
    QCOMPARE (sender_of ("CQ DX K1ABC FN42"), QString {"K1ABC"});
    QCOMPARE (sender_of ("K1ABC G3XYZ -23"), QString {"G3XYZ"});
    QCOMPARE (sender_of ("<...> PJ4/K1ABC RR73"), QString {"PJ4/K1ABC"});
    QVERIFY (sender_of ("TNX BOB 73 GL").isEmpty ());
    QCOMPARE (grid_of ("CQ DB0QP JN68"), QString {"JN68"});
    QVERIFY (grid_of ("K1ABC G3XYZ RR73").isEmpty ());
    QVERIFY (same_station ("g3xyz", "G3XYZ/P"));
    QVERIFY (!same_station ("G3XYZ", ""));
  }

  void window_asks_about_another_station ()
  {
    QTemporaryDir dir;
    QStringList const paths {dir.filePath ("261223_1807.wav"), dir.filePath ("261223_1809.wav")};
    for (auto const& path : paths) QVERIFY (write_wav (path, tone (15)));
    Settings s = defaults ();
    s.codec = FAKE_DECODER;
    s.period = 15;
    s.trials = 4;
    s.workers = 2;
    s.dx_call = "W9BAD";
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    DecodeMarginDialog dialog {&settings, [&] () {return s;}, [] () {return false;}, [] () {}};
    dialog.findChild<QSpinBox *> ("bandwidth")->setValue (2500);
    dialog.add_files (paths);
    auto * files = dialog.findChild<QTreeWidget *> ("file_list");
    auto const prompt = [&dialog] () {return dialog.findChild<QDialog *> ("station_prompt");};
    auto const gone = [&] () {
      QCoreApplication::sendPostedEvents (nullptr, QEvent::DeferredDelete);
      return !prompt ();
    };

    // keeping the call as typed is asked once for the whole run
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QPushButton *> ("keep")->click ();
    QVERIFY (gone ());
    QTRY_VERIFY_WITH_TIMEOUT (!dialog.running () || prompt (), 60000);
    QVERIFY (!prompt ());
    QVERIFY (!files->topLevelItem (1)->text (5).isEmpty ());
    QCOMPARE (dialog.settings ().dx_call, QString {"W9BAD"});

    // the decoded call replaces it, without the other station's grid
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QPushButton *> ("use")->click ();
    QVERIFY (gone ());
    QTRY_VERIFY_WITH_TIMEOUT (!dialog.running (), 60000);
    QCOMPARE (dialog.settings ().dx_call, QString {"G3XYZ"});
    QVERIFY (dialog.settings ().dx_grid.isEmpty ());

    // entered the wrong way round, the two are swapped
    s.my_call = "G3XYZ";
    s.my_grid = "IO91";
    s.dx_grid = "FN42";
    dialog.use_main_window ();
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QPushButton *> ("use")->click ();
    QVERIFY (gone ());
    QTRY_VERIFY_WITH_TIMEOUT (!dialog.running (), 60000);
    QCOMPARE (dialog.settings ().my_call, QString {"W9BAD"});
    QCOMPARE (dialog.settings ().dx_call, QString {"G3XYZ"});
    // the grids change places with the calls, a report having none of its own
    QCOMPARE (dialog.settings ().my_grid, QString {"FN42"});
    QCOMPARE (dialog.settings ().dx_grid, QString {"IO91"});

    // Stop ends the run
    dialog.use_main_window ();
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QPushButton *> ("end")->click ();
    QVERIFY (!dialog.running ());
    QVERIFY (gone ());
  }

  void steep_curves_get_half_steps ()
  {
    std::vector<Level> const steep {{3, 20, 20, 0}, {4, 20, 20, 0}, {5, 7, 20, 0}, {6, 0, 20, 0}};
    QCOMPARE (half_steps (steep, 1.), (std::vector<double> {4.5, 5.5}));
    QCOMPARE (half_steps ({{3, 20, 20, 0}, {4, 0, 20, 0}}, 1.), (std::vector<double> {3.5}));
    QVERIFY (half_steps ({{3, 20, 20, 0}, {4, 15, 20, 0}, {5, 4, 20, 0}, {6, 0, 20, 0}}, 1.).empty ());

    // stopped before the half steps: a margin, but no range yet
    Result r;
    r.step = 1.;
    r.levels = {{3, 20, 20, 0}, {4, 15, 20, 0}, {5, 0, 20, 0}};
    conclude (r);
    QVERIFY (r.has_margin);
    QVERIFY (!r.has_range);
    r.levels = {{3, 20, 20, 0}, {3.5, 20, 20, 0}, {4, 15, 20, 0}, {4.5, 3, 20, 0}, {5, 0, 20, 0}};
    conclude (r);
    QVERIFY (r.has_range);
  }

  void sweep_with_a_stand_in_decoder ()
  {
    QTemporaryDir dir;
    auto const path = dir.filePath ("261223_1807.wav");
    QVERIFY (write_wav (path, tone (15)));

    Settings s = defaults ();
    s.codec = FAKE_DECODER;
    s.period = 15;
    s.trials = 4;
    s.workers = 2;
    s.bandwidth = 2500;
    Sweep sweep;
    Result result;
    QString failure;
    double first {-1.};
    bool done {false};
    QStringList found;
    int refused {0};
    connect (&sweep, &Sweep::not_decoded, [&] (QString const&, QStringList const& f) {++refused; found = f; done = true;});
    connect (&sweep, &Sweep::first_step, [&] (double db) {first = db;});
    connect (&sweep, &Sweep::finished, [&] (Result const& r) {result = r; done = true;});
    connect (&sweep, &Sweep::failed, [&] (QString const& what) {failure = what; done = true;});
    sweep.start (s, path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QCOMPARE (result.expect, QString {"K1ABC G3XYZ -23"});
    QCOMPARE (first, 2.);       // found by the short runs
    QCOMPARE (result.path, path);
    QCOMPARE (result.progress, 1);    // a report was received
    QVERIFY (result.has_margin);
    QVERIFY2 (std::abs (result.margin - 4.5) <= 0.5, qPrintable (QString::number (result.margin)));
    bool halved {false};
    for (auto const& l : result.levels) halved = halved || std::abs (l.db - 4.5) < 1e-9;
    QVERIFY (halved);

    // only one period counts: silence after it changes nothing
    auto const margin = result.margin;
    auto longer = tone (15);
    longer += Samples (15 * sample_rate, 0);
    auto const long_path = dir.filePath ("261223_1808.wav");
    QVERIFY (write_wav (long_path, longer));
    done = false;
    sweep.start (s, long_path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QCOMPARE (result.margin, margin);

    // if only the state that found the message decodes it, that one is kept
    done = false;
    s.my_call = "ONLY0";
    sweep.start (s, path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QCOMPARE (result.progress, 0);
    QVERIFY (result.has_margin);
    s.my_call = defaults ().my_call;

    // part of the message is not the message
    done = false;
    s.expect = "K1ABC G3XYZ -2";
    sweep.start (s, path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QCOMPARE (refused, 1);
    QCOMPARE (found, QStringList {"K1ABC G3XYZ -23"});
    QVERIFY (!sweep.running ());
    s.expect.clear ();

    done = false;
    s.my_call = "SKIP";
    sweep.start (s, path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QVERIFY2 (failure.contains ("skipped"), qPrintable (failure));
    failure.clear ();

    // a decoder that stops, and one that is not there
    done = false;
    s.my_call = "FAIL";
    sweep.start (s, path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QVERIFY2 (failure.contains ("code 3"), qPrintable (failure));
    done = false;
    failure.clear ();
    s.codec = dir.filePath ("no_such_decoder");
    sweep.start (s, path);
    QTRY_VERIFY_WITH_TIMEOUT (done, 60000);
    QVERIFY2 (failure.contains ("Cannot start"), qPrintable (failure));
  }

  void window_limits_submodes_and_keeps_same_names ()
  {
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    DecodeMarginDialog dialog {&settings, [] () {return defaults ();}, [] () {return false;}, [] () {}};
    auto * period = dialog.findChild<QComboBox *> ("period");
    auto * submode = dialog.findChild<QComboBox *> ("submode");
    period->setCurrentText ("15");
    QCOMPARE (submode->count (), 3);
    period->setCurrentText ("120");
    QCOMPARE (submode->count (), 6);

    // the arrows move the step by 0.1 dB, up to 2 dB
    auto * step = dialog.findChild<QDoubleSpinBox *> ("step");
    step->setValue (0.1);
    step->stepUp ();
    QCOMPARE (step->value (), 0.2);
    step->setValue (5.);
    QCOMPARE (step->value (), 2.);

    QVERIFY (QDir {dir.path ()}.mkdir ("here") && QDir {dir.path ()}.mkdir ("there"));
    QStringList const paths {dir.filePath ("here/a.wav"), dir.filePath ("there/a.wav")};
    for (auto const& path : paths) QVERIFY (write_wav (path, white_noise (100, 100.)));
    dialog.add_files (paths);
    dialog.add_files (paths);
    auto * files = dialog.findChild<QTreeWidget *> ("file_list");
    QCOMPARE (files->topLevelItemCount (), 2);
    QCOMPARE (files->topLevelItem (0)->text (0), QString {"a.wav (here)"});

    auto * controls = dialog.findChild<QWidget *> ("controls");
    QVERIFY (controls->isEnabled ());
    dialog.start ();
    QVERIFY (!controls->isEnabled ());
    dialog.stop ();
    QVERIFY (controls->isEnabled ());
  }

  void window_asks_when_a_message_does_not_decode ()
  {
    QTemporaryDir dir;
    QStringList const paths {dir.filePath ("261223_1807.wav"), dir.filePath ("261223_1809.wav")};
    for (auto const& path : paths) QVERIFY (write_wav (path, tone (15)));
    Settings s = defaults ();
    s.codec = FAKE_DECODER;
    s.period = 15;
    s.submode = 1;              // wrong: the stand-in wants A
    s.trials = 4;
    s.workers = 2;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    DecodeMarginDialog dialog {&settings, [&] () {return s;}, [] () {return false;}, [] () {}};
    dialog.findChild<QSpinBox *> ("bandwidth")->setValue (2500);
    dialog.add_files (paths);
    auto * files = dialog.findChild<QTreeWidget *> ("file_list");
    auto const prompt = [&dialog] () {return dialog.findChild<QDialog *> ("prompt");};
    auto const gone = [&] () {
      QCoreApplication::sendPostedEvents (nullptr, QEvent::DeferredDelete);
      return !prompt ();
    };

    // skip the first, correct the second
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    QVERIFY (dialog.running ());
    QStringList shown;
    for (auto const * l : prompt ()->findChildren<QLabel *> ()) shown << l->text ();
    QVERIFY (shown.join ('\n').contains ("that K1ABC recorded this and that G3XYZ was being received"));
    prompt ()->findChild<QPushButton *> ("skip")->click ();
    QVERIFY (gone ());
    QCOMPARE (files->topLevelItem (0)->text (1), QString {"not decoded"});
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QComboBox *> ("submode")->setCurrentIndex (0);
    prompt ()->findChild<QPushButton *> ("again")->click ();
    QVERIFY (gone ());
    QTRY_VERIFY_WITH_TIMEOUT (!dialog.running (), 60000);
    QCOMPARE (files->topLevelItem (1)->text (1), QString {"K1ABC G3XYZ -23"});
    QVERIFY (!files->topLevelItem (1)->text (5).isEmpty ());
    QCOMPARE (dialog.settings ().submode, 0);     // the correction is kept

    // a message typed in the prompt is for that recording alone
    dialog.findChild<QComboBox *> ("submode")->setCurrentIndex (1);
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QComboBox *> ("submode")->setCurrentIndex (0);
    prompt ()->findChild<QLineEdit *> ("expect")->setText ("K1ABC G3XYZ -23");
    prompt ()->findChild<QPushButton *> ("again")->click ();
    QVERIFY (gone ());
    QTRY_VERIFY_WITH_TIMEOUT (!dialog.running (), 60000);
    QCOMPARE (dialog.settings ().submode, 0);
    QVERIFY (dialog.settings ().expect.isEmpty ());

    // Stop ends the run
    dialog.findChild<QComboBox *> ("submode")->setCurrentIndex (1);
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    prompt ()->findChild<QPushButton *> ("end")->click ();
    QVERIFY (!dialog.running ());
    QVERIFY (gone ());

    // so does stopping the run from outside, which takes the prompt away
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (prompt (), 60000);
    dialog.stop ();
    QVERIFY (gone ());
    QVERIFY (!dialog.running ());
  }

  //! Monitor coming back on as one recording ends used to crash.
  void window_stops_between_recordings ()
  {
    QTemporaryDir dir;
    QStringList const paths {dir.filePath ("261223_1807.wav"), dir.filePath ("261223_1809.wav")};
    for (auto const& path : paths) QVERIFY (write_wav (path, tone (15)));
    Settings s = defaults ();
    s.codec = FAKE_DECODER;
    s.period = 15;
    s.trials = 4;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    // Monitor is found on just as the second recording is about to start,
    // more than 5 s after Start
    DecodeMarginDialog * window {nullptr};
    bool busy {false};
    auto const monitoring = [&] () {
      auto * files = window ? window->findChild<QTreeWidget *> ("file_list") : nullptr;
      if (!busy && files && files->topLevelItemCount () && !files->topLevelItem (0)->text (5).isEmpty ())
        {
          QTest::qSleep (5100);
          busy = true;
        }
      return busy;
    };
    DecodeMarginDialog dialog {&settings, [&] () {return s;}, monitoring, [] () {}};
    window = &dialog;
    dialog.findChild<QSpinBox *> ("bandwidth")->setValue (2500);
    dialog.add_files (paths);
    dialog.start ();
    QTRY_VERIFY_WITH_TIMEOUT (busy && !dialog.running (), 60000);
    QTest::qWait (100);         // the queued start must not happen
    QVERIFY (!dialog.running ());
    QVERIFY (dialog.findChild<QTreeWidget *> ("file_list")->topLevelItem (1)->text (5).isEmpty ());
  }

  void window_starts_from_the_main_window_but_keeps_its_own ()
  {
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    auto const main_window = defaults ();
    bool busy {false};
    int quieted {0};
    DecodeMarginDialog dialog {&settings, [&] () {return main_window;}, [&] () {return busy;}, [&] () {++quieted; busy = false;}};
    QCOMPARE (dialog.settings ().my_call, QString {"K1ABC"});
    QCOMPARE (dialog.settings ().bandwidth, 0);    // measured unless typed
    QCOMPARE (dialog.settings ().qso_progress, -1); // from the message unless chosen
    dialog.swap_stations ();
    QCOMPARE (dialog.settings ().my_call, QString {"G3XYZ"});
    QCOMPARE (dialog.settings ().dx_grid, QString {"FN42"});
    dialog.use_main_window ();
    QCOMPARE (dialog.settings ().my_call, QString {"K1ABC"});

    // Start switches Monitor and Tx off rather than refusing
    busy = true;
    dialog.add_files ({dir.filePath ("a.wav")});
    QTRY_VERIFY (dialog.findChild<QPushButton *> ("start")->isEnabled ());
    QCOMPARE (quieted, 0);
    dialog.start ();
    QCOMPARE (quieted, 1);
    QVERIFY (dialog.running ());
    dialog.stop ();
  }

  void window_fits_a_small_screen ()
  {
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    DecodeMarginDialog dialog {&settings, [] () {return defaults ();}, [] () {return false;}, [] () {}};
    dialog.show ();
    dialog.resize (1000, 600);
    QTest::qWait (100);
    QVERIFY2 (dialog.height () <= 650, qPrintable (QString::number (dialog.minimumSizeHint ().height ())));
    auto const picture = qEnvironmentVariable ("DECODE_MARGIN_PICTURE");
    if (!picture.isEmpty ())
      {
        dialog.resize (1000, 760);
        QTest::qWait (100);
        QVERIFY (dialog.grab ().save (picture));
      }
  }

  void window_remembers_the_stations ()
  {
    QTemporaryDir dir;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    auto const main_window = defaults ();
    auto const open = [&] () {
      return std::make_unique<DecodeMarginDialog> (&settings, [&] () {return main_window;}
                                                   , [] () {return false;}, [] () {});
    };
    {
      auto const dialog = open ();
      dialog->findChild<QLineEdit *> ("dx_call")->setText ("VK7XYZ");
      dialog->findChild<QSpinBox *> ("rx")->setValue (1082);
      dialog->findChild<QSpinBox *> ("tol")->setValue (150);
    }
    auto const again = open ();
    QCOMPARE (again->settings ().dx_call, QString {"VK7XYZ"});
    QCOMPARE (again->settings ().start_db, -1.);
    QCOMPARE (again->settings ().rx, 1082);
    QCOMPARE (again->settings ().tol, 150);
    again->use_main_window ();
    QCOMPARE (again->settings ().dx_call, QString {"G3XYZ"});
    QCOMPARE (again->settings ().rx, main_window.rx);
  }

  //! Optional: a real sweep. DECODE_MARGIN_CODEC, DECODE_MARGIN_WAV (";"
  //! separated), _PERIOD, _PROGRESS, _SUBMODE, _RX, _TRIALS, _MY, _DX, _DXGRID, _PICTURE.
  void real_sweep ()
  {
    auto const codec = qEnvironmentVariable ("DECODE_MARGIN_CODEC");
    if (codec.isEmpty ()) QSKIP ("set DECODE_MARGIN_CODEC and DECODE_MARGIN_WAV");
    Settings s;
    s.codec = codec;
    if (qEnvironmentVariableIsSet ("DECODE_MARGIN_PROGRESS")) s.qso_progress = qEnvironmentVariableIntValue ("DECODE_MARGIN_PROGRESS");
    if (qEnvironmentVariableIsSet ("DECODE_MARGIN_PERIOD")) s.period = qEnvironmentVariableIntValue ("DECODE_MARGIN_PERIOD");
    s.submode = qEnvironmentVariableIntValue ("DECODE_MARGIN_SUBMODE");
    s.rx = qEnvironmentVariableIntValue ("DECODE_MARGIN_RX");
    s.trials = qEnvironmentVariableIntValue ("DECODE_MARGIN_TRIALS");
    s.my_call = qEnvironmentVariable ("DECODE_MARGIN_MY");
    s.dx_call = qEnvironmentVariable ("DECODE_MARGIN_DX");
    s.dx_grid = qEnvironmentVariable ("DECODE_MARGIN_DXGRID");
    if (qEnvironmentVariableIsSet ("DECODE_MARGIN_START")) s.start_db = qEnvironmentVariableIntValue ("DECODE_MARGIN_START");

    QTemporaryDir dir;
    QSettings settings {dir.filePath ("s.ini"), QSettings::IniFormat};
    DecodeMarginDialog dialog {&settings, [&] () {return s;}, [] () {return false;}, [] () {}};
    dialog.add_files (qEnvironmentVariable ("DECODE_MARGIN_WAV").split (';'));
    dialog.resize (1000, 760);
    dialog.show ();
    QElapsedTimer timer;
    timer.start ();
    dialog.start ();
    auto * bar = dialog.findChild<QProgressBar *> ("progress");
    QTRY_VERIFY_WITH_TIMEOUT (bar->value () > 0 && bar->value () < bar->maximum (), 100000);
    QTRY_VERIFY_WITH_TIMEOUT (!dialog.running (), 1500000);
    qInfo () << "full run took" << timer.elapsed () / 1000. << "s";
    QCOMPARE (bar->value (), bar->maximum ());
    auto * files = dialog.findChild<QTreeWidget *> ("file_list");
    for (int row = 0; row < files->topLevelItemCount (); ++row)
      {
        auto * item = files->topLevelItem (row);
        QStringList text;
        for (int column = 0; column < files->columnCount (); ++column) text << item->text (column);
        qInfo ().noquote () << text.join (" | ");
        if (s.start_db >= 0.) QCOMPARE (item->text (4), QString {"+%1 dB"}.arg (s.start_db));
      }
    auto * steps = dialog.findChild<QTreeWidget *> ("level_list");
    for (int row = 0; row < steps->topLevelItemCount (); ++row)
      qInfo ().noquote () << steps->topLevelItem (row)->text (1) << steps->topLevelItem (row)->text (2);
    auto const picture = qEnvironmentVariable ("DECODE_MARGIN_PICTURE");
    if (!picture.isEmpty ()) QVERIFY (dialog.grab ().save (picture));

    // Clear empties the plot and the answers but keeps the recordings
    auto const recordings = files->topLevelItemCount ();
    auto * levels = dialog.findChild<QTreeWidget *> ("level_list");
    QVERIFY (levels->topLevelItemCount () > 0);

    // a step with no decodes is the last one for its recording
    for (int row = 0; row + 1 < levels->topLevelItemCount (); ++row)
      if (levels->topLevelItem (row)->text (2).startsWith ("0/"))
        QVERIFY (levels->topLevelItem (row)->text (0) != levels->topLevelItem (row + 1)->text (0)
                 || levels->topLevelItem (row + 1)->text (1).toDouble () < levels->topLevelItem (row)->text (1).toDouble ());

    dialog.findChild<QPushButton *> ("clear")->click ();
    QCOMPARE (levels->topLevelItemCount (), 0);
    QCOMPARE (files->topLevelItemCount (), recordings);
    QVERIFY (files->topLevelItem (0)->text (5).isEmpty ());
    QCOMPARE (bar->value (), 0);
    QCOMPARE (dialog.settings ().my_call, s.my_call);

    // Stop once a step is below half: the completed steps still give a margin
    dialog.start ();
    auto const below_half = [levels] () {
      bool below {false}, above {false};
      for (int row = 0; row < levels->topLevelItemCount (); ++row)
        {
          auto const parts = levels->topLevelItem (row)->text (2).split ('/');
          below = below || 2 * parts.at (0).toInt () < parts.at (1).toInt ();
          above = above || 2 * parts.at (0).toInt () > parts.at (1).toInt ();
        }
      return below && above;
    };
    QTRY_VERIFY_WITH_TIMEOUT (below_half (), 500000);
    dialog.stop ();
    QVERIFY (!dialog.running ());
    QVERIFY (!files->topLevelItem (0)->text (5).isEmpty ());
    qInfo ().noquote () << "stopped:" << files->topLevelItem (0)->text (5) << files->topLevelItem (0)->text (6);
  }
};

QTEST_MAIN (TestDecodeMargin)

#include "test_decode_margin.moc"
