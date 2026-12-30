#include <iostream>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>
#include <iterator>
#include <algorithm>
#include <ios>
#include <locale>
#include <memory>
#include <fftw3.h>

#include <QApplication>
#include <QAction>
#include <QScopeGuard>
#include <QActionGroup>
#include <QProcessEnvironment>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QDateTime>
#include <QLocale>
#include <QTranslator>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QObject>
#include <QSettings>
#include <QSysInfo>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>
#include <QLockFile>
#include <QSplashScreen>
#include <QCommandLineParser>
#include <QCommandLineOption>
#include <QTimer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QSequentialIterable>
#endif
#include <QByteArray>
#include <QBitArray>
#include <QMetaType>
#include <QPushButton>
#include <QMessageBox>
#include <QProgressDialog>

#include "ExceptionCatchingApplication.hpp"
#include "HamlibLibraryFiles.hpp"
#include "Logger.hpp"
#include "PerformanceTrace.hpp"
#include "revision_utils.hpp"
#include "MetaDataRegistry.hpp"
#include "qt_helpers.hpp"
#include "L10nLoader.hpp"
#include "SettingsGroup.hpp"
//#include "TraceFile.hpp"
#include "WSJTXLogging.hpp"
#include "ApplicationPaths.hpp"
#include "GuiTestTrace.hpp"
#include "MultiSettings.hpp"
#include "widgets/Theme.hpp"
#include "widgets/mainwindow.h"
#include "Audio/AudioInputSource.hpp"
#include "Audio/soundout.h"
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
#include "tests/integration/GuiTestWorkspace.hpp"
#include "BestSPApplicationTestController.hpp"
#include "WaitFeaturesApplicationTestController.hpp"
#include "OperatingBandApplicationTestController.hpp"
#include "Audio/BWFFile.hpp"
#include "Audio/FixtureAudioInput.hpp"
#include "Audio/FixtureSoundOutput.hpp"
#include "Ft8TxLoopbackTestController.hpp"
#include "JttyTxLoopbackTestController.hpp"
#include "WavDecodeTestController.hpp"
#include "LiveAudioTestController.hpp"
#include "ReceiveHandoffTestController.hpp"
#include <QAudioFormat>
#endif
#include "commons.h"
#include "DecoderIpc.hpp"
#include "lib/init_random_seed.h"
#include "Radio.hpp"
#include "models/FrequencyList.hpp"
#include "models/Modes.hpp"
#include "widgets/SplashScreen.hpp"
#include "widgets/MessageBox.hpp"       // last to avoid nasty MS macro definitions

extern "C" {
  // Fortran procedures we need
  void four2a_(_Complex float *, int * nfft, int * ndim, int * isign, int * iform, int len);
  void jtty_release_fft_resources();
}

namespace
{
#if QT_VERSION < QT_VERSION_CHECK (5, 15, 0)
  struct RNGSetup
  {
    RNGSetup ()
    {
      // one time seed of pseudo RNGs from current time
      auto seed = QDateTime::currentMSecsSinceEpoch ();
      qsrand (seed);            // this is good for rand() as well
    }
  } seeding;
#endif

  void safe_stream_QVariant (boost::log::record_ostream& os, QVariant const& v)
  {
    switch (static_cast<QMetaType::Type> (v.userType ()))
      {
      case QMetaType::QByteArray:
        os << "0x"
#if QT_VERSION >= QT_VERSION_CHECK (5, 9, 0)
           << v.toByteArray ().toHex (':').toStdString ()
#else
           << v.toByteArray ().toHex ().toStdString ()
#endif
          ;
        break;

      case QMetaType::QBitArray:
        {
          auto const& bits = v.toBitArray ();
          os << "0b";
          for (int i = 0; i < bits.size (); ++ i)
            {
              os << (bits[i] ? '1' : '0');
            }
        }
        break;

      default:
        os << v.toString ();
      }
  }

  QString lock_file_details (QLockFile const& lock, QString const& path)
  {
    QStringList details {QCoreApplication::translate ("main", "Lock file: %1").arg (QDir::toNativeSeparators (path))};
    qint64 pid;
    QString hostname;
    QString appname;
    if (lock.getLockInfo (&pid, &hostname, &appname))
      {
        details << QCoreApplication::translate ("main", "Owner process: %1").arg (pid);
        if (!appname.isEmpty ())
          {
            details << QCoreApplication::translate ("main", "Owner application: %1").arg (appname);
          }
        if (!hostname.isEmpty ())
          {
            details << QCoreApplication::translate ("main", "Owner host: %1").arg (hostname);
          }
      }
    else
      {
        details << QCoreApplication::translate ("main", "Owner information is not available.");
      }
    return details.join ('\n');
  }

  QString diagnostic_text (QString text)
  {
    return text.replace ('\\', "\\\\")
      .replace ('\n', "\\n")
      .replace ('\r', "\\r")
      .replace ('\t', "\\t")
      .replace ('"', "\\\"");
  }

  char const * window_modality_name (Qt::WindowModality modality)
  {
    switch (modality)
      {
      case Qt::NonModal: return "NonModal";
      case Qt::WindowModal: return "WindowModal";
      case Qt::ApplicationModal: return "ApplicationModal";
      }
    return "Unknown";
  }

  void report_unexpected_modal (QWidget const& modal)
  {
    if (ApplicationPaths::managed ())
      {
        std::cerr << "Unexpected modal window class=" << modal.metaObject ()->className () << std::endl;
        return;
      }
    std::cerr << "WSJT-X startup smoke: unexpected modal window:"
              << " class=" << modal.metaObject ()->className ()
              << " objectName=\"" << diagnostic_text (modal.objectName ()).toStdString () << '"'
              << " title=\"" << diagnostic_text (modal.windowTitle ()).toStdString () << '"'
              << " visible=" << (modal.isVisible () ? "true" : "false")
              << " modal=" << (modal.isModal () ? "true" : "false")
              << " modality=" << window_modality_name (modal.windowModality ());

    if (auto const *message_box = qobject_cast<QMessageBox const *> (&modal))
      {
        std::cerr << " text=\"" << diagnostic_text (message_box->text ()).toStdString () << '"'
                  << " informativeText=\""
                  << diagnostic_text (message_box->informativeText ()).toStdString () << '"';
      }
    if (auto const *progress_dialog = qobject_cast<QProgressDialog const *> (&modal))
      {
        std::cerr << " labelText=\""
                  << diagnostic_text (progress_dialog->labelText ()).toStdString () << '"';
      }
    std::cerr << std::endl;
  }

  enum class LockFileAction
  {
    RemoveLockFile,
    Retry,
    Stop
  };

  struct LockFileRemovalResult
  {
    bool removed;
    QString error;
  };

  LockFileRemovalResult remove_stale_lock_file (QLockFile& lock, QString const& path)
  {
    if (lock.removeStaleLockFile ())
      {
        return {true, QString {}};
      }

    QFile lock_file {path};
    if (!lock_file.exists ())
      {
        return {true, QString {}};
      }
    if (lock_file.remove ())
      {
        return {true, QString {}};
      }
    return {false, QCoreApplication::translate ("main", "Remove error: %1").arg (lock_file.errorString ())};
  }

  LockFileAction query_lock_file_recovery (QLockFile const& lock, QString const& path)
  {
    MessageBox message_box {MessageBox::Question
      , QCoreApplication::translate ("main", "Another instance may be running")
      , MessageBox::NoButton};
    message_box.setInformativeText (QCoreApplication::translate ("main", "WSJT-X could not lock its temporary instance file. "
                                                                 "\n\nIf another WSJT-X window is still running, choose No. "
                                                                 "\nUse a unique rig name to run more than one instance. "
                                                                 "\n\nIf WSJT-X crashed or will not restart, choose Remove Lock File. "
                                                                 "\nChoose Retry after closing the other instance."));
    message_box.setDetailedText (lock_file_details (lock, path));

    auto remove_button = message_box.addButton (QCoreApplication::translate ("main", "Remove Lock File"), MessageBox::ActionRole);
    auto retry_button = message_box.addButton (MessageBox::Retry);
    auto no_button = message_box.addButton (MessageBox::No);
    message_box.setDefaultButton (retry_button);
    message_box.setEscapeButton (no_button);

    if (message_box.exec () == -1)
      {
        return LockFileAction::Stop;
      }
    auto clicked_button = message_box.clickedButton ();
    if (remove_button == clicked_button)
      {
        return LockFileAction::RemoveLockFile;
      }
    if (retry_button == clicked_button)
      {
        return LockFileAction::Retry;
      }
    return LockFileAction::Stop;
  }

  bool test_mode_requested (int argc, char * argv[])
  {
    for (int i = 1; i < argc; ++i)
      {
        auto const option = QByteArray {argv[i]};
        if (option == "--test-mode" || option == "--startup-smoke-test") return true;
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
        if (option.startsWith ("--") && option.endsWith ("-test")) return true;
#endif
      }
    return false;
  }
}

static int run_application (int argc, char *argv[], bool& startup_smoke_test,
                            std::unique_ptr<QTemporaryDir>& owned_workspace)
{
  PerformanceTrace::begin_run ("startup", "initial");
  PerformanceTrace::Phase process_bootstrap {"process.bootstrap"};
  init_random_seed ();

  // make the Qt type magic happen
  Radio::register_types ();
  register_types ();

  if (test_mode_requested (argc, argv)) QStandardPaths::setTestModeEnabled (true);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
  QApplication::setAttribute (Qt::AA_EnableHighDpiScaling);
  QApplication::setAttribute (Qt::AA_UseHighDpiPixmaps);
#endif

  Q_UNUSED (owned_workspace)

  ExceptionCatchingApplication a(argc, argv);
  Theme theme {a};
  bool automated_test {false};
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
  bool live_audio_test {false};
  bool jtty_live_audio_test {false};
  bool jtty_tx_loopback_test {false};
  bool ft8_tx_loopback_test {false};
  bool receive_handoff_test {false};
  bool qso_completion_test {false};
  bool fox_hound_exchange_test {false};
  bool best_sp_test {false};
  bool wait_features_test {false};
  bool operating_band_test {false};
  bool update_check_test {false};
  bool jt4_wav_test {false};
  bool jt9_wav_test {false};
  bool jt65_wav_test {false};
  bool q65_wav_test {false};
  bool fst4_wav_test {false};
  bool fst4w_wav_test {false};
  unsigned test_audio_speed {1};
#endif
  try
    {
      // LOG_INfO ("+++++++++++++++++++++++++++ Resources ++++++++++++++++++++++++++++");
      // {
      //   QDirIterator resources_iter {":/", QDirIterator::Subdirectories};
      //   while (resources_iter.hasNext ())
      //     {
      //       LOG_INFO (resources_iter.next ());
      //     }
      // }
      // LOG_INFO ("--------------------------- Resources ----------------------------");

      QLocale locale;              // get the current system locale

      // reset the C+ & C global locales to the classic C locale
      std::locale::global (std::locale::classic ());

      // Override programs executable basename as application name.
      a.setApplicationName ("WSJT-X");
      a.setApplicationVersion (version ());

      QCommandLineParser parser;
      parser.setApplicationDescription ("\n" PROJECT_DESCRIPTION);
      auto help_option = parser.addHelpOption ();
      auto version_option = parser.addVersionOption ();

      // support for multiple instances running from a single installation
      QCommandLineOption rig_option (QStringList {} << "r" << "rig-name"
                                     , "Where <rig-name> is for multi-instance support."
                                     , "rig-name");
      parser.addOption (rig_option);

      QCommandLineOption n1mm_tcp_port_option (QStringList {} << "p" << "n1mm-tcp-port" << "n1mm_tcp_port"
                                        , "N1MM Logger+ TCP port number."
                                        , "TCP port");
      parser.addOption (n1mm_tcp_port_option);

      QCommandLineOption mode_option (QStringList {} << "mode"
                                     , "Startup mode (ft8, ft4, jtty)."
                                     , "mode");
      parser.addOption (mode_option);

      // support for start up configuration
      QCommandLineOption cfg_option (QStringList {} << "c" << "config"
                                     , "Where <configuration> is an existing one."
                                     , "configuration");
      parser.addOption (cfg_option);

      // support for UI language override (useful on Windows)
      QCommandLineOption lang_option (QStringList {} << "l" << "language"
                                     , "Where <language> is <lang-code>[-<country-code>]."
                                     , "language");
      parser.addOption (lang_option);

      QCommandLineOption test_option (QStringList {} << "test-mode"
                                      , "Writable files in test location.  Use with caution, for testing only.");
      parser.addOption (test_option);

      QCommandLineOption startup_smoke_test_option (
        QStringList {} << "startup-smoke-test",
        "Start the application, process initial GUI events, and exit.");
      parser.addOption (startup_smoke_test_option);

#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
      QCommandLineOption contest_log_test_option {"contest-log-test",
        "Check QSO count updates after reopening the Cabrillo log in an isolated instance."};
      parser.addOption (contest_log_test_option);
      QCommandLineOption live_audio_test_option (
        QStringList {} << "live-audio-test",
        "Feed a WAV fixture through the live receive path.", "wav-path");
      parser.addOption (live_audio_test_option);
      QCommandLineOption live_audio_expected_option (
        QStringList {} << "live-audio-expected",
        "Expected decoder output used by --live-audio-test.", "expected-path");
      parser.addOption (live_audio_expected_option);
      QCommandLineOption live_audio_data_dir_option (
        QStringList {} << "live-audio-data-dir",
        "Shipped decoder data used by --live-audio-test.", "directory");
      parser.addOption (live_audio_data_dir_option);
      QCommandLineOption live_audio_scheduling_option (
        QStringList {} << "live-audio-ft8-stages",
        "Check ordinary FT8 scheduling with two or three stages.", "count");
      parser.addOption (live_audio_scheduling_option);
      QCommandLineOption jtty_live_audio_test_option (
        QStringList {} << "jtty-live-audio-test",
        "Feed a WAV fixture through the live JTTY receive path.", "wav-path");
      parser.addOption (jtty_live_audio_test_option);
      QCommandLineOption jtty_live_audio_expected_option (
        QStringList {} << "jtty-live-audio-expected",
        "Expected message used by --jtty-live-audio-test.", "text-path");
      parser.addOption (jtty_live_audio_expected_option);
      QCommandLineOption jtty_tx_loopback_test_option (
        QStringList {} << "jtty-tx-loopback-test",
        "Capture two gaplessly queued JTTY messages to a WAV file.", "wav-path");
      parser.addOption (jtty_tx_loopback_test_option);
      QCommandLineOption ft8_tx_loopback_test_option (
        QStringList {} << "ft8-tx-loopback-test",
        "Capture one period-aligned FT8 transmission to a WAV file.", "wav-path");
      parser.addOption (ft8_tx_loopback_test_option);
      QCommandLineOption receive_handoff_test_option (
        QStringList {} << "receive-handoff-test",
        "Backlog two synthetic periods at the MainWindow receive boundary.");
      parser.addOption (receive_handoff_test_option);
      QCommandLineOption qso_completion_test_option (
        QStringList {} << "qso-completion-test",
        "Exercise QSO completion with automatic, prompt, or disabled logging; append -keep, -keep-call, or -keep-grid to retain fields.", "profile");
      parser.addOption (qso_completion_test_option);
      QCommandLineOption fox_hound_exchange_test_option (
        QStringList {} << "fox-hound-exchange-test",
        "Run the isolated classic Fox/Hound audio exchange test.", "station", "fox");
      parser.addOption (fox_hound_exchange_test_option);
      QCommandLineOption best_sp_test_option (
        QStringList {} << "best-sp-test",
        "Exercise Best S+P through the application with a scripted decoder and silent audio.");
      parser.addOption (best_sp_test_option);
      QCommandLineOption wait_features_test_option (
        QStringList {} << "wait-features-test",
        "Exercise Wait features through the application with a scripted decoder and silent audio.");
      parser.addOption (wait_features_test_option);
      QCommandLineOption operating_band_test_option (
        QStringList {} << "operating-band-test",
        "Exercise operating-band transitions and frequency-editor presentation with isolated fixtures.");
      parser.addOption (operating_band_test_option);
#if WSJT_ENABLE_UPDATE_CHECK
      QCommandLineOption update_check_test_option {"update-check-test",
        "Exercise update scheduling and banner presentation with local release fixtures."};
      parser.addOption (update_check_test_option);
#endif
      QCommandLineOption jt4_wav_test_option (
        QStringList {} << "jt4-wav-test",
        "Decode a JT4 WAV through the application and repeat the decode.", "wav-path");
      parser.addOption (jt4_wav_test_option);
      QCommandLineOption jt4_wav_expected_option (
        QStringList {} << "jt4-wav-expected",
        "Message that must appear during both JT4 WAV decodes.", "message");
      parser.addOption (jt4_wav_expected_option);
      QCommandLineOption jt9_wav_test_option (
        QStringList {} << "jt9-wav-test",
        "Decode a JT9 WAV through the application and repeat the decode.", "wav-path");
      parser.addOption (jt9_wav_test_option);
      QCommandLineOption jt9_wav_expected_option (
        QStringList {} << "jt9-wav-expected",
        "Message that must appear during both JT9 WAV decodes.", "message");
      parser.addOption (jt9_wav_expected_option);
      QCommandLineOption jt65_wav_test_option (
        QStringList {} << "jt65-wav-test",
        "Decode a JT65 WAV through the application and repeat the decode.", "wav-path");
      parser.addOption (jt65_wav_test_option);
      QCommandLineOption jt65_wav_expected_option (
        QStringList {} << "jt65-wav-expected",
        "Message that must appear during both JT65 WAV decodes.", "message");
      parser.addOption (jt65_wav_expected_option);
      QCommandLineOption q65_wav_test_option (
        QStringList {} << "q65-wav-test",
        "Decode a Q65 WAV through the application and repeat the decode.", "wav-path");
      parser.addOption (q65_wav_test_option);
      QCommandLineOption q65_wav_expected_option (
        QStringList {} << "q65-wav-expected",
        "Message that must appear during both Q65 WAV decodes.", "message");
      parser.addOption (q65_wav_expected_option);
      QCommandLineOption fst4_wav_test_option (
        QStringList {} << "fst4-wav-test",
        "Decode a FST4 WAV through the application and repeat the decode.", "wav-path");
      parser.addOption (fst4_wav_test_option);
      QCommandLineOption fst4_wav_expected_option (
        QStringList {} << "fst4-wav-expected",
        "Message that must appear during both FST4 WAV decodes.", "message");
      parser.addOption (fst4_wav_expected_option);
      QCommandLineOption fst4w_wav_test_option (
        QStringList {} << "fst4w-wav-test",
        "Decode a FST4W WAV through the application and repeat the decode.", "wav-path");
      parser.addOption (fst4w_wav_test_option);
      QCommandLineOption fst4w_wav_expected_option (
        QStringList {} << "fst4w-wav-expected",
        "Message that must appear during both FST4W WAV decodes.", "message");
      parser.addOption (fst4w_wav_expected_option);
      QCommandLineOption test_audio_speed_option (
        QStringList {} << "test-audio-speed",
        "JTTY fixture delivery speed (integer 1 through 4).", "factor", "1");
      parser.addOption (test_audio_speed_option);
#endif

      if (!parser.parse (a.arguments ()))
        {
#if defined (Q_OS_WIN)
          if (qEnvironmentVariableIsSet ("WSJT_TEST_ROOT"))
            std::cerr << "Invalid GUI test arguments" << std::endl;
          else MessageBox::critical_message (nullptr, "Command line error", parser.errorText ());
#else
          std::cerr << parser.errorText ().toLocal8Bit ().constData () << std::endl;
#endif
          process_bootstrap.cancel ();
          return -1;
        }
      else
        {
          if (parser.isSet (help_option))
            {
#if defined (Q_OS_WIN)
              // Windows keeps the boxes: the release build (WSJT_CREATE_WINMAIN) has no console
              MessageBox::information_message (nullptr, "Command line help", parser.helpText ());
#else
              std::cout << parser.helpText ().toLocal8Bit ().constData () << std::flush;
#endif
              process_bootstrap.cancel ();
              return 0;
            }
          else if (parser.isSet (version_option))
            {
#if defined (Q_OS_WIN)
              MessageBox::information_message (nullptr, "Application version", a.applicationVersion ());
#else
              std::cout << (a.applicationName () + ' ' + a.applicationVersion ()).toLocal8Bit ().constData ()
                        << std::endl;
#endif
              process_bootstrap.cancel ();
              return 0;
            }
          else if (parser.isSet ("help-all"))
            {
              // parse() accepts --help-all; only process() prints it (and exits)
              parser.process (a);
            }
        }

      startup_smoke_test = parser.isSet (startup_smoke_test_option);
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
      bool const contest_log_test = parser.isSet (contest_log_test_option);
      startup_smoke_test = startup_smoke_test || contest_log_test;
      bool const companion_test = startup_smoke_test && qEnvironmentVariableIsSet ("WSJT_COMPANION_PANELS_TEST");
      live_audio_test = parser.isSet (live_audio_test_option);
      jtty_live_audio_test = parser.isSet (jtty_live_audio_test_option);
      jtty_tx_loopback_test = parser.isSet (jtty_tx_loopback_test_option);
      ft8_tx_loopback_test = parser.isSet (ft8_tx_loopback_test_option);
      receive_handoff_test = parser.isSet (receive_handoff_test_option);
      qso_completion_test = parser.isSet (qso_completion_test_option);
      fox_hound_exchange_test = parser.isSet (fox_hound_exchange_test_option);
      auto const fox_hound_station = parser.value (fox_hound_exchange_test_option);
      if (fox_hound_exchange_test
          && !QStringList {"fox", "hound", "compound"}.contains (fox_hound_station))
        {
          std::cerr << "--fox-hound-exchange-test requires fox, hound, or compound" << std::endl;
          return EXIT_FAILURE;
        }
      auto const qso_completion_profile = parser.value (qso_completion_test_option);
      auto const qso_logging_profile = qso_completion_profile.section ('-', 0, 0);
      auto const qso_field_profile = qso_completion_profile.mid (qso_logging_profile.size ());
      bool const qso_keep_call = qso_field_profile == "-keep" || qso_field_profile == "-keep-call";
      bool const qso_keep_grid = qso_field_profile == "-keep" || qso_field_profile == "-keep-grid";
      if (qso_completion_test
          && (!QStringList {"automatic", "prompt", "disabled"}.contains (qso_logging_profile)
              || !QStringList {"", "-keep", "-keep-call", "-keep-grid"}.contains (qso_field_profile)))
        {
          std::cerr << "--qso-completion-test requires automatic, prompt, or disabled, optionally suffixed with -keep, -keep-call, or -keep-grid" << std::endl;
          return EXIT_FAILURE;
        }
      best_sp_test = parser.isSet (best_sp_test_option);
      wait_features_test = parser.isSet (wait_features_test_option);
      operating_band_test = parser.isSet (operating_band_test_option);
#if WSJT_ENABLE_UPDATE_CHECK
      update_check_test = parser.isSet (update_check_test_option);
#endif
      jt4_wav_test = parser.isSet (jt4_wav_test_option);
      jt9_wav_test = parser.isSet (jt9_wav_test_option);
      jt65_wav_test = parser.isSet (jt65_wav_test_option);
      q65_wav_test = parser.isSet (q65_wav_test_option);
      fst4_wav_test = parser.isSet (fst4_wav_test_option);
      fst4w_wav_test = parser.isSet (fst4w_wav_test_option);
      bool audio_speed_valid {false};
      test_audio_speed = parser.value (test_audio_speed_option).toUInt (&audio_speed_valid);
      if (!audio_speed_valid || test_audio_speed < 1 || test_audio_speed > 4
          || (parser.isSet (test_audio_speed_option)
              && !jtty_live_audio_test && !jtty_tx_loopback_test))
        {
          std::cerr << "--test-audio-speed requires a JTTY audio test and an integer from 1 through 4"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (live_audio_test != parser.isSet (live_audio_expected_option)
          || live_audio_test != parser.isSet (live_audio_data_dir_option))
        {
          std::cerr << "--live-audio-test, --live-audio-expected, and "
                       "--live-audio-data-dir must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      auto const ft8_stages = parser.value (live_audio_scheduling_option);
      if (parser.isSet (live_audio_scheduling_option)
          && (!live_audio_test || (ft8_stages != "2" && ft8_stages != "3")))
        {
          std::cerr << "--live-audio-ft8-stages requires --live-audio-test and 2 or 3"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (jtty_live_audio_test != parser.isSet (jtty_live_audio_expected_option))
        {
          std::cerr << "--jtty-live-audio-test and --jtty-live-audio-expected "
                       "must be used together" << std::endl;
          return EXIT_FAILURE;
        }
      if (jt4_wav_test != parser.isSet (jt4_wav_expected_option)
          || (jt4_wav_test && parser.value (jt4_wav_expected_option).trimmed ().isEmpty ()))
        {
          std::cerr << "--jt4-wav-test and a nonempty --jt4-wav-expected must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (jt9_wav_test != parser.isSet (jt9_wav_expected_option)
          || (jt9_wav_test && parser.value (jt9_wav_expected_option).trimmed ().isEmpty ()))
        {
          std::cerr << "--jt9-wav-test and a nonempty --jt9-wav-expected must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (jt65_wav_test != parser.isSet (jt65_wav_expected_option)
          || (jt65_wav_test && parser.value (jt65_wav_expected_option).trimmed ().isEmpty ()))
        {
          std::cerr << "--jt65-wav-test and a nonempty --jt65-wav-expected must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (q65_wav_test != parser.isSet (q65_wav_expected_option)
          || (q65_wav_test && parser.value (q65_wav_expected_option).trimmed ().isEmpty ()))
        {
          std::cerr << "--q65-wav-test and a nonempty --q65-wav-expected must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (fst4_wav_test != parser.isSet (fst4_wav_expected_option)
          || (fst4_wav_test && parser.value (fst4_wav_expected_option).trimmed ().isEmpty ()))
        {
          std::cerr << "--fst4-wav-test and a nonempty --fst4-wav-expected must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (fst4w_wav_test != parser.isSet (fst4w_wav_expected_option)
          || (fst4w_wav_test && parser.value (fst4w_wav_expected_option).trimmed ().isEmpty ()))
        {
          std::cerr << "--fst4w-wav-test and a nonempty --fst4w-wav-expected must be used together"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if ((startup_smoke_test ? 1 : 0) + (live_audio_test ? 1 : 0)
          + (jtty_live_audio_test ? 1 : 0)
          + (jtty_tx_loopback_test ? 1 : 0)
          + (ft8_tx_loopback_test ? 1 : 0)
          + (receive_handoff_test ? 1 : 0) + (qso_completion_test ? 1 : 0)
          + (fox_hound_exchange_test ? 1 : 0)
          + (jt4_wav_test ? 1 : 0) + (jt9_wav_test ? 1 : 0)
          + (best_sp_test ? 1 : 0)
          + (wait_features_test ? 1 : 0)
          + (operating_band_test ? 1 : 0) + (update_check_test ? 1 : 0)
          + (jt65_wav_test ? 1 : 0) + (q65_wav_test ? 1 : 0) + (fst4_wav_test ? 1 : 0)
          + (fst4w_wav_test ? 1 : 0) > 1)
        {
          std::cerr << "Startup, audio, WAV, and receive-handoff tests are mutually exclusive"
                    << std::endl;
          return EXIT_FAILURE;
        }
      if (live_audio_test)
        {
          QDir const decoderDataDir {parser.value (live_audio_data_dir_option)};
          QFileInfo const allCallsigns {
            decoderDataDir.absoluteFilePath ("ALLCALL7.TXT")};
          if (!allCallsigns.isFile () || !allCallsigns.isReadable ())
            {
              std::cerr << "--live-audio-data-dir does not contain a readable "
                           "ALLCALL7.TXT"
                        << std::endl;
              return EXIT_FAILURE;
            }
        }
      automated_test = startup_smoke_test || live_audio_test
        || jtty_live_audio_test || jtty_tx_loopback_test || ft8_tx_loopback_test
        || receive_handoff_test || qso_completion_test || fox_hound_exchange_test
        || best_sp_test || wait_features_test || operating_band_test || update_check_test
        || jt4_wav_test || jt9_wav_test || jt65_wav_test || q65_wav_test || fst4_wav_test || fst4w_wav_test;
#else
      automated_test = startup_smoke_test;
      constexpr bool companion_test = false;
#endif
      auto const smoke_phase = [startup_smoke_test] (char const *phase) {
        if (startup_smoke_test)
          {
            std::cerr << "WSJT-X startup smoke: " << phase << std::endl;
          }
      };
      smoke_phase ("command line accepted");
      QStandardPaths::setTestModeEnabled (parser.isSet (test_option) || automated_test);

      // support for multiple instances running from a single installation
      if (parser.isSet (rig_option) || parser.isSet (test_option) || automated_test)
        {
          auto temp_name = parser.value (rig_option);
          if (!temp_name.isEmpty ())
            {
              if (temp_name.contains (QRegularExpression {R"([\\/,])"}))
                {
                  std::cerr << "Invalid rig name - \\ & / not allowed" << std::endl;
                  parser.showHelp (-1);
                }
                
              a.setApplicationName (a.applicationName () + " - " + temp_name);
            }

          if (parser.isSet (test_option) || automated_test)
            {
              a.setApplicationName (a.applicationName () + " - test");
            }
        }

#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
      bool const scripted_radio_test = best_sp_test || wait_features_test || operating_band_test || update_check_test;
      if (scripted_radio_test || qso_completion_test || fox_hound_exchange_test || companion_test
          || contest_log_test || (automated_test && qEnvironmentVariableIsSet ("WSJT_TEST_ROOT")))
        {
          auto const name = a.applicationName ();
          GuiTest::selectProfile (owned_workspace);
#ifdef Q_OS_LINUX
          // The Q65 fixture exercises the native INI inside the launcher's private HOME.
          if (startup_smoke_test && name.startsWith ("WSJT-X - CTEST-Q65-")
              && qEnvironmentVariableIsSet ("WSJT_TEST_NATIVE_PROFILE"))
            {
              ApplicationPaths::profile.clear ();
              a.setApplicationName (name);
            }
#endif
        }
#endif
      auto const env = QProcessEnvironment::systemEnvironment ();
      // Take the instance lock BEFORE the settings are opened: opening them
      // backs up and may restore the settings file, which must never happen
      // underneath a running instance of the same rig name.

      // find the temporary files path
      QDir temp_dir {ApplicationPaths::managed () ? ApplicationPaths::profile
                     : QStandardPaths::writableLocation (QStandardPaths::TempLocation)};
      Q_ASSERT (temp_dir.exists ()); // sanity check

      // disallow multiple instances with same instance key
      auto const instance_lock_path = temp_dir.absoluteFilePath (ApplicationPaths::managed () ? QString {"instance.lock"} : a.applicationName () + ".lock");
      GuiTestTrace::phase ("instance.acquire");
      QLockFile instance_lock {instance_lock_path};
      instance_lock.setStaleLockTime (0);
      while (!instance_lock.tryLock ())
        {
          if (automated_test) throw std::runtime_error {"Cannot acquire the test instance lock"};
          if (QLockFile::LockFailedError == instance_lock.error ())
            {
              switch (query_lock_file_recovery (instance_lock, instance_lock_path))
                {
                case LockFileAction::RemoveLockFile:
                  {
                    auto const removal = remove_stale_lock_file (instance_lock, instance_lock_path);
                    if (!removal.removed)
                    {
                      auto details = lock_file_details (instance_lock, instance_lock_path);
                      if (!removal.error.isEmpty ())
                        {
                          details += '\n';
                          details += removal.error;
                        }
                      MessageBox::warning_message (nullptr
                                                   , a.translate ("main", "Unable to remove stale lock file")
                                                   , a.translate ("main", "Close any running WSJT-X instance or remove the lock file manually after confirming WSJT-X is not running.")
                                                   , details);
                    }
                  }
                  break;

                case LockFileAction::Retry:
                  break;

                case LockFileAction::Stop:
                  throw std::runtime_error {"Multiple instances must have unique rig names"};
                }
            }
          else
            {
              throw std::runtime_error {"Failed to access lock file"};
            }
        }

      GuiTestTrace::phase ("instance.acquired");
      WSJTXLogging lg;
      LOG_INFO (program_title (revision ()) << " - Program startup");
      process_bootstrap.finish ();
      PerformanceTrace::milestone ("logging.ready");
      PerformanceTrace::Phase process_prepare {"process.prepare"};
      auto const settings_file = ApplicationPaths::managed ()
        ? ApplicationPaths::config () + "/settings.ini" : QString {};
      MultiSettings multi_settings {parser.value (cfg_option), settings_file};
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
      if (ApplicationPaths::managed () && (multi_settings.settings ()->fileName () != settings_file
          || multi_settings.settings ()->status () != QSettings::NoError || QFileInfo::exists (settings_file + ".lock")))
        throw std::runtime_error {"Invalid initial test settings sync"};
      if (companion_test)
        {
          auto * settings = multi_settings.settings ();
          settings->setValue ("MainWindow/LiveCQViewDisplayed", true);
          settings->setValue ("MainWindow/DXcall", "K2XYZ");
          settings->setValue ("MainWindow/DXcallWithoutTx", "K2XYZ");
          settings->setValue ("Configuration/MyCall", "W1AAA");
          settings->setValue ("Configuration/MyGrid", "FN31");
          settings->setValue ("Configuration/QuickCall", true);
          settings->setValue ("Configuration/WaitFeaturesEnabled", true);
        }
      auto const release_radio = qScopeGuard ([operating_band_test] {
        if (operating_band_test) OperatingBandApplicationTestController::stopFixtures ();
      });
      if (scripted_radio_test)
        {
          auto const error = operating_band_test
            ? OperatingBandApplicationTestController::prepareSettings (multi_settings.settings ())
            : wait_features_test
            ? WaitFeaturesApplicationTestController::prepareSettings (multi_settings.settings ())
            : BestSPApplicationTestController::prepareSettings (multi_settings.settings ());
          if (!error.isEmpty ()) throw std::runtime_error {error.toStdString ()};
        }
#endif

#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
      if (update_check_test)
        {
          multi_settings.set_common_value ("UpdateCheckEnabled", false);
          multi_settings.set_common_value ("UpdateCheckChannel", "stable");
          multi_settings.set_common_value ("UpdateCheckLastCheckedUtc", QDateTime::currentDateTimeUtc ().toString (Qt::ISODate));
        }
      if (fox_hound_exchange_test)
        {
          auto * settings = multi_settings.settings ();
          auto const error = BestSPApplicationTestController::prepareSettings (settings);
          if (!error.isEmpty ()) throw std::runtime_error {error.toStdString ()};
          bool const fox = fox_hound_station == "fox";
          settings->setValue ("Configuration/MyCall",
            fox ? "K1ABC" : fox_hound_station == "compound" ? "PJ2/W1AW" : "W9XYZ");
          settings->setValue ("Configuration/AutoLog", true);
          settings->setValue ("Configuration/ContestingOnly", false);
          settings->setValue ("Configuration/clear_DXcall", false);
          settings->setValue ("Configuration/SpecialOpActivity", fox);
          settings->setValue ("Configuration/SelectedActivity", static_cast<int> (
            fox ? SpecialOperatingActivity::FOX : SpecialOperatingActivity::HOUND));
          settings->setValue ("Configuration/SuperFox", false);
          settings->setValue ("Common/Mode", "FT8");
        }
#endif

      // Release the mapping before the instance lock, including on startup failure.
      DecoderIpc::Session decoderSession;

      // load UI translations
      auto language = parser.value (lang_option);
      if (!parser.isSet (lang_option))
        {
          language = multi_settings.common_value ("UiLanguage").toString ();
          if (!L10nLoader::available_languages ().contains (language)) language.clear ();
        }
      L10nLoader l10n {&a, locale, language};

      // Create a unique writeable temporary directory in a suitable location
      bool temp_ok {false};
      QString unique_directory {ApplicationPaths::managed () ? QString {"scratch"} : a.applicationName ()};
      do
        {
          if (!temp_dir.mkpath (unique_directory)
              || !temp_dir.cd (unique_directory))
            {
              if (automated_test) throw std::runtime_error {"Cannot create test scratch directory"};
              MessageBox::critical_message (nullptr,
                                            a.translate ("main", "Failed to create a temporary directory"),
                                            a.translate ("main", "Path: \"%1\"").arg (temp_dir.absolutePath ()));
              throw std::runtime_error {"Failed to create a temporary directory"};
            }
          if (!temp_dir.isReadable () || !(temp_ok = QTemporaryFile {temp_dir.absoluteFilePath ("test")}.open ()))
            {
              if (automated_test) throw std::runtime_error {"Cannot write test scratch directory"};
              auto button =  MessageBox::critical_message (nullptr,
                                                           a.translate ("main", "Failed to create a usable temporary directory"),
                                                           a.translate ("main", "Another application may be locking the directory"),
                                                           a.translate ("main", "Path: \"%1\"").arg (temp_dir.absolutePath ()),
                                                           MessageBox::Retry | MessageBox::Cancel);
              if (MessageBox::Cancel == button)
                {
                  throw std::runtime_error {"Failed to create a usable temporary directory"};
                }
              temp_dir.cdUp ();  // revert to parent as this one is no good
            }
        }
      while (!temp_ok);

      auto const startup_theme = Configuration::interface_theme_request (
        Configuration::read_interface_theme (*multi_settings.settings ()));
      std::unique_ptr<SplashScreen> splash;
      {
        // change this key if you want to force a new splash screen
        // for a new version, the user will be able to re-disable it
        // if they wish
        QString splash_flag_name {"Splash_v1.7"};
#if defined(WSJT_TSAN_TEST_PROFILE)
        // GCC TSan cannot track Qt's instrumented SVG setjmp/longjmp rasterizer.
        auto const skip_splash = automated_test;
#else
        auto const skip_splash = false;
#endif
        auto const suppress_artwork = theme.suppressStartupArtwork (startup_theme);
        if (!skip_splash && !suppress_artwork
            && multi_settings.common_value (splash_flag_name, true).toBool ())
          {
            splash = std::make_unique<SplashScreen> ();
            QObject::connect (splash.get (), &SplashScreen::disabled, [&, splash_flag_name] {
                multi_settings.set_common_value (splash_flag_name, false);
                splash->close ();
              });
            splash->show ();
            a.processEvents ();
          }
      }

      // create writeable data directory if not already there
      auto writeable_data_dir = QDir {ApplicationPaths::data ()};
      if (!writeable_data_dir.mkpath ("."))
        {
          if (automated_test) throw std::runtime_error {"Cannot create test data directory"};
          MessageBox::critical_message (nullptr, a.translate ("main", "Failed to create data directory"),
                                        a.translate ("main", "path: \"%1\"").arg (writeable_data_dir.absolutePath ()));
          throw std::runtime_error {"Failed to create data directory"};
        }

      GuiTestTrace::phase ("database.open");
      if (!QSqlDatabase::drivers ().contains ("QSQLITE"))
        {
          throw std::runtime_error {"Failed to find SQLite Qt driver"};
        }
      auto db = QSqlDatabase::addDatabase ("QSQLITE");
      auto const close_database = qScopeGuard ([&db, automated_test] {
        if (!automated_test) return;
        auto const connection = db.connectionName ();
        db.close ();
        db = QSqlDatabase {};
        QSqlDatabase::removeDatabase (connection);
        GuiTestTrace::phase ("database.closed");
      });
      db.setDatabaseName (writeable_data_dir.absoluteFilePath ("db.sqlite"));
      if (!db.open ())
        {
          throw std::runtime_error {("Database Error: " + db.lastError ().text ()).toStdString ()};
        }
      smoke_phase ("SQLite opened");
      // better performance traded for a risk of d/b corruption
      // on system crash or application crash
      // db.exec ("PRAGMA synchronous=OFF"); // system crash risk
      // db.exec ("PRAGMA journal_mode=MEMORY"); // application crash risk
      {
        QSqlQuery policy {db};
        bool const applied = policy.exec ("PRAGMA locking_mode=EXCLUSIVE");
        if (ApplicationPaths::managed () && (!applied || !policy.next () || policy.value (0).toString () != "exclusive"
            || QFileInfo {db.databaseName ()}.canonicalFilePath () != writeable_data_dir.absoluteFilePath ("db.sqlite")))
          throw std::runtime_error {"Cannot verify exclusive test database"};
      }
      GuiTestTrace::phase ("database.ready");
      process_prepare.finish ();

      int result;
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
#if WSJT_ENABLE_UPDATE_CHECK
      bool update_check_succeeded {false};
#endif
      bool qso_completion_succeeded {false};
      bool fox_hound_exchange_succeeded {false};
#endif
      auto const original_font = a.font ();
      auto const apply_application_appearance = [&] {
        auto font = original_font;
        if (!font.fromString (font_setting (*multi_settings.settings (), "Configuration/Font",
                                            original_font.toString ())))
          {
            font = original_font;
          }

        auto const preference = Configuration::read_interface_theme (*multi_settings.settings ());
        theme.apply (Configuration::interface_theme_request (preference), font);
      };
      HamlibUpdateState hamlib_update {QDir {QCoreApplication::applicationDirPath ()}};
      do
        {
          bool startup_smoke_ready {false};
          PerformanceTrace::Phase runtime_prepare {"runtime.prepare"};
          // dump settings
          auto sys_lg = sys::get ();
          if (auto rec = sys_lg.open_record
              (
               boost::log::keywords::severity = boost::log::trivial::trace)
              )
            {
              boost::log::record_ostream strm (rec);
              strm << "++++++++++++++++++++++++++++ Settings ++++++++++++++++++++++++++++\n";
              for (auto const& key: multi_settings.settings ()->allKeys ())
                {
                  if (!key.contains (QRegularExpression {"^MultiSettings/[^/]*/"}))
                    {
                      auto const& value = multi_settings.settings ()->value (key);
                      if (value.canConvert<QVariantList> ())
                        {
                          auto const sequence = value.value<QSequentialIterable> ();
                          strm << key << ":\n";
                          for (auto const& item: sequence)
                            {
                              strm << "\t";
                              safe_stream_QVariant (strm, item);
                              strm << '\n';
                            }
                        }
                      else
                        {
                          strm << key << ": ";
                          safe_stream_QVariant (strm, value);
                          strm << '\n';
                        }
                    }
                }
              strm << "---------------------------- Settings ----------------------------\n";
              strm.flush ();
              sys_lg.push_record (boost::move (rec));
            }

          GuiTestTrace::phase ("decoder.open");
          auto const sessionStatus = decoderSession.open (DecoderIpc::memoryName (instance_lock_path),
                                                        instance_lock_path + QStringLiteral (".decoder"));
          if (DecoderIpc::Status::Ok != sessionStatus)
            {
              std::cerr << "WSJT-X startup: " << decoderSession.errorString ().toStdString ()
                        << std::endl;
              if (!automated_test)
                {
                  if (splash) splash->hide ();
                  MessageBox::critical_message (
                    nullptr, a.translate ("main", "Shared memory error"),
                    decoderSession.errorString ());
                }
              throw std::runtime_error {"Decoder session error"};
            }
          LOG_INFO ("shmem size: " << decoderSession.size ());

          unsigned downSampleFactor;
          {
            SettingsGroup {multi_settings.settings (), "Tune"};

            // deal with Windows Vista and earlier input audio rate
            // converter problems
            downSampleFactor = multi_settings.settings()->value(
                "Audio/DisableInputResampling",
#if defined (Q_OS_WIN)
                                                                  // default to true for
                (QOperatingSystemVersion::current() <
                 QOperatingSystemVersion(QOperatingSystemVersion::Windows, 6))
                    ? true
                    : false
#else
                                                                  false
#endif
                                                                  ).toBool () ? 1u : 4u;

#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
            if (live_audio_test)
              {
                BWFFile fixture {QAudioFormat {}, parser.value (live_audio_test_option)};
                if (fixture.open (BWFFile::ReadOnly))
                  {
                    downSampleFactor = fixture.format ().sampleRate () == 48000
                      ? 4u : 1u;
                  }
              }
            if (jtty_live_audio_test)
              {
                BWFFile fixture {QAudioFormat {},
                                 parser.value (jtty_live_audio_test_option)};
                if (fixture.open (BWFFile::ReadOnly))
                  {
                    downSampleFactor = fixture.format ().sampleRate () == 48000
                      ? 4u : 1u;
                  }
              }
            if (receive_handoff_test || qso_completion_test) downSampleFactor = 1u;
#endif

          }

          QDir::setCurrent(qApp->applicationDirPath()); //This helps to find the SF executables
          runtime_prepare.finish ();

          apply_application_appearance ();
          if (!automated_test) multi_settings.show_backup_notice (splash.get ());

          // run the application UI
          smoke_phase ("constructing MainWindow");
          PerformanceTrace::Phase main_window_construct {"mainwindow.construct"};
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
          FixtureAudioInput * fixture_input {nullptr};
          FixtureSoundOutput * fixture_output {nullptr};
          std::unique_ptr<AudioInputSource> audio_input;
          std::unique_ptr<AudioOutputSink> sound_output;
          std::unique_ptr<DecoderBackend> decoder_backend;
          DecoderBackend * scripted_test_backend {nullptr};
          if (scripted_radio_test || fox_hound_exchange_test)
            {
              audio_input = makeBestSPTestAudioInput ();
              sound_output = makeBestSPTestAudioOutput ();
              decoder_backend = makeBestSPTestBackend ();
              scripted_test_backend = decoder_backend.get ();
            }
          if (live_audio_test || jtty_live_audio_test || receive_handoff_test || qso_completion_test)
            {
              std::unique_ptr<FixtureAudioInput> fixture {
                new FixtureAudioInput {
                  (receive_handoff_test || qso_completion_test) ? QString {}
                    : parser.value (live_audio_test
                                    ? live_audio_test_option
                                    : jtty_live_audio_test_option),
                  (receive_handoff_test || qso_completion_test) ? FixtureAudioInput::Profile::ReceiveHandoff
                    : (live_audio_test ? FixtureAudioInput::Profile::Ft8
                                       : FixtureAudioInput::Profile::Jtty),
                  test_audio_speed}};
              fixture_input = fixture.get ();
              audio_input = std::move (fixture);
            }
          if (jtty_tx_loopback_test || ft8_tx_loopback_test || qso_completion_test)
            {
              std::unique_ptr<FixtureSoundOutput> fixture {
                new FixtureSoundOutput {
                  qso_completion_test ? temp_dir.absoluteFilePath ("qso-completion.wav")
                    : parser.value (jtty_tx_loopback_test
                                ? jtty_tx_loopback_test_option
                                : ft8_tx_loopback_test_option),
                  ft8_tx_loopback_test
                    ? FixtureSoundOutput::Profile::Ft8Period
                    : FixtureSoundOutput::Profile::JttyStrict,
                  test_audio_speed}};
              fixture_output = fixture.get ();
              sound_output = std::move (fixture);
            }
#else
          std::unique_ptr<AudioInputSource> audio_input;
#endif
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
          if (qso_completion_test)
            {
              auto * settings = multi_settings.settings ();
              settings->setValue ("Configuration/MyCall", "K1ABC");
              settings->setValue ("Configuration/MyGrid", "FN42");
              settings->setValue ("Configuration/RepeatTx", true);
              settings->setValue ("Configuration/AutoLog", qso_logging_profile == "automatic");
              settings->setValue ("Configuration/PromptToLog", qso_logging_profile == "prompt");
              settings->setValue ("Configuration/ContestingOnly", false);
              settings->setValue ("Configuration/clear_DXcall", !qso_keep_call);
              settings->setValue ("Configuration/clear_DXgrid", !qso_keep_grid);
            }
#endif
          GuiTestTrace::phase ("window.construct");
          MainWindow w(temp_dir, &multi_settings, decoderSession, downSampleFactor, splash.get (), env,
                       automated_test, hamlib_update, theme, std::move (audio_input),
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
                       std::move (sound_output),
#else
                       {},
#endif
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
                       live_audio_test ? parser.value (live_audio_data_dir_option) : QString {}
#else
                       QString {}
#endif
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
                       , std::move (decoder_backend)
#endif
                       );
          main_window_construct.finish ();
          smoke_phase ("MainWindow constructed");
#ifdef Q_OS_WIN
          quint16 mmtty_port = 0;
          if (parser.isSet(n1mm_tcp_port_option)) {
              mmtty_port = parser.value(n1mm_tcp_port_option).toUShort();
          }
          
          if (mmtty_port > 0) {
              LOG_INFO("Starting JTTY/N1MM Logger interface on port: " << mmtty_port);
              w.initMMTTY(mmtty_port);
          } else {
              LOG_INFO("JTTY/N1MM Logger interface not enabled (no port or matching rig name provided).");
          }
#endif
          if (parser.isSet(mode_option)) {
              bool lock_mode = parser.isSet(n1mm_tcp_port_option);
              w.set_mode_from_command_line(parser.value(mode_option), lock_mode);
          }

          w.show();
          PerformanceTrace::milestone ("ui.show_returned");
          smoke_phase ("MainWindow shown");
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
          std::unique_ptr<LiveAudioTestController> live_audio_controller;
          std::unique_ptr<ReceiveHandoffTestController> receive_handoff_controller;
          std::unique_ptr<WavDecodeTestController> wav_decode_controller;
          std::unique_ptr<JttyTxLoopbackTestController> jtty_tx_controller;
          std::unique_ptr<Ft8TxLoopbackTestController> ft8_tx_controller;
          std::unique_ptr<BestSPApplicationTestController> best_sp_controller;
          std::unique_ptr<WaitFeaturesApplicationTestController> wait_features_controller;
          std::unique_ptr<OperatingBandApplicationTestController> operating_band_controller;
          if (best_sp_test)
            {
              a.setQuitOnLastWindowClosed (false);
              best_sp_controller.reset (new BestSPApplicationTestController {&w, scripted_test_backend});
              auto * controller = best_sp_controller.get ();
              QTimer::singleShot (0, controller, [controller] {controller->begin ();});
            }
          if (wait_features_test)
            {
              a.setQuitOnLastWindowClosed (false);
              wait_features_controller.reset (new WaitFeaturesApplicationTestController {&w, scripted_test_backend});
              auto * controller = wait_features_controller.get ();
              QTimer::singleShot (0, controller, [controller] {controller->begin ();});
            }
#if WSJT_ENABLE_UPDATE_CHECK
          if (update_check_test)
            {
              a.setQuitOnLastWindowClosed (false);
              QTimer::singleShot (0, &w, [&] {
                auto const error = w.checkUpdatePreferencesTest ();
                update_check_succeeded = error.isEmpty ();
                if (!update_check_succeeded) std::cerr << error.toStdString () << std::endl;
                w.close ();
                a.exit (update_check_succeeded ? EXIT_SUCCESS : EXIT_FAILURE);
              });
            }
#endif
          if (operating_band_test)
            {
              a.setQuitOnLastWindowClosed (false);
              operating_band_controller.reset (new OperatingBandApplicationTestController {&w, scripted_test_backend});
              auto * controller = operating_band_controller.get ();
              QTimer::singleShot (0, controller, [controller] {controller->begin ();});
            }
          if (live_audio_test || jtty_live_audio_test)
            {
              a.setQuitOnLastWindowClosed (false);
              live_audio_controller.reset (new LiveAudioTestController {
                &w, fixture_input,
                parser.value (live_audio_test
                              ? live_audio_expected_option
                              : jtty_live_audio_expected_option),
                !live_audio_test ? LiveAudioTestController::Mode::Jtty
                  : ft8_stages == "2" ? LiveAudioTestController::Mode::Ft8TwoStage
                  : ft8_stages == "3" ? LiveAudioTestController::Mode::Ft8ThreeStage
                  : LiveAudioTestController::Mode::Ft8});
              auto * controller = live_audio_controller.get ();
              QTimer::singleShot (0, live_audio_controller.get (),
                                  [controller] {
                                    controller->begin ();
                                  });
            }
          if (jt4_wav_test || jt9_wav_test || jt65_wav_test || q65_wav_test || fst4_wav_test || fst4w_wav_test)
            {
              a.setQuitOnLastWindowClosed (false);
              wav_decode_controller.reset (new WavDecodeTestController {
                &w, parser.value (jt4_wav_test ? jt4_wav_test_option
                                  : jt9_wav_test ? jt9_wav_test_option
                                  : jt65_wav_test ? jt65_wav_test_option
                                  : q65_wav_test ? q65_wav_test_option
                                  : fst4_wav_test ? fst4_wav_test_option : fst4w_wav_test_option),
                parser.value (jt4_wav_test ? jt4_wav_expected_option
                              : jt9_wav_test ? jt9_wav_expected_option
                              : jt65_wav_test ? jt65_wav_expected_option
                              : q65_wav_test ? q65_wav_expected_option
                              : fst4_wav_test ? fst4_wav_expected_option : fst4w_wav_expected_option),
                jt4_wav_test ? WavDecodeTestController::Mode::Jt4
                  : jt9_wav_test ? WavDecodeTestController::Mode::Jt9
                  : jt65_wav_test ? WavDecodeTestController::Mode::Jt65
                                 : q65_wav_test ? WavDecodeTestController::Mode::Q65
                  : fst4_wav_test ? WavDecodeTestController::Mode::Fst4
                                 : WavDecodeTestController::Mode::Fst4w});
              auto * controller = wav_decode_controller.get ();
              QTimer::singleShot (0, controller, [controller] { controller->begin (); });
            }
          if (receive_handoff_test)
            {
              a.setQuitOnLastWindowClosed (false);
              receive_handoff_controller.reset (new ReceiveHandoffTestController {
                &w, fixture_input});
              auto * controller = receive_handoff_controller.get ();
              QTimer::singleShot (0, controller, [controller] { controller->begin (); });
            }
          if (qso_completion_test)
            {
              a.setQuitOnLastWindowClosed (false);
              QTimer::singleShot (0, &w, [&a, &w, &qso_completion_succeeded, qso_completion_profile] {
                auto const error = w.checkQsoCompletionTest (qso_completion_profile);
                qso_completion_succeeded = error.isEmpty ();
                std::cerr << "WSJT-X QSO completion test "
                          << (error.isEmpty () ? "passed" : "failed: ")
                          << error.toStdString () << std::endl;
                w.close ();
                a.exit (qso_completion_succeeded ? EXIT_SUCCESS : EXIT_FAILURE);
              });
            }
          if (fox_hound_exchange_test)
            {
              a.setQuitOnLastWindowClosed (false);
              QTimer::singleShot (0, &w, [&a, &w, &fox_hound_exchange_succeeded, fox_hound_station] {
                auto const error = w.checkFoxHoundExchangeTest (fox_hound_station);
                fox_hound_exchange_succeeded = error.isEmpty ();
                std::cerr << "Classic Fox/Hound " << fox_hound_station.toStdString ()
                          << (error.isEmpty () ? " passed" : " failed: ")
                          << error.toStdString () << std::endl;
                w.close ();
                a.exit (fox_hound_exchange_succeeded ? EXIT_SUCCESS : EXIT_FAILURE);
              });
            }
          if (jtty_tx_loopback_test)
            {
              a.setQuitOnLastWindowClosed (false);
              jtty_tx_controller.reset (new JttyTxLoopbackTestController {
                &w, fixture_output,
                parser.value (jtty_tx_loopback_test_option)});
              auto * controller = jtty_tx_controller.get ();
              QTimer::singleShot (0, jtty_tx_controller.get (),
                                  [controller] {
                                    controller->begin ();
                                  });
            }
          if (ft8_tx_loopback_test)
            {
              a.setQuitOnLastWindowClosed (false);
              ft8_tx_controller.reset (new Ft8TxLoopbackTestController {
                &w, fixture_output,
                parser.value (ft8_tx_loopback_test_option)});
              auto * controller = ft8_tx_controller.get ();
              QTimer::singleShot (0, ft8_tx_controller.get (),
                                  [controller] {
                                    controller->begin ();
                                  });
            }
#endif
          if (startup_smoke_test)
            {
              QString expectedMmttyMode;
              if (parser.isSet (n1mm_tcp_port_option))
                {
                  expectedMmttyMode = parser.isSet (mode_option)
                    ? parser.value (mode_option).toUpper () : QStringLiteral ("JTTY");
                  if (!parser.isSet (mode_option)) w.set_mode_from_command_line ("FT8");
                }
              QTimer::singleShot (1000, &w, [&, expectedMmttyMode] {
                smoke_phase ("event loop reached");
                if (auto *modal = QApplication::activeModalWidget ())
                  {
                    report_unexpected_modal (*modal);
                    modal->close ();
                    w.close ();
                    a.exit (EXIT_FAILURE);
                    return;
                  }
                if (!expectedMmttyMode.isEmpty ())
                  {
                    auto * action = w.findChild<QAction *> ("action" + expectedMmttyMode);
                    if (!QMetaObject::invokeMethod (&w, "switchToJttyAfterMmttyStartup", Qt::DirectConnection))
                      {
                        std::cerr << "WSJT-X startup smoke: MMTTY startup callback was not found" << std::endl;
                        w.close ();
                        a.exit (EXIT_FAILURE);
                        return;
                      }
                    if (!action || !action->isChecked ())
                      {
                        std::cerr << "WSJT-X startup smoke: MMTTY startup did not preserve/select "
                                  << expectedMmttyMode.toStdString () << std::endl;
                        w.close ();
                        a.exit (EXIT_FAILURE);
                        return;
                      }
                    smoke_phase ("MMTTY startup mode verified");
                  }
                {
                  // A mode action outside the exclusive group leaves two
                  // modes checked in the Mode menu at once.
                  QStringList ungrouped;
                  QStringList checkedModes;
                  for (int m = Modes::ALL + 1;
                       m < Modes::MODES_END_SENTINAL_AND_COUNT; ++m)
                    {
                      QString const name {Modes::name (Modes::Mode (m))};
                      auto * action = w.findChild<QAction *> ("action" + name);
                      if (!action) {ungrouped << name + " (no action)"; continue;}
                      auto * group = action->actionGroup ();
                      if (!group || !group->isExclusive ()) ungrouped << name;
                      if (action->isChecked ()) checkedModes << name;
                    }
                  if (!ungrouped.isEmpty () || checkedModes.size () != 1)
                    {
                      std::cerr << "WSJT-X startup smoke: mode actions not exclusive"
                                << "; ungrouped=[" << ungrouped.join (',').toStdString ()
                                << "] checked=[" << checkedModes.join (',').toStdString ()
                                << ']' << std::endl;
                      w.close ();
                      a.exit (EXIT_FAILURE);
                      return;
                    }
                  smoke_phase ("mode actions exclusive");
                }
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
                if (contest_log_test || companion_test)
                  if (auto const error = companion_test ? w.checkCompanionPanelsTest () : w.checkContestLogTest ();
                      !error.isEmpty ())
                    {
                      std::cerr << error.toStdString () << std::endl;
                      w.close ();
                      a.exit (EXIT_FAILURE);
                      return;
                    }
#endif
                if (w.close ())
                  {
                    smoke_phase ("close accepted");
                    startup_smoke_ready = true;
                    a.quit ();
                  }
                else
                  {
                    std::cerr << "WSJT-X startup smoke: main window rejected close" << std::endl;
                    a.exit (EXIT_FAILURE);
                  }
              });
            }
          if (splash) splash->raise ();
          QObject::connect (&a, SIGNAL (lastWindowClosed()), &a, SLOT (quit()));
          GuiTestTrace::phase ("event-loop.enter");
          result = a.exec();
          GuiTestTrace::phase ("event-loop.exit");
          PerformanceTrace::milestone ("event_loop.exit");
          if (startup_smoke_test && !startup_smoke_ready)
            {
              std::cerr << "WSJT-X startup smoke: application exited before readiness" << std::endl;
              result = EXIT_FAILURE;
            }
#ifdef WSJT_ENABLE_LIVE_AUDIO_TEST
#if WSJT_ENABLE_UPDATE_CHECK
          if (update_check_test && !update_check_succeeded) result = EXIT_FAILURE;
#endif
          if (qso_completion_test && !qso_completion_succeeded) result = EXIT_FAILURE;
          if (fox_hound_exchange_test && !fox_hound_exchange_succeeded) result = EXIT_FAILURE;
          if ((live_audio_test || jtty_live_audio_test)
              && (!live_audio_controller || !live_audio_controller->succeeded ()))
            {
              result = EXIT_FAILURE;
            }
          if (jtty_tx_loopback_test
              && (!jtty_tx_controller || !jtty_tx_controller->succeeded ()))
            {
              result = EXIT_FAILURE;
            }
          if (ft8_tx_loopback_test
              && (!ft8_tx_controller || !ft8_tx_controller->succeeded ()))
            {
              result = EXIT_FAILURE;
            }
          if ((jt4_wav_test || jt9_wav_test || jt65_wav_test || q65_wav_test || fst4_wav_test || fst4w_wav_test)
              && (!wav_decode_controller || !wav_decode_controller->succeeded ()))
            {
              result = EXIT_FAILURE;
            }
          if (receive_handoff_test
              && (!receive_handoff_controller
                  || !receive_handoff_controller->succeeded ()))
            {
              result = EXIT_FAILURE;
            }
          if (best_sp_test && (!best_sp_controller || !best_sp_controller->succeeded ()))
            result = EXIT_FAILURE;
          if (wait_features_test && (!wait_features_controller || !wait_features_controller->succeeded ()))
            result = EXIT_FAILURE;
          if (operating_band_test && (!operating_band_controller || !operating_band_controller->succeeded ()))
            result = EXIT_FAILURE;
#endif

        }
      while (!multi_settings.exit () && !result && (!automated_test || companion_test));

      GuiTestTrace::phase (result ? "scenario.failed" : "scenario.passed");
      // clean up lazily initialized resources
      jtty_release_fft_resources ();
      {
        int nfft {-1};
        int ndim {1};
        int isign {1};
        int iform {1};
        // free FFT plan resources
        four2a_ (nullptr, &nfft, &ndim, &isign, &iform, 0);
      }
      fftwf_forget_wisdom ();
      fftwf_cleanup ();

      if (automated_test)
        {
          decoderSession.detach ();
          GuiTestTrace::phase ("decoder.detached");
          if (ApplicationPaths::managed ())
            multi_settings.settings ()->setValue ("GuiTest/CompletedRun", env.value ("WSJT_TEST_ID"));
          auto const status = multi_settings.finalize ();
          if (status != MultiSettings::Finalization::Complete)
            {
              std::cerr << (status == MultiSettings::Finalization::SyncFailed
                            ? "Final settings sync failed" : "Exit backup failed") << std::endl;
              result = EXIT_FAILURE;
            }
        }
      if (!temp_dir.removeRecursively () && automated_test)
        {
          std::cerr << "Scratch cleanup failed" << std::endl;
          result = EXIT_FAILURE;
        }
      return result;
    }
  catch (std::exception const& e)
    {
      if (!automated_test)
        {
          MessageBox::critical_message (nullptr, "Fatal error", e.what ());
        }
      auto message = QString::fromLocal8Bit (e.what ());
      if (ApplicationPaths::managed ())
        message.replace (ApplicationPaths::profile, "<profile>").replace (QDir::homePath (), "<home>");
      std::cerr << "Error: " << message.toStdString () << '\n';
    }
  catch (...)
    {
      if (!automated_test)
        {
          MessageBox::critical_message (nullptr, "Unexpected fatal error");
        }
      std::cerr << "Unexpected fatal error\n";
      throw;			// hoping the runtime might tell us more about the exception
    }
  return -1;
}

int main (int argc, char *argv[])
{
  bool smoke {false};
  std::unique_ptr<QTemporaryDir> workspace;
  int result = run_application (argc, argv, smoke, workspace);
  GuiTestTrace::phase (result ? "application.failed" : "application.complete");
  if (GuiTestTrace::failed || (workspace && !workspace->remove ())) result = EXIT_FAILURE;
  if (smoke && !result)
    {
      std::cerr << "WSJT-X startup smoke: cleanup complete" << std::endl;
      std::cout << "WSJT-X startup smoke test passed" << std::endl;
    }
  return result;
}
