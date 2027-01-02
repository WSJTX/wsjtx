#include "wsjtx_config.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QSemaphore>
#include <atomic>
#include <boost/make_shared.hpp>
#include <boost/log/core.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/sinks/sync_frontend.hpp>
#include <boost/log/sinks/text_ostream_backend.hpp>
#include <boost/log/trivial.hpp>
#include <sstream>
#include "WSJTXLogging.hpp"
#include "OperatingFrequency.hpp"
#include "TciSimServer.hpp"
#include "TciSimScript.hpp"
#include "Transceiver/TCIStream.hpp"
#include <QThreadPool>
#include <QScrollBar>
#include <QSet>
#include <QStyleOptionButton>
#include <QTranslator>
#include <cstring>
#include <QUuid>
#include <functional>
#include <utility>
#include <hamlib/rig.h>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#if defined(WSJTX_HAVE_QT6_MULTIMEDIA_PRIVATE)
#include <QtMultimedia/private/qaudiodevice_p.h>
#include <memory>
#endif
#include "logbook/WorkedBefore.hpp"
#include "logbook/logbook.h"

// Exercise the private dialog and its auto-connected slots without exposing a test API.
#include "Configuration.cpp"
#include "FakeServiceBrowser.hpp"
#include "Transceiver/EmulateSplitTransceiver.hpp"
#include "Transceiver/PollingTransceiver.hpp"
#include "Transceiver/TransceiverBase.hpp"
#include "widgets/itoneAndicw.h"

int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () { return 0; }

class RadioTestApplication final : public QApplication
{
public:
  using QApplication::QApplication;
  std::atomic<QThread *> catThread {nullptr};
  std::atomic<bool> wrongThread {false};

  bool notify (QObject * receiver, QEvent * event) override
  {
    if (event->type () != QEvent::MetaCall || !qobject_cast<Transceiver *> (receiver))
      return QApplication::notify (receiver, event);
    catThread.store (QThread::currentThread ());
    if (receiver->thread () != QThread::currentThread ()) wrongThread.store (true);
    return QApplication::notify (receiver, event);
  }
};

static void simulateSplit (TciSimServer& server)
{
  QObject::connect (&server, &TciSimServer::text_received, &server,
    [&server, generation = 0, split = false] (QString const& raw, int client) mutable {
      if (client != server.connection_generation ()) return;
      if (client != generation)
        {
          generation = client;
          split = false;
        }
      for (auto const& command : raw.split (';', Qt::SkipEmptyParts))
        {
          if (command == "split_enable:true" || command == "split_enable:0,true") split = true;
          else if (command == "split_enable:false" || command == "split_enable:0,false") split = false;
          else if (command != "split_enable:0") continue;
          server.send_text (split ? "split_enable:0,true" : "split_enable:0,false");
        }
    });
}

struct FrequencySession final : QObject
{
  using Frequency = Radio::Frequency;
  static constexpr Frequency nominal = 144200000;
  TciSimServer server;
  OperatingFrequency frequency {nominal};
  RigFrequencyChangePolicy::Activity activity;
  OperatingFrequency::Context context {true, true, true, false, false, false, true};
  OperatingFrequency::Observation previous {};
  OperatingFrequency::Dispatch dispatch;
  QVector<RigFrequency::Result> results;
  QStringList failures;
  Frequency appliedRx = 14074000;
  Frequency appliedTx = 14075000;
  QString appliedMode {"digu"};
  Transceiver::MODE observedMode = Transceiver::UNK;
  bool holdMode = false;
  bool retireClientOnClose = false;
  Frequency withheldTarget = 0;
  QString withheld;
  bool wrongThread = false;

  explicit FrequencySession (Configuration& configuration)
  {
    dispatch = [&configuration] (RigFrequency::Request const& request) {
      return configuration.request_frequency (
        request, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection);
    };
    configuration.set_frequency_activity_provider ([this] { checkThread (); return activity; });
    connect (&configuration, &Configuration::frequency_result, this,
      [this, &configuration] (RigFrequency::Result const& result) {
        checkThread ();
        frequency.setConnectionGeneration (configuration.frequency_generation ());
        results.push_back (result);
        frequency.handleResult (result);
      });
    connect (&configuration, &Configuration::frequency_observation, this,
      [this, &configuration] (RigFrequency::Evidence const& evidence) {
        checkThread ();
        frequency.setConnectionGeneration (configuration.frequency_generation ());
        frequency.observe (evidence, context);
      });
    connect (&configuration, &Configuration::transceiver_update, this,
      [this, &configuration] (Transceiver::TransceiverState const& state) {
        checkThread ();
        frequency.setConnectionGeneration (configuration.frequency_generation (), state.online ());
        activity.rigPtt = state.ptt ();
        observedMode = state.mode ();
        activity.rigTune = state.tune ();
        context.transmitting = state.ptt ();
        OperatingFrequency::Observation current {
          state.online (), state.ptt (), state.split (), state.frequency (), state.tx_frequency ()};
        frequency.reconcile (previous, current, context, dispatch);
        previous = current;
      });
    connect (&configuration, &Configuration::transceiver_closing, this,
      [this] (bool) {
        checkThread ();
        frequency.disconnect ();
        // The single-client server may see a replacement before it processes the old socket's FIN.
        if (std::exchange (retireClientOnClose, false)) server.abort_client ();
      });
    connect (&configuration, &Configuration::frequency_failure, this,
      [this] (QString const& reason) { failures.push_back (reason); frequency.requireRecovery (); });
    connect (&configuration, &Configuration::transceiver_failure, this,
      [this] (QString const& reason) { failures.push_back (reason); });
    simulateSplit (server);
    connect (&server, &TciSimServer::client_arrived, this, [this] (int) {
      for (auto message : TciSimScript::greeting_messages (TciSimGreeting::Thetis))
        {
          if (message.startsWith ("vfo:0,0,")) message = QString {"vfo:0,0,%1"}.arg (appliedRx);
          else if (message.startsWith ("vfo:0,1,")) message = QString {"vfo:0,1,%1"}.arg (appliedTx);
          else if (message.startsWith ("modulation:0,")) message = QString {"modulation:0,%1"}.arg (appliedMode);
          server.send_text (message);
        }
    });
    connect (&server, &TciSimServer::text_received, this, [this] (QString const& raw, int) {
      for (auto message : raw.split (';', Qt::SkipEmptyParts))
        {
          auto const colon = message.indexOf (':');
          auto const verb = message.left (colon);
          auto const args = message.mid (colon + 1).split (',');
          if (verb == "vfo" && args.size () >= 2)
            {
              auto& applied = args.at (1) == "0" ? appliedRx : appliedTx;
              if (args.size () == 3)
                {
                  if (args.at (2).toULongLong () == withheldTarget)
                    { withheld = message; continue; }
                  applied = args.at (2).toULongLong ();
                }
              server.send_text (QString {"vfo:0,%1,%2"}.arg (args.at (1)).arg (applied));
            }
          else if (verb == "modulation")
            {
              if (holdMode && args.size () >= 2) continue;
              if (args.size () >= 2) appliedMode = args.at (1);
              server.send_text (QString {"modulation:0,%1"}.arg (appliedMode));
            }
          else if (verb == "trx" || verb == "rx_enable" || verb == "start" || verb == "stop")
            server.send_text (message);
        }
    });
  }

  void checkThread () { wrongThread |= QThread::currentThread () != thread (); }
  bool apply (RigFrequency::Path path)
  {
    return frequency.applyCorrection (path, activity, false, dispatch);
  }
  int modeWrites () const
  {
    int writes = 0;
    for (auto const& message : server.messages (TciSimServer::Direction::ClientToServer, "modulation"))
      if (message.args.size () >= 2) ++writes;
    return writes;
  }
  void selectMode (QString const& mode)
  {
    appliedMode = mode;
    server.send_text (QString {"modulation:0,%1"}.arg (mode));
    server.flush ();
  }
  void release ()
  {
    auto const message = withheld;
    auto const args = message.mid (message.indexOf (':') + 1).split (',');
    (args.at (1) == "0" ? appliedRx : appliedTx) = args.at (2).toULongLong ();
    withheld.clear ();
    withheldTarget = 0;
    server.send_text (message);
    server.flush ();
  }
};

class ControlledDownloadReply final : public QNetworkReply
{
public:
  ControlledDownloadReply (QNetworkAccessManager::Operation operation, QNetworkRequest const& request, QObject * parent)
    : QNetworkReply {parent}
  {
    setOperation (operation);
    setRequest (request);
    setUrl (request.url ());
    open (ReadOnly | Unbuffered);
  }

  void send (QByteArray const& bytes)
  {
    unread_ = bytes;
    Q_EMIT readyRead ();
  }

  void report_error (NetworkError code)
  {
    setError (code, "Download interrupted");
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    Q_EMIT errorOccurred (code);
#else
    Q_EMIT error (code);
#endif
  }

  void finish ()
  {
    setFinished (true);
    Q_EMIT finished ();
  }

  void abort () override
  {
    if (!isRunning ()) return;
    report_error (OperationCanceledError);
    finish ();
  }

  qint64 bytesAvailable () const override { return unread_.size () + QNetworkReply::bytesAvailable (); }

protected:
  qint64 readData (char * destination, qint64 limit) override
  {
    auto const count = std::min (limit, qint64 {unread_.size ()});
    if (!count) return -1;
    std::memcpy (destination, unread_.constData (), count);
    unread_.remove (0, static_cast<int> (count));
    return count;
  }

private:
  QByteArray unread_;
};

class ControlledDownloadNetwork final : public QNetworkAccessManager
{
public:
  QPointer<ControlledDownloadReply> reply;
  int requests {0};

protected:
  QNetworkReply * createRequest (Operation operation, QNetworkRequest const& request, QIODevice *) override
  {
    ++requests;
    reply = new ControlledDownloadReply {operation, request, this};
    return reply;
  }
};

class TestConfigurationRadio final : public QObject
{
  Q_OBJECT

  using RadioValidationError = Configuration::impl::RadioValidationError;

  QTemporaryDir directory_;
  QNetworkAccessManager network_;
  std::unique_ptr<QSettings> settings_;
  std::unique_ptr<Configuration> configuration_;
  QString serial_rig_;
  QString network_rig_;
  std::unique_ptr<FrequencySession> session_;
  QString const login_rig_ {"Network login fixture"};
  QString const other_login_rig_ {"Other network login fixture"};
  QString const radio_iq_rig_ {"Radio IQ fixture"};

  void selectNetworkLogin ()
  {
    ui ().rig_combo_box->setCurrentText (login_rig_);
    ui ().CAT_port_combo_box->setEditText ("localhost:50001");
    QMetaObject::invokeMethod (ui ().CAT_port_combo_box->lineEdit (), "editingFinished");
    ui ().PTT_CAT_radio_button->setChecked (true);
  }

  void prepareForSettingsAcceptance ()
  {
    // The injected capability record has no physical backend or connection.
    auto& d = dialog ();
    if (ui ().sound_input_combo_box->currentIndex () < 0)
      ui ().sound_input_combo_box->addItem ("Test input");
    if (ui ().sound_input_channel_combo_box->currentIndex () < 0)
      ui ().sound_input_channel_combo_box->addItem ("Mono");
    if (ui ().sound_output_combo_box->currentIndex () < 0)
      ui ().sound_output_combo_box->addItem ("Test output");
    if (d.dns_lookup_id_ > -1) QHostInfo::abortHostLookup (d.dns_lookup_id_);
    d.dns_lookup_id_ = -1;
  }

  void acceptWithoutOpeningRig ()
  {
    prepareForSettingsAcceptance ();
    auto& d = dialog ();
    d.opened_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = true;
    QSignalSpy starts {&d, &Configuration::impl::start_transceiver};
    d.accept ();
    QCOMPARE (d.result (), static_cast<int> (QDialog::Accepted));
    QCOMPARE (starts.count (), 0);
  }

  Configuration::impl& dialog () { return *configuration_->m_; }
  Ui::configuration_dialog& ui () { return *dialog ().ui_; }

  static inline FakeServiceBrowser * fake_browser_ {nullptr};

  static ServiceBrowser * makeFakeBrowser (QObject * parent)
  {
    fake_browser_ = new FakeServiceBrowser {parent};
    return fake_browser_;
  }

  static ServiceBrowser * makeNoBrowser (QObject *) { return nullptr; }

  void makeWithFakeBrowser (ServiceBrowser::Factory factory = &TestConfigurationRadio::makeFakeBrowser)
  {
    auto ports = [] {
      static auto const snapshot = QSerialPortInfo::availablePorts ();
      return snapshot;
    };
    configuration_.reset ();
    fake_browser_ = nullptr;
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (),
                                             nullptr, ports, nullptr, 48000, factory});
    auto& d = dialog ();
    if (d.dns_lookup_id_ > -1) QHostInfo::abortHostLookup (d.dns_lookup_id_);
    d.dns_lookup_id_ = -1;
  }

  QString netRigctlName ()
  {
    auto const& rigs = dialog ().transceiver_factory_.supported_transceivers ();
    for (auto it = rigs.cbegin (); it != rigs.cend (); ++it)
      {
        if (it->model_number_ == RIG_MODEL_NETRIGCTL) return it.key ();
      }
    return {};
  }

  // a choice by the operator, who can also choose the same rig again
  void chooseRig (QString const& rig)
  {
    auto * box = ui ().rig_combo_box;
    box->setCurrentText (rig);
    QCOMPARE (box->currentText (), rig);
    Q_EMIT box->activated (box->currentIndex ());
  }

  static ServiceRecord dummyDaemon (QString const& name, QString const& host, quint16 port)
  {
    ServiceRecord record;
    record.instance = name.toUtf8 ();
    record.type = "_rigctld._tcp";
    record.domain = "local.";
    record.interfaceIndex = 1;
    record.host = host.toUtf8 ();
    record.port = port;
    record.txt = {{"streams", "AUDIO_RX,AUDIO_TX"}};
    return record;
  }

  // one whose entry shows the name alone
  static ServiceRecord bareDaemon (QString const& name, QString const& host, quint16 port)
  {
    auto record = dummyDaemon (name, host, port);
    record.txt.clear ();
    return record;
  }

  QStringList catPortRows ()
  {
    QStringList rows;
    for (int i = 0; i < ui ().CAT_port_combo_box->count (); ++i)
      {
        rows << ui ().CAT_port_combo_box->itemText (i);
      }
    return rows;
  }

  // an empty address: the system gave none for the host
  static ServiceRecord dummyTciServer (QString const& name, QString const& host, quint16 port,
                                       QByteArray const& address = "192.168.1.50")
  {
    ServiceRecord record;
    record.instance = name.toUtf8 ();
    record.type = "_tci._tcp";
    record.domain = "local.";
    record.interfaceIndex = 1;
    record.host = host.toUtf8 ();
    record.port = port;
    record.address = address;
    return record;
  }

  void showWithTciRig (QString const& rig = "TCI Client RX1")
  {
    makeWithFakeBrowser ();
    dialog ().show ();
    chooseRig (rig);
  }

  // What the return key does in the box. The key itself would also press the
  // dialog's OK button, and that opens the rig.
  void finishEditing ()
  {
    auto * edit = ui ().CAT_port_combo_box->lineEdit ();
    Q_EMIT edit->returnPressed ();
    Q_EMIT edit->editingFinished ();
  }

  int rigctldEndpoints ()
  {
    int count {0};
    for (int i = 0; i < ui ().CAT_port_combo_box->count (); ++i)
      {
        if (ui ().CAT_port_combo_box->itemData (i, Qt::UserRole).isValid ()) ++count;
      }
    return count;
  }

  bool openFrequencySession (bool testCat = false)
  {
    auto& session = *session_;
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    ui ().CAT_port_combo_box->setEditText (QString {"127.0.0.1:%1"}.arg (session.server.port ()));
    ui ().PTT_CAT_radio_button->setChecked (true);
    ui ().split_rig_radio_button->setChecked (true);
    ui ().tci_audio_check_box->setChecked (false);
    ui ().CAT_poll_interval_spin_box->setValue (0);
    if (testCat)
      ui ().test_CAT_push_button->click ();
    else
      {
        dialog ().rig_params_ = dialog ().gather_rig_data ();
        dialog ().rig_is_dummy_ = false;
        if (!dialog ().open_rig ()) return false;
      }
    session.frequency.setConnectionGeneration (configuration_->frequency_generation ());
    return session.server.wait_for ([&] { return session.previous.online || !session.failures.isEmpty (); }, 7000)
      && session.previous.online && session.failures.isEmpty ();
  }

  bool stageFrequencyForReconnect (RigFrequency::Path path, bool queueResult, Radio::Frequency nominal = 0)
  {
    auto& s = *session_;
    QEventLoop command;
    auto established = std::make_shared<QSemaphore> ();
    auto dispatch = [&] (RigFrequency::Request const& request) {
      if (request.path != path || request.target != s.withheldTarget) return false;
      if (queueResult)
        {
          // Observe the worker directly so the matching result stays queued for Configuration.
          connect (dialog ().rig_instance_.data (), &Transceiver::frequency_result, &command,
            [request, established] (RigFrequency::Result const& result) {
              if (RigFrequency::same_operation (result.request, request)
                  && result.outcome == RigFrequency::Outcome::Established
                  && result.applied == request.target)
                established->release ();
            }, Qt::DirectConnection);
        }
      return nominal
        ? configuration_->request_frequency (request, RigFrequencyChangePolicy::ChangeKind::NominalQsy)
        : s.dispatch (request);
    };
    connect (&s.server, &TciSimServer::text_received, &command, [&] {
      if (!s.withheld.isEmpty ()) command.quit ();
    });
    auto const accepted = nominal ? s.frequency.requestNominal (nominal, dispatch)
                                  : s.frequency.applyCorrection (path, s.activity, false, dispatch);
    if (!accepted) return false;
    QTimer::singleShot (8000, &command, &QEventLoop::quit);
    command.exec ();
    if (s.withheld.isEmpty ()) return false;
    if (!queueResult) return true;
    s.release ();
    return established->tryAcquire (1, 8000);
  }

  bool openPttTestWithLatchedYield (bool testCat = false)
  {
    dialog ().data_mode_ = Configuration::data_mode_data;
    ui ().mode_data_radio_button->setChecked (true);
    dialog ().show ();
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    s.appliedMode = "cw";
    dialog ().radio_mode_policy_.configure (Transceiver::DIG_U);
    dialog ().radio_mode_policy_.prepare (dialog ().transceiver_command_number_);
    dialog ().handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed},
      dialog ().transceiver_command_number_);
    if (!s.server.listen () || !openFrequencySession (testCat)) return false;
    dialog ().have_rig_ = true;
    dialog ().rig_changed_ = false;
    return configuration_->radio_mode_yielded () && !configuration_->radio_mode_ready ()
      && s.observedMode == Transceiver::CW;
  }

  bool stageYieldedRadioWithoutTransport ()
  {
    auto& d = dialog ();
    d.data_mode_ = Configuration::data_mode_data;
    ui ().mode_data_radio_button->setChecked (true);
    d.show ();
    d.rig_params_ = d.opened_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = d.have_rig_ = true;
    d.rig_changed_ = d.rig_is_dummy_ = false;
    Transceiver::TransceiverState observed;
    observed.online (true);
    observed.frequency (14074000);
    observed.mode (Transceiver::CW);
    d.cached_rig_state_ = observed;
    d.send_transceiver (Transceiver::DIG_U);
    d.handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed}, d.transceiver_command_number_);
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    return configuration_->radio_mode_yielded () && ui ().test_PTT_push_button->isEnabled ();
  }

  void verifyRetryDelay (qint64 before, qint64 delay)
  {
    auto& d = dialog ();
    auto const after = d.recovery_now ();
    // The retry was scheduled between these samples, even if it is already due.
    QVERIFY (!d.recovery_.paused ());
    QVERIFY (d.recovery_.remaining (before) >= delay);
    QVERIFY (d.recovery_.remaining (after) <= delay);
  }

  using DialogAction = std::function<void (QDialog&)>;
  DialogAction on_show_;
  QStringList messages_;

  bool eventFilter (QObject * object, QEvent * event) override
  {
    if (event->type () != QEvent::Show) return false;
    auto shown = qobject_cast<QDialog *> (object);
    if (!shown || !shown->isModal ()) return false;
    if (auto box = qobject_cast<QMessageBox *> (shown))
      {
        QTimer::singleShot (0, box, [this, box] {
          messages_.append (box->text ());
          box->accept ();
        });
      }
    else if (on_show_)
      {
        // Run inside exec(), after the dialog has finished showing and laying out its controls.
        QTimer::singleShot (0, shown, [this, shown] {
          if (!shown->isVisible () || !on_show_) return;
          auto action = std::exchange (on_show_, {});
          action (*shown);
          if (shown->isVisible ())
            {
              QTest::qFail ("Modal dialog did not close", __FILE__, __LINE__);
              shown->done (QDialog::Rejected);
            }
        });
      }
    return false;
  }

  int execSettings (Configuration& configuration, std::function<void ()> const& action)
  {
    QScopedValueRollback<DialogAction> guard {on_show_, [&] (QDialog& shown) {
      QVERIFY (&shown == &*configuration.m_);
      action ();
    }};
    return configuration.exec ();
  }

  bool inspectHistoryDialog (DialogAction const& inspect, bool accept = false)
  {
    bool found {false};
    auto& d = dialog ();
    QScopedValueRollback<DialogAction> guard {on_show_, [&] (QDialog& nested) {
      QVERIFY (nested.parentWidget () == &d);
      QVERIFY (nested.findChild<QListWidget *> ("history_sources_list"));
      found = true;
      inspect (nested);
      nested.done (accept ? QDialog::Accepted : QDialog::Rejected);
    }};
    d.on_history_sources_push_button_clicked (false);
    return found;
  }

  bool writeHistoryFile (QString const& path, QByteArray const& contents)
  {
    QFile file {path};
    return file.open (QIODevice::WriteOnly) && file.write (contents) == contents.size ();
  }

  QByteArray historyFileContents (QString const& path)
  {
    QFile file {path};
    return file.open (QIODevice::ReadOnly) ? file.readAll () : QByteArray {};
  }

  bool createHistorySymlink (QString const& source, QString const& alias, bool directory)
  {
#ifdef Q_OS_WIN
    auto const target = QDir::toNativeSeparators (source).toStdWString ();
    auto const link = QDir::toNativeSeparators (alias).toStdWString ();
    DWORD const flags = directory ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
    constexpr DWORD allow_unprivileged_create {0x2};
    return CreateSymbolicLinkW (link.c_str (), target.c_str (), flags | allow_unprivileged_create)
      || CreateSymbolicLinkW (link.c_str (), target.c_str (), flags);
#else
    Q_UNUSED (directory);
    return QFile::link (source, alias);
#endif
  }

  bool prepareHistoryDirectory (QTemporaryDir const& directory)
  {
    dialog ().writeable_data_dir_ = QDir {directory.path ()};
    dialog ().data_dir_ = QDir {directory.path ()};
    dialog ().history_settings_.load (*settings_, {QDir {directory.path ()}, QDir {directory.path ()}});
    return directory.isValid () && writeHistoryFile (directory.filePath ("cty.dat"),
      "United States: 05: 08: NA: 37.0: 95.0: 5.0: K:\n K,W,N;\n"
      "Germany: 14: 28: EU: 51.0: -10.0: -1.0: DL:\n DL;\n");
  }

  void setCommittedHistory (QStringList files, HistoryFolders folders = {})
  {
    auto next = dialog ().history_settings_.settings ();
    next.supplemental_history_files = std::move (files);
    next.supplemental_history_folders = std::move (folders);
    QSignalBlocker const block {&dialog ().history_settings_};
    dialog ().history_settings_.commit (std::move (next));
  }

private slots:
  void hamlibUpdaterRequiresCompatibleLibrary ()
  {
#if HAVE_HAMLIB_STREAM_API || !defined(Q_OS_WIN)
    QVERIFY (!configuration_->hamlib_updates_supported ());
#else
    auto const expected = GetModuleHandleW (L"libhamlib-4.dll") != nullptr;
    QCOMPARE (configuration_->hamlib_updates_supported (), expected);
#endif
#ifdef Q_OS_WIN
    auto const supported = configuration_->hamlib_updates_supported ();
    QCOMPARE (ui ().hamlib_download_button->isEnabled (), supported);
    QCOMPARE (ui ().revert_update_button->isEnabled (), supported);
    if (!supported)
      {
        QVERIFY (!ui ().hamlib_download_button->toolTip ().isEmpty ());
        QCOMPARE (ui ().hamlib_download_button->accessibleDescription (),
                  ui ().hamlib_download_button->toolTip ());
        auto const settings_before = settings_->allKeys ();
        dialog ().on_hamlib_download_button_clicked (false);
        dialog ().on_revert_update_button_clicked (false);
        QCOMPARE (settings_->allKeys (), settings_before);
      }
#endif
  }
  void initTestCase ()
  {
    register_types ();
    qRegisterMetaType<Configuration::RecoveryStatus> ("RecoveryStatus");
    qApp->installEventFilter (this);
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setApplicationName ("test_configuration_radio");
    QVERIFY (directory_.isValid ());
  }

  void init ()
  {
    auto& app = *static_cast<RadioTestApplication *> (qApp);
    messages_.clear ();
    app.catThread.store (nullptr);
    app.wrongThread.store (false);
    settings_.reset (new QSettings {directory_.filePath ("settings.ini"), QSettings::IniFormat});
    settings_->clear ();
    auto ports = [] {
      static auto const snapshot = QSerialPortInfo::availablePorts ();
      return snapshot;
    };
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (),
                                             nullptr, ports});
    auto& d = dialog ();
    auto& rigs = const_cast<TransceiverFactory::Transceivers&> (d.transceiver_factory_.supported_transceivers ());
    using Caps = TransceiverFactory::Capabilities;
    for (auto it = rigs.cbegin (); it != rigs.cend (); ++it)
      {
        if (it->port_type_ == Caps::serial) serial_rig_ = it.key ();
        if (it->port_type_ == Caps::network) network_rig_ = it.key ();
      }
    QVERIFY (!serial_rig_.isEmpty ());
    QVERIFY (!network_rig_.isEmpty ());
    // OmniRig's Windows COM transport is unavailable here; use its registered capabilities.
    if (!rigs.contains ("OmniRig Rig 1"))
      {
        rigs.insert ("OmniRig Rig 1", Caps {99904, Caps::none, true, false, true, true});
        ui ().rig_combo_box->addItem ("OmniRig Rig 1", 99904);
      }
    rigs.insert (login_rig_, Caps {99905, Caps::network, true, false, false, false, true, true, true});
    rigs.insert (other_login_rig_, Caps {99906, Caps::network, true, false, false, false, true});
    rigs.insert ("Network without login fixture", Caps {99907, Caps::network, true});
    rigs.insert ("Receive audio fixture", Caps {99908, Caps::network, true, false, false, false, false, true});
    ui ().rig_combo_box->addItem (login_rig_, 99905);
    ui ().rig_combo_box->addItem (other_login_rig_, 99906);
    ui ().rig_combo_box->addItem ("Network without login fixture", 99907);
    ui ().rig_combo_box->addItem ("Receive audio fixture", 99908);
    // Only a build with radio IQ streaming offers the choice, so only it gets the fixture.
    if (HamlibIqReceiver::supported ())
      {
        rigs.insert (radio_iq_rig_, Caps {99909, Caps::network, true, false, false, false, false, true, true, true});
        ui ().rig_combo_box->addItem (radio_iq_rig_, 99909);
      }
    d.rig_params_.rig_name = serial_rig_;
    d.rig_params_.serial_port = "/dev/test-cat";
    d.rig_params_.network_port = "localhost:4532";
    d.rig_params_.ptt_port = "/dev/test-cat";
    d.rig_params_.ptt_type = TransceiverFactory::PTT_method_DTR;
    d.rig_params_.handshake = TransceiverFactory::handshake_none;
    d.initialize_models ();
    // Audio availability is independent of these radio validation cases.
    if (ui ().sound_input_combo_box->currentIndex () < 0)
      ui ().sound_input_combo_box->addItem ("Test input");
    if (ui ().sound_input_channel_combo_box->currentIndex () < 0)
      ui ().sound_input_channel_combo_box->addItem ("Mono");
    if (ui ().sound_output_combo_box->currentIndex () < 0)
      ui ().sound_output_combo_box->addItem ("Test output");
    if (d.dns_lookup_id_ > -1) QHostInfo::abortHostLookup (d.dns_lookup_id_);
    d.dns_lookup_id_ = -1;
  }

  void cleanup ()
  {
    bool disconnected = true;
    if (session_)
      {
        configuration_->transceiver_offline ();
        disconnected = session_->server.wait_for ([&] { return session_->server.client_disconnected (); }, 3000);
      }
    configuration_.reset ();
    session_.reset ();
    settings_.reset ();
    QVERIFY (disconnected);
    QVERIFY2 (messages_.isEmpty (), qPrintable (messages_.join ("\n")));
  }

  void acceptingUnrelatedSettingsPreservesRigConnection_data ()
  {
    QTest::addColumn<bool> ("online");
    QTest::newRow ("offline") << false;
    QTest::newRow ("online") << true;
  }

  void acceptingUnrelatedSettingsPreservesRigConnection ()
  {
    QFETCH (bool, online);
    auto& d = dialog ();
    d.rig_params_.rig_name = TransceiverFactory::basic_transceiver_name_;
    d.rig_params_.ptt_type = TransceiverFactory::PTT_method_VOX;
    d.rig_params_.poll_interval = 0;
    d.initialize_models ();
    QCOMPARE (d.gather_rig_data ().poll_interval, 1);
    if (online)
      {
        QVERIFY (configuration_->transceiver_online ());
        QTRY_VERIFY_WITH_TIMEOUT (d.cached_rig_state_.online (), 8000);
      }
    auto const generation = configuration_->frequency_generation ();
    auto const previous = configuration_->best_sp_new_dxcc ();
    auto const result = execSettings (*configuration_, [&] {
      ui ().best_sp_new_dxcc_check_box->setChecked (!previous);
      d.accept ();
    });
    QCOMPARE (result, int (QDialog::Accepted));
    QCOMPARE (configuration_->best_sp_new_dxcc (), !previous);
    QCOMPARE (configuration_->is_transceiver_online (), online);
    QCOMPARE (configuration_->frequency_generation (), generation);

    // The main window requests an online rig after Settings OK.
    QVERIFY (configuration_->transceiver_online ());
    QTRY_VERIFY_WITH_TIMEOUT (d.cached_rig_state_.online (), 8000);
    if (online) QCOMPARE (configuration_->frequency_generation (), generation);
    else QVERIFY (configuration_->frequency_generation () != generation);
  }

  void acceptingDefaultPortsKeepsSerialRigOffline ()
  {
    auto& d = dialog ();
    d.rig_params_.poll_interval = 1;
    d.rig_params_.serial_port.clear ();
    d.rig_params_.ptt_port.clear ();
    ui ().PTT_port_combo_box->insertItem (0, "/dev/test-default-ptt");
    d.initialize_models ();
    auto expected = d.rig_params_;
    expected.serial_port = ui ().CAT_port_combo_box->itemText (0);
    expected.ptt_port = "/dev/test-default-ptt";
    QVERIFY (!expected.serial_port.isEmpty ());
    QVERIFY (d.gather_rig_data () == expected);
    QVERIFY (!d.rig_active_);
    auto const generation = configuration_->frequency_generation ();
    d.accept ();
    QCOMPARE (d.result (), int (QDialog::Accepted));
    QCOMPARE (configuration_->frequency_generation (), generation);
    QVERIFY (!d.rig_active_);
  }

  void testCatReopensUnchangedConnection ()
  {
    auto& d = dialog ();
    auto& rigs = const_cast<TransceiverFactory::Transceivers&> (d.transceiver_factory_.supported_transceivers ());
    auto const dummy = rigs.value (TransceiverFactory::basic_transceiver_name_);
    auto const name = QStringLiteral ("Test CAT dummy");
    rigs.insert (name, dummy);
    ui ().rig_combo_box->addItem (name, dummy.model_number_);
    ui ().rig_combo_box->setCurrentText (name);
    ui ().PTT_VOX_radio_button->setChecked (true);
    QVERIFY (configuration_->transceiver_online ());
    QTRY_VERIFY_WITH_TIMEOUT (d.cached_rig_state_.online (), 8000);
    auto const generation = configuration_->frequency_generation ();
    ui ().test_CAT_push_button->click ();
    QVERIFY (configuration_->frequency_generation () != generation);
    QTRY_VERIFY_WITH_TIMEOUT (d.cached_rig_state_.online (), 8000);
  }

  void testCatRestoresOriginalConnection_data ()
  {
    QTest::addColumn<bool> ("cancel");
    QTest::addColumn<bool> ("duringTeardown");
    QTest::newRow ("cancel while testing alternate") << true << false;
    QTest::newRow ("select original and accept") << false << false;
    QTest::newRow ("cancel before alternate opens") << true << true;
    QTest::newRow ("accept original before alternate opens") << false << true;
  }

  void testCatRestoresOriginalConnection ()
  {
    QFETCH (bool, cancel);
    QFETCH (bool, duringTeardown);
    session_.reset (new FrequencySession {*configuration_});
    auto& original = session_->server;
    QVERIFY (original.listen ());
    QVERIFY (openFrequencySession ());
    auto const originalPort = ui ().CAT_port_combo_box->currentText ();
    TciSimServer alternate;
    simulateSplit (alternate);
    QVERIFY (alternate.listen ());
    connect (&alternate, &TciSimServer::client_arrived, &alternate, [&] (int) {
      for (auto const& message : TciSimScript::greeting_messages (TciSimGreeting::Thetis))
        alternate.send_text (message);
    });
    auto& d = dialog ();
    QVERIFY (configuration_->split_mode ());
    bool alternateSplit = true;
    bool tested = false;
    session_->retireClientOnClose = duringTeardown;
    auto const result = execSettings (*configuration_, [&] {
      ui ().split_none_radio_button->setChecked (true);
      ui ().CAT_port_combo_box->setEditText (QString {"127.0.0.1:%1"}.arg (alternate.port ()));
      ui ().test_CAT_push_button->click ();
      tested = duringTeardown ? d.rig_teardown_pending_ && d.pending_rig_open_ : alternate.wait_for ([&] {
        return alternate.client_connected () && original.client_disconnected () && d.cached_rig_state_.online ();
      }, 8000);
      alternateSplit = configuration_->split_mode ();
      if (cancel || !tested) d.reject ();
      else
        {
          ui ().split_rig_radio_button->setChecked (true);
          ui ().CAT_port_combo_box->setEditText (originalPort);
          d.accept ();
        }
    });
    QVERIFY (tested);
    if (!duringTeardown) QVERIFY (!alternateSplit);
    QCOMPARE (result, int (cancel ? QDialog::Rejected : QDialog::Accepted));
    QCOMPARE (ui ().CAT_port_combo_box->currentText (), originalPort);
    QVERIFY (configuration_->split_mode ());
    QVERIFY (original.wait_for ([&] {
      return original.connection_count () == 2 && original.client_connected ()
        && (duringTeardown ? !alternate.connection_count () : alternate.client_disconnected ())
        && d.cached_rig_state_.online ();
    }, 8000));
  }

  void acceptingChangedRigOpensSelectedRig ()
  {
    auto& d = dialog ();
    QVERIFY (!configuration_->is_transceiver_online ());
    ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
    ui ().PTT_VOX_radio_button->setChecked (true);
    d.accept ();
    QCOMPARE (d.result (), int (QDialog::Accepted));
    QTRY_VERIFY_WITH_TIMEOUT (d.cached_rig_state_.online (), 8000);
    QVERIFY (configuration_->is_dummy_rig ());
    QCOMPARE (settings_->value ("Configuration/Rig").toString (), QString {"None"});
  }

  void missingAudioDeviceRemainsUnavailableAfterRefresh ()
  {
    auto& d = dialog ();
    d.tci_audio_ = false;
    d.is_tci_ = false;
    QString const missing = "wsjtx-missing-" + QUuid::createUuid ().toString (QUuid::WithoutBraces);
    for (auto direction : {AudioDirection::Input, AudioDirection::Output})
      for (bool sorted : {false, true})
        {
          QComboBox& devices = direction == AudioDirection::Output
            ? *ui ().sound_output_combo_box : *ui ().sound_input_combo_box;
          devices.clear ();
          auto device = d.find_audio_device (direction, &devices, missing);
          QVERIFY (device.isNull ());
          QVERIFY (devices.currentText ().startsWith (missing));
          auto const placeholder = devices.currentText ();
          d.sortAlphabetically_ = sorted;
          d.load_audio_devices (direction, &devices, &device);
          QCOMPARE (devices.currentText (), placeholder);
          QVERIFY (devices.currentData ().value<Configuration::impl::audio_info_type> ().first.isNull ());
          if (direction == AudioDirection::Output)
            QCOMPARE (d.current_tx_output ().settings_name, missing);
        }
  }

#if defined(WSJTX_HAVE_QT6_MULTIMEDIA_PRIVATE)
  static AudioDeviceInfo makeSyntheticOutputDevice (QByteArray const& id,
                                                    QString const& description,
                                                    int preferredChannels,
                                                    int minChannels,
                                                    int maxChannels)
  {
    QAudioDevicePrivate::AudioDeviceFormat caps;
    caps.minimumSampleRate = 8000;
    caps.maximumSampleRate = 192000;
    caps.minimumChannelCount = minChannels;
    caps.maximumChannelCount = maxChannels;
    caps.supportedSampleFormats = qAllSupportedSampleFormats ();
    caps.preferredFormat.setChannelConfig (preferredChannels == 1
                                           ? QAudioFormat::ChannelConfigMono
                                           : QAudioFormat::ChannelConfigStereo);
    caps.preferredFormat.setSampleFormat (QAudioFormat::Float);
    caps.preferredFormat.setSampleRate (44100);
    return QAudioDevicePrivate::createQAudioDevice (
      std::make_unique<QAudioDevicePrivate> (id, QAudioDevice::Output, description, false, caps));
  }

  static QList<QVariant> variantChannelCounts (AudioDeviceInfo const& device)
  {
    QList<QVariant> counts;
    for (int count : AudioOutputFormat::supportedChannelCounts (device, 48000)) counts << count;
    return counts;
  }

  static void setSyntheticOutputList (QComboBox * devices,
                                      QList<QPair<AudioDeviceInfo, QList<QVariant>>> const& entries,
                                      int currentIndex)
  {
    QSignalBlocker block {devices};
    devices->clear ();
    for (auto const& entry : entries)
      devices->addItem (entry.first.description (),
                        QVariant::fromValue (Configuration::impl::audio_info_type {entry.first, entry.second}));
    devices->setCurrentIndex (currentIndex);
  }

  void unsupportedOutputChannelIsRejectedWithoutRewriting_data ()
  {
    QTest::addColumn<QString> ("channelName");
    QTest::addColumn<int> ("preferredChannels");
    for (int preferred : {1, 2})
      for (auto const * name : {"Left", "Right", "Both"})
        QTest::newRow (qPrintable (QStringLiteral ("%1-pref%2").arg (name).arg (preferred)))
          << QString::fromLatin1 (name) << preferred;
  }

  void unsupportedOutputChannelIsRejectedWithoutRewriting ()
  {
    QFETCH (QString, channelName);
    QFETCH (int, preferredChannels);
    auto const saved = AudioDevice::fromString (channelName);
    auto const monoDevice = makeSyntheticOutputDevice ("synthetic-mono", "Synthetic Mono Output",
                                                       preferredChannels, 1, 1);
    auto const stereoDevice = makeSyntheticOutputDevice ("synthetic-stereo", "Synthetic Stereo Output",
                                                         preferredChannels, 1, 2);
    auto const monoCounts = variantChannelCounts (monoDevice);
    auto const stereoCounts = variantChannelCounts (stereoDevice);
    QCOMPARE (monoCounts, (QList<QVariant> {1}));
    QCOMPARE (stereoCounts, (QList<QVariant> {1, 2}));

    auto& d = dialog ();
    d.is_tci_ = false;
    d.tci_audio_ = false;
    d.rig_params_.hamlib_audio_tx = false;
    ui ().hamlib_audio_tx_check_box->setChecked (false);
    ui ().tci_audio_check_box->setChecked (false);
    ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
    ui ().configuration_tabs->setCurrentWidget (ui ().audio_tab);

    auto * devices = ui ().sound_output_combo_box;
    auto * channels = ui ().sound_output_channel_combo_box;
    auto * warning = ui ().sound_output_channel_warning_label;

    setSyntheticOutputList (devices, {{monoDevice, monoCounts}, {stereoDevice, stereoCounts}}, 0);
    d.next_audio_output_device_ = monoDevice;
    d.audio_output_device_ = monoDevice;
    d.next_audio_output_channel_ = saved;
    d.audio_output_channel_ = saved;
    d.committed_tx_output_ = d.current_tx_output ();
    d.restore_output_audio_channel (saved);
    d.write_settings ();

    // Unsupported choice remains selected and explicitly flagged instead of rewritten to Mono.
    QVERIFY (channels->model ()->flags (channels->model ()->index (AudioDevice::Mono, 0)).testFlag (Qt::ItemIsEnabled));
    QVERIFY (!channels->model ()->flags (channels->model ()->index (int (saved), 0)).testFlag (Qt::ItemIsEnabled));
    QCOMPARE (channels->currentIndex (), int (saved));
    QVERIFY (!warning->isHidden ());
    QVERIFY (warning->text ().contains (channelName));
    QVERIFY (warning->text ().contains (monoDevice.description ()));
    QVERIFY (channels->toolTip ().contains (channelName));
    QVERIFY (channels->accessibleDescription ().contains (channelName));
    QVERIFY (!d.output_channel_issue (0, saved).isEmpty ());

    // Reject accepting the incompatible route on the Audio tab.
    messages_.clear ();
    QTimer::singleShot (0, &d, [&] {
      if (auto * box = d.findChild<QMessageBox *> ()) box->reject ();
    });
    QVERIFY (!d.validate ());
    QCOMPARE (messages_, (QStringList {QStringLiteral ("Unsupported audio output channel")}));
    messages_.clear ();
    QCOMPARE (channels->currentIndex (), int (saved));
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel").toString (), channelName);

    // Unrelated edits on another tab are not blocked, and the saved route is preserved.
    ui ().configuration_tabs->setCurrentWidget (ui ().general_tab);
    QVERIFY (d.validate ());
    QCOMPARE (configuration_->audio_output_channel (), saved);
    QVERIFY (!d.output_channel_issue (0, saved).isEmpty ());
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel").toString (), channelName);

    // Cancel restores the saved channel even when the device itself did not change.
    channels->setCurrentIndex (AudioDevice::Mono);
    QVERIFY (warning->isHidden ());
    d.reject ();
    QCOMPARE (channels->currentIndex (), int (saved));
    QCOMPARE (configuration_->audio_output_channel (), saved);
    QVERIFY (!warning->isHidden ());
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel").toString (), channelName);

    // Switching from a valid stereo device to a mono-only device is blocked from any tab.
    devices->setCurrentIndex (1);
    d.audio_output_device_ = stereoDevice;
    d.next_audio_output_device_ = stereoDevice;
    d.committed_tx_output_ = d.current_tx_output ();
    QVERIFY (warning->isHidden ());
    QVERIFY (d.output_channel_issue (1, saved).isEmpty ());
    QVERIFY (channels->model ()->flags (channels->model ()->index (int (saved), 0)).testFlag (Qt::ItemIsEnabled));
    ui ().configuration_tabs->setCurrentWidget (ui ().general_tab);
    devices->setCurrentIndex (0);
    QVERIFY (!warning->isHidden ());
    QCOMPARE (channels->currentIndex (), int (saved));
    messages_.clear ();
    QTimer::singleShot (0, &d, [&] {
      if (auto * box = d.findChild<QMessageBox *> ()) box->reject ();
    });
    QVERIFY (!d.validate ());
    QCOMPARE (messages_, (QStringList {QStringLiteral ("Unsupported audio output channel")}));
    messages_.clear ();
    QCOMPARE (ui ().configuration_tabs->currentWidget (), ui ().audio_tab);

    // Explicit operator selection of Mono clears the warning and allows acceptance.
    channels->setCurrentIndex (AudioDevice::Mono);
    QVERIFY (warning->isHidden ());
    QVERIFY (d.validate ());
    d.next_audio_output_device_ = monoDevice;
    d.next_audio_output_channel_ = AudioDevice::Mono;
    d.audio_output_device_ = monoDevice;
    d.audio_output_channel_ = AudioDevice::Mono;
    d.write_settings ();
    QVERIFY (d.output_channel_issue (0, AudioDevice::Mono).isEmpty ());
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel").toString (), QString {"Mono"});

    // Switching back to the stereo device restores stereo capability cleanly.
    devices->setCurrentIndex (1);
    QVERIFY (channels->model ()->flags (channels->model ()->index (int (saved), 0)).testFlag (Qt::ItemIsEnabled));
    QVERIFY (warning->isHidden ());
    QVERIFY (d.validate ());
  }

  void outputChannelValidationPreservesMissingIncompleteAndNetworkRoutes ()
  {
    auto const stereoDevice = makeSyntheticOutputDevice ("synthetic-stereo-only", "Synthetic Stereo Only",
                                                         2, 2, 2);
    auto const monoDevice = makeSyntheticOutputDevice ("synthetic-mono-net", "Synthetic Mono Net",
                                                       1, 1, 1);
    auto const stereoOnlyCounts = variantChannelCounts (stereoDevice);
    auto const monoCounts = variantChannelCounts (monoDevice);
    QCOMPARE (stereoOnlyCounts, (QList<QVariant> {2}));
    QCOMPARE (monoCounts, (QList<QVariant> {1}));

    auto& d = dialog ();
    auto * devices = ui ().sound_output_combo_box;
    auto * channels = ui ().sound_output_channel_combo_box;
    auto * warning = ui ().sound_output_channel_warning_label;

    d.is_tci_ = false;
    d.tci_audio_ = false;
    d.rig_params_.hamlib_audio_tx = false;
    ui ().hamlib_audio_tx_check_box->setChecked (false);
    ui ().tci_audio_check_box->setChecked (false);
    ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
    ui ().configuration_tabs->setCurrentWidget (ui ().audio_tab);

    // Stereo-only device rejects saved Mono with actionable guidance.
    setSyntheticOutputList (devices, {{stereoDevice, stereoOnlyCounts}}, 0);
    d.audio_output_device_ = stereoDevice;
    d.next_audio_output_device_ = stereoDevice;
    d.audio_output_channel_ = AudioDevice::Mono;
    d.next_audio_output_channel_ = AudioDevice::Mono;
    d.committed_tx_output_ = d.current_tx_output ();
    d.restore_output_audio_channel (AudioDevice::Mono);
    QVERIFY (!warning->isHidden ());
    QVERIFY (warning->text ().contains ("Mono"));
    QVERIFY (!d.output_channel_issue (0, AudioDevice::Mono).isEmpty ());
    messages_.clear ();
    QTimer::singleShot (0, &d, [&] {
      if (auto * box = d.findChild<QMessageBox *> ()) box->reject ();
    });
    QVERIFY (!d.validate ());
    QCOMPARE (messages_, (QStringList {QStringLiteral ("Unsupported audio output channel")}));
    messages_.clear ();

    // Missing device (null AudioDeviceInfo) preserves saved Both with no false channel error.
    {
      QSignalBlocker block {devices};
      devices->clear ();
      devices->addItem ("Missing Output (Not found)",
                        QVariant::fromValue (Configuration::impl::audio_info_type {}));
      devices->setCurrentIndex (0);
    }
    d.audio_output_device_ = {};
    d.next_audio_output_device_ = {};
    d.audio_output_channel_ = AudioDevice::Both;
    d.next_audio_output_channel_ = AudioDevice::Both;
    d.restore_output_audio_channel (AudioDevice::Both);
    QVERIFY (warning->isHidden ());
    QCOMPARE (channels->currentIndex (), int (AudioDevice::Both));
    QVERIFY (d.output_channel_issue (0, AudioDevice::Both).isEmpty ());
    QVERIFY (d.validate ());

    // Present device with empty capability list is treated as incomplete, not a mismatch.
    setSyntheticOutputList (devices, {{monoDevice, {}}}, 0);
    d.audio_output_device_ = monoDevice;
    d.next_audio_output_device_ = monoDevice;
    d.restore_output_audio_channel (AudioDevice::Both);
    QVERIFY (warning->isHidden ());
    QCOMPARE (channels->currentIndex (), int (AudioDevice::Both));
    QVERIFY (d.output_channel_issue (0, AudioDevice::Both).isEmpty ());
    QVERIFY (d.validate ());

    // Negative channel index on a device with known capabilities is rejected.
    setSyntheticOutputList (devices, {{monoDevice, monoCounts}}, 0);
    d.audio_output_device_ = monoDevice;
    d.next_audio_output_device_ = monoDevice;
    d.audio_output_channel_ = AudioDevice::Both;
    d.next_audio_output_channel_ = AudioDevice::Both;
    d.restore_output_audio_channel (AudioDevice::Both);
    channels->setCurrentIndex (-1);
    messages_.clear ();
    QTimer::singleShot (0, &d, [&] {
      if (auto * box = d.findChild<QMessageBox *> ()) box->reject ();
    });
    QVERIFY (!d.validate ());
    QCOMPARE (messages_, (QStringList {QStringLiteral ("Unsupported audio output channel")}));
    messages_.clear ();

    // TCI audio bypasses local output channel validation.
    d.restore_output_audio_channel (AudioDevice::Both);
    QVERIFY (!warning->isHidden ());
    ui ().rig_combo_box->setCurrentText (QStringLiteral ("TCI Client RX1"));
    ui ().PTT_CAT_radio_button->setChecked (true);
    d.tci_audio_ = true;
    ui ().tci_audio_check_box->setChecked (true);
    QVERIFY (d.is_tci_);
    QVERIFY (warning->isHidden ());
    QVERIFY (d.output_channel_issue (0, AudioDevice::Both).isEmpty ());
    QVERIFY (d.validate ());

    // Switching back from TCI audio to a mono-only local output with Both re-activates validation.
    d.committed_tx_output_ = {Configuration::impl::TxOutputKind::Tci, {}, {}};
    d.tci_audio_ = false;
    ui ().tci_audio_check_box->setChecked (false);
    setSyntheticOutputList (devices, {{monoDevice, monoCounts}}, 0);
    d.restore_output_audio_channel (AudioDevice::Both);
    QVERIFY (!warning->isHidden ());
    messages_.clear ();
    QTimer::singleShot (0, &d, [&] {
      if (auto * box = d.findChild<QMessageBox *> ()) box->reject ();
    });
    QVERIFY (!d.validate ());
    QCOMPARE (messages_, (QStringList {QStringLiteral ("Unsupported audio output channel")}));
    messages_.clear ();

    // Hamlib TX bypasses local output channel validation and exposes no local issue.
    d.rig_params_.hamlib_audio_tx = true;
    QCOMPARE (d.audio_output_channel_, AudioDevice::Both);
#if HAVE_HAMLIB_STREAM_API
    selectNetworkLogin ();
    ui ().hamlib_audio_tx_check_box->setChecked (true);
    QVERIFY (warning->isHidden ());
    QVERIFY (d.output_channel_issue (0, AudioDevice::Both).isEmpty ());
    QVERIFY (d.validate ());
#endif
  }

  void unknownOutputCapabilitiesSurviveDropdownRefreshAndAccept_data ()
  {
    QTest::addColumn<bool> ("sorted");
    QTest::newRow ("unsorted") << false;
    QTest::newRow ("sorted") << true;
  }

  void unknownOutputCapabilitiesSurviveDropdownRefreshAndAccept ()
  {
    QFETCH (bool, sorted);
    auto const unknownSelected = makeSyntheticOutputDevice ("synthetic-unknown-selected",
                                                            "Synthetic Unknown Output", 2, 0, 0);
    auto const unknownOther = makeSyntheticOutputDevice ("synthetic-unknown-other",
                                                         "Synthetic Unselected Unknown", 2, 0, 0);
    auto const stereoDevice = makeSyntheticOutputDevice ("synthetic-stereo-known",
                                                         "Synthetic Stereo Output", 2, 1, 2);
    QVERIFY (AudioOutputFormat::supportedChannelCounts (unknownSelected, 48000).isEmpty ());

    auto& d = dialog ();
    d.is_tci_ = false;
    d.tci_audio_ = false;
    d.rig_params_.hamlib_audio_tx = false;
    d.sortAlphabetically_ = sorted;
    ui ().hamlib_audio_tx_check_box->setChecked (false);
    ui ().tci_audio_check_box->setChecked (false);
    ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
    ui ().PTT_VOX_radio_button->setChecked (true);
    ui ().configuration_tabs->setCurrentWidget (ui ().audio_tab);

    auto * devices = ui ().sound_output_combo_box;
    auto * channels = ui ().sound_output_channel_combo_box;
    auto * warning = ui ().sound_output_channel_warning_label;

    setSyntheticOutputList (devices, {{unknownSelected, {}}}, 0);
    d.audio_output_device_ = unknownSelected;
    d.next_audio_output_device_ = unknownSelected;
    d.audio_output_channel_ = AudioDevice::Both;
    d.next_audio_output_channel_ = AudioDevice::Both;
    d.committed_tx_output_ = d.current_tx_output ();
    d.restore_output_audio_channel (AudioDevice::Both);

    {
      QSignalBlocker block {devices};
      d.populate_audio_devices (AudioDirection::Output, devices, &d.next_audio_output_device_,
                                {stereoDevice, unknownSelected, unknownOther});
    }
    d.restore_output_audio_channel (d.next_audio_output_channel_);

    QCOMPARE (devices->count (), sorted ? 2 : 3);
    QCOMPARE (devices->currentText (), unknownSelected.description ());
    auto const currentInfo = devices->currentData ().value<Configuration::impl::audio_info_type> ();
    QCOMPARE (currentInfo.first, unknownSelected);
    QVERIFY (currentInfo.second.isEmpty ());
    QCOMPARE (channels->currentIndex (), int (AudioDevice::Both));
    QVERIFY (warning->isHidden ());
    QVERIFY (d.output_channel_issue (devices->currentIndex (), AudioDevice::Both).isEmpty ());

    d.accept ();
    QCOMPARE (d.result (), int (QDialog::Accepted));
    QCOMPARE (d.audio_output_device_, unknownSelected);
    QCOMPARE (configuration_->audio_output_channel (), AudioDevice::Both);
    d.write_settings ();
    QCOMPARE (settings_->value ("Configuration/SoundOutName").toString (),
              audio_device_settings_name (unknownSelected));
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel").toString (), QString {"Both"});
  }
#endif

  void pulseAudioNamesRoundTripThroughConfiguration ()
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0) && defined(Q_OS_LINUX)
    auto& d = dialog ();
    d.tci_audio_ = false;
    d.is_tci_ = false;
    d.hideCARD_ = false;
    bool checked {false};
    for (auto direction : {AudioDirection::Input, AudioDirection::Output})
      {
        auto const devices = available_audio_devices (direction);
        auto candidate = std::find_if (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& device) {
          auto const label = device.description ();
          return !audio_channel_counts (device, 48000).isEmpty ()
            && QString::fromUtf8 (device.id ()) != label
            && std::count_if (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& other) {
              return other.description () == label;
            }) == 1
            && std::none_of (devices.cbegin (), devices.cend (), [&] (AudioDeviceInfo const& other) {
              return QString::fromUtf8 (other.id ()) == label;
            });
        });
        if (candidate == devices.cend ()) continue;
        checked = true;
        auto const name = QString::fromUtf8 (candidate->id ());
        QList<AudioDeviceInfo> const duplicates {*candidate, *candidate};
        QVERIFY (!unique_audio_description (candidate->description (), duplicates));
        QCOMPARE (audio_device_display_name (*candidate, duplicates), candidate->description () + " (" + name + ')');
        if (direction == AudioDirection::Output)
          {
            QVERIFY (resolve_alert_pin ({name, {}}, devices) == *candidate);
            QVERIFY (resolve_alert_pin ({candidate->description (), {}}, devices) == *candidate);
            QVERIFY (resolve_alert_pin ({candidate->description (), {}}, duplicates).isNull ());
            QVERIFY (resolve_alert_pin ({candidate->description (), "absent-output-id"}, devices).isNull ());
          }
        QComboBox choices;
        auto restored = d.find_audio_device (direction, &choices, name);
        QVERIFY (restored == *candidate);
        QCOMPARE (choices.currentText (), candidate->description ());
        QComboBox description_choices;
        QVERIFY (d.find_audio_device (direction, &description_choices, candidate->description ()) == *candidate);
        for (bool sorted : {false, true})
          {
            d.sortAlphabetically_ = sorted;
            AudioDeviceInfo previous_selection;
            d.load_audio_devices (direction, &choices, &previous_selection);
            QVERIFY (previous_selection.isNull ());
            QVERIFY (choices.currentData ().value<Configuration::impl::audio_info_type> ().first == *candidate);
            QCOMPARE (choices.currentText (), candidate->description ());
          }
        if (direction == AudioDirection::Input) d.audio_input_device_ = restored;
        else d.audio_output_device_ = restored;
        d.write_settings ();
        auto const key = direction == AudioDirection::Input
          ? "Configuration/SoundInName" : "Configuration/SoundOutName";
        QCOMPARE (settings_->value (key).toString (), name);
      }
    if (!checked) QSKIP ("Requires a PulseAudio device with distinct native ID and description.");
#else
    QSKIP ("This check exercises Qt 6 Linux PulseAudio device identities.");
#endif
  }

  void baudRatePresetsRemainCanonicalAcrossTranslations ()
  {
    class Translator final : public QTranslator
    {
    public:
      bool isEmpty () const override { return false; }
      QString translate (char const * context, char const * source,
                         char const * = nullptr, int = -1) const override
      {
        bool numeric {false};
        QString::fromLatin1 (source).toInt (&numeric);
        return QByteArray {context} == "configuration_dialog" && numeric
          ? QStringLiteral ("Translated baud rate") : QString {};
      }
      ~Translator () override { QCoreApplication::removeTranslator (this); }
    } translator;
    QVERIFY (QCoreApplication::installTranslator (&translator));
    QCOMPARE (QCoreApplication::translate ("configuration_dialog", "1200"),
              QStringLiteral ("Translated baud rate"));
    ui ().retranslateUi (&dialog ());

    int const rates[] {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
    auto * const combo = ui ().CAT_serial_baud_combo_box;
    QCOMPARE (combo->count (), int (sizeof rates / sizeof rates[0]));
    for (int row = 0; row < combo->count (); ++row)
      {
        QCOMPARE (combo->itemText (row), QString::number (rates[row]));
        combo->setCurrentIndex ((row + 1) % combo->count ());
        dialog ().rig_params_.baud = rates[row];
        dialog ().initialize_models ();
        QCOMPARE (combo->currentIndex (), row);
        QCOMPARE (dialog ().gather_rig_data ().baud, rates[row]);

        auto const changed = (row + 1) % combo->count ();
        combo->setCurrentIndex (changed);
        QCOMPARE (dialog ().gather_rig_data ().baud, rates[changed]);
      }
  }

  void threadedFrequencyApplicationAcrossPttTail ()
  {
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    s.appliedRx = s.appliedTx = FrequencySession::nominal;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    s.frequency.setDesiredCorrection (125, -125);
    QVERIFY (s.frequency.requestNominal (FrequencySession::nominal, s.dispatch));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingRx; }, 3000));
    QVERIFY (s.apply (RigFrequency::Path::Tx));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingTx; }, 3000));
    configuration_->transceiver_ptt (true);
    QVERIFY (s.server.wait_for ([&] { return s.activity.rigPtt; }, 3000));
    s.activity.stopDelayActive = true;
    s.frequency.setDesiredCorrection (175, -175);
    QVERIFY (!s.apply (RigFrequency::Path::Rx));
    configuration_->transceiver_ptt (false);
    QVERIFY (s.server.wait_for ([&] { return !s.activity.rigPtt; }, 3000));
    QVERIFY (!s.apply (RigFrequency::Path::Rx));
    QCOMPARE (s.frequency.correctedRx (), FrequencySession::nominal + 125);
    s.activity.stopDelayActive = false;
    s.withheldTarget = FrequencySession::nominal + 175;
    QVERIFY (s.apply (RigFrequency::Path::Rx));
    QVERIFY (s.server.wait_for ([&] { return !s.withheld.isEmpty (); }, 1000));
    s.frequency.setDesiredCorrection (200, -200);
    QVERIFY (!s.apply (RigFrequency::Path::Rx));
    QCOMPARE (s.frequency.correctedRx (), FrequencySession::nominal + 125);
    s.release ();
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingRx; }, 3000));
    QVERIFY (s.apply (RigFrequency::Path::Rx));
    QVERIFY (s.apply (RigFrequency::Path::Tx));
    QVERIFY (s.server.wait_for ([&] {
      return !s.frequency.snapshot ().pendingRx && !s.frequency.snapshot ().pendingTx;
    }, 3000));
    QCOMPARE (s.appliedRx, FrequencySession::nominal + 200);
    QCOMPARE (s.appliedTx, FrequencySession::nominal - 200);
    QCOMPARE (s.frequency.correctedRx (), s.appliedRx);
    QCOMPARE (s.frequency.correctedTx (), s.appliedTx);
    QCOMPARE (s.frequency.snapshot ().establishedRxBasis, RigFrequency::Basis::Readback);
    QCOMPARE (s.frequency.snapshot ().establishedTxBasis, RigFrequency::Basis::Readback);
    QCOMPARE (s.frequency.rx (), FrequencySession::nominal);
    QCOMPARE (s.frequency.tx (), FrequencySession::nominal);
    QCOMPARE (s.frequency.remembered (), FrequencySession::nominal);
    QVERIFY (s.failures.isEmpty ());
    QVERIFY (!s.wrongThread);
    auto& app = *static_cast<RadioTestApplication *> (qApp);
    QCOMPARE (app.catThread.load (), dialog ().transceiver_thread_);
    QVERIFY (app.catThread.load () != QThread::currentThread ());
    QVERIFY (!app.wrongThread.load ());
  }

  void threadedTciPollPublishesTransmitMeters ()
  {
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    ui ().PWR_and_SWR_check_box->setChecked (true);
    Transceiver::TransceiverState latest;
    QObject observer;
    connect (configuration_.get (), &Configuration::transceiver_update, &observer,
      [&latest] (Transceiver::TransceiverState const& state) { latest = state; });

    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 5000));
    configuration_->transceiver_ptt (true);
    QVERIFY (s.server.wait_for ([&] { return latest.ptt (); }, 5000));

    s.server.send_text (QStringLiteral ("tx_power:12.3;tx_swr:1.5;"));
    // These meter reports are published only when the transceiver polls.
    QVERIFY2 (s.server.wait_for ([&] {
      return latest.online () && latest.ptt () && latest.power () == 12300 && latest.swr () == 150;
    }, 5000), qPrintable (QString {"Last update had power %1 and SWR %2"}
      .arg (latest.power ()).arg (latest.swr ())));

    configuration_->transceiver_ptt (false);
    QVERIFY (s.server.wait_for ([&] { return latest.online () && !latest.ptt (); }, 5000));
    QVERIFY (s.failures.isEmpty ());
    QVERIFY (!s.wrongThread);
    auto& app = *static_cast<RadioTestApplication *> (qApp);
    QCOMPARE (app.catThread.load (), dialog ().transceiver_thread_);
    QVERIFY (app.catThread.load () != QThread::currentThread ());
    QVERIFY (!app.wrongThread.load ());
  }

  void tciReconnectRetainsAudioPeriod_data ()
  {
    QTest::addColumn<double> ("period");
    QTest::addColumn<bool> ("dropWhileModulating");
    QTest::newRow ("FT8-receiving") << 15.0 << false;
    QTest::newRow ("FT4-transmitting") << 7.5 << true;
  }

  void tciReconnectRetainsAudioPeriod ()
  {
    QFETCH (double, period);
    QFETCH (bool, dropWhileModulating);
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    auto& d = dialog ();
    QVERIFY (s.server.listen ());
    connect (&s.server, &TciSimServer::text_received, &s, [&s] (QString const& raw, int) {
      for (auto const& message : raw.split (';', Qt::SkipEmptyParts))
        if (message == "audio_start:0" || message == "audio_stop:0")
          s.server.send_text (message);
    });
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    ui ().CAT_port_combo_box->setEditText (QString {"127.0.0.1:%1"}.arg (s.server.port ()));
    ui ().PTT_CAT_radio_button->setChecked (true);
    ui ().split_none_radio_button->setChecked (true);
    ui ().tci_audio_check_box->setChecked (true);
    ui ().CAT_poll_interval_spin_box->setValue (1);
    d.rig_params_ = d.gather_rig_data ();
    d.rig_is_dummy_ = false;
    if (!dropWhileModulating) configuration_->transceiver_period (period);

    QList<bool> activity;
    ReceiveAudio received;
    QObject observer;
    connect (configuration_.get (), &Configuration::transceiver_TCImodActive, &observer,
      [&activity] (bool active) {activity.append (active);});
    connect (configuration_.get (), &Configuration::transceiverReceiveAudio, &observer,
      [&received] (ReceiveAudio const& audio) {received = audio;});
    if (dropWhileModulating)
      connect (configuration_.get (), &Configuration::transceiver_closing, &observer,
        [&d] (bool failed) {
          if (!failed) return;
          auto * retiring = d.rig_instance_.data ();
          QVERIFY (retiring);
          // Queue an activity report while the retiring adapter is still connected to Configuration.
          QVERIFY (QMetaObject::invokeMethod (retiring, [retiring] {
            Q_EMIT retiring->tci_mod_active (true);
          }, Qt::BlockingQueuedConnection));
        });

    QVERIFY (configuration_->transceiver_online ());
    QVERIFY (s.server.wait_for ([&] {return s.previous.online || !s.failures.isEmpty ();}, 7000));
    QVERIFY2 (s.previous.online && s.failures.isEmpty (), qPrintable (s.failures.join ("; ")));

    if (dropWhileModulating)
      {
        configuration_->transceiver_period (period);
        QVERIFY (s.server.wait_for ([&] {return configuration_->radio_mode_ready ();}, 5000));
        configuration_->transceiver_ptt (true);
        QVERIFY (s.server.wait_for ([&] {return s.activity.rigPtt || !s.failures.isEmpty ();}, 5000));
        QVERIFY (s.activity.rigPtt);
        TxEvidence::TxRequest request;
        request.mode = "FT4";
        request.tr_period_s = period;
        request.symbols_length = 105;
        request.frames_per_symbol = 576;
        configuration_->transceiver_modulator_start (request);
        QVERIFY (s.server.wait_for ([&] {return !activity.isEmpty ();}, 5000));
        QCOMPARE (activity, (QList<bool> {true}));
      }

    QByteArray rxPacket;
    QVERIFY (TciStream::prepare_float_frame (&rxPacket, TciStream::MaxFloatSamples));
    auto * header = TciStream::header (&rxPacket);
    header->receiver = 0;
    header->sampleRate = 48000;
    header->format = TciStream::Float32Format;
    header->type = TciStream::RxAudioStream;
    header->length = TciStream::MaxFloatSamples;
    header->channels = 2;
    auto const pullReceiveBlock = [&] {
      received.reset ();
      for (int i = 0; i < 8; ++i)
        if (!s.server.send_binary (rxPacket)) return false;
      return s.server.wait_for ([&] {return bool (received);}, 5000);
    };

    if (!dropWhileModulating)
      {
        QVERIFY (pullReceiveBlock ());
        QCOMPARE (received->periodFrames, int (period * RX_SAMPLE_RATE));
      }

    auto const connection = s.server.connection_generation ();
    s.server.abort_client ();
    QVERIFY (s.server.wait_for ([&] {
      return !s.failures.isEmpty () && !d.rig_teardown_pending_;
    }, 8000));
    s.previous.online = false;
    QVERIFY (configuration_->transceiver_online ());
    QVERIFY (s.server.wait_for ([&] {
      return s.server.connection_generation () > connection && s.previous.online;
    }, 7000));
    QVERIFY (!s.activity.rigPtt);

    QVERIFY (pullReceiveBlock ());
    QCOMPARE (received->periodFrames, int (period * RX_SAMPLE_RATE));
    if (dropWhileModulating) QCOMPARE (activity, (QList<bool> {true, false}));

    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    configuration_->transceiver_audio (true);
    QCOMPARE (commands.size (), 1);
    auto const monitor = commands.constFirst ().constFirst ().value<Transceiver::TransceiverState> ();
    QVERIFY (monitor.audio ());
    QCOMPARE (monitor.period (), period);
  }

  void reconnectDiscardsPendingFrequencyApplication_data ()
  {
    QTest::addColumn<bool> ("tx");
    QTest::addColumn<bool> ("testCat");
    QTest::addColumn<bool> ("queuedResult");
    QTest::newRow ("offline-rx-queued") << false << false << true;
    QTest::newRow ("test-cat-rx-queued") << false << true << true;
    QTest::newRow ("test-cat-tx-queued") << true << true << true;
    QTest::newRow ("test-cat-rx-awaiting-readback") << false << true << false;
    QTest::newRow ("test-cat-tx-awaiting-readback") << true << true << false;
  }

  void reconnectDiscardsPendingFrequencyApplication ()
  {
    QFETCH (bool, tx);
    QFETCH (bool, testCat);
    QFETCH (bool, queuedResult);
    auto const path = tx ? RigFrequency::Path::Tx : RigFrequency::Path::Rx;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    s.appliedRx = s.appliedTx = FrequencySession::nominal;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    s.frequency.setDesiredCorrection (125, -125);
    QVERIFY (s.frequency.requestNominal (FrequencySession::nominal, s.dispatch));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingRx; }, 3000));
    QVERIFY (s.apply (RigFrequency::Path::Tx));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingTx; }, 3000));
    s.frequency.setDesiredCorrection (175, -175);
    s.withheldTarget = tx ? FrequencySession::nominal - 175 : FrequencySession::nominal + 175;
    QVERIFY (stageFrequencyForReconnect (path, queuedResult));
    QVERIFY (tx ? s.frequency.snapshot ().pendingTx : s.frequency.snapshot ().pendingRx);
    auto const oldGeneration = configuration_->frequency_generation ();
    auto const resultsBeforeClose = s.results.size ();
    if (testCat)
      {
        s.retireClientOnClose = true;
        s.previous = {};
        dialog ().on_test_CAT_push_button_clicked ();
        QVERIFY (s.server.wait_for ([&] { return s.previous.online || !s.failures.isEmpty (); }, 7000));
        QVERIFY (s.previous.online);
      }
    else
      {
        configuration_->transceiver_offline ();
        QVERIFY (s.server.wait_for ([&] { return s.server.client_disconnected (); }, 3000));
        s.previous = {};
        QVERIFY (openFrequencySession ());
      }
    QCOMPARE (s.results.size (), resultsBeforeClose);
    s.withheld.clear ();
    s.withheldTarget = 0;
    QVERIFY (configuration_->frequency_generation () > oldGeneration);
    QVERIFY (s.frequency.recoveryRequired ());
    QVERIFY (!s.apply (RigFrequency::Path::Rx));
    QVERIFY (!s.apply (RigFrequency::Path::Tx));
    QVERIFY (!s.frequency.snapshot ().pendingRx);
    QVERIFY (!s.frequency.snapshot ().pendingTx);
    QCOMPARE (s.frequency.rx (), FrequencySession::nominal);
    QCOMPARE (s.frequency.remembered (), FrequencySession::nominal);
    for (auto const& message : s.server.messages (TciSimServer::Direction::ClientToServer, "vfo"))
      QVERIFY (message.connection_generation != s.server.connection_generation () || message.args.size () != 3);
    s.frequency.retry (configuration_->frequency_generation ());
    QVERIFY (s.apply (RigFrequency::Path::Rx));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingRx; }, 3000));
    QCOMPARE (s.appliedRx, FrequencySession::nominal + 175);
    QCOMPARE (s.frequency.correctedRx (), s.appliedRx);
    QVERIFY (s.apply (RigFrequency::Path::Tx));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingTx; }, 3000));
    QCOMPARE (s.appliedTx, FrequencySession::nominal - 175);
    QCOMPARE (s.frequency.correctedTx (), s.appliedTx);
    QVERIFY (!s.frequency.recoveryRequired ());
    QVERIFY (s.failures.isEmpty ());
    QVERIFY (!s.wrongThread);
  }

  void reconnectAfterInterruptedFrequencyPreservesExternalMode_data ()
  {
    QTest::addColumn<bool> ("tx");
    QTest::addColumn<bool> ("queuedCompletion");
    QTest::addColumn<QString> ("externalMode");
    QTest::newRow ("RX-QSY-pending-CW") << false << false << QString {"cw"};
    QTest::newRow ("RX-QSY-queued-USB") << false << true << QString {"usb"};
    QTest::newRow ("TX-correction-pending-CW") << true << false << QString {"cw"};
    QTest::newRow ("TX-correction-queued-USB") << true << true << QString {"usb"};
  }

  void reconnectAfterInterruptedFrequencyPreservesExternalMode ()
  {
    QFETCH (bool, tx);
    QFETCH (bool, queuedCompletion);
    QFETCH (QString, externalMode);
    dialog ().data_mode_ = Configuration::data_mode_data;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    s.appliedRx = s.appliedTx = FrequencySession::nominal;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    s.frequency.setDesiredCorrection (125, -125);
    QVERIFY (s.frequency.requestNominal (FrequencySession::nominal, s.dispatch));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingRx; }, 3000));
    QVERIFY (s.apply (RigFrequency::Path::Tx));
    QVERIFY (s.server.wait_for ([&] { return !s.frequency.snapshot ().pendingTx; }, 3000));

    s.frequency.setDesiredCorrection (175, -175);
    auto const path = tx ? RigFrequency::Path::Tx : RigFrequency::Path::Rx;
    s.withheldTarget = tx ? FrequencySession::nominal - 175 : FrequencySession::nominal + 1175;
    QVERIFY (stageFrequencyForReconnect (path, queuedCompletion, tx ? 0 : FrequencySession::nominal + 1000));
    QVERIFY (tx ? s.frequency.snapshot ().pendingTx : s.frequency.snapshot ().pendingRx);
    auto const oldGeneration = configuration_->frequency_generation ();
    QObject stopping;
    auto const stopConnection = connect (configuration_.get (), &Configuration::radio_mode_control_changed, &stopping,
      [&] (bool yielded, bool) {
        if (!yielded) return;
        configuration_->transceiver_ptt (false);
        configuration_->transceiver_tune (false);
        configuration_->transceiver_audio (false);
        configuration_->transceiver_txvolume (1.0, true);
      });
    QSignalSpy closingCommands {&dialog (), &Configuration::impl::set_transceiver};
    configuration_->transceiver_offline ();
    QVERIFY (closingCommands.isEmpty ());
    disconnect (stopConnection);
    QVERIFY (s.server.wait_for ([&] { return s.server.client_disconnected (); }, 3000));
    QVERIFY (s.frequency.recoveryRequired ());
    auto const resultsAfterClose = s.results.size ();

    FrequencySession::Frequency const externalDial = 7074000;
    s.appliedRx = externalDial;
    s.appliedTx = externalDial + 1000;
    s.appliedMode = externalMode;
    s.withheld.clear ();
    s.withheldTarget = 0;
    s.previous = {};
    auto const modeWritesBeforeReconnect = s.modeWrites ();
    QVector<Transceiver::TransceiverState> commands;
    QObject capture;
    connect (&dialog (), &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& state, unsigned) { commands.push_back (state); });
    QVERIFY (openFrequencySession ());
    QVERIFY (configuration_->frequency_generation () > oldGeneration);
    QVERIFY (s.server.wait_for ([&] {
      return configuration_->radio_mode_yielded () && s.previous.rx == externalDial;
    }, 3000));
    QCOMPARE (s.results.size (), resultsAfterClose);
    QVERIFY (!configuration_->radio_mode_ready ());
    QVERIFY (s.frequency.recoveryRequired ());
    QVERIFY (!s.apply (RigFrequency::Path::Rx));
    QVERIFY (!s.apply (RigFrequency::Path::Tx));

    QSignalSpy updates {configuration_.get (), &Configuration::transceiver_update};
    configuration_->transceiver_tune (true);
    configuration_->transceiver_ptt (false);
    configuration_->transceiver_tune (false);
    configuration_->transceiver_audio (false);
    configuration_->transceiver_txvolume (1.0, true);
    QVERIFY (s.server.wait_for ([&] { return !updates.isEmpty (); }, 3000));
    QCOMPARE (s.modeWrites (), modeWritesBeforeReconnect);
    QCOMPARE (s.appliedMode, externalMode);
    QCOMPARE (s.appliedRx, externalDial);
    for (auto const& message : s.server.messages (TciSimServer::Direction::ClientToServer, "vfo"))
      QVERIFY (message.connection_generation != s.server.connection_generation () || message.args.size () != 3);

    s.activity.stopDelayActive = true;
    QVERIFY (!configuration_->prepare_radio_mode ());
    QCOMPARE (s.modeWrites (), modeWritesBeforeReconnect);
    QVERIFY (configuration_->radio_mode_yielded ());
    s.activity.stopDelayActive = false;
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    QVERIFY (!configuration_->radio_mode_yielded ());
    QCOMPARE (s.appliedMode, QString {"digu"});
    QCOMPARE (s.appliedRx, externalDial);
    QVERIFY (s.frequency.recoveryRequired ());
    for (auto const& command : commands)
      QVERIFY (!command.ptt () && !command.tune () && !command.tx_audio ());
    QVERIFY (s.failures.isEmpty ());
    QVERIFY (!s.wrongThread);
  }

  void yieldedModeSurvivesCatRestart_data ()
  {
    QTest::addColumn<QString> ("externalMode");
    QTest::newRow ("CW") << QString {"cw"};
    QTest::newRow ("USB") << QString {"usb"};
  }

  void yieldedModeSurvivesCatRestart ()
  {
    QFETCH (QString, externalMode);
    dialog ().data_mode_ = Configuration::data_mode_data;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    s.selectMode (externalMode);
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_yielded (); }, 3000));
    s.appliedRx += 1000;
    s.server.send_text (QString {"vfo:0,0,%1"}.arg (s.appliedRx));
    auto const externalDial = s.appliedRx;
    QVERIFY (s.server.wait_for ([&] { return s.previous.rx == externalDial; }, 3000));
    auto const modeWrites = s.modeWrites ();
    configuration_->transceiver_offline ();
    QVERIFY (s.server.wait_for ([&] { return s.server.client_disconnected (); }, 3000));
    QCOMPARE (s.appliedMode, externalMode);
    QCOMPARE (s.modeWrites (), modeWrites);
    s.previous = {};
    QVERIFY (openFrequencySession ());
    QCOMPARE (s.appliedMode, externalMode);
    QCOMPARE (s.appliedRx, externalDial);
    QCOMPARE (s.modeWrites (), modeWrites);
    QVERIFY (configuration_->radio_mode_yielded ());
    QVERIFY (!configuration_->radio_mode_ready ());
    QVERIFY (s.failures.isEmpty ());
  }

  void externalModeSurvivesHousekeepingAndRequiresExplicitRecovery ()
  {
    dialog ().data_mode_ = Configuration::data_mode_data;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    auto const initialWrites = s.modeWrites ();

    s.selectMode ("cw");
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_yielded (); }, 3000));
    QVERIFY (!configuration_->radio_mode_ready ());
    QCOMPARE (s.modeWrites (), initialWrites);

    QSignalSpy blockedTune {&dialog (), &Configuration::impl::set_transceiver};
    configuration_->transceiver_tune (true);
    QVERIFY (blockedTune.isEmpty ());

    ++s.appliedRx;
    s.server.send_text (QString {"vfo:0,0,%1"}.arg (s.appliedRx));
    QVERIFY (s.server.wait_for ([&] { return s.previous.rx == s.appliedRx; }, 3000));
    auto const physicalDial = s.appliedRx;
    QVERIFY (!configuration_->transceiver_tx_frequency (
      physicalDial + 1000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QSignalSpy updates {configuration_.get (), &Configuration::transceiver_update};
    configuration_->transceiver_ptt (false);
    configuration_->transceiver_tune (false);
    configuration_->transceiver_audio (false);
    configuration_->transceiver_txvolume (1.0);
    QVERIFY (s.server.wait_for ([&] { return !updates.isEmpty (); }, 3000));
    QCOMPARE (s.appliedMode, QString {"cw"});
    QCOMPARE (s.modeWrites (), initialWrites);
    QVERIFY (configuration_->radio_mode_yielded ());

    s.selectMode ("digu");
    QVERIFY (s.server.wait_for ([&] { return s.observedMode == Transceiver::DIG_U; }, 3000));
    QVERIFY (configuration_->radio_mode_yielded ());
    QVERIFY (!configuration_->radio_mode_ready ());
    s.selectMode ("cw");
    QVERIFY (s.server.wait_for ([&] { return s.observedMode == Transceiver::CW; }, 3000));
    int preparationCommands = 0;
    QObject capture;
    connect (&dialog (), &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& command, unsigned) {
        if (command.mode () != Transceiver::UNK) ++preparationCommands;
      });
    QVERIFY (configuration_->prepare_radio_mode ());
    auto const commandsAfterPreparation = preparationCommands;
    QVERIFY (commandsAfterPreparation > 0);
    QVERIFY (configuration_->prepare_radio_mode ());
    QCOMPARE (preparationCommands, commandsAfterPreparation);
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    QVERIFY (!configuration_->radio_mode_yielded ());
    QCOMPARE (s.appliedMode, QString {"digu"});
    QCOMPARE (s.appliedRx, physicalDial);
    QVERIFY (s.modeWrites () > initialWrites);
    QVERIFY (s.failures.isEmpty ());
    QVERIFY (!s.wrongThread);
  }

  void testPttPreparesModeBeforeKeying_data ()
  {
    QTest::addColumn<bool> ("testCat");
    QTest::newRow ("configured rig") << false;
    QTest::newRow ("Test CAT with None saved") << true;
  }

  void testPttPreparesModeBeforeKeying ()
  {
    QFETCH (bool, testCat);
    if (testCat)
      {
        ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
        ui ().PTT_VOX_radio_button->setChecked (true);
        dialog ().accept ();
        QCOMPARE (dialog ().result (), int (QDialog::Accepted));
      }
    QVERIFY (openPttTestWithLatchedYield (testCat));
    if (testCat) QCOMPARE (configuration_->rig_name (), QString {"None"});
    auto& s = *session_;
    auto const dial = s.appliedRx;
    auto const writes = s.modeWrites ();
    s.holdMode = true;
    QSignalSpy commands {&dialog (), &Configuration::impl::set_transceiver};
    bool keyedBeforeReady = false;
    QObject capture;
    connect (&dialog (), &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& state, unsigned) {
        keyedBeforeReady |= state.ptt () && !configuration_->radio_mode_ready ();
      });
    ui ().test_PTT_push_button->click ();
    QVERIFY (s.server.wait_for ([&] { return s.modeWrites () > writes; }, 1000));
    QVERIFY (!ui ().test_PTT_push_button->isChecked ());
    QCOMPARE (ui ().test_PTT_push_button->text (), QString {"Cancel PTT test"});
    QVERIFY (!ui ().test_PTT_status_label->isHidden ());
    for (auto const& command : commands)
      QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (command.at (0)).ptt ());

    s.holdMode = false;
    s.selectMode ("digu");
    QVERIFY (s.server.wait_for ([&] { return s.activity.rigPtt; }, 3000));
    QVERIFY (!keyedBeforeReady);
    QVERIFY (ui ().test_PTT_push_button->isChecked ());
    QVERIFY (ui ().test_PTT_status_label->isHidden ());
    QCOMPARE (s.appliedRx, dial);
    for (auto const& command : commands)
      {
        auto const state = qvariant_cast<Transceiver::TransceiverState> (command.at (0));
        QVERIFY (!state.tune ());
        QVERIFY (!state.tx_audio ());
      }
    ui ().test_PTT_push_button->click ();
    QVERIFY (s.server.wait_for ([&] { return !s.activity.rigPtt; }, 3000));
    QVERIFY (s.failures.isEmpty ());
  }

  void receiveContextDispatchesOnlyChanges ()
  {
    auto& d = dialog ();
    d.rig_params_.rig_name = TransceiverFactory::basic_transceiver_name_;
    d.rig_params_.ptt_type = TransceiverFactory::PTT_method_VOX;
    d.initialize_models ();
    QVERIFY (configuration_->transceiver_online ());
    QTRY_VERIFY_WITH_TIMEOUT (d.cached_rig_state_.online (), 8000);

    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    QVERIFY (commands.isValid ());

    configuration_->transceiver_receive_context (0);
    QVERIFY (commands.isEmpty ());

    configuration_->transceiver_receive_context (1);
    configuration_->transceiver_receive_context (1);
    configuration_->transceiver_receive_context (2);
    configuration_->transceiver_receive_context (0);
    configuration_->transceiver_receive_context (0);

    QCOMPARE (commands.size (), 3);
    quint64 const expected[] {1, 2, 0};
    for (int i = 0; i < commands.size (); ++i)
      {
        QCOMPARE (qvariant_cast<Transceiver::TransceiverState> (commands.at (i).at (0)).receive_context (),
                  expected[i]);
      }
  }

  void testPttWaitsForReplacement_data ()
  {
    QTest::addColumn<bool> ("cancel");
    QTest::newRow ("key replacement") << false;
    QTest::newRow ("cancel before opening") << true;
  }

  void testPttWaitsForReplacement ()
  {
    QFETCH (bool, cancel);
    auto& d = dialog ();
    d.data_mode_ = Configuration::data_mode_none;
    d.show ();
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    ui ().PWR_and_SWR_check_box->toggle ();
    s.retireClientOnClose = true;
    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    ui ().test_PTT_push_button->click ();
    QVERIFY (d.rig_teardown_pending_);
    QVERIFY (d.pending_rig_open_);
    QCOMPARE (ui ().test_PTT_push_button->text (), QString {"Cancel PTT test"});
    if (cancel)
      {
        ui ().test_PTT_push_button->click ();
        QVERIFY (!ui ().test_PTT_push_button->isEnabled ());
      }
    QVERIFY (s.server.wait_for ([&] {
      return s.server.connection_count () == 2 && d.recovery_cat_online_;
    }, 8000));
    if (cancel)
      {
        QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Idle);
        QVERIFY (ui ().test_PTT_push_button->isEnabled ());
        for (auto const& command : commands)
          QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (command.at (0)).ptt ());
      }
    else
      {
        QVERIFY (s.server.wait_for ([&] { return s.activity.rigPtt; }, 3000));
        ui ().test_PTT_push_button->click ();
        QVERIFY (s.server.wait_for ([&] { return !s.activity.rigPtt; }, 3000));
      }
  }

  void testPttWaitsUntilRigReportsOnline ()
  {
    selectNetworkLogin ();
    auto& d = dialog ();
    d.show ();
    d.data_mode_ = Configuration::data_mode_none;
    d.rig_params_ = d.opened_rig_params_ = d.presented_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = true;
    d.recovery_cat_online_ = false;
    // Outbound requests set cached_rig_state_.online() before the backend responds.
    configuration_->transceiver_mode (Transceiver::DIG_U);
    QVERIFY (d.cached_rig_state_.online ());
    QVERIFY (!d.recovery_cat_online_);
    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    d.on_test_PTT_push_button_clicked (true);
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Opening);
    QCOMPARE (ui ().test_PTT_push_button->text (), QString {"Cancel PTT test"});
    for (auto const& command : commands)
      QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (command.at (0)).ptt ());
    Transceiver::TransceiverState observed;
    observed.online (true);
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QVERIFY (!commands.isEmpty ());
    QVERIFY (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());
    d.stop_test_ptt ();
    d.rig_active_ = false;
  }

  void testPttOffDoesNotSendToOfflineRig ()
  {
    QSignalSpy commands {&dialog (), &Configuration::impl::set_transceiver};
    dialog ().on_test_PTT_push_button_clicked (false);
    QVERIFY (commands.isEmpty ());
    QVERIFY (!dialog ().cached_rig_state_.online ());
  }

  void canceledPttTestDoesNotKeyAfterLateModeReadback_data ()
  {
    QTest::addColumn<QString> ("action");
    for (auto action : {"button", "accept", "reject", "close", "settings", "audio-source", "inhibit", "stop-delay"})
      QTest::newRow (action) << QString {action};
  }

  void canceledPttTestDoesNotKeyAfterLateModeReadback ()
  {
    QFETCH (QString, action);
    QVERIFY (stageYieldedRadioWithoutTransport ());
    QSignalSpy commands {&dialog (), &Configuration::impl::set_transceiver};
    ui ().test_PTT_push_button->click ();
    QCOMPARE (commands.size (), 1);
    QCOMPARE (dialog ().test_ptt_state_, Configuration::impl::TestPttState::Preparing);
    auto const sequence = dialog ().transceiver_command_number_;
    if (action == "button") ui ().test_PTT_push_button->click ();
    else if (action == "accept") dialog ().accept ();
    else if (action == "reject") dialog ().reject ();
    else if (action == "close") dialog ().close ();
    else if (action == "settings") ui ().mode_USB_radio_button->setChecked (true);
    else if (action == "audio-source")
      {
        for (auto button : ui ().TX_audio_source_button_group->buttons ())
          if (!button->isChecked ()) { button->setChecked (true); break; }
      }
    else if (action == "inhibit") dialog ().tx_inhibit_active_ = true;
    else dialog ().frequency_activity_provider_ = [] {
        RigFrequencyChangePolicy::Activity activity;
        activity.stopDelayActive = true;
        return activity;
      };
    dialog ().handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed}, sequence);
    QCOMPARE (dialog ().test_ptt_state_, Configuration::impl::TestPttState::Idle);
    dialog ().tx_inhibit_active_ = false;
    dialog ().frequency_activity_provider_ = {};
    dialog ().handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed}, sequence);
    for (auto const& command : commands)
      QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (command.at (0)).ptt ());
    QVERIFY (!ui ().test_PTT_push_button->isChecked ());
  }

  void canceledPttTestIgnoresLateTransportReadback_data ()
  {
    QTest::addColumn<QString> ("action");
    for (auto action : {"button", "test-cat", "offline"})
      QTest::newRow (action) << QString {action};
  }

  void canceledPttTestIgnoresLateTransportReadback ()
  {
    QFETCH (QString, action);
    QVERIFY (openPttTestWithLatchedYield ());
    auto& s = *session_;
    s.holdMode = true;
    auto const writes = s.modeWrites ();
    QSignalSpy commands {&dialog (), &Configuration::impl::set_transceiver};
    ui ().test_PTT_push_button->click ();
    QVERIFY (s.server.wait_for ([&] { return s.modeWrites () > writes; }, 1000));
    if (action == "button") ui ().test_PTT_push_button->click ();
    else if (action == "test-cat")
      {
        s.retireClientOnClose = true;
        s.previous = {};
        dialog ().on_test_CAT_push_button_clicked ();
        QVERIFY (s.server.wait_for ([&] { return s.previous.online || !s.failures.isEmpty (); }, 7000));
        QVERIFY (s.previous.online);
      }
    else
      {
        configuration_->transceiver_offline ();
        QVERIFY (s.server.wait_for ([&] { return s.server.client_disconnected (); }, 3000));
        s.previous = {};
        QVERIFY (openFrequencySession ());
      }
    QVERIFY (s.server.client_connected ());
    if (action != "button") QCOMPARE (s.server.connection_count (), 2);
    QVERIFY (s.observedMode != Transceiver::DIG_U);
    s.holdMode = false;
    s.selectMode ("digu");
    QVERIFY (s.server.wait_for ([&] { return s.observedMode == Transceiver::DIG_U; }, 3000));
    for (auto const& command : commands)
      QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (command.at (0)).ptt ());
    QVERIFY (!s.activity.rigPtt);
    QVERIFY (!ui ().test_PTT_push_button->isChecked ());
    QVERIFY (s.failures.isEmpty ());
  }

  void failedPttModePreparationExplainsFailureWithoutKeying ()
  {
    QVERIFY (openPttTestWithLatchedYield ());
    auto& s = *session_;
    s.holdMode = true;
    QSignalSpy commands {&dialog (), &Configuration::impl::set_transceiver};
    ui ().test_PTT_push_button->click ();
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_yielded (); }, 3000));
    QVERIFY (ui ().test_PTT_status_label->text ().contains ("could not be confirmed"));
    QVERIFY (!ui ().test_PTT_status_label->isHidden ());
    QCOMPARE (ui ().test_PTT_push_button->accessibleDescription (), ui ().test_PTT_status_label->text ());
    QVERIFY (!ui ().test_PTT_push_button->isChecked ());
    s.selectMode ("digu");
    QVERIFY (s.server.wait_for ([&] { return s.observedMode == Transceiver::DIG_U; }, 3000));
    for (auto const& command : commands)
      QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (command.at (0)).ptt ());
  }

  void refusedTestPttShowsNoticeAndResetsState ()
  {
    selectNetworkLogin ();
    auto& d = dialog ();
    d.show ();
    d.data_mode_ = Configuration::data_mode_none;
    d.rig_params_ = d.opened_rig_params_ = d.presented_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = true;
    d.recovery_cat_online_ = true;
    ui ().test_PTT_push_button->setEnabled (true);

    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    QSignalSpy refused_spy {configuration_.get (), &Configuration::transceiverKeyDownRefused};
    QSignalSpy status_spy {configuration_.get (), &Configuration::transceiverReceiveStatus};

    ui ().test_PTT_push_button->click ();
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QCOMPARE (commands.size (), 1);
    QVERIFY (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());
    QVERIFY (d.cached_rig_state_.ptt ());

    QString const reason {"The radio refused to transmit: this slice belongs to another station or is unavailable"};
    d.handle_transceiver_key_down_refused ();
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Idle);
    QVERIFY (!d.cached_rig_state_.ptt ());
    QVERIFY (!d.ptt_command_sent_);
    QVERIFY (!ui ().test_PTT_push_button->isChecked ());
    QCOMPARE (commands.size (), 2);
    QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());
    QCOMPARE (refused_spy.size (), 1);

    d.handle_transceiver_receive_status (reason);
    QCOMPARE (status_spy.size (), 1);
    QCOMPARE (status_spy.last ().at (0).toString (), reason);
    QCOMPARE (ui ().test_PTT_status_label->text (), reason);
    QVERIFY (!ui ().test_PTT_status_label->isHidden ());
    QCOMPARE (ui ().test_PTT_push_button->accessibleDescription (), reason);

    // Match HamlibTransceiver::do_ptt()'s trailing update_PTT(false): the online
    // update re-enables Test PTT while keeping the refusal notice visible.
    Transceiver::TransceiverState observed;
    observed.online (true);
    observed.ptt (false);
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (ui ().test_PTT_status_label->text (), reason);
    QVERIFY (!ui ().test_PTT_status_label->isHidden ());

    // Later unrelated status messages must not overwrite Test PTT status once the refusal completed.
    QString const later_status {"The radio's Tx is inhibited: its interlock is preventing transmission"};
    d.handle_transceiver_receive_status (later_status);
    QCOMPARE (status_spy.size (), 2);
    QCOMPARE (ui ().test_PTT_status_label->text (), reason);

    // Clicking Test PTT again starts a fresh transmit attempt rather than sending PTT-off.
    QVERIFY (ui ().test_PTT_push_button->isEnabled ());
    ui ().test_PTT_push_button->click ();
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QCOMPARE (commands.size (), 3);
    QVERIFY (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());
    QVERIFY (ui ().test_PTT_status_label->isHidden ());

    // Switching rigs clears a leftover refusal notice from the previous rig.
    d.handle_transceiver_key_down_refused ();
    d.handle_transceiver_receive_status (reason);
    QCOMPARE (ui ().test_PTT_status_label->text (), reason);
    ui ().rig_combo_box->setCurrentText (other_login_rig_);
    QVERIFY (ui ().test_PTT_status_label->text ().isEmpty ());
    QVERIFY (ui ().test_PTT_status_label->isHidden ());
    QVERIFY (ui ().test_PTT_push_button->accessibleDescription ().isEmpty ());

    d.stop_test_ptt ();
    d.rig_active_ = false;
  }

  void canceledTestPttIgnoresLateRefusalForReplacement ()
  {
    selectNetworkLogin ();
    auto& d = dialog ();
    d.show ();
    d.data_mode_ = Configuration::data_mode_none;
    d.rig_params_ = d.opened_rig_params_ = d.presented_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = true;
    d.recovery_cat_online_ = true;
    ui ().test_PTT_push_button->setEnabled (true);

    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};

    // Start Test PTT, cancel it before its queued refusal arrives, then start a replacement.
    ui ().test_PTT_push_button->click ();
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QCOMPARE (commands.size (), 1);

    d.stop_test_ptt ();
    auto const cancel_seq = d.transceiver_command_number_;
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Idle);
    QCOMPARE (commands.size (), 2);
    QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());

    ui ().test_PTT_push_button->setEnabled (true);
    ui ().test_PTT_push_button->click ();
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QCOMPARE (commands.size (), 3);
    QVERIFY (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());

    // Late refusal and status from the canceled attempt must not reset the replacement.
    QString const stale_reason {"The radio refused to transmit: stale slice refusal"};
    d.handle_transceiver_key_down_refused ();
    d.handle_transceiver_receive_status (stale_reason);
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QCOMPARE (commands.size (), 3);
    QVERIFY (ui ().test_PTT_status_label->text ().isEmpty ());
    QVERIFY (ui ().test_PTT_status_label->isHidden ());

    // An earlier update or periodic poll (seq 0) must not clear the cancel fence.
    Transceiver::TransceiverState observed;
    observed.online (true);
    observed.ptt (false);
    d.handle_transceiver_update (observed, 0);
    d.handle_transceiver_update (observed, cancel_seq - 1);
    d.handle_transceiver_key_down_refused ();
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Active);
    QCOMPARE (commands.size (), 3);

    // Once the cancel command's update is observed, a refusal on the replacement is handled.
    d.handle_transceiver_update (observed, cancel_seq);
    QString const fresh_reason {"The radio refused to transmit: replacement slice refusal"};
    d.handle_transceiver_key_down_refused ();
    d.handle_transceiver_receive_status (fresh_reason);
    QCOMPARE (d.test_ptt_state_, Configuration::impl::TestPttState::Idle);
    QCOMPARE (commands.size (), 4);
    QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());
    QCOMPARE (ui ().test_PTT_status_label->text (), fresh_reason);
    QVERIFY (!ui ().test_PTT_status_label->isHidden ());

    d.stop_test_ptt ();
    d.rig_active_ = false;
  }

  void testPttModeNonePreservesModeAndStopsOnDialogClose ()
  {
    dialog ().data_mode_ = Configuration::data_mode_none;
    dialog ().show ();
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    s.selectMode ("cw");
    QVERIFY (s.server.wait_for ([&] { return s.observedMode == Transceiver::CW; }, 3000));
    auto const writes = s.modeWrites ();
    ui ().test_PTT_push_button->click ();
    QVERIFY (s.server.wait_for ([&] { return s.activity.rigPtt; }, 3000));
    QCOMPARE (s.modeWrites (), writes);
    QCOMPARE (s.appliedMode, QString {"cw"});
    dialog ().done (QDialog::Rejected);
    QVERIFY (s.server.wait_for ([&] { return !s.activity.rigPtt; }, 3000));
  }

  void firstPreparationOnCompatibleRadioStillDetectsLaterOverride ()
  {
    dialog ().data_mode_ = Configuration::data_mode_data;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (s.server.wait_for ([&] {
      return dialog ().cached_rig_state_.mode () == Transceiver::DIG_U;
    }, 3000));
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    s.selectMode ("cw");
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_yielded (); }, 3000));
    QVERIFY (!configuration_->radio_mode_ready ());
    QVERIFY (s.failures.isEmpty ());
  }

  void modePreparationUsesLatestEstablishedRxDial_data ()
  {
    QTest::addColumn<bool> ("dial_changed_during_next_write");
    QTest::newRow ("queued-startup-readback") << false;
    QTest::newRow ("readback-during-cancelled-write") << true;
  }

  void modePreparationUsesLatestEstablishedRxDial ()
  {
    QFETCH (bool, dial_changed_during_next_write);
    using namespace RigFrequency;
    auto& d = dialog ();
    d.data_mode_ = Configuration::data_mode_data;
    d.rig_params_ = d.opened_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = true;
    d.rig_is_dummy_ = false;
    d.frequency_adapter_.resolution (10);

    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    QSignalSpy results {configuration_.get (), &Configuration::frequency_result};
    auto const generation = configuration_->frequency_generation ();
    auto const kind = RigFrequencyChangePolicy::ChangeKind::NominalQsy;
    auto const command = [&] {
      return qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0));
    };
    QVERIFY (configuration_->request_frequency ({generation, 1, Path::Rx, 7074000}, kind));
    QCOMPARE (commands.size (), 1);
    auto const qsy = command ().frequency_request (Path::Rx);
    QVERIFY (qsy);
    auto const applied = qsy.target + 3;

    d.handle_frequency_observation ({generation, 10, Path::Rx, 14074000, Basis::Readback, {}});
    d.handle_frequency_result ({qsy, Outcome::Pending, Basis::Retained, 14074000, 10});
    d.handle_frequency_observation ({generation, 11, Path::Rx, applied, Basis::BackendOperation, qsy});
    d.handle_frequency_result ({qsy, Outcome::Established, Basis::BackendOperation, applied, 10});
    QCOMPARE (results.size (), 2);
    QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Established);

    Radio::Frequency expected = applied;
    if (dial_changed_during_next_write)
      {
        QVERIFY (configuration_->request_frequency ({generation, 2, Path::Rx, 10136000}, kind));
        QCOMPARE (commands.size (), 2);
        auto const next = command ().frequency_request (Path::Rx);
        QVERIFY (next);
        expected = 7075000;
        d.handle_frequency_observation ({generation, 12, Path::Rx, expected, Basis::Readback, {}});
        d.handle_frequency_result ({next, Outcome::Pending, Basis::Retained, expected, 12});
      }

    d.handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_yielded ());
    commands.clear ();
    QVERIFY (configuration_->prepare_radio_mode ());
    QCOMPARE (commands.size (), 1);
    QCOMPARE (command ().mode (), Transceiver::DIG_U);
    QVERIFY (!command ().frequency_request (Path::Rx));
    QCOMPARE (command ().frequency (), expected);
  }

  void modeNoneAfterYieldAllowsQsyWithoutChangingPhysicalMode ()
  {
    dialog ().data_mode_ = Configuration::data_mode_data;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    s.selectMode ("cw");
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_yielded (); }, 3000));
    auto const initialWrites = s.modeWrites ();

    ui ().mode_none_radio_button->setChecked (true);
    dialog ().accept ();
    QVERIFY (configuration_->radio_mode_ready ());
    QVERIFY (!configuration_->radio_mode_yielded ());
    auto const target = s.appliedRx + 500;
    QVERIFY (configuration_->transceiver_frequency (
      target, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QVERIFY (s.server.wait_for ([&] { return s.appliedRx == target; }, 3000));
    QCOMPARE (s.modeWrites (), initialWrites);
    QCOMPARE (s.appliedMode, QString {"cw"});
    QVERIFY (s.failures.isEmpty ());
  }

  void frequencyMaintenancePreservesCompatibleMode ()
  {
    dialog ().data_mode_ = Configuration::data_mode_data;
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (s.server.wait_for ([&] { return configuration_->radio_mode_ready (); }, 3000));
    auto const initialWrites = s.modeWrites ();

    QVector<Transceiver::TransceiverState> commands;
    QObject capture;
    connect (&dialog (), &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& state, unsigned) { commands.push_back (state); });
    auto const target = s.appliedTx + 1000;
    QVERIFY (configuration_->transceiver_tx_frequency (
      target, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QVERIFY (!commands.isEmpty ());
    auto const request = commands.first ().frequency_request (RigFrequency::Path::Tx);
    QCOMPARE (request.target, target);
    QVERIFY (s.server.wait_for ([&] {
      for (auto const& result : s.results)
        if (RigFrequency::same_operation (result.request, request)
            && result.outcome == RigFrequency::Outcome::Established && result.applied == target) return true;
      return false;
    }, 8000));
    QCOMPARE (s.appliedTx, target);
    for (auto const& command : commands) QCOMPARE (command.mode (), Transceiver::UNK);
    QCOMPARE (s.modeWrites (), initialWrites);
    QCOMPARE (s.appliedMode, QString {"digu"});
    QVERIFY (configuration_->radio_mode_ready ());
    QVERIFY (s.failures.isEmpty ());
  }

  void keyingUsesTheLatestAcceptedTxFrequencyAfterADeferral ()
  {
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    QVERIFY (s.server.listen ());
    QVERIFY (openFrequencySession ());
    auto const first = s.appliedTx + 1000;
    auto const latest = s.appliedTx + 2000;
    QVector<Transceiver::TransceiverState> commands;
    QObject capture;
    connect (&dialog (), &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& state, unsigned) { commands.push_back (state); });
    // The radio does not follow the first Tx frequency, so its request is deferred.
    s.withheldTarget = first;
    QVERIFY (configuration_->transceiver_tx_frequency (
      first, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QVERIFY (s.server.wait_for ([&]
      {
        for (auto const& result : s.results)
          if (result.request.path == RigFrequency::Path::Tx
              && result.outcome == RigFrequency::Outcome::Deferred) return true;
        return false;
      }, 5000));
    // A newer Tx frequency is accepted and queued behind it, then the
    // transmission starts before the retry.
    QVERIFY (configuration_->transceiver_tx_frequency (
      latest, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!commands.isEmpty ());
    QVERIFY (commands.last ().ptt ());
    QCOMPARE (commands.last ().tx_frequency (), latest);
    QVERIFY (commands.last ().split ());
    QVERIFY (s.server.wait_for ([&] { return s.activity.rigPtt; }, 5000));
    QCOMPARE (s.appliedTx, latest);
    QVERIFY (s.failures.isEmpty ());
    // The PTT-off keeps the value that was keyed, so it does not send VFO B
    // back to the superseded one.
    commands.clear ();
    configuration_->transceiver_ptt (false);
    QVERIFY (!commands.isEmpty ());
    QVERIFY (!commands.last ().ptt ());
    QCOMPARE (commands.last ().tx_frequency (), latest);
    QVERIFY (commands.last ().split ());
    QVERIFY (s.server.wait_for ([&] { return !s.activity.rigPtt; }, 3000));
    // The deferred request is then replaced by the newer one, which finds the
    // radio already there; that must not read as a failure.
    QVERIFY (s.server.wait_for ([&]
      {
        for (auto const& result : s.results)
          if (result.request.path == RigFrequency::Path::Tx && result.request.target == latest
              && result.outcome == RigFrequency::Outcome::Established) return true;
        return false;
      }, 5000));
    QVERIFY (s.failures.isEmpty ());
  }

private:
  // Without a transport: the Configuration under test sends its commands to a
  // list and every request is answered by hand.
  struct Keying
  {
    Keying (Configuration& configuration, Configuration::impl& impl, int splitMode,
            Radio::Frequency vfoA)
      : d {impl}
    {
      d.rig_params_.split_mode = TransceiverFactory::SplitMode (splitMode);
      d.opened_rig_params_ = d.rig_params_;
      d.rig_active_ = d.have_rig_ = true;
      d.rig_changed_ = d.rig_is_dummy_ = false;
      Transceiver::TransceiverState observed;
      observed.online (true);
      observed.frequency (vfoA);
      d.cached_rig_state_ = observed;
      QObject::connect (&d, &Configuration::impl::set_transceiver, &capture,
        [this] (Transceiver::TransceiverState const& state, unsigned) {commands.push_back (state);});
      QObject::connect (&configuration, &Configuration::frequency_failure, &capture,
        [this] (QString const&) {++failures;});
    }

    // Take command by value: handle_frequency_result can synchronously emit
    // set_transceiver and append to commands, invalidating references into it.
    void answer (Transceiver::TransceiverState command,
                 RigFrequency::Outcome outcome = RigFrequency::Outcome::Established)
    {
      bool const established = outcome == RigFrequency::Outcome::Established;
      for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx})
        if (auto const request = command.frequency_request (path))
          d.handle_frequency_result ({request, outcome,
                                      established ? RigFrequency::Basis::Readback
                                                  : RigFrequency::Basis::Retained,
                                      established ? request.target : 0});
    }
    void answer (RigFrequency::Outcome outcome = RigFrequency::Outcome::Established)
    {
      answer (commands.last (), outcome);
    }

    Configuration::impl& d;
    QVector<Transceiver::TransceiverState> commands;
    QObject capture;
    int failures {0};
  };

private slots:
  void preparingAnAlreadyPreparedModeSendsNothing_data ()
  {
    QTest::addColumn<bool> ("cwReceiveMode");
    QTest::newRow ("same mode on both VFOs") << false;
    QTest::newRow ("CW on the Rx VFO") << true;
  }

  // Once the rig has reported the mode the policy asked for, preparing the same
  // mode again is a no-op. With a receive-mode override the rig reports the Rx
  // VFO's mode, so the check has to compare against that.
  void preparingAnAlreadyPreparedModeSendsNothing ()
  {
    QFETCH (bool, cwReceiveMode);
    auto& d = dialog ();
    auto const& rigs = d.transceiver_factory_.supported_transceivers ();
    QString splitRig;
    for (auto const& name : rigs.keys ())
      if (rigs.value (name).can_set_split_mode_) {splitRig = name; break;}
    if (splitRig.isEmpty ()) QSKIP ("no rig that can set the split mode");
    d.rig_params_.rig_name = splitRig;
    d.data_mode_ = Configuration::data_mode_data;
    Keying k {*configuration_, d, TransceiverFactory::split_mode_rig, 14074000};
    QVERIFY (configuration_->split_receive_mode_available ());
    if (cwReceiveMode) configuration_->receive_mode_override (Transceiver::CW);
    QVERIFY (configuration_->prepare_radio_mode ());
    QVERIFY (!k.commands.isEmpty ());
    // What the transceiver reports back once the rig is in the requested mode.
    d.handle_mode_status ({d.expected_rig_mode (), Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_ready ());
    k.commands.clear ();
    for (int i = 0; i < 3; ++i) QVERIFY (configuration_->prepare_radio_mode ());
    QCOMPARE (k.commands.size (), 0);
  }

  // With Split = Fake It no command carries the receive-mode override, so
  // turning it on or off has nothing to send.
  void receiveModeOverrideWithoutSplitReceiveSendsNothing ()
  {
    auto& d = dialog ();
    d.data_mode_ = Configuration::data_mode_data;
    Keying k {*configuration_, d, TransceiverFactory::split_mode_emulate, 14074000};
    QVERIFY (!configuration_->split_receive_mode_available ());
    k.commands.clear ();
    configuration_->receive_mode_override (Transceiver::CW);
    configuration_->receive_mode_override (Transceiver::UNK);
    QCOMPARE (k.commands.size (), 0);
    QCOMPARE (k.failures, 0);
  }

  void keyingUsesTheRequestedTxFrequencyAfterAnUnsolicitedVfoBReport ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    auto const requested = Radio::Frequency {14076000};
    QVERIFY (configuration_->transceiver_tx_frequency (
      requested, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    // The radio moves VFO B on its own; the application's request is unchanged.
    dialog ().cached_rig_state_.tx_frequency (14079000);
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), requested);
    // Only the command that turns PTT on is rewritten: a later command sent
    // while keyed carries what the radio reports.
    auto const movedAgain = Radio::Frequency {14077000};
    dialog ().cached_rig_state_.tx_frequency (movedAgain);
    k.commands.clear ();
    dialog ().transceiver_period (15.);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), movedAgain);
    configuration_->transceiver_ptt (false);
    QCOMPARE (k.failures, 0);
  }

  void keyingFollowsTheLatestAcceptedTxFrequencyWhileAnEarlierRequestIsInFlight_data ()
  {
    QTest::addColumn<bool> ("afterDeferral");
    QTest::newRow ("dispatched") << false;
    QTest::newRow ("retried-after-deferral") << true;
  }

  // A Tx request is in flight (dispatched, or retried after a deferral) and a
  // newer one is accepted behind it: the key-down follows the newer one, and the
  // request in flight still completes without a failure.
  void keyingFollowsTheLatestAcceptedTxFrequencyWhileAnEarlierRequestIsInFlight ()
  {
    QFETCH (bool, afterDeferral);
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    auto const inFlight = Radio::Frequency {14076000};
    auto const newer = Radio::Frequency {14077000};
    QVERIFY (configuration_->transceiver_tx_frequency (
      inFlight, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    if (afterDeferral)
      {
        k.answer (RigFrequency::Outcome::Deferred);
        dialog ().frequency_adapter_.resume_deferred ();
        dialog ().dispatch_frequencies ();
        QVERIFY (k.commands.last ().frequency_request (RigFrequency::Path::Tx));
      }
    auto const dispatched = k.commands.last ();
    QCOMPARE (dispatched.frequency_request (RigFrequency::Path::Tx).target, inFlight);
    QVERIFY (configuration_->transceiver_tx_frequency (
      newer, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    auto const keyed = k.commands.last ();
    QVERIFY (keyed.ptt ());
    QCOMPARE (keyed.tx_frequency (), newer);
    QVERIFY (keyed.split ());
    QVERIFY (!keyed.frequency_request (RigFrequency::Path::Tx));
    // The command after it keeps the value and carries no request for another one.
    k.commands.clear ();
    configuration_->transceiver_ptt (false);
    QVERIFY (!k.commands.isEmpty ());
    QCOMPARE (k.commands.first ().tx_frequency (), newer);
    QVERIFY (!k.commands.first ().frequency_request (RigFrequency::Path::Tx));
    // The request in flight completes, and the newer one follows it.
    k.answer (dispatched);
    QCOMPARE (k.failures, 0);
  }

  void modeStaysWithTheRequestsOfANominalQsyUntilOneIsEstablished_data ()
  {
    QTest::addColumn<bool> ("replaced");
    QTest::addColumn<bool> ("radioInMode");
    QTest::newRow ("same-request") << false << false;
    QTest::newRow ("replaced-while-deferred") << true << false;
    QTest::newRow ("radio-reports-the-mode-while-deferred") << true << true;
  }

  // The transceiver holds the mode while its request is deferred, so every
  // request for the path carries it until one is established, unless the
  // radio has already reported the mode.
  void modeStaysWithTheRequestsOfANominalQsyUntilOneIsEstablished ()
  {
    QFETCH (bool, replaced);
    QFETCH (bool, radioInMode);
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_none, 14074000};
    dialog ().data_mode_ = Configuration::data_mode_data;
    QVERIFY (configuration_->radio_mode_ready ());
    QVERIFY (configuration_->transceiver_frequency (
      14075500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QCOMPARE (k.commands.last ().mode (), Transceiver::DIG_U);
    QVERIFY (!configuration_->radio_mode_ready ());
    k.answer (RigFrequency::Outcome::Deferred);
    if (radioInMode)
      {
        dialog ().handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed},
                                      dialog ().transceiver_command_number_);
        QVERIFY (configuration_->radio_mode_ready ());
      }
    if (replaced)
      QVERIFY (configuration_->transceiver_frequency (
        14075600, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    dialog ().frequency_adapter_.resume_deferred ();
    dialog ().dispatch_frequencies ();
    QVERIFY (k.commands.last ().frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (k.commands.last ().mode (),
              radioInMode ? Transceiver::UNK : Transceiver::DIG_U);
    QCOMPARE (configuration_->radio_mode_ready (), radioInMode);
    auto const sent = k.commands.size ();
    k.answer ();
    // The retry carried the mode, so nothing is sent on its own.
    QCOMPARE (k.commands.size (), sent);
    // The mode went out with the established request: a later correction has none.
    QVERIFY (configuration_->transceiver_frequency (
      14075700, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QVERIFY (k.commands.last ().frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (k.commands.last ().mode (), Transceiver::UNK);
    QCOMPARE (k.failures, 0);
  }

  // A changed station offset can put the radio on a frequency that it refuses.
  void aRefusedReceiveFrequencyHoldsTransmission ()
  {
    auto& d = dialog ();
    Keying k {*configuration_, d, TransceiverFactory::split_mode_none, 14074000};
    auto const nominal = RigFrequencyChangePolicy::ChangeKind::NominalQsy;
    QVERIFY (configuration_->transceiver_frequency (14074000, nominal));
    k.answer ();
    QVERIFY (configuration_->radio_mode_ready ());

    d.stations_.station_list ({{QStringLiteral ("20m"), 56000000, {}}});
    QVERIFY (configuration_->transceiver_frequency (14074000, nominal));
    auto const refuse = [&] {
      auto const request = k.commands.last ().frequency_request (RigFrequency::Path::Rx);
      QCOMPARE (request.target, Radio::Frequency {70074000});
      RigFrequency::Result result {request, RigFrequency::Outcome::Pending, RigFrequency::Basis::Retained, 14074000};
      d.handle_frequency_result (result);
      result.outcome = RigFrequency::Outcome::Deferred;
      result.refused = true;
      d.handle_frequency_result (result);
    };
    auto const retry = [&] {
      d.frequency_adapter_.resume_deferred ();
      d.dispatch_frequencies ();
    };
    auto const held = [&] {
      return configuration_->refused_rx_frequency () == 70074000 && !configuration_->radio_mode_ready ();
    };
    refuse ();
    QVERIFY (held ());
    auto const sent = k.commands.size ();
    configuration_->transceiver_ptt (true);
    configuration_->transceiver_tune (true);
    QCOMPARE (k.commands.size (), sent);
    retry ();
    QVERIFY (held ());
    refuse ();
    QVERIFY (held ());

    d.stations_.station_list ({});
    QVERIFY (configuration_->transceiver_frequency (14074000, nominal));
    QVERIFY (held ());
    retry ();
    k.answer ();
    QCOMPARE (configuration_->refused_rx_frequency (), Radio::Frequency {0});
    QVERIFY (configuration_->radio_mode_ready ());
    configuration_->transceiver_ptt (true);
    QVERIFY (k.commands.last ().ptt ());
    configuration_->transceiver_ptt (false);
    QCOMPARE (k.failures, 0);
  }

  void aStationOffsetChangeHoldsTransmissionUntilBothFrequenciesFollow_data ()
  {
    QTest::addColumn<int> ("splitMode");
    QTest::newRow ("none") << int (TransceiverFactory::split_mode_none);
    QTest::newRow ("rig") << int (TransceiverFactory::split_mode_rig);
    QTest::newRow ("fake it") << int (TransceiverFactory::split_mode_emulate);
  }

  void aStationOffsetChangeHoldsTransmissionUntilBothFrequenciesFollow ()
  {
    QFETCH (int, splitMode);
    bool const split = splitMode != TransceiverFactory::split_mode_none;
    auto& d = dialog ();
    auto const nominal = RigFrequencyChangePolicy::ChangeKind::NominalQsy;
    Keying k {*configuration_, d, splitMode, 14074000};
    QVERIFY (configuration_->transceiver_frequency (14074000, nominal));
    k.answer ();
    if (split)
      {
        QVERIFY (configuration_->transceiver_tx_frequency (14073500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
        k.answer ();
      }
    QVERIFY (configuration_->radio_mode_ready ());

    // One request from before the change is still on its way.
    QVERIFY (configuration_->transceiver_frequency (14075000, nominal));
    auto const before = k.commands.last ();
    d.stations_.station_list ({{QStringLiteral ("20m"), 1000000, {}}});
    configuration_->hold_tx_for_station_offset ();
    QVERIFY (configuration_->dial_resend_needed ());
    auto const sent = k.commands.size ();
    configuration_->transceiver_ptt (true);
    QCOMPARE (k.commands.size (), sent);
    k.answer (before);
    QVERIFY (configuration_->tx_start_held ());
    QVERIFY (configuration_->dial_resend_needed ());

    // The receive frequency alone does not do: a key-down would carry the old transmit frequency.
    if (split)
      {
        QVERIFY (configuration_->transceiver_frequency (14075000, nominal));
        k.answer ();
        QVERIFY (configuration_->tx_start_held ());
        QVERIFY (configuration_->dial_resend_needed ());
      }

    QVERIFY (configuration_->transceiver_frequency (14075000, nominal));
    auto const rx = k.commands.last ();
    configuration_->resend_tx_frequency ();
    auto const tx = k.commands.last ();
    QVERIFY (!configuration_->dial_resend_needed ());
    k.answer (rx);
    QVERIFY (configuration_->radio_mode_ready ());
    configuration_->transceiver_ptt (true);
    QVERIFY (k.commands.last ().ptt ());
    if (split) QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {15073500});
    configuration_->transceiver_ptt (false);
    if (split) k.answer (tx);
    QCOMPARE (k.failures, 0);

    // The radio may come back on the frequency of the old offset.
    d.stations_.station_list ({});
    configuration_->hold_tx_for_station_offset ();
    d.mark_rig_offline ();
    QVERIFY (configuration_->tx_start_held () && !configuration_->radio_mode_ready ());
    configuration_->transceiver_frequency (14075000, nominal);
    configuration_->resend_tx_frequency ();
    for (int i = k.commands.size () - (split ? 2 : 1); i >= 0 && i < k.commands.size (); ++i) k.answer (k.commands.at (i));
    QVERIFY (!configuration_->tx_start_held ());
    d.stations_.station_list ({});
  }

  // A mode change that waits for an Rx correction the transceiver defers is
  // held with it. The correction's retry carries no mode, so the mode is sent
  // on its own once the request is established.
  void modeIsSentOnItsOwnWhenADeferredCorrectionIsEstablished ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_none, 14074000};
    dialog ().data_mode_ = Configuration::data_mode_data;
    dialog ().radio_mode_policy_.configure (Transceiver::DIG_U);
    dialog ().radio_mode_policy_.prepare (dialog ().transceiver_command_number_);
    QVERIFY (!configuration_->radio_mode_ready () && !configuration_->radio_mode_yielded ());
    QVERIFY (configuration_->transceiver_frequency (
      14075500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QCOMPARE (k.commands.last ().mode (), Transceiver::UNK);
    k.answer (RigFrequency::Outcome::Deferred);
    dialog ().frequency_adapter_.resume_deferred ();
    dialog ().dispatch_frequencies ();
    QVERIFY (k.commands.last ().frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (k.commands.last ().mode (), Transceiver::UNK);
    auto const sent = k.commands.size ();
    k.answer ();
    QCOMPARE (k.commands.size (), sent + 1);
    QCOMPARE (k.commands.last ().mode (), Transceiver::DIG_U);
    QVERIFY (!k.commands.last ().frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (k.failures, 0);
  }

  void noExtraModeCommandWhenTheQsyIsEstablishedAtOnce ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_none, 14074000};
    dialog ().data_mode_ = Configuration::data_mode_data;
    QVERIFY (configuration_->transceiver_frequency (
      14075500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    auto const sent = k.commands.size ();
    k.answer ();
    QCOMPARE (k.commands.size (), sent);
  }

  // The key-down does not apply a queued Rx frequency: the normal dispatch
  // holds a queued nominal QSY while transmitting is requested.
  void keyingLeavesAQueuedRxFrequencyToTheNormalDispatch ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_none, 14074000};
    auto const inFlight = Radio::Frequency {14075500};
    auto const newer = Radio::Frequency {14076500};
    QVERIFY (configuration_->transceiver_frequency (
      inFlight, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QVERIFY (configuration_->transceiver_frequency (
      newer, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    auto const keyed = k.commands.last ();
    QVERIFY (keyed.ptt ());
    QVERIFY (!keyed.rx_frequency_command ());
    QVERIFY (!keyed.frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (keyed.frequency (), Radio::Frequency {14074000});
    configuration_->transceiver_ptt (false);
    QCOMPARE (k.failures, 0);
  }

  // With an Rx request on record and VFO A where it put it, the keying command
  // carries the requested Tx frequency, and it does so on every key-down.
  void keyingWithAnRxRequestRestoresTheRequestedTxEachTime ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    auto const requested = Radio::Frequency {14076000};
    QVERIFY (configuration_->transceiver_frequency (
      14074500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    k.answer ();
    QVERIFY (configuration_->transceiver_tx_frequency (
      requested, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    for (int round = 0; round < 2; ++round)
      {
        dialog ().cached_rig_state_.tx_frequency (requested + 3000 + 1000 * round);
        k.commands.clear ();
        configuration_->transceiver_ptt (true);
        QVERIFY (!k.commands.isEmpty ());
        QVERIFY (k.commands.last ().ptt ());
        QCOMPARE (k.commands.last ().tx_frequency (), requested);
        configuration_->transceiver_ptt (false);
      }
    QCOMPARE (k.failures, 0);
  }

  // Without a transport: while an Rx request is unfinished VFO A is judged by
  // the radio's last report, not by the cached value (the request's target).
  void keyingJudgesVfoAByTheRadiosReportWhileAnRxRequestIsUnfinished ()
  {
    auto& d = dialog ();
    d.rig_params_.split_mode = TransceiverFactory::split_mode_rig;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.rig_changed_ = d.rig_is_dummy_ = false;
    Transceiver::TransceiverState observed;
    observed.online (true);
    observed.frequency (14074000);
    d.cached_rig_state_ = observed;
    QVector<Transceiver::TransceiverState> commands;
    QObject capture;
    connect (&d, &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& state, unsigned) { commands.push_back (state); });
    auto answer = [&d] (Transceiver::TransceiverState const& command)
      {
        for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx})
          if (auto const request = command.frequency_request (path))
            d.handle_frequency_result ({request, RigFrequency::Outcome::Established,
                                        RigFrequency::Basis::Readback, request.target});
      };
    auto const tx = Radio::Frequency {14076000};
    auto const moved = Radio::Frequency {14079000};
    QVERIFY (configuration_->transceiver_frequency (
      14074500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    answer (commands.last ());
    QVERIFY (configuration_->transceiver_tx_frequency (
      tx, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    answer (commands.last ());
    // A newer Rx request is dispatched and not answered.
    QVERIFY (configuration_->transceiver_frequency (
      14075500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    auto const target = commands.last ().frequency ();
    auto key = [&] (Radio::Frequency vfoA)
      {
        d.rig_rx_frequency_ = vfoA;
        d.cached_rig_state_.tx_frequency (moved);
        commands.clear ();
        configuration_->transceiver_ptt (true);
        auto const keyed = commands.isEmpty () ? Radio::Frequency {0}
                                               : commands.last ().tx_frequency ();
        configuration_->transceiver_ptt (false);
        return keyed;
      };
    // VFO A is at the request's target: the plan is followed, Tx is restored.
    QCOMPARE (key (target), tx);
    // The operator moved VFO A away: the key-down keeps what the radio shows.
    QCOMPARE (key (target + 500000), moved);
    // No report yet: the cached value (the target) is used.
    QCOMPARE (key (0), tx);
  }

  void keyingLeavesTheFrequenciesAloneInNormalOperation_data ()
  {
    QTest::addColumn<int> ("splitMode");
    QTest::newRow ("split-none") << int (TransceiverFactory::split_mode_none);
    QTest::newRow ("split-rig") << int (TransceiverFactory::split_mode_rig);
    QTest::newRow ("split-fake-it") << int (TransceiverFactory::split_mode_emulate);
  }

  // Without a transport, for split off and on: when every request has been
  // answered, the PTT-on and PTT-off commands carry the frequencies the
  // commands before them carried. Fake It differs from Rig only below this
  // layer, in EmulateSplitTransceiver, which this test does not reach.
  void keyingLeavesTheFrequenciesAloneInNormalOperation ()
  {
    QFETCH (int, splitMode);
    bool const split = splitMode != int (TransceiverFactory::split_mode_none);
    auto& d = dialog ();
    d.rig_params_.split_mode = TransceiverFactory::SplitMode (splitMode);
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.rig_changed_ = d.rig_is_dummy_ = false;
    Transceiver::TransceiverState observed;
    observed.online (true);
    observed.frequency (14074000);
    d.cached_rig_state_ = observed;
    QVector<Transceiver::TransceiverState> commands;
    QObject capture;
    connect (&d, &Configuration::impl::set_transceiver, &capture,
      [&] (Transceiver::TransceiverState const& state, unsigned) { commands.push_back (state); });
    auto answer = [&d] (Transceiver::TransceiverState const& command)
      {
        for (auto path : {RigFrequency::Path::Rx, RigFrequency::Path::Tx})
          if (auto const request = command.frequency_request (path))
            d.handle_frequency_result ({request, RigFrequency::Outcome::Established,
                                        RigFrequency::Basis::Readback, request.target});
      };
    auto const rx = Radio::Frequency {14074500};
    auto const tx = split ? Radio::Frequency {14076000} : Radio::Frequency {0};
    QVERIFY (configuration_->transceiver_frequency (
      rx, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QVERIFY (!commands.isEmpty ());
    answer (commands.last ());
    QVERIFY (configuration_->transceiver_tx_frequency (
      tx, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    answer (commands.last ());
    commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!commands.isEmpty ());
    auto const keyed = commands.last ();
    QVERIFY (keyed.ptt ());
    QCOMPARE (keyed.frequency (), rx);
    QCOMPARE (keyed.tx_frequency (), tx);
    QCOMPARE (keyed.split (), split);
    commands.clear ();
    configuration_->transceiver_ptt (false);
    QVERIFY (!commands.isEmpty ());
    auto const unkeyed = commands.first ();
    QVERIFY (!unkeyed.ptt ());
    QCOMPARE (unkeyed.frequency (), rx);
    QCOMPARE (unkeyed.tx_frequency (), tx);
    QCOMPARE (unkeyed.split (), split);
  }

  void keyingKeepsTheRadiosTxAfterTheOperatorRetunedVfoA_data ()
  {
    QTest::addColumn<bool> ("withRxRequest");
    QTest::newRow ("with-rx-request") << true;
    QTest::newRow ("without-rx-request") << false;
  }

  void keyingKeepsTheRadiosTxAfterTheOperatorRetunedVfoA ()
  {
    QFETCH (bool, withRxRequest);
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    if (withRxRequest)
      {
        QVERIFY (configuration_->transceiver_frequency (
          14074500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
        k.answer ();
      }
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    // The operator changes band on the radio: both VFOs move, and the
    // application has issued no new request.
    auto const newTx = Radio::Frequency {21076000};
    dialog ().cached_rig_state_.frequency (21074000);
    dialog ().cached_rig_state_.tx_frequency (newTx);
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), newTx);
    configuration_->transceiver_ptt (false);
  }

  // The Rx request is established after the Tx request: VFO A is where the
  // application put it, so the override still applies.
  void keyingUsesTheRequestedTxFrequencyWhenAnRxRequestIsEstablishedAfterIt ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    auto const requested = Radio::Frequency {14076000};
    QVERIFY (configuration_->transceiver_tx_frequency (
      requested, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    QVERIFY (configuration_->transceiver_frequency (
      14074500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    k.answer ();
    dialog ().cached_rig_state_.tx_frequency (14079000);
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), requested);
    configuration_->transceiver_ptt (false);
    QCOMPARE (k.failures, 0);
  }

  // A Tx request accepted while VFO A is not known leaves no reference, so the
  // keying command keeps what the radio reports.
  void keyingDoesNotOverrideTxWhenTheRxReferenceIsUnknown ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 0};
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    // VFO A is still unknown when the radio's VFO B moves.
    auto const moved = Radio::Frequency {14079000};
    dialog ().cached_rig_state_.tx_frequency (moved);
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), moved);
    configuration_->transceiver_ptt (false);
  }

  void testPttKeysOnWhatTheRadioShows ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    auto const moved = Radio::Frequency {14079000};
    dialog ().cached_rig_state_.tx_frequency (moved);
    // The Test PTT button does not rewrite the command.
    dialog ().test_ptt_state_ = Configuration::impl::TestPttState::Active;
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), moved);
    dialog ().test_ptt_state_ = Configuration::impl::TestPttState::Idle;
    configuration_->transceiver_ptt (false);
  }

  void keyingWithoutSplitDoesNotApplyAQueuedRxFrequencyAfterADeferral ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_none, 14074000};
    auto const first = Radio::Frequency {14075500};
    auto const latest = Radio::Frequency {14076500};
    // The radio does not follow the first Rx frequency, so its request is deferred,
    // and a newer one is queued behind it.
    QVERIFY (configuration_->transceiver_frequency (
      first, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    k.answer (RigFrequency::Outcome::Deferred);
    QVERIFY (configuration_->transceiver_frequency (
      latest, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QVERIFY (!k.commands.last ().rx_frequency_command ());
    QVERIFY (!k.commands.last ().frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (k.commands.last ().frequency (), Radio::Frequency {14074000});
    QVERIFY (!k.commands.last ().split ());
    k.commands.clear ();
    configuration_->transceiver_ptt (false);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (!k.commands.first ().ptt ());
    QVERIFY (!k.commands.first ().rx_frequency_command ());
    QVERIFY (!k.commands.first ().frequency_request (RigFrequency::Path::Rx));
    QCOMPARE (k.commands.first ().frequency (), Radio::Frequency {14074000});
    QCOMPARE (k.failures, 0);
  }

  void keyingWithoutSplitKeepsTheVfoAThatTheOperatorTuned ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_none, 14074000};
    QVERIFY (configuration_->transceiver_frequency (
      14075000, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    k.answer ();
    // The operator turns VFO A on the radio; the finished request is not the plan.
    auto const tuned = Radio::Frequency {14079000};
    dialog ().cached_rig_state_.frequency (tuned);
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().frequency (), tuned);
    configuration_->transceiver_ptt (false);
  }

  void unsolicitedTxObservationDoesNotEnableSplitOrWriteOtherVfo_data ()
  {
    QTest::addColumn<quint64> ("inactive");
    QTest::addColumn<quint64> ("requested");
    QTest::newRow ("saved-B") << quint64 (147040000) << quint64 (0);
    QTest::newRow ("changed-B") << quint64 (145500000) << quint64 (0);
    QTest::newRow ("equal-A-B") << quint64 (144174000) << quint64 (0);
    QTest::newRow ("zero-B") << quint64 (0) << quint64 (0);
    QTest::newRow ("explicit-split") << quint64 (147040000) << quint64 (144175000);
    QTest::newRow ("explicit-equal-split") << quint64 (147040000) << quint64 (144174000);
  }

  void unsolicitedTxObservationDoesNotEnableSplitOrWriteOtherVfo ()
  {
    QFETCH (quint64, inactive);
    QFETCH (quint64, requested);

    class StartupVfoRig final : public TransceiverBase
    {
    public:
      StartupVfoRig (logger_type * log, Frequency b) : TransceiverBase {log, nullptr}, other {b} {}
      Frequency other;
      QStringList calls;
      Frequency keyed = 0;
      bool keyedSplit = false;
    private:
      int do_start () override
      {
        update_other_frequency (other);
        update_rx_frequency (144174000);
        update_split (false);
        return 0;
      }
      void do_stop () override {}
      void do_frequency (Frequency f, MODE, bool) override { update_rx_frequency (f); }
      void do_tx_frequency (Frequency f, MODE, bool) override
      {
        calls << QStringLiteral ("SET_TX(%1)").arg (f);
        update_other_frequency (f);
        update_split (f != 0);
        if (f) other = f;
      }
      void do_mode (MODE m) override { update_mode (m); }
      void do_ptt (bool on) override
      {
        if (on)
          {
            calls << QStringLiteral ("PTT_ON");
            keyedSplit = state ().split ();
            keyed = keyedSplit ? other : state ().frequency ();
          }
        update_PTT (on);
      }
    };

    auto& d = dialog ();
    d.data_mode_ = Configuration::data_mode_none;
    d.rig_is_dummy_ = false;
    d.rig_params_.split_mode = requested
      ? TransceiverFactory::split_mode_rig : TransceiverFactory::split_mode_none;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.frequency_adapter_.new_connection ();
    auto const generation = d.frequency_adapter_.generation ();
    Transceiver::logger_type logger;
    StartupVfoRig rig {&logger, inactive};
    QVector<RigFrequency::Evidence> forwarded;
    QObject observer;
    connect (configuration_.get (), &Configuration::frequency_observation, &observer,
      [&] (RigFrequency::Evidence const& ev) { forwarded.push_back (ev); });
    connect (&rig, &Transceiver::frequency_observation, &observer, [&] (RigFrequency::Evidence ev) {
      if (!ev.generation && !ev.operation) ev.generation = generation;
      d.handle_frequency_observation (ev);
    });
    connect (&rig, &Transceiver::frequency_result, &observer, [&] (RigFrequency::Result const& res) {
      d.handle_frequency_result (res);
    });
    connect (&d, &Configuration::impl::set_transceiver, &rig, &TransceiverBase::set);

    rig.start (1);
    QVERIFY (!rig.state ().split ());
    // The passive observation must still reach consumers, without populating outgoing TX intent.
    bool sawTxObservation = false;
    for (auto const& ev : forwarded)
      if (ev.path == RigFrequency::Path::Tx && ev.value == inactive) sawTxObservation = true;
    QVERIFY (sawTxObservation);
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!d.cached_rig_state_.split ());

    // An unrelated untagged rig update and an RX QSY must not trigger split or B writes.
    d.transceiver_txvolume (0.5, true);
    QVERIFY (configuration_->transceiver_frequency (
      144174500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    if (requested)
      QVERIFY (configuration_->transceiver_tx_frequency (
        requested, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    configuration_->transceiver_ptt (true);
    configuration_->transceiver_ptt (false);
    d.rig_active_ = false;

    QVERIFY (rig.calls.contains (QStringLiteral ("PTT_ON")));
    QCOMPARE (rig.keyedSplit, requested != 0);
    QCOMPARE (rig.keyed, requested ? requested : quint64 (144174500));
    if (!requested)
      {
        QCOMPARE (rig.calls, QStringList {QStringLiteral ("PTT_ON")});
        QCOMPARE (rig.other, inactive);
      }
  }

  void externalSplitOffAfterOtherVfoObservationKeysSimplex ()
  {
    class SplitPollRig final : public TransceiverBase
    {
    public:
      explicit SplitPollRig (logger_type * log) : TransceiverBase {log, nullptr} {}
      QStringList calls;
      Frequency keyed = 0;
      bool keyedSplit = false;
      void external_split_off () { update_split (false); }
    private:
      int do_start () override
      {
        update_split (true);
        update_rx_frequency (28074000);
        update_other_frequency (28075000);
        return 0;
      }
      void do_stop () override {}
      void do_frequency (Frequency f, MODE, bool) override { update_rx_frequency (f); }
      void do_tx_frequency (Frequency f, MODE, bool) override
      {
        calls << QStringLiteral ("SET_TX(%1)").arg (f);
        update_other_frequency (f);
        update_split (f != 0);
      }
      void do_mode (MODE m) override { update_mode (m); }
      void do_ptt (bool on) override
      {
        if (on)
          {
            calls << QStringLiteral ("PTT_ON");
            keyedSplit = state ().split ();
            keyed = keyedSplit ? state ().tx_frequency () : state ().frequency ();
          }
        update_PTT (on);
      }
    };

    auto& d = dialog ();
    d.data_mode_ = Configuration::data_mode_none;
    d.rig_is_dummy_ = false;
    d.rig_params_.split_mode = TransceiverFactory::split_mode_none;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.frequency_adapter_.new_connection ();
    auto const generation = d.frequency_adapter_.generation ();
    Transceiver::logger_type logger;
    SplitPollRig rig {&logger};
    QObject observer;
    connect (&rig, &Transceiver::frequency_observation, &observer, [&] (RigFrequency::Evidence ev) {
      if (!ev.generation && !ev.operation) ev.generation = generation;
      d.handle_frequency_observation (ev);
    });
    connect (&rig, &Transceiver::frequency_result, &observer, [&] (RigFrequency::Result const& res) {
      d.handle_frequency_result (res);
    });
    connect (&d, &Configuration::impl::set_transceiver, &rig, &TransceiverBase::set);

    rig.start (1);
    QVERIFY (rig.state ().split ());
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {0});

    rig.external_split_off ();
    QVERIFY (!rig.state ().split ());
    configuration_->transceiver_ptt (true);
    configuration_->transceiver_ptt (false);
    d.rig_active_ = false;

    QCOMPARE (rig.calls, QStringList {QStringLiteral ("PTT_ON")});
    QVERIFY (!rig.keyedSplit);
    QCOMPARE (rig.keyed, Radio::Frequency {28074000});
  }

  void explicitSplitOffSurvivesLaterUnsolicitedOtherVfoObservation ()
  {
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    QVERIFY (configuration_->transceiver_tx_frequency (
      14075000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    QVERIFY (configuration_->transceiver_tx_frequency (
      0, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    QCOMPARE (dialog ().cached_rig_state_.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!dialog ().cached_rig_state_.split ());

    // An unsolicited VFO B report after explicit split-off (e.g., WSPR on TCI/OmniRig)
    // must not re-enable split on key-down or unrelated updates.
    auto const gen = configuration_->frequency_generation ();
    dialog ().handle_frequency_observation (
      {gen, 42, RigFrequency::Path::Tx, 14097000, RigFrequency::Basis::Readback, {}});
    QCOMPARE (dialog ().cached_rig_state_.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!dialog ().cached_rig_state_.split ());

    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {0});
    QVERIFY (!k.commands.last ().split ());
    configuration_->transceiver_ptt (false);
  }

  void reconnectFromSplitToSimplexDoesNotLeakPriorTxTarget ()
  {
    auto& d = dialog ();
    Keying k {*configuration_, d, TransceiverFactory::split_mode_rig, 14074000};
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {14076000});

    // Simulate reconnect into a new simplex session where the radio still has B=14.076.
    d.frequency_adapter_.new_connection ();
    d.mark_rig_offline ();
    d.cached_rig_state_ = Transceiver::TransceiverState {};
    d.rig_params_.split_mode = TransceiverFactory::split_mode_none;
    d.opened_rig_params_ = d.rig_params_;
    d.cached_rig_state_.online (true);
    auto const gen = configuration_->frequency_generation ();
    d.handle_frequency_observation (
      {gen, 1, RigFrequency::Path::Rx, 14074000, RigFrequency::Basis::Readback, {}});
    d.handle_frequency_observation (
      {gen, 2, RigFrequency::Path::Tx, 14076000, RigFrequency::Basis::Readback, {}});

    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {0});
    QVERIFY (!k.commands.last ().split ());
    configuration_->transceiver_ptt (false);
  }

  void modeYieldCancelsDeferredTxTarget ()
  {
    auto& d = dialog ();
    Keying k {*configuration_, d, TransceiverFactory::split_mode_rig, 14074000};
    d.data_mode_ = Configuration::data_mode_data;
    d.radio_mode_policy_.configure (Transceiver::DIG_U);
    d.radio_mode_policy_.prepare (d.transceiver_command_number_);
    d.handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_ready ());
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer (RigFrequency::Outcome::Deferred);
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!d.cached_rig_state_.split ());
    QVERIFY (d.frequency_adapter_.snapshot (RigFrequency::Path::Tx).pending.has_value ());

    // Operator switches the radio to CW: mode control yields and cancels the deferred TX.
    d.handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_yielded ());
    QVERIFY (!d.frequency_adapter_.snapshot (RigFrequency::Path::Tx).pending.has_value ());
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!d.cached_rig_state_.split ());
  }

  void observationDrivenRigSplitManualBandChangeAndTestPtt_data ()
  {
    QTest::addColumn<bool> ("withRxRequest");
    QTest::newRow ("without-rx-request") << false;
    QTest::newRow ("with-rx-request") << true;
  }

  void observationDrivenRigSplitManualBandChangeAndTestPtt ()
  {
    using namespace RigFrequency;
    QFETCH (bool, withRxRequest);
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    auto& d = dialog ();
    auto const gen = configuration_->frequency_generation ();
    if (withRxRequest)
      {
        QVERIFY (configuration_->transceiver_frequency (
          14074500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
        k.answer ();
      }
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();

    // Operator changes band on the radio via production observation handler.
    d.handle_frequency_observation ({gen, 10, Path::Rx, 21074000, Basis::Readback, {}});
    d.handle_frequency_observation ({gen, 11, Path::Tx, 21076000, Basis::Readback, {}});
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {21076000});

    // Later period update while keyed carries a newly observed VFO B without TX write authority.
    d.handle_frequency_observation ({gen, 12, Path::Tx, 21077000, Basis::Readback, {}});
    k.commands.clear ();
    d.transceiver_period (15.);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {21077000});
    QVERIFY (!k.commands.last ().tx_frequency_command ());
    configuration_->transceiver_ptt (false);

    // Test PTT after moving B through the observation handler keys on what the radio shows.
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    d.handle_frequency_observation ({gen, 13, Path::Tx, 14079000, Basis::Readback, {}});
    d.test_ptt_state_ = Configuration::impl::TestPttState::Active;
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {14079000});
    QVERIFY (!k.commands.last ().tx_frequency_command ());
    d.test_ptt_state_ = Configuration::impl::TestPttState::Idle;
    configuration_->transceiver_ptt (false);
    QCOMPARE (k.failures, 0);
  }

  void observationDrivenUnknownRxReferenceKeepsObservedTx ()
  {
    using namespace RigFrequency;
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 0};
    auto& d = dialog ();
    auto const gen = configuration_->frequency_generation ();
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();
    d.handle_frequency_observation ({gen, 10, Path::Tx, 14079000, Basis::Readback, {}});
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {14079000});
    configuration_->transceiver_ptt (false);
  }

  void rigSplitExternalPhysicalSplitOffOrdinaryPttVsTestPtt ()
  {
    using namespace RigFrequency;
    Keying k {*configuration_, dialog (), TransceiverFactory::split_mode_rig, 14074000};
    auto& d = dialog ();
    auto const gen = configuration_->frequency_generation ();
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    k.answer ();

    // Operator turns physical split OFF on the radio while VFO A stays on plan.
    Transceiver::TransceiverState rig_state;
    rig_state.online (true);
    rig_state.frequency (14074000);
    rig_state.tx_frequency (14076000);
    rig_state.split (false);
    d.handle_transceiver_update (rig_state, d.transceiver_command_number_);

    // Test PTT honors the radio's current simplex arrangement.
    d.test_ptt_state_ = Configuration::impl::TestPttState::Active;
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {0});
    QVERIFY (!k.commands.last ().split ());
    QVERIFY (!k.commands.last ().tx_frequency_command ());
    d.test_ptt_state_ = Configuration::impl::TestPttState::Idle;
    configuration_->transceiver_ptt (false);

    // Ordinary PTT with VFO A still on plan deliberately re-establishes split.
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {14076000});
    QVERIFY (k.commands.last ().split ());
    QVERIFY (k.commands.last ().tx_frequency_command ());
    configuration_->transceiver_ptt (false);

    // If operator turns split OFF and also moves VFO A off plan, ordinary PTT stays simplex.
    d.handle_transceiver_update (rig_state, d.transceiver_command_number_);
    d.handle_frequency_observation ({gen, 20, Path::Rx, 21074000, Basis::Readback, {}});
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {0});
    QVERIFY (!k.commands.last ().split ());
    QVERIFY (!k.commands.last ().tx_frequency_command ());
    configuration_->transceiver_ptt (false);
    rig_state.frequency (21074000);
    rig_state.tx_frequency (21076000);
    rig_state.split (true);
    d.handle_transceiver_update (rig_state, d.transceiver_command_number_);
    d.handle_frequency_observation ({gen, 21, Path::Tx, 21076000, Basis::Readback, {}});
    k.commands.clear ();
    configuration_->transceiver_ptt (true);
    QVERIFY (!k.commands.isEmpty ());
    QVERIFY (k.commands.last ().ptt ());
    QVERIFY (k.commands.last ().split ());
    QCOMPARE (k.commands.last ().tx_frequency (), Radio::Frequency {21076000});
    configuration_->transceiver_ptt (false);
  }

  void fakeItManualTuneWhileKeyedAndDelayedRestore ()
  {
    using namespace RigFrequency;
    class FakeItRig final : public TransceiverBase
    {
    public:
      explicit FakeItRig (logger_type * logger) : TransceiverBase {logger, nullptr} {}
      bool delayed_rx = false;
      Radio::Frequency dial = 14074000;
      int rx_writes = 0;
      void emit_dial (Radio::Frequency value)
      {
        dial = value;
        update_rx_frequency (value, Basis::Readback);
      }
      void emit_parked_b (Radio::Frequency value)
      {
        update_other_frequency (value, Basis::Readback);
      }
    private:
      int do_start () override { emit_dial (14074000); return 0; }
      void do_stop () override {}
      void do_frequency (Frequency value, MODE, bool) override
      {
        ++rx_writes;
        dial = value;
        if (!delayed_rx) update_rx_frequency (value, Basis::Readback);
      }
      void do_tx_frequency (Frequency, MODE, bool) override {}
      void do_mode (MODE mode) override { update_mode (mode); }
      void do_ptt (bool on) override { update_PTT (on); }
      bool frequency_readback_expected (Path, Frequency) const override { return true; }
    };

    auto& d = dialog ();
    d.rig_params_.rig_name = QStringLiteral ("Elecraft K3");
    d.rig_params_.split_mode = TransceiverFactory::split_mode_emulate;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = true;
    d.cached_rig_state_ = {};
    d.cached_rig_state_.online (true);
    d.cached_rig_state_.frequency (14074000);
    d.frequency_adapter_.new_connection ();
    auto const gen = d.frequency_adapter_.generation ();

    Transceiver::logger_type logger;
    auto * raw = new FakeItRig {&logger};
    EmulateSplitTransceiver rig {&logger, std::unique_ptr<Transceiver> {raw}};
    QObject guard;
    connect (&d, &Configuration::impl::set_transceiver, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) { rig.set (s, seq); });
    connect (&rig, &Transceiver::frequency_result, &guard,
             [&] (Result const& r) { d.handle_frequency_result (r); });
    connect (&rig, &Transceiver::frequency_observation, &guard,
             [&] (Evidence ev) {
               if (!ev.generation && !ev.operation) ev.generation = gen;
               d.handle_frequency_observation (ev);
             });
    connect (&rig, &Transceiver::update, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) { d.handle_transceiver_update (s, seq); });

    rig.start (1);
    // Passive parked VFO B from wrapped rig while unkeyed is dropped by EmulateSplitTransceiver.
    raw->emit_parked_b (147040000);
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {0});

    // Establish Fake It TX target and key down.
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    configuration_->transceiver_ptt (true);
    QCOMPARE (raw->dial, Radio::Frequency {14076000});

    // Operator manually tunes the active dial to 14.079 MHz while keyed, then changes TX volume.
    raw->emit_dial (14079000);
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {14079000});
    d.transceiver_txvolume (0.5, true);
    QCOMPARE (raw->dial, Radio::Frequency {14079000});

    // Unkey with delayed RX restoration, issue a newer TX target, then deliver a late TX report.
    raw->delayed_rx = true;
    configuration_->transceiver_ptt (false);
    QVERIFY (configuration_->transceiver_tx_frequency (
      14077000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {14077000});
    raw->emit_dial (14079000); // late remapped Path::Tx before RX restoration evidence
    QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {14077000});

    d.rig_active_ = false;
  }

private:
  class DeferredSplitRig final : public TransceiverBase
  {
  public:
    explicit DeferredSplitRig (logger_type * logger) : TransceiverBase {logger, nullptr} {}
    bool defer_tx_writes = true;
    bool enable_split_before_defer = true;
    std::optional<TransceiverState> keyed_state;
    int tx_writes = 0;
    Radio::Frequency last_tx_written = 0;
    void observe_parked_b (Radio::Frequency value)
    {
      update_other_frequency (value, RigFrequency::Basis::Readback);
    }
    void report_split (bool on)
    {
      update_split (on);
      update_complete (true);
    }
    void settle ()
    {
      for (int i = 0; i < 3; ++i) update_complete (true);
    }
  private:
    int do_start () override
    {
      update_split (false);
      update_rx_frequency (14074000, RigFrequency::Basis::Readback);
      update_mode (Transceiver::DIG_U);
      return 1; // 10 Hz resolution for quantized readback testing
    }
    void do_stop () override {}
    void do_frequency (Frequency value, MODE, bool) override
    {
      update_rx_frequency (value, RigFrequency::Basis::Readback);
    }
    void do_tx_frequency (Frequency value, MODE, bool force) override
    {
      ++tx_writes;
      last_tx_written = value;
      if (defer_tx_writes && !force && value)
        {
          if (enable_split_before_defer) update_split (true);
          defer_frequency (RigFrequency::Path::Tx);
          return;
        }
      update_split (value != 0);
      update_other_frequency (value ? value - 4 : 0, RigFrequency::Basis::Readback); // quantized readback
    }
    void do_mode (MODE mode) override { update_mode (mode); }
    void do_ptt (bool on) override
    {
      if (on) keyed_state = state ();
      update_PTT (on);
    }
    bool frequency_readback_expected (RigFrequency::Path, Frequency) const override { return true; }
  };

  void connectDeferredSplitRig (DeferredSplitRig& rig, QObject& guard, QVector<RigFrequency::Result> * held_results)
  {
    using namespace RigFrequency;
    auto& d = dialog ();
    d.rig_params_.rig_name = QStringLiteral ("Elecraft K3");
    d.rig_params_.split_mode = TransceiverFactory::split_mode_rig;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = true;
    d.data_mode_ = Configuration::data_mode_data;
    d.cached_rig_state_ = {};
    d.cached_rig_state_.online (true);
    d.cached_rig_state_.frequency (14074000);
    d.frequency_adapter_.new_connection ();
    d.rig_resolution_ = 1;
    d.frequency_adapter_.resolution (FrequencyAdapter::resolution_hz (1));
    d.radio_mode_policy_ = {};
    d.radio_mode_policy_.configure (Transceiver::DIG_U);
    d.radio_mode_policy_.prepare (++d.transceiver_command_number_);
    d.handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    auto const gen = d.frequency_adapter_.generation ();
    connect (&d, &Configuration::impl::set_transceiver, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) { rig.set (s, seq); });
    connect (&rig, &Transceiver::frequency_result, &guard,
             [&d, held_results] (Result const& r) {
               if (held_results) held_results->append (r);
               else d.handle_frequency_result (r);
             });
    connect (&rig, &Transceiver::frequency_observation, &guard,
             [&d, gen] (Evidence ev) {
               if (!ev.generation && !ev.operation) ev.generation = gen;
               d.handle_frequency_observation (ev);
             });
    connect (&rig, &Transceiver::update, &guard,
             [&d] (Transceiver::TransceiverState const& state, unsigned sequence) {
               d.handle_transceiver_update (state, sequence);
             });
    rig.start (1);
    rig.observe_parked_b (147040000);
  }

private slots:
  void establishedSimplexDisablesExternalSplitOnlyOnPlan ()
  {
    using namespace RigFrequency;
    Transceiver::logger_type logger;
    DeferredSplitRig rig {&logger};
    QObject guard;
    auto& d = dialog ();
    connectDeferredSplitRig (rig, guard, nullptr);
    QVERIFY (configuration_->transceiver_tx_frequency (
      0, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QVERIFY (d.frequency_adapter_.snapshot (Path::Tx).established);
    rig.observe_parked_b (14076000);
    rig.report_split (true);

    d.set_test_ptt_state (Configuration::impl::TestPttState::Active);
    configuration_->transceiver_ptt (true);
    QVERIFY (rig.keyed_state && rig.keyed_state->split ());
    d.stop_test_ptt ();

    rig.keyed_state.reset ();
    configuration_->transceiver_ptt (true);
    QVERIFY (rig.keyed_state && !rig.keyed_state->split ());
    configuration_->transceiver_ptt (false);

    rig.keyed_state.reset ();
    rig.report_split (true);
    d.handle_frequency_observation ({configuration_->frequency_generation (), 20, Path::Rx,
                                     21074000, Basis::Readback, {}});
    configuration_->transceiver_ptt (true);
    QVERIFY (rig.keyed_state && rig.keyed_state->split ());
    configuration_->transceiver_ptt (false);
    d.rig_active_ = false;
  }

  void splitTargetIsAppliedBeforeKeyDown_data ()
  {
    QTest::addColumn<bool> ("queuedSplitOff");
    QTest::newRow ("RX-and-TX-results-in-flight") << false;
    QTest::newRow ("queued-split-off-after-partial-split") << true;
  }

  void splitTargetIsAppliedBeforeKeyDown ()
  {
    using namespace RigFrequency;
    QFETCH (bool, queuedSplitOff);
    Transceiver::logger_type logger;
    DeferredSplitRig rig {&logger};
    QObject guard;
    QVector<Result> held;
    auto& d = dialog ();
    connectDeferredSplitRig (rig, guard, queuedSplitOff ? nullptr : &held);
    constexpr Radio::Frequency tx = 14076000;
    QVERIFY (configuration_->transceiver_tx_frequency (
      tx, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QVERIFY (rig.state ().split ());
    QCOMPARE (rig.state ().tx_frequency (), Radio::Frequency {147040000});
    QCOMPARE (rig.tx_writes, 1);
    if (queuedSplitOff)
      {
        QVERIFY (configuration_->transceiver_tx_frequency (
          0, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
        auto const plan = d.frequency_adapter_.snapshot (Path::Tx);
        QVERIFY (plan.queued);
        QCOMPARE (plan.queued->request.target, Radio::Frequency {0});
      }
    else
      {
        QVERIFY (configuration_->transceiver_frequency (
          14074500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
        QVERIFY (d.frequency_adapter_.snapshot (Path::Rx).pending);
        QVERIFY (d.frequency_adapter_.snapshot (Path::Tx).pending);
      }
    configuration_->transceiver_ptt (true);
    QVERIFY (rig.keyed_state);
    QCOMPARE (rig.keyed_state->split (), !queuedSplitOff);
    QCOMPARE (rig.keyed_state->tx_frequency (), queuedSplitOff ? 0 : tx - 4);
    QCOMPARE (rig.tx_writes, 2);
    configuration_->transceiver_ptt (false);
    d.rig_active_ = false;
  }

  void modeYieldKeepsTheCorrectDialAtNextKeyDown_data ()
  {
    QTest::addColumn<bool> ("externalSplit");
    QTest::addColumn<bool> ("holdResult");
    QTest::addColumn<bool> ("keyBeforeResult");
    QTest::newRow ("deferred-then-yield") << false << false << false;
    QTest::newRow ("test-PTT-then-yield") << false << true << false;
    QTest::newRow ("recovery-before-deferred") << false << true << true;
    QTest::newRow ("preserve-front-panel-split") << true << true << false;
    QTest::newRow ("front-panel-split-with-deferred-in-transit") << true << true << true;
  }

  void modeYieldKeepsTheCorrectDialAtNextKeyDown ()
  {
    using namespace RigFrequency;
    QFETCH (bool, externalSplit);
    QFETCH (bool, holdResult);
    QFETCH (bool, keyBeforeResult);
    Transceiver::logger_type logger;
    DeferredSplitRig rig {&logger};
    QObject guard;
    QVector<Result> held;
    auto& d = dialog ();
    connectDeferredSplitRig (rig, guard, holdResult ? &held : nullptr);
    rig.report_split (externalSplit);
    rig.enable_split_before_defer = !externalSplit;
    QVERIFY (configuration_->transceiver_tx_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QCOMPARE (rig.tx_writes, 1);
    QVERIFY (rig.state ().split ());
    constexpr Radio::Frequency parkedB = 147040000;
    QCOMPARE (rig.state ().tx_frequency (), parkedB);
    d.transceiver_txvolume (0.4, true);
    QCOMPARE (rig.tx_writes, 1);
    if (holdResult)
      {
        QVERIFY (!held.isEmpty ());
        QCOMPARE (held.last ().outcome, Outcome::Deferred);
        d.set_test_ptt_state (Configuration::impl::TestPttState::Active);
        configuration_->transceiver_ptt (true);
        QVERIFY (rig.keyed_state);
        if (externalSplit)
          {
            QVERIFY (rig.keyed_state->split ());
            QCOMPARE (rig.keyed_state->tx_frequency (), parkedB);
          }
        QCOMPARE (rig.tx_writes, 1);
      }
    d.handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_yielded ());
    QVERIFY (!rig.state ().ptt ());
    QVERIFY (!d.frequency_adapter_.snapshot (Path::Tx).pending);
    d.transceiver_txvolume (0.5, true);
    QCOMPARE (rig.tx_writes, 1);
    auto deliverResults = [&] {
      for (auto const& r : std::exchange (held, {})) d.handle_frequency_result (r);
    };
    if (!keyBeforeResult) deliverResults ();
    d.transceiver_txvolume (0.6, true);
    QCOMPARE (rig.tx_writes, 1);
    d.send_transceiver (Transceiver::DIG_U);
    d.handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_ready ());
    QCOMPARE (rig.tx_writes, 1);
    rig.keyed_state.reset ();
    configuration_->transceiver_ptt (true);
    QVERIFY (rig.keyed_state);
    QCOMPARE (rig.keyed_state->split (), externalSplit);
    auto const keyedDial = rig.keyed_state->split () ? rig.keyed_state->tx_frequency ()
                                                      : rig.keyed_state->frequency ();
    QCOMPARE (keyedDial, externalSplit ? parkedB : Radio::Frequency {14074000});
    auto const expectedWrites = externalSplit ? 1 : 2;
    QCOMPARE (rig.tx_writes, expectedWrites);
    if (!externalSplit) QCOMPARE (rig.last_tx_written, Radio::Frequency {0});
    if (keyBeforeResult) deliverResults ();
    d.transceiver_txvolume (0.7, true);
    configuration_->transceiver_ptt (false);
    QCOMPARE (rig.tx_writes, expectedWrites);
    d.rig_active_ = false;
  }

  void deferredTxVolumeAndModeYieldBackendWriteCount ()
  {
    using namespace RigFrequency;
    // Key-down applies the second TX request even when the previous TX readback was rounded.
    {
      Transceiver::logger_type logger;
      DeferredSplitRig rig {&logger};
      QObject guard;
      connectDeferredSplitRig (rig, guard, nullptr);
      auto& d = dialog ();
      rig.defer_tx_writes = false;
      QVERIFY (configuration_->transceiver_tx_frequency (
        14075000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
      rig.settle ();
      QCOMPARE (rig.tx_writes, 1);
      rig.defer_tx_writes = true;
      QVERIFY (configuration_->transceiver_tx_frequency (
        14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
      QCOMPARE (rig.tx_writes, 2);
      d.transceiver_txvolume (0.4, true);
      QCOMPARE (rig.tx_writes, 2);
      // Deliberate key-down applies the deferred target (force=true).
      configuration_->transceiver_ptt (true);
      QCOMPARE (rig.tx_writes, 3);
      QCOMPARE (rig.last_tx_written, Radio::Frequency {14076000});
      d.transceiver_txvolume (0.5, true);
      QCOMPARE (rig.tx_writes, 3);
      // Key-up intentionally resumes deferred requests, while volume still writes 0 times.
      configuration_->transceiver_ptt (false);
      QCOMPARE (rig.tx_writes, 4);
      d.transceiver_txvolume (0.6, true);
      QCOMPARE (rig.tx_writes, 4);
      d.rig_active_ = false;
    }

    // Confirmation can arrive after mode yield for a frequency the rig already applied.
    {
      Transceiver::logger_type logger;
      DeferredSplitRig rig {&logger};
      rig.defer_tx_writes = false;
      QObject guard;
      QVector<Result> held;
      connectDeferredSplitRig (rig, guard, &held);
      auto& d = dialog ();
      QVERIFY (configuration_->transceiver_tx_frequency (
        14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
      QCOMPARE (rig.tx_writes, 1);
      // Mode yields before the GUI sees the Established result.
      d.handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed},
                            d.transceiver_command_number_);
      QVERIFY (configuration_->radio_mode_yielded ());
      for (auto const& r : held) d.handle_frequency_result (r);
      QCOMPARE (d.cached_rig_state_.tx_frequency (), Radio::Frequency {14076000});
      d.transceiver_txvolume (0.5, true);
      QCOMPARE (rig.tx_writes, 1);
      d.rig_active_ = false;
    }
  }

  void pendingRxWithAudioAndVolumeUpdatesWritesOnce_data ()
  {
    QTest::addColumn<int> ("resolutionCode");
    QTest::addColumn<qint64> ("readbackDelta");
    QTest::newRow ("exact") << 0 << qint64 {0};
    QTest::newRow ("quantized-10hz") << 1 << qint64 {-4};
  }

  void pendingRxWithAudioAndVolumeUpdatesWritesOnce ()
  {
    using namespace RigFrequency;
    QFETCH (int, resolutionCode);
    QFETCH (qint64, readbackDelta);

    class DelayedRxRig final : public TransceiverBase
    {
    public:
      explicit DelayedRxRig (logger_type * logger, int res)
        : TransceiverBase {logger, nullptr}, res_code {res} {}
      int res_code = 0;
      int rx_writes = 0;
      Radio::Frequency last_rx_written = 0;
      void deliver_rx (Radio::Frequency value) { update_rx_frequency (value, Basis::Readback); }
    private:
      int do_start () override
      {
        update_rx_frequency (14074000, Basis::Readback);
        update_mode (Transceiver::DIG_U);
        return res_code;
      }
      void do_stop () override {}
      void do_frequency (Frequency value, MODE, bool) override
      {
        ++rx_writes;
        last_rx_written = value;
      }
      void do_tx_frequency (Frequency, MODE, bool) override {}
      void do_mode (MODE mode) override { update_mode (mode); }
      void do_ptt (bool on) override { update_PTT (on); }
      bool frequency_readback_expected (Path, Frequency) const override { return true; }
    };

    auto& d = dialog ();
    d.rig_params_.rig_name = QStringLiteral ("Elecraft K3");
    d.rig_params_.split_mode = TransceiverFactory::split_mode_none;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.data_mode_ = Configuration::data_mode_none;
    d.cached_rig_state_ = {};
    d.cached_rig_state_.online (true);
    d.cached_rig_state_.frequency (14074000);
    d.frequency_adapter_.new_connection ();
    d.rig_resolution_ = resolutionCode;
    d.frequency_adapter_.resolution (FrequencyAdapter::resolution_hz (resolutionCode));
    auto const gen = d.frequency_adapter_.generation ();

    Transceiver::logger_type logger;
    DelayedRxRig rig {&logger, resolutionCode};
    QVector<Result> forwarded_results;
    QObject guard;
    connect (&d, &Configuration::impl::set_transceiver, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) { rig.set (s, seq); });
    connect (&rig, &Transceiver::frequency_result, &guard,
             [&] (Result const& r) { d.handle_frequency_result (r); });
    connect (&rig, &Transceiver::frequency_observation, &guard,
             [&] (Evidence ev) {
               if (!ev.generation && !ev.operation) ev.generation = gen;
               d.handle_frequency_observation (ev);
             });
    connect (configuration_.get (), &Configuration::frequency_result, &guard,
             [&] (Result const& r) { forwarded_results.append (r); });

    rig.start (1);
    constexpr Radio::Frequency target = 14075000;
    auto const reported = Radio::Frequency (qint64 (target) + readbackDelta);

    // Issue QSY and keep its readback pending.
    QVERIFY (configuration_->transceiver_frequency (
      target, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QCOMPARE (rig.rx_writes, 1);
    QCOMPARE (rig.last_rx_written, target);
    QCOMPARE (d.cached_rig_state_.frequency (), Radio::Frequency {14074000});

    // Interleave period (audio_cmd) and volume updates while RX readback is delayed.
    d.transceiver_period (15.0);
    d.transceiver_txvolume (0.4, true);
    d.transceiver_period (30.0);
    d.transceiver_txvolume (0.5, true);
    QCOMPARE (rig.rx_writes, 1);
    for (auto const& r : forwarded_results)
      QVERIFY (r.outcome != Outcome::Deferred);

    // Deliver delayed readback: original RX request must establish with zero extra writes.
    rig.deliver_rx (reported);
    QCOMPARE (rig.rx_writes, 1);
    QVERIFY (!forwarded_results.isEmpty ());
    QCOMPARE (forwarded_results.last ().outcome, Outcome::Established);
    QCOMPARE (forwarded_results.last ().basis, Basis::Readback);
    QCOMPARE (d.cached_rig_state_.frequency (), reported);

    // Follow-up volume update after quantized settlement must also issue zero writes.
    d.transceiver_txvolume (0.6, true);
    QCOMPARE (rig.rx_writes, 1);
    d.rig_active_ = false;
  }

  void deferredRxAndModeYieldNeverReplayRxWrites_data ()
  {
    QTest::addColumn<bool> ("yieldBeforeDeferred");
    QTest::newRow ("deferred-then-yield") << false;
    QTest::newRow ("yield-before-deferred") << true;
  }

  void deferredRxAndModeYieldNeverReplayRxWrites ()
  {
    using namespace RigFrequency;
    QFETCH (bool, yieldBeforeDeferred);

    class DeferringRxRig final : public TransceiverBase
    {
    public:
      explicit DeferringRxRig (logger_type * logger) : TransceiverBase {logger, nullptr} {}
      int rx_writes = 0;
    private:
      int do_start () override
      {
        update_rx_frequency (14074000, Basis::Readback);
        update_mode (Transceiver::DIG_U);
        return 0;
      }
      void do_stop () override {}
      void do_frequency (Frequency, MODE, bool) override
      {
        ++rx_writes;
        defer_frequency (Path::Rx);
      }
      void do_tx_frequency (Frequency, MODE, bool) override {}
      void do_mode (MODE mode) override { update_mode (mode); }
      void do_ptt (bool on) override { update_PTT (on); }
      bool frequency_readback_expected (Path, Frequency) const override { return true; }
    };

    auto& d = dialog ();
    d.rig_params_.rig_name = QStringLiteral ("Elecraft K3");
    d.rig_params_.split_mode = TransceiverFactory::split_mode_none;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.data_mode_ = Configuration::data_mode_data;
    d.cached_rig_state_ = {};
    d.cached_rig_state_.online (true);
    d.cached_rig_state_.frequency (14074000);
    d.frequency_adapter_.new_connection ();
    d.rig_resolution_ = 0;
    d.frequency_adapter_.resolution (1);
    d.radio_mode_policy_ = {};
    d.radio_mode_policy_.configure (Transceiver::DIG_U);
    d.radio_mode_policy_.prepare (++d.transceiver_command_number_);
    d.handle_mode_status ({Transceiver::DIG_U, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);

    Transceiver::logger_type logger;
    DeferringRxRig rig {&logger};
    QVector<Result> held_results;
    QObject guard;
    connect (&d, &Configuration::impl::set_transceiver, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) { rig.set (s, seq); });
    connect (&rig, &Transceiver::frequency_result, &guard,
             [&] (Result const& r) {
               if (yieldBeforeDeferred) held_results.append (r);
               else d.handle_frequency_result (r);
             });
    rig.start (1);

    QVERIFY (configuration_->transceiver_frequency (
      14076000, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QCOMPARE (rig.rx_writes, 1);
    QCOMPARE (d.cached_rig_state_.frequency (), Radio::Frequency {14074000});

    // Volume update between deferral and yield issues zero RX writes.
    d.transceiver_txvolume (0.4, true);
    QCOMPARE (rig.rx_writes, 1);

    // Operator changes mode to CW -> yields mode control and cancels deferred RX.
    d.handle_mode_status ({Transceiver::CW, Transceiver::ModeStatusKind::Observed},
                          d.transceiver_command_number_);
    QVERIFY (configuration_->radio_mode_yielded ());
    d.transceiver_txvolume (0.5, true);
    QCOMPARE (rig.rx_writes, 1);

    for (auto const& r : held_results) d.handle_frequency_result (r);
    d.transceiver_txvolume (0.6, true);
    QCOMPARE (rig.rx_writes, 1);
    QCOMPARE (d.cached_rig_state_.frequency (), Radio::Frequency {14074000});
    d.rig_active_ = false;
  }

  void fakeItManualRxTuneWithVolumeRestoresManualDialOnUnkey ()
  {
    using namespace RigFrequency;
    class FakeItManualRxRig final : public TransceiverBase
    {
    public:
      explicit FakeItManualRxRig (logger_type * logger) : TransceiverBase {logger, nullptr} {}
      Radio::Frequency dial = 14074000;
      int rx_writes = 0;
      void manual_tune (Radio::Frequency value)
      {
        dial = value;
        update_rx_frequency (value, Basis::Readback);
      }
    private:
      int do_start () override { manual_tune (14074000); return 0; }
      void do_stop () override {}
      void do_frequency (Frequency value, MODE, bool) override
      {
        ++rx_writes;
        dial = value;
        update_rx_frequency (value, Basis::Readback);
      }
      void do_tx_frequency (Frequency, MODE, bool) override {}
      void do_mode (MODE mode) override { update_mode (mode); }
      void do_ptt (bool on) override { update_PTT (on); }
      bool frequency_readback_expected (Path, Frequency) const override { return true; }
    };

    auto& d = dialog ();
    d.rig_params_.rig_name = QStringLiteral ("Elecraft K3");
    d.rig_params_.split_mode = TransceiverFactory::split_mode_emulate;
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = d.have_rig_ = true;
    d.data_mode_ = Configuration::data_mode_none;
    d.cached_rig_state_ = {};
    d.cached_rig_state_.online (true);
    d.cached_rig_state_.frequency (14074000);
    d.frequency_adapter_.new_connection ();
    auto const gen = d.frequency_adapter_.generation ();

    Transceiver::logger_type logger;
    auto * raw = new FakeItManualRxRig {&logger};
    EmulateSplitTransceiver rig {&logger, std::unique_ptr<Transceiver> {raw}};
    QObject guard;
    connect (&d, &Configuration::impl::set_transceiver, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) { rig.set (s, seq); });
    connect (&rig, &Transceiver::frequency_result, &guard,
             [&] (Result const& r) { d.handle_frequency_result (r); });
    connect (&rig, &Transceiver::frequency_observation, &guard,
             [&] (Evidence ev) {
               if (!ev.generation && !ev.operation) ev.generation = gen;
               d.handle_frequency_observation (ev);
             });
    connect (&rig, &Transceiver::update, &guard,
             [&] (Transceiver::TransceiverState const& s, unsigned seq) {
               d.handle_transceiver_update (s, seq);
             });

    rig.start (1);
    QVERIFY (configuration_->transceiver_frequency (
      14075000, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QCOMPARE (raw->rx_writes, 1);
    QCOMPARE (raw->dial, Radio::Frequency {14075000});

    // Operator manually tunes RX dial to 14.079 MHz, followed by volume update.
    raw->manual_tune (14079000);
    d.transceiver_txvolume (0.4, true);
    QCOMPARE (raw->rx_writes, 1);
    QCOMPARE (raw->dial, Radio::Frequency {14079000});

    // Establish Fake It TX target, key down, change volume, then unkey.
    QVERIFY (configuration_->transceiver_tx_frequency (
      14077500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
    QCOMPARE (raw->rx_writes, 1);
    configuration_->transceiver_ptt (true);
    QCOMPARE (raw->rx_writes, 2);
    QCOMPARE (raw->dial, Radio::Frequency {14077500});
    d.transceiver_txvolume (0.5, true);
    QCOMPARE (raw->rx_writes, 2);
    configuration_->transceiver_ptt (false);
    QCOMPARE (raw->rx_writes, 3);
    QCOMPARE (raw->dial, Radio::Frequency {14079000});
    QCOMPARE (d.cached_rig_state_.frequency (), Radio::Frequency {14079000});
    d.rig_active_ = false;
  }

  void tciSimplexGreetingAndQsyStaySimplexAtKeyDown ()
  {
    session_.reset (new FrequencySession {*configuration_});
    auto& s = *session_;
    s.appliedRx = 14074000;
    s.appliedTx = 14075000;
    QVERIFY (s.server.listen ());
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    ui ().CAT_port_combo_box->setEditText (QString {"127.0.0.1:%1"}.arg (s.server.port ()));
    ui ().PTT_CAT_radio_button->setChecked (true);
    ui ().split_none_radio_button->setChecked (true);
    ui ().tci_audio_check_box->setChecked (false);
    ui ().CAT_poll_interval_spin_box->setValue (0);
    dialog ().rig_params_ = dialog ().gather_rig_data ();
    dialog ().rig_is_dummy_ = false;
    QVERIFY (dialog ().open_rig ());
    s.frequency.setConnectionGeneration (configuration_->frequency_generation ());
    QVERIFY (s.server.wait_for ([&] { return s.previous.online || !s.failures.isEmpty (); }, 7000));
    QVERIFY (s.previous.online && s.failures.isEmpty ());

    // Greeting reported vfo:0,1,14075000 while Split Operation is None.
    QCOMPARE (dialog ().cached_rig_state_.tx_frequency (), Radio::Frequency {0});
    QVERIFY (!dialog ().cached_rig_state_.split ());
    auto const fromClient = TciSimServer::Direction::ClientToServer;
    auto cursor = s.server.cursor ();
    TciSimServer::Message startupSplit;
    QVERIFY (s.server.wait_for ([&] {
      return s.server.consume (&cursor, fromClient, "split_enable", &startupSplit);
    }, 5000));
    QCOMPARE (startupSplit.raw, QStringLiteral ("split_enable:false"));

    // Perform an RX QSY, then key and unkey.
    QVERIFY (configuration_->transceiver_frequency (
      14074500, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
    QVERIFY (s.server.wait_for ([&] { return s.appliedRx == 14074500; }, 5000));
    configuration_->transceiver_ptt (true);
    QVERIFY (s.server.wait_for ([&] { return s.activity.rigPtt; }, 5000));
    configuration_->transceiver_ptt (false);
    QVERIFY (s.server.wait_for ([&] { return !s.activity.rigPtt; }, 5000));

    QCOMPARE (s.server.count (fromClient, "split_enable"), 1);
    for (auto const& msg : s.server.messages (fromClient, "vfo"))
      QVERIFY2 (!(msg.args.size () == 3 && msg.args.at (1) == "1"),
                qPrintable (QStringLiteral ("Unexpected VFO B write: %1").arg (msg.raw)));
    QCOMPARE (s.appliedTx, Radio::Frequency {14075000});
    QVERIFY (s.failures.isEmpty ());
  }

  void networkLoginControlsFollowCapabilities ()
  {
    QVERIFY (ui ().network_credentials_group_box->isHidden ());
    ui ().rig_combo_box->setCurrentText ("Network without login fixture");
    QVERIFY (ui ().network_credentials_group_box->isHidden ());
    selectNetworkLogin ();
    QVERIFY (!ui ().network_credentials_group_box->isHidden ());
    QCOMPARE (ui ().network_username_label->buddy (), ui ().network_username_line_edit);
    QCOMPARE (ui ().network_password_label->buddy (), ui ().network_password_line_edit);
    QCOMPARE (ui ().network_password_line_edit->echoMode (), QLineEdit::Password);
    QVERIFY (!ui ().network_username_line_edit->accessibleName ().isEmpty ());
    QVERIFY (!ui ().network_password_line_edit->accessibleName ().isEmpty ());
    QVERIFY (ui ().remember_network_password_check_box->toolTip ().contains ("unencrypted"));
    QVERIFY (!ui ().remember_network_password_check_box->isChecked ());
  }

  void networkLoginGatherAndSameDestinationRebuild ()
  {
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("test-user");
    ui ().network_password_line_edit->setText ("test-password");
    for (int i = 0; i != 3; ++i) dialog ().set_rig_invariants ();
    auto const selected = dialog ().gather_rig_data ();
    QCOMPARE (selected.network_username, QString {"test-user"});
    QCOMPARE (selected.network_password, QString {"test-password"});
    auto changed = selected;
    changed.network_username = "other-user";
    QVERIFY (changed != selected);
    changed = selected;
    changed.network_password = "other-password";
    QVERIFY (changed != selected);
  }

  void networkPasswordIsSessionOnlyByDefault ()
  {
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("test-user");
    ui ().network_password_line_edit->setText ("test-password");
    acceptWithoutOpeningRig ();
    QCOMPARE (dialog ().rig_params_.network_password, QString {"test-password"});
    QCOMPARE (settings_->value ("Configuration/CATNetworkUsername").toString (), QString {"test-user"});
    QVERIFY (!settings_->contains ("Configuration/CATNetworkPassword"));
    QVERIFY (!settings_->value ("Configuration/CATNetworkRememberPassword").toBool ());
    dialog ().initialize_models ();
    QCOMPARE (ui ().network_password_line_edit->text (), QString {"test-password"});
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QCOMPARE (ui ().network_username_line_edit->text (), QString {"test-user"});
    QVERIFY (ui ().network_password_line_edit->text ().isEmpty ());
  }

  void networkPasswordRememberAndForget ()
  {
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("test-user");
    ui ().network_password_line_edit->setText ("test-password");
    ui ().remember_network_password_check_box->setChecked (true);
    acceptWithoutOpeningRig ();
    QCOMPARE (settings_->value ("Configuration/CATNetworkPassword").toString (), QString {"test-password"});
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QCOMPARE (ui ().network_password_line_edit->text (), QString {"test-password"});
    QVERIFY (ui ().remember_network_password_check_box->isChecked ());
    ui ().remember_network_password_check_box->setChecked (false);
    acceptWithoutOpeningRig ();
    QVERIFY (!settings_->contains ("Configuration/CATNetworkPassword"));
    QCOMPARE (dialog ().rig_params_.network_password, QString {"test-password"});
    dialog ().read_settings ();
    QVERIFY (dialog ().rig_params_.network_password.isEmpty ());
  }

  void radioTestInvalidatedByNetworkEdits_data ()
  {
    QTest::addColumn<QString> ("field");
    QTest::newRow ("username") << QStringLiteral ("username");
    QTest::newRow ("password") << QStringLiteral ("password");
#if HAVE_HAMLIB_STREAM_API
    QTest::newRow ("receive") << QStringLiteral ("receive");
    QTest::newRow ("transmit") << QStringLiteral ("transmit");
#endif
  }

  void radioTestInvalidatedByNetworkEdits ()
  {
    QFETCH (QString, field);
    selectNetworkLogin ();
    auto& d = dialog ();
    d.show ();
    d.data_mode_ = Configuration::data_mode_none;
    d.rig_params_ = d.opened_rig_params_ = d.gather_rig_data ();
    d.rig_active_ = true;
    Transceiver::TransceiverState observed;
    observed.online (true);
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.cat_test_state_, Theme::State::Active);
    QVERIFY (ui ().test_PTT_push_button->isEnabled ());
    ui ().test_PTT_push_button->click ();
    QVERIFY (d.cached_rig_state_.ptt ());
    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    if (field == "username") ui ().network_username_line_edit->setText ("new-user");
    else if (field == "password") ui ().network_password_line_edit->setText ("new-password");
    else if (field == "receive") ui ().hamlib_audio_rx_check_box->click ();
    else ui ().hamlib_audio_tx_check_box->click ();
    QVERIFY (!commands.isEmpty ());
    QVERIFY (!qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).ptt ());
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.cat_test_state_, Theme::State::Normal);
    QVERIFY (!ui ().test_PTT_push_button->isEnabled ());
  }

  void catIndicatorRecognizesRecoveredSavedProfile ()
  {
    selectNetworkLogin ();
    auto& d = dialog ();
    d.rig_params_ = d.gather_rig_data ();
    d.rig_params_.poll_interval = 0;
    d.initialize_models ();
    QVERIFY (d.presented_rig_params_ != d.rig_params_);
    d.opened_rig_params_ = d.rig_params_;
    d.rig_active_ = true;
    d.show ();
    Transceiver::TransceiverState observed;
    observed.online (true);
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.cat_test_state_, Theme::State::Active);
    QVERIFY (ui ().test_PTT_push_button->isEnabled ());
    QVERIFY (!d.rig_restart_required (d.gather_rig_data (), false));

    prepareForSettingsAcceptance ();
    QSignalSpy closing {configuration_.get (), &Configuration::transceiver_closing};
    d.accept ();
    QCOMPARE (d.result (), static_cast<int> (QDialog::Accepted));
    QVERIFY (!d.rig_restart_required (d.gather_rig_data (), false));
    QVERIFY (configuration_->transceiver_online ());
    QCOMPARE (closing.count (), 0);

    d.initialize_models ();
    d.show ();
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.cat_test_state_, Theme::State::Active);
    QVERIFY (ui ().test_PTT_push_button->isEnabled ());

    ui ().network_password_line_edit->setText ("edited-password");
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.cat_test_state_, Theme::State::Normal);
    QVERIFY (!ui ().test_PTT_push_button->isEnabled ());
    QVERIFY (d.rig_restart_required (d.gather_rig_data (), false));

    d.opened_rig_params_.network_port = QStringLiteral ("localhost:50002");
    ui ().network_password_line_edit->setText (d.rig_params_.network_password);
    d.handle_transceiver_update (observed, d.transceiver_command_number_);
    QCOMPARE (d.cat_test_state_, Theme::State::Normal);
    QVERIFY (!ui ().test_PTT_push_button->isEnabled ());
    QVERIFY (d.rig_restart_required (d.gather_rig_data (), false));
    d.rig_active_ = false;
  }

  void networkLoginCancelRestoresAcceptedPair ()
  {
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("accepted-user");
    ui ().network_password_line_edit->setText ("accepted-password");
    acceptWithoutOpeningRig ();
    ui ().network_username_line_edit->setText ("edited-user");
    ui ().network_password_line_edit->setText ("edited-password");
    ui ().remember_network_password_check_box->setChecked (true);
    dialog ().reject ();
    QCOMPARE (ui ().network_username_line_edit->text (), QString {"accepted-user"});
    QCOMPARE (ui ().network_password_line_edit->text (), QString {"accepted-password"});
    QVERIFY (!ui ().remember_network_password_check_box->isChecked ());
    QVERIFY (!settings_->contains ("Configuration/CATNetworkPassword"));
  }

  void networkLoginDestinationChange_data ()
  {
    QTest::addColumn<bool> ("change_rig");
    QTest::newRow ("endpoint") << false;
    QTest::newRow ("rig") << true;
  }

  void networkLoginDestinationChange ()
  {
    QFETCH (bool, change_rig);
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("accepted-user");
    ui ().network_password_line_edit->setText ("accepted-password");
    ui ().remember_network_password_check_box->setChecked (true);
    acceptWithoutOpeningRig ();
    if (change_rig)
      ui ().rig_combo_box->setCurrentText (other_login_rig_);
    else
      ui ().CAT_port_combo_box->setEditText ("localhost:50002");
    auto const changed = dialog ().gather_rig_data ();
    QVERIFY (changed.network_username.isEmpty ());
    QVERIFY (changed.network_password.isEmpty ());
    QVERIFY (ui ().network_username_line_edit->text ().isEmpty ());
    QVERIFY (ui ().network_password_line_edit->text ().isEmpty ());
    QVERIFY (!ui ().remember_network_password_check_box->isChecked ());
    if (change_rig)
      ui ().rig_combo_box->setCurrentText (login_rig_);
    else
      ui ().CAT_port_combo_box->setEditText ("localhost:50001");
    QCOMPARE (dialog ().gather_rig_data ().network_username, QString {"accepted-user"});
    QCOMPARE (dialog ().gather_rig_data ().network_password, QString {"accepted-password"});
    QVERIFY (ui ().remember_network_password_check_box->isChecked ());
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QVERIFY (ui ().network_credentials_group_box->isHidden ());
    QVERIFY (dialog ().gather_rig_data ().network_password.isEmpty ());
  }

  void networkLoginDraftSurvivesUncommittedHostEdit ()
  {
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("draft-user");
    ui ().network_password_line_edit->setText ("draft-password");
    ui ().remember_network_password_check_box->setChecked (true);
    ui ().CAT_port_combo_box->setEditText ("localhost:5000");
    dialog ().set_rig_invariants ();
    QCOMPARE (ui ().network_username_line_edit->text (), QString {"draft-user"});
    QCOMPARE (ui ().network_password_line_edit->text (), QString {"draft-password"});
    QVERIFY (ui ().remember_network_password_check_box->isChecked ());
    ui ().CAT_port_combo_box->setEditText ("localhost:50001");
    QMetaObject::invokeMethod (ui ().CAT_port_combo_box->lineEdit (), "editingFinished");
    QCOMPARE (dialog ().gather_rig_data ().network_username, QString {"draft-user"});
    QCOMPARE (dialog ().gather_rig_data ().network_password, QString {"draft-password"});
    QVERIFY (ui ().remember_network_password_check_box->isChecked ());
  }

  void networkLoginHostCommitClearsPreviousCredentials_data ()
  {
    QTest::addColumn<bool> ("select_item");
    QTest::newRow ("edit-finished") << false;
    QTest::newRow ("selected-item") << true;
  }

  void networkLoginHostCommitClearsPreviousCredentials ()
  {
    QFETCH (bool, select_item);
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("old-user");
    ui ().network_password_line_edit->setText ("old-password");
    ui ().remember_network_password_check_box->setChecked (true);
    if (select_item)
      {
        ui ().CAT_port_combo_box->addItem ("localhost:50002");
        ui ().CAT_port_combo_box->setCurrentIndex (ui ().CAT_port_combo_box->count () - 1);
        QMetaObject::invokeMethod (ui ().CAT_port_combo_box, "activated",
                                   Q_ARG (int, ui ().CAT_port_combo_box->currentIndex ()));
      }
    else
      {
        ui ().CAT_port_combo_box->setEditText ("localhost:50002");
        QMetaObject::invokeMethod (ui ().CAT_port_combo_box->lineEdit (), "editingFinished");
      }
    QVERIFY (ui ().network_username_line_edit->text ().isEmpty ());
    QVERIFY (ui ().network_password_line_edit->text ().isEmpty ());
    QVERIFY (!ui ().remember_network_password_check_box->isChecked ());
    ui ().network_username_line_edit->setText ("new-user");
    ui ().network_password_line_edit->setText ("new-password");
    auto const selected = dialog ().gather_rig_data ();
    QCOMPARE (selected.network_port, QString {"localhost:50002"});
    QCOMPARE (selected.network_username, QString {"new-user"});
    QCOMPARE (selected.network_password, QString {"new-password"});
  }

  void networkLoginGatherCommitsHostWithoutFocusChange ()
  {
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("old-user");
    ui ().network_password_line_edit->setText ("old-password");
    ui ().CAT_port_combo_box->setEditText ("localhost:50002");
    auto const selected = dialog ().gather_rig_data ();
    QCOMPARE (selected.network_port, QString {"localhost:50002"});
    QVERIFY (selected.network_username.isEmpty ());
    QVERIFY (selected.network_password.isEmpty ());
    QVERIFY (ui ().network_password_line_edit->text ().isEmpty ());
  }

  void savedNetworkLoginDoesNotFollowChangedDestination_data ()
  {
    QTest::addColumn<QString> ("setting");
    QTest::addColumn<QString> ("replacement");
    QTest::newRow ("endpoint") << QString {"CATNetworkPort"} << QString {"localhost:50002"};
    QTest::newRow ("rig") << QString {"Rig"} << other_login_rig_;
  }

  void savedNetworkLoginDoesNotFollowChangedDestination ()
  {
    QFETCH (QString, setting);
    QFETCH (QString, replacement);
    selectNetworkLogin ();
    ui ().network_username_line_edit->setText ("test-user");
    ui ().network_password_line_edit->setText ("test-password");
    ui ().remember_network_password_check_box->setChecked (true);
    acceptWithoutOpeningRig ();
    settings_->setValue ("Configuration/" + setting, replacement);
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QVERIFY (dialog ().gather_rig_data ().network_username.isEmpty ());
    QVERIFY (dialog ().gather_rig_data ().network_password.isEmpty ());
    QVERIFY (!ui ().remember_network_password_check_box->isChecked ());
  }

  void independentHamlibAudioSelection_data ()
  {
    QTest::addColumn<bool> ("rx");
    QTest::addColumn<bool> ("tx");
    QTest::newRow ("local") << false << false;
    QTest::newRow ("hamlib-rx") << true << false;
    QTest::newRow ("hamlib-tx") << false << true;
    QTest::newRow ("duplex") << true << true;
  }

  void independentHamlibAudioSelection ()
  {
    QFETCH (bool, rx);
    QFETCH (bool, tx);
    selectNetworkLogin ();
    auto& d = dialog ();
    d.rig_params_.rig_name = login_rig_;
    bool const enabledRx = HAVE_HAMLIB_STREAM_API && rx;
    bool const enabledTx = HAVE_HAMLIB_STREAM_API && tx;
    auto const selectedInput = ui ().sound_input_combo_box->currentText ();
    auto const selectedOutput = ui ().sound_output_combo_box->currentText ();
    ui ().hamlib_audio_rx_check_box->setChecked (enabledRx);
    ui ().hamlib_audio_tx_check_box->setChecked (enabledTx);
    QCOMPARE (ui ().sound_output_combo_box->isEnabled (), !enabledTx);
    QCOMPARE (ui ().sound_input_combo_box->currentText (), selectedInput);
    QCOMPARE (ui ().sound_output_combo_box->currentText (), selectedOutput);
    auto const selected = d.gather_rig_data ();
    QCOMPARE (selected.hamlib_audio_rx, enabledRx);
    QCOMPARE (selected.hamlib_audio_tx, enabledTx);
    auto changed = selected;
    changed.hamlib_audio_tx = !enabledTx;
    QVERIFY (changed != selected);
    changed = selected;
    changed.hamlib_audio_rx = !enabledRx;
    QVERIFY (changed != selected);

    d.audio_output_channel_ = AudioDevice::Right;
    d.write_settings ();
    auto const input = settings_->value ("Configuration/SoundInName");
    auto const output = settings_->value ("Configuration/SoundOutName");
    auto const inputChannel = settings_->value ("Configuration/AudioInputChannel");
    auto const outputChannel = settings_->value ("Configuration/AudioOutputChannel");
    d.rig_params_.hamlib_audio_rx = rx;
    d.rig_params_.hamlib_audio_tx = tx;
    d.write_settings ();
    d.rig_params_.hamlib_audio_rx = !rx;
    d.rig_params_.hamlib_audio_tx = !tx;
    d.read_settings ();
    d.initialize_models ();
    QCOMPARE (configuration_->hamlib_audio_rx (), enabledRx);
    QCOMPARE (configuration_->hamlib_audio_tx (), enabledTx);
    QCOMPARE (configuration_->audio_output_channel (), enabledTx ? AudioDevice::Mono : AudioDevice::Right);
    QCOMPARE (ui ().hamlib_audio_rx_check_box->isChecked (), enabledRx);
    QCOMPARE (ui ().hamlib_audio_tx_check_box->isChecked (), enabledTx);
    QCOMPARE (ui ().hamlib_audio_rx_group_box->isHidden (), !bool (HAVE_HAMLIB_STREAM_API));
    QCOMPARE (settings_->value ("Configuration/SoundInName"), input);
    QCOMPARE (settings_->value ("Configuration/SoundOutName"), output);
    QCOMPARE (settings_->value ("Configuration/AudioInputChannel"), inputChannel);
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel"), outputChannel);
  }

  void hamlibAudioChoicesFollowSelectedModel_data ()
  {
    QTest::addColumn<QString> ("rig");
    QTest::addColumn<bool> ("rx");
    QTest::addColumn<bool> ("tx");
    QTest::newRow ("non-hamlib") << QString {"Network without login fixture"} << false << false;
    QTest::newRow ("serial") << QString {"Icom IC-9700"} << false << false;
    QTest::newRow ("none") << QString {TransceiverFactory::basic_transceiver_name_} << false << false;
    QTest::newRow ("receive-only") << QString {"Receive audio fixture"} << true << false;
  }

  void hamlibAudioChoicesFollowSelectedModel ()
  {
    QFETCH (QString, rig);
    QFETCH (bool, rx);
    QFETCH (bool, tx);
    QVERIFY (ui ().rig_combo_box->findText (rig) >= 0);
    selectNetworkLogin ();
    ui ().hamlib_audio_rx_check_box->setChecked (true);
    ui ().hamlib_audio_tx_check_box->setChecked (true);
    auto const input = ui ().sound_input_combo_box->currentText ();
    auto const output = ui ().sound_output_combo_box->currentText ();
    ui ().rig_combo_box->setCurrentText (rig);
    bool const enabledRx = HAVE_HAMLIB_STREAM_API && rx;
    bool const enabledTx = HAVE_HAMLIB_STREAM_API && tx;
    QCOMPARE (ui ().hamlib_audio_rx_check_box->isEnabled (), enabledRx);
    QCOMPARE (ui ().hamlib_audio_tx_check_box->isEnabled (), enabledTx);
    QCOMPARE (ui ().hamlib_audio_rx_check_box->isChecked (), enabledRx);
    QCOMPARE (ui ().hamlib_audio_tx_check_box->isChecked (), enabledTx);
    QCOMPARE (dialog ().gather_rig_data ().hamlib_audio_rx, enabledRx);
    QCOMPARE (dialog ().gather_rig_data ().hamlib_audio_tx, enabledTx);
    QCOMPARE (ui ().hamlib_audio_rx_attenuation_spin_box->isEnabled (), enabledRx);
    QCOMPARE (ui ().sound_output_combo_box->isEnabled (), !enabledTx);
    QCOMPARE (ui ().sound_input_combo_box->currentText (), input);
    QCOMPARE (ui ().sound_output_combo_box->currentText (), output);
    ui ().rig_combo_box->setCurrentText (login_rig_);
    QCOMPARE (ui ().hamlib_audio_tx_check_box->isEnabled (), bool (HAVE_HAMLIB_STREAM_API));
    QVERIFY (!ui ().hamlib_audio_tx_check_box->isChecked ());
  }

  void persistedHamlibSelectionIgnoresUnsupportedModel ()
  {
    settings_->setValue ("Configuration/Rig", "Network without login fixture");
    settings_->setValue ("Configuration/HamlibAudioRx", true);
    settings_->setValue ("Configuration/HamlibAudioTx", true);
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QVERIFY (!configuration_->hamlib_audio_rx ());
    QVERIFY (!configuration_->hamlib_audio_tx ());
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isChecked ());
    QVERIFY (!ui ().hamlib_audio_tx_check_box->isChecked ());
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isEnabled ());
    QVERIFY (!ui ().hamlib_audio_tx_check_box->isEnabled ());
  }

  void txAntennaHoldBlocksTransmissionUntilReleased ()
  {
    QVERIFY (configuration_->radio_mode_ready ());
    QVERIFY (!configuration_->tx_antenna_hold ());
    configuration_->set_tx_antenna_hold (true);
    QVERIFY (configuration_->tx_antenna_hold ());
    QVERIFY (!configuration_->radio_mode_ready ());
    configuration_->set_tx_antenna_hold (false);
    QVERIFY (configuration_->radio_mode_ready ());
  }

  void anotherRigIsNotHeldForTheAntennaOfARadioIqRig ()
  {
    auto& d = dialog ();
    configuration_->set_tx_antenna_hold (true);    // judged for a radio IQ rig that was open
    auto& rigs = const_cast<TransceiverFactory::Transceivers&> (d.transceiver_factory_.supported_transceivers ());
    selectNetworkLogin ();
    rigs[login_rig_].model_number_ = RIG_MODEL_DUMMY;      // Hamlib's Dummy opens without a radio
    d.rig_active_ = false;
    ui ().test_CAT_push_button->click ();
    QVERIFY (d.rig_active_);
    QVERIFY (!configuration_->radio_iq_rig_open ());
    QVERIFY (!configuration_->tx_antenna_hold ());
    configuration_->transceiver_offline ();
  }

  void radioIqIsOfferedByStreamCapability ()
  {
    auto const& factory = dialog ().transceiver_factory_;
    for (auto it = factory.supported_transceivers ().cbegin ();
         it != factory.supported_transceivers ().cend (); ++it)
      {
        bool const offered = factory.may_have_radio_iq (it.key ());
        // An Icom network rig offers IQ_RX too, but only as CS16 at 48 kHz.
        QVERIFY2 (!offered || !it.key ().contains ("Icom"), qPrintable (it.key ()));
#ifdef RIG_MODEL_SMARTSDR_IQ
        // The other SmartSDR models advertise the stream as well, but use a slice that exists.
        QVERIFY2 (!offered || it->model_number_ == RIG_MODEL_SMARTSDR_IQ || it.key () == radio_iq_rig_,
                  qPrintable (it.key ()));
#endif
        if (!HamlibIqReceiver::supported () || it->model_number_ == RIG_MODEL_DUMMY
            || it->model_number_ == RIG_MODEL_NETRIGCTL)
          QVERIFY2 (!offered, qPrintable (it.key ()));
      }
    for (int i = 0; i < ui ().rig_combo_box->count (); ++i)
      {
        ui ().rig_combo_box->setCurrentIndex (i);
        QCOMPARE (!ui ().iq_audio_check_box->isHidden (),
                  factory.may_have_radio_iq (ui ().rig_combo_box->currentText ()));
      }
  }

  void radioIqAndHamlibAudioRxExcludeEachOther ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    // always the fixture: which real rigs offer radio IQ depends on the Hamlib in use
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    ui ().rig_combo_box->setCurrentText (flex);
    bool const txOffered = HAVE_HAMLIB_STREAM_API
      && dialog ().transceiver_factory_.may_have_hamlib_audio_tx (flex);
    ui ().iq_audio_check_box->setChecked (false);
    ui ().hamlib_audio_rx_check_box->setChecked (false);
    ui ().hamlib_audio_tx_check_box->setChecked (false);

    // Radio IQ replaces Hamlib audio for receiving only.
    ui ().hamlib_audio_rx_check_box->setChecked (true);
    ui ().hamlib_audio_tx_check_box->setChecked (true);
    ui ().iq_audio_check_box->setChecked (true);
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isChecked ());
    QVERIFY (ui ().hamlib_audio_tx_check_box->isChecked ());
    QVERIFY (ui ().iq_audio_check_box->isChecked ());

    ui ().hamlib_audio_tx_check_box->setChecked (false);
    ui ().hamlib_audio_tx_check_box->setChecked (true);
    QVERIFY (ui ().iq_audio_check_box->isChecked ());
    // This rig always receives from its IQ stream: a Hamlib audio Rx request is reverted and
    // leaves radio IQ checked.
    ui ().hamlib_audio_rx_check_box->setChecked (true);
    QVERIFY (ui ().iq_audio_check_box->isChecked ());
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isChecked ());
    ui ().hamlib_audio_tx_check_box->setChecked (false);

    // Whatever the check boxes show, the applied settings never have IQ and Hamlib audio Rx.
    ui ().iq_audio_check_box->setChecked (false);
    ui ().hamlib_audio_tx_check_box->setChecked (true);
    {
      // Without the signals the rig's invariants do not run, so both boxes can show a checked state.
      QSignalBlocker block_iq {ui ().iq_audio_check_box};
      QSignalBlocker block_rx {ui ().hamlib_audio_rx_check_box};
      ui ().hamlib_audio_rx_check_box->setChecked (true);
      ui ().iq_audio_check_box->setChecked (true);
    }
    QVERIFY (ui ().hamlib_audio_rx_check_box->isChecked ());
    QVERIFY (ui ().hamlib_audio_tx_check_box->isChecked ());
    auto const data = dialog ().gather_rig_data ();
    QVERIFY (data.poll_interval & iq__audio);
    QVERIFY (!data.hamlib_audio_rx);
    QCOMPARE (data.hamlib_audio_tx, txOffered);

    // Changing to a Flex rig clears Hamlib audio Rx that was set for another rig.
    ui ().iq_audio_check_box->setChecked (false);
    ui ().hamlib_audio_rx_check_box->setChecked (false);
    ui ().hamlib_audio_tx_check_box->setChecked (false);
    selectNetworkLogin ();
    ui ().hamlib_audio_rx_check_box->setChecked (true);
    ui ().hamlib_audio_tx_check_box->setChecked (true);
    ui ().iq_audio_check_box->setChecked (true);
    QVERIFY (ui ().hamlib_audio_rx_check_box->isChecked ());
    ui ().rig_combo_box->setCurrentText (flex);
    QVERIFY (ui ().iq_audio_check_box->isChecked ());
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isChecked ());
    QCOMPARE (ui ().hamlib_audio_tx_check_box->isChecked (), txOffered);
  }

  void radioIqRigAlwaysReceivesIqAndTransmitsThroughHamlibAudio ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    // always the fixture: which real rigs offer radio IQ depends on the Hamlib in use
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    // whatever an earlier configuration stored, this rig has no choice
    settings_->setValue ("Configuration/Rig", flex);
    settings_->setValue ("Configuration/HamlibAudioRx", true);
    settings_->setValue ("Configuration/HamlibAudioTx", false);
    settings_->setValue ("Configuration/IQAudio", false);
    dialog ().read_settings ();
    QVERIFY (configuration_->iq_audio ());
    QVERIFY (!configuration_->hamlib_audio_rx ());
    QVERIFY (configuration_->hamlib_audio_tx ());

    // the dialog shows the three boxes fixed
    ui ().rig_combo_box->setCurrentText (flex);
    QVERIFY (ui ().iq_audio_check_box->isChecked () && !ui ().iq_audio_check_box->isEnabled ());
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isChecked () && !ui ().hamlib_audio_rx_check_box->isEnabled ());
    QVERIFY (!ui ().hamlib_audio_tx_check_box->isEnabled ());
    // choosing another rig gives the choice back
    selectNetworkLogin ();
    QVERIFY (ui ().iq_audio_check_box->isEnabled ());
  }

  void radioIqNeedsNoSoundCardInput ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    QString other;
    for (int i = 0; i < ui ().rig_combo_box->count () && other.isEmpty (); ++i)
      {
        auto const name = ui ().rig_combo_box->itemText (i);
        if (!dialog ().transceiver_factory_.may_have_radio_iq (name)) other = name;
      }
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText (flex);
    ui ().hamlib_audio_rx_check_box->setChecked (false);
    ui ().sound_input_combo_box->clear ();
    ui ().sound_input_channel_combo_box->clear ();
    d.next_audio_input_device_ = AudioDeviceInfo {};
    if (ui ().sound_output_combo_box->currentIndex () < 0)
      ui ().sound_output_combo_box->addItem ("Test output");

    // the fixture records and dismisses every message box in messages_
    messages_.clear ();

    // this rig always receives from its IQ stream, whatever the box was set to
    ui ().iq_audio_check_box->setChecked (false);
    QVERIFY (d.validate ());
    QVERIFY2 (messages_.isEmpty (), qPrintable (messages_.join ('|')));
    QVERIFY (ui ().iq_audio_check_box->isChecked ());

    // no sound card input is used, and the input attenuation applies to the IQ audio
    QVERIFY (!ui ().sound_input_combo_box->isEnabled ());
    QVERIFY (!ui ().sound_input_channel_combo_box->isEnabled ());
    QVERIFY (ui ().hamlib_audio_rx_attenuation_spin_box->isEnabled ());

    // a stale ticked box on a rig that cannot do radio IQ does not excuse the input
    if (!other.isEmpty ())
      {
        messages_.clear ();
        ui ().rig_combo_box->setCurrentText (other);
        ui ().iq_audio_check_box->setChecked (true);
        QVERIFY (!d.validate ());
        QCOMPARE (messages_, QStringList {Configuration::impl::tr ("Invalid audio input device")});
        messages_.clear ();             // the fixture fails a test that leaves a message box unaccounted for
        QVERIFY (ui ().sound_input_combo_box->isEnabled ());
        QVERIFY (ui ().sound_input_channel_combo_box->isEnabled ());
      }
  }

  void radioIqRigConnectionLossReopensTheRigInPlace ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.recovery_established_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;                // as if the rig were open
    ui ().rig_combo_box->setCurrentText (flex);
    QSignalSpy lost {configuration_.get (), &Configuration::radio_connection_lost};
    QSignalSpy failures {configuration_.get (), &Configuration::transceiver_failure};
    QSignalSpy recoveries {configuration_.get (), &Configuration::recovery_started};

    // the radio closed the connection: no recovery, no failure dialog, the application is told, and
    // the rig is opened again once the radio has had time to drop the old client
    QString const reason {Transceiver::connection_lost_prefix () + ": the radio closed the connection"};
    d.handle_transceiver_failure (reason);
    QVERIFY (!configuration_->recovery_active ());
    QCOMPARE (recoveries.count (), 0);
    QCOMPARE (failures.count (), 0);
    QCOMPARE (lost.count (), 1);
    QCOMPARE (lost.at (0).at (0).toString (), reason);
    QVERIFY (!d.rig_active_);
    QCoreApplication::processEvents ();
    QVERIFY2 (d.pending_rig_open_, "the rig was not scheduled to open again");
    d.pending_rig_open_ = false;         // do not let the test open a rig
    d.radio_iq_closed_at_.invalidate ();

    // any other failure of the same rig still takes the usual path
    lost.clear ();
    d.handle_transceiver_failure ("connection reset");
    QCOMPARE (lost.count (), 0);
    QVERIFY (configuration_->recovery_active () || failures.count () == 1 || recoveries.count () == 1);

    // the rig that is open decides, not the one the dialog shows
    configuration_->stop_recovery ();
    selectNetworkLogin ();
    d.rig_active_ = true;
    d.handle_transceiver_failure (reason);
    QCOMPARE (lost.count (), 1);
    QCoreApplication::processEvents ();
    d.pending_rig_open_ = false;
    d.radio_iq_closed_at_.invalidate ();

    // and a rig that is not a radio IQ rig is not closed for the same text
    lost.clear ();
    d.opened_rig_params_.rig_name = login_rig_;
    d.rig_active_ = true;
    ui ().rig_combo_box->setCurrentText (flex);
    d.handle_transceiver_failure (reason);
    QCOMPARE (lost.count (), 0);
  }

  // The radio can still count the connection just closed when the rig is opened again.
  void aRadioIqRigIsOpenedAgainAtTheClientLimit ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    auto& d = dialog ();
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = radio_iq_rig_;
    d.radio_iq_open_retries_ = 0;
    QSignalSpy failures {configuration_.get (), &Configuration::transceiver_failure};

    // the radio has taken 11 s to let go, with an attempt every 3 s; leave a margin
    int const limit = d.radio_iq_open_retry_limit;
    QVERIFY (limit >= 5);
    for (int i = 1; i <= limit; ++i)
      {
        d.rig_active_ = true;            // as if the rig were being opened
        d.handle_transceiver_failure ("rig_open: SmartSDR err=0xf3000001");
        QCOMPARE (failures.count (), 0);
        QCOMPARE (d.radio_iq_open_retries_, i);
        QVERIFY (!d.rig_active_);
      }

    // a radio that stays full is reported
    d.rig_active_ = true;
    d.handle_transceiver_failure ("rig_open: SmartSDR err=0xf3000001");
    QCOMPARE (failures.count (), 1);
    d.close_rig ();                      // drops the attempts still scheduled
    d.radio_iq_open_retries_ = 0;
  }

  // The settings are opened while such an attempt is still to come, and cancelled once the rig is open.
  void aCancelLeavesARadioIqRigThatWasOpenedAgainAlone ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    auto& d = dialog ();
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = radio_iq_rig_;
    d.rig_active_ = false;
    d.have_rig_ = false;                 // as exec () finds it
    d.rig_changed_ = false;
    d.recovery_manual_replacement_ = false;
    d.radio_iq_closed_at_.start ();      // so that the open is put off and no rig is opened here

    QVERIFY (d.open_rig (true, &d.opened_rig_params_));
    QVERIFY (d.pending_rig_open_);
    d.pending_rig_open_ = false;
    d.rig_active_ = true;                // as if it had been opened
    d.reject ();
    QVERIFY (d.rig_active_);

    d.radio_iq_closed_at_.invalidate ();
    d.close_rig ();
  }

  void aRecoveryThatClosesARadioIqRigIsAnnouncedAtEveryClose ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.recovery_established_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;                // as if the rig were open
    ui ().rig_combo_box->setCurrentText (flex);
    QSignalSpy closed {configuration_.get (), &Configuration::radio_closed_for_recovery};
    QSignalSpy lost {configuration_.get (), &Configuration::radio_connection_lost};
    QSignalSpy recoveries {configuration_.get (), &Configuration::recovery_started};

    // a failure other than a lost connection is recovered: the rig is closed and opened again, so
    // the application is told when the rig is closed
    d.handle_transceiver_failure ("connection reset");
    QVERIFY (configuration_->recovery_active ());
    QCOMPARE (recoveries.count (), 1);
    QCOMPARE (closed.count (), 1);
    QCOMPARE (lost.count (), 0);
    QVERIFY (!d.rig_active_);

    // a failure while the same recovery goes on (it ends only after the connection has been healthy
    // for a while) closes the rig again, and the new connection needs its own restore
    d.rig_active_ = true;
    d.handle_transceiver_failure ("connection reset");
    QCOMPARE (recoveries.count (), 1);
    QCOMPARE (closed.count (), 2);

    // also while the dialog shows another rig that is not accepted
    selectNetworkLogin ();
    d.rig_active_ = true;
    d.handle_transceiver_failure ("connection reset");
    QCOMPARE (closed.count (), 3);
    configuration_->stop_recovery ();

    // a rig that is not a radio IQ rig has no new slice to restore
    d.opened_rig_params_.rig_name = login_rig_;
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.recovery_established_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    closed.clear ();
    recoveries.clear ();
    d.handle_transceiver_failure ("connection reset");
    QCOMPARE (recoveries.count (), 1);   // recovered, as for any rig
    QCOMPARE (closed.count (), 0);
    configuration_->stop_recovery ();
  }

  void aLostRadioIqConnectionIsReopenedWithTheAcceptedSettings ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.recovery_established_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.rig_params_.split_mode = TransceiverFactory::split_mode_none;
    d.opened_rig_parameters_ = d.rig_params_;
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;                // as if the rig were open
    ui ().rig_combo_box->setCurrentText (flex);
    ui ().split_rig_radio_button->setChecked (true);   // changed in the dialog, not accepted

    d.handle_transceiver_failure (Transceiver::connection_lost_prefix () + ": the radio closed the connection");
    QCoreApplication::processEvents ();
    QVERIFY2 (d.pending_rig_open_, "the rig was not scheduled to open again");
    // the rig that was lost is opened again as it was, not with what the dialog shows now
    QCOMPARE (d.pending_rig_parameters_.split_mode, TransceiverFactory::split_mode_none);
    d.pending_rig_open_ = false;         // do not let the test open a rig
    d.radio_iq_closed_at_.invalidate ();
  }

  void aLostRadioIqConnectionIsNotReopenedWhenTheApplicationCloses ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.recovery_established_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;                // as if the rig were open
    ui ().rig_combo_box->setCurrentText (flex);

    d.handle_transceiver_failure (Transceiver::connection_lost_prefix () + ": the radio closed the connection");
    // the application closes before the reopen timer fires
    configuration_->transceiver_offline ();
    QCoreApplication::processEvents ();
    QVERIFY2 (!d.pending_rig_open_, "a rig was opened after the application went offline");
    QVERIFY (!d.rig_active_);
    d.radio_iq_closed_at_.invalidate ();
  }

  void radioIqRigIsNotReopenedForChangesNotYetAccepted ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    d.rig_params_.split_mode = TransceiverFactory::split_mode_none;
    d.opened_rig_parameters_ = d.rig_params_;
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;                // as if the rig were open
    ui ().rig_combo_box->setCurrentText (flex);
    ui ().split_rig_radio_button->setChecked (true);   // a change that needs a new connection, not accepted yet
    d.radio_iq_closed_at_.start ();      // an open would wait instead of reaching a rig
    auto const generation = d.rig_generation_;

    // Anything that prepares the radio mode (a transmission starting, Tune) asks for the rig; the rig
    // that is open serves it, the change waits for OK
    QVERIFY (d.have_rig ());
    QVERIFY (d.rig_active_);
    QCOMPARE (d.rig_generation_, generation);
    QVERIFY (!d.pending_rig_open_);
    d.pending_rig_open_ = false;
    d.radio_iq_closed_at_.invalidate ();
  }

  void radioIqRestoreHoldRefusesTransmissionUntilReleased ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText (flex);
    QVERIFY (d.radio_iq_rig_);
    QVERIFY (configuration_->radio_mode_ready ());

    // while a reopened radio IQ rig is not restored, no transmission may start
    configuration_->set_rig_restore_hold (true);
    QVERIFY (configuration_->rig_restore_hold ());
    QVERIFY (!configuration_->radio_mode_ready ());

    configuration_->set_rig_restore_hold (false);
    QVERIFY (!configuration_->rig_restore_hold ());
    QVERIFY (configuration_->radio_mode_ready ());

    // looking at another rig in the dialog does not drop the hold; opening one does, without
    // anyone releasing it
    configuration_->set_rig_restore_hold (true);
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;
    selectNetworkLogin ();
    QVERIFY (!d.radio_iq_rig_);
    QVERIFY (configuration_->rig_restore_hold ());
    d.opened_rig_params_.rig_name = login_rig_;
    QVERIFY (!configuration_->rig_restore_hold ());
    QVERIFY (configuration_->radio_mode_ready ());
  }

  void radioIqRestoreHoldDoesNotBlockPreparingTheMode ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText (flex);
    QVERIFY (d.radio_iq_rig_);
    // a mode to prepare and an open rig with a dial, so that prepare_radio_mode () gets past its early
    // returns to the point where it sends the mode
    d.data_mode_ = Configuration::data_mode_data;
    d.opened_rig_parameters_ = d.rig_params_;
    d.opened_rig_params_ = d.rig_params_;
    d.opened_rig_params_.rig_name = flex;
    d.rig_active_ = true;
    d.cached_rig_state_.frequency (14074000);
    QSignalSpy sent {&d, &Configuration::impl::set_transceiver};

    // the restore of the dial is a user request that needs the mode: the hold must not refuse it
    configuration_->set_rig_restore_hold (true);
    QVERIFY (!configuration_->radio_mode_ready ());
    QVERIFY (configuration_->prepare_radio_mode ());
    QCOMPARE (sent.count (), 1);
  }

  void radioIqRigAppliesTheInputAttenuationAtOnce ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    QVERIFY2 (dialog ().transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText (flex);
    acceptWithoutOpeningRig ();
    QVERIFY (configuration_->iq_audio ());

    // moving the control changes the attenuation of the IQ audio at once, with no restart
    QSignalSpy commands {&d, &Configuration::impl::set_transceiver};
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (20);
    QVERIFY (!commands.isEmpty ());
    QCOMPARE (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).iq_attenuation (), 20);
    commands.clear ();
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (0);
    QCOMPARE (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).iq_attenuation (), 0);

    // Cancel puts back the value Settings was opened with, on the radio as well as in the box
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (30);
    QCOMPARE (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).iq_attenuation (), 30);
    d.reject ();
    QCOMPARE (ui ().hamlib_audio_rx_attenuation_spin_box->value (), 0);
    QCOMPARE (qvariant_cast<Transceiver::TransceiverState> (commands.last ().at (0)).iq_attenuation (), 0);
    QCOMPARE (configuration_->hamlib_audio_rx_attenuation_db (), 0);

    // another rig has no IQ audio to attenuate
    selectNetworkLogin ();
    commands.clear ();
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (10);
    QVERIFY (commands.isEmpty ());
  }

  void testCatOpensTheRadioIqRigWithTheAttenuationShown ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    auto& d = dialog ();
    QVERIFY2 (d.transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    // Hamlib's Dummy opens without a radio; only the state the application sends it is checked
    auto& rigs = const_cast<TransceiverFactory::Transceivers&> (d.transceiver_factory_.supported_transceivers ());
    rigs[flex].model_number_ = RIG_MODEL_DUMMY;
    selectNetworkLogin ();
    acceptWithoutOpeningRig ();
    QVERIFY (!configuration_->iq_audio ());        // the accepted rig has no IQ audio

    d.rig_active_ = false;
    ui ().rig_combo_box->setCurrentText (flex);
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (20);
    d.radio_iq_closed_at_.invalidate ();
    QSignalSpy replaced {configuration_.get (), &Configuration::radio_iq_rig_replaced};
    ui ().test_CAT_push_button->click ();
    QVERIFY (d.rig_active_);
    QVERIFY (configuration_->radio_iq_rig_open ());
    QCOMPARE (replaced.count (), 0);               // no radio IQ rig was open before
    QCOMPARE (d.cached_rig_state_.iq_attenuation (), 20);
    // it cannot be keyed before the application has judged its transmit antenna
    QVERIFY (configuration_->tx_antenna_hold ());
    QVERIFY (!configuration_->radio_mode_ready ());

    // the control acts on the rig Test CAT opened, and Cancel puts the accepted value back on it
    // whatever rig the dialog shows by then
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (10);
    QCOMPARE (d.cached_rig_state_.iq_attenuation (), 10);
    selectNetworkLogin ();
    d.rig_changed_ = false;                        // the reopening of the accepted rig is not under test
    d.recovery_manual_replacement_ = false;
    d.reject ();
    QCOMPARE (d.cached_rig_state_.iq_attenuation (), 0);
    configuration_->transceiver_offline ();
    d.radio_iq_closed_at_.invalidate ();
  }

  void replacingAnOpenRadioIqRigIsAnnouncedBeforeItIsClosed ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    auto& d = dialog ();
    QVERIFY2 (d.transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    ui ().rig_combo_box->setCurrentText (flex);
    acceptWithoutOpeningRig ();                    // leaves the rig marked open
    QVERIFY (configuration_->radio_iq_rig_open ());
    bool open_when_told = false;
    int told = 0;
    connect (configuration_.get (), &Configuration::radio_iq_rig_replaced, this, [&] {
        ++told;
        open_when_told = d.rig_active_;
      });
    ui ().test_CAT_push_button->click ();
    QCOMPARE (told, 1);
    QVERIFY (open_when_told);
    QVERIFY (!d.rig_active_);                      // closed; it opens again after a pause
    QVERIFY (d.pending_rig_open_);
    disconnect (configuration_.get (), &Configuration::radio_iq_rig_replaced, this, nullptr);
    d.pending_rig_open_ = false;                   // do not let the test open a rig
    d.radio_iq_closed_at_.invalidate ();
  }

  void calibrationAndAttenuationReachAnOpenRadioIqRigWithoutReopeningIt ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    auto& d = dialog ();
    QVERIFY2 (d.transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    ui ().rig_combo_box->setCurrentText (flex);
    acceptWithoutOpeningRig ();                    // leaves the rig marked open
    QVERIFY (configuration_->radio_iq_rig_open ());
    QCOMPARE (d.cached_rig_state_.iq_attenuation (), 0);

    ui ().calibration_slope_ppm_spin_box->setValue (1.5);
    QVERIFY (configuration_->radio_iq_rig_open ());
    ui ().calibration_intercept_spin_box->setValue (2.0);
    QVERIFY (configuration_->radio_iq_rig_open ());

    selectNetworkLogin ();                         // look at another rig, change the attenuation, come back
    ui ().hamlib_audio_rx_attenuation_spin_box->setValue (20);
    QCOMPARE (d.cached_rig_state_.iq_attenuation (), 0);
    ui ().rig_combo_box->setCurrentText (flex);
    acceptWithoutOpeningRig ();
    QVERIFY (configuration_->radio_iq_rig_open ());
    QCOMPARE (d.calibration_.slope_ppm, 1.5);
    QCOMPARE (d.cached_rig_state_.iq_attenuation (), 20);
    d.pending_rig_open_ = false;                   // do not let the test open a rig
    d.radio_iq_closed_at_.invalidate ();
  }

  void radioIqRigGivesTheHamlibAudioChoicesBack ()
  {
    if (!HamlibIqReceiver::supported ())
      QSKIP ("only a build with radio IQ streaming has the Receive radio IQ choice");
    QString const flex {radio_iq_rig_};
    auto& d = dialog ();
    QVERIFY2 (d.transceiver_factory_.may_have_radio_iq (flex), "the radio IQ fixture rig is missing");
    auto const select_login = [&] {
      selectNetworkLogin ();
      ui ().network_username_line_edit->setText ("user");
      ui ().network_password_line_edit->setText ("password");
    };
    auto const rx = [&] {return ui ().hamlib_audio_rx_check_box->isChecked ();};
    auto const tx = [&] {return ui ().hamlib_audio_tx_check_box->isChecked ();};
    select_login ();
    ui ().hamlib_audio_rx_check_box->setChecked (true);
    ui ().hamlib_audio_tx_check_box->setChecked (false);
    ui ().rig_combo_box->setCurrentText (flex);
    QVERIFY (!rx () && tx ());
    acceptWithoutOpeningRig ();
    QVERIFY (configuration_->iq_audio ());
    d.write_settings ();
    QCOMPARE (settings_->value ("Configuration/Rig").toString (), flex);
    QVERIFY (settings_->value ("Configuration/HamlibAudioRx").toBool ());
    QVERIFY (!settings_->value ("Configuration/HamlibAudioTx").toBool ());

    // after a restart, Settings opened again, and a Cancel in between
    d.read_settings ();
    d.initialize_models ();
    QVERIFY (!rx () && tx ());
    select_login ();
    QVERIFY (rx () && !tx ());
    d.rig_changed_ = false;
    d.reject ();
    QVERIFY (!rx () && tx ());
    select_login ();
    QVERIFY (rx () && !tx ());
    acceptWithoutOpeningRig ();
    QVERIFY (configuration_->hamlib_audio_rx ());
    QVERIFY (!configuration_->hamlib_audio_tx ());
  }

  void registeredHamlibAudioAvailability ()
  {
    auto const& factory = dialog ().transceiver_factory_;
    bool proxyFound {false};
    for (auto it = factory.supported_transceivers ().cbegin ();
         it != factory.supported_transceivers ().cend (); ++it)
      {
        if (it->model_number_ == RIG_MODEL_NETRIGCTL)
          {
            proxyFound = true;
            QCOMPARE (factory.may_have_hamlib_audio_rx (it.key ()), bool (HAVE_HAMLIB_STREAM_API));
            QCOMPARE (factory.may_have_hamlib_audio_tx (it.key ()), bool (HAVE_HAMLIB_STREAM_API));
            ui ().rig_combo_box->setCurrentText (it.key ());
            ui ().hamlib_audio_rx_check_box->setChecked (bool (HAVE_HAMLIB_STREAM_API));
            ui ().hamlib_audio_tx_check_box->setChecked (bool (HAVE_HAMLIB_STREAM_API));
            dialog ().set_rig_invariants ();
            QCOMPARE (dialog ().gather_rig_data ().hamlib_audio_rx, bool (HAVE_HAMLIB_STREAM_API));
            QCOMPARE (dialog ().gather_rig_data ().hamlib_audio_tx, bool (HAVE_HAMLIB_STREAM_API));
          }
#ifdef RIG_MODEL_IC9700NET
        if (it->model_number_ == RIG_MODEL_IC9700NET)
          {
            QCOMPARE (factory.may_have_hamlib_audio_rx (it.key ()), bool (HAVE_HAMLIB_STREAM_API));
            QCOMPARE (factory.may_have_hamlib_audio_tx (it.key ()), bool (HAVE_HAMLIB_STREAM_API));
          }
#endif
      }
    QVERIFY (proxyFound);
  }

  void closingRigClearsAudioSession ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    dialog ().hamlib_stream_session_ = session;
    int cleared = 0;
    connect (configuration_.get (), &Configuration::hamlib_stream_session_changed,
             this, [&cleared] (std::shared_ptr<HamlibStreamSession> replacement) {
        if (!replacement) ++cleared;
      });
    dialog ().close_rig ();
    QVERIFY (!configuration_->hamlib_stream_session ());
    QCOMPARE (cleared, 1);
    dialog ().close_rig ();
    QCOMPARE (cleared, 1);
  }

  void unprovenSessionKeepsManualFailurePath ()
  {
    auto& d = dialog ();
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    QSignalSpy failures {configuration_.get (), &Configuration::transceiver_failure};
    QSignalSpy recoveries {configuration_.get (), &Configuration::recovery_started};
    d.handle_transceiver_failure ("initial open failed");
    QCOMPARE (failures.count (), 1);
    QCOMPARE (recoveries.count (), 0);
    QVERIFY (!configuration_->recovery_active ());
  }

  void provenSessionRecoversUsingAcceptedParameters ()
  {
    auto& d = dialog ();
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.recovery_established_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    auto const accepted = d.rig_params_;
    QSignalSpy failures {configuration_.get (), &Configuration::transceiver_failure};
    QSignalSpy recoveries {configuration_.get (), &Configuration::recovery_started};
    auto const before = d.recovery_now ();
    d.handle_transceiver_failure ("connection lost");
    QVERIFY (configuration_->recovery_active ());
    QCOMPARE (failures.count (), 0);
    QCOMPARE (recoveries.count (), 1);
    QCOMPARE (d.recovery_.attempts (), 0);
    QVERIFY (!session->isValid ());
    ui ().CAT_port_combo_box->setEditText ("/dev/unaccepted-edit");
    QVERIFY (d.recovery_parameters_ == accepted);
    verifyRetryDelay (before, 1000);
    configuration_->stop_recovery ();
    QVERIFY (!configuration_->recovery_active ());
    QVERIFY (!d.recovery_.dispatch (d.recovery_now () + 1000000));
  }

  void cancelledSettingsEditsPreserveRecovery ()
  {
    auto& d = dialog ();
    d.recovery_parameters_ = d.rig_params_;
    d.recovery_.begin ();
    d.recovery_.schedule (d.recovery_now ());
    d.have_rig_ = true;
    d.rig_changed_ = true;
    configuration_->pause_recovery (true);
    auto const pausedDelay = d.recovery_.remaining (d.recovery_now ());
    QVERIFY (pausedDelay >= 0);
    ui ().CAT_port_combo_box->setEditText ("/dev/cancelled-edit");
    QSignalSpy starts {&d, &Configuration::impl::start_transceiver};
    d.reject ();
    QVERIFY (configuration_->recovery_active ());
    QVERIFY (d.recovery_.paused ());
    QCOMPARE (starts.count (), 0);
    QCOMPARE (ui ().CAT_port_combo_box->currentText (), d.rig_params_.serial_port);
    auto const before = d.recovery_now ();
    configuration_->pause_recovery (false);
    verifyRetryDelay (before, pausedDelay);
  }

  void testCatPreservesRecoveringSessionDuringTxInhibit ()
  {
    auto& d = dialog ();
    selectNetworkLogin ();
    ui ().PTT_DTR_radio_button->setChecked (true);
    ui ().PTT_port_combo_box->setEditText ("/dev/test-ptt");
    d.opened_rig_parameters_ = d.gather_rig_data ();
    d.opened_rig_parameters_.hamlib_audio_tx = true;
    d.rig_active_ = true;
    d.recovery_cat_online_ = true;
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.recovery_.begin ();
    d.recovery_tick ();
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Reconnected);
    configuration_->pause_recovery (true);
    d.tx_inhibit_active_ = true;
    auto const generation = configuration_->frequency_generation ();

    ui ().test_CAT_push_button->click ();
    QCOMPARE (messages_, QStringList {Configuration::impl::tr ("Cannot change radio settings while TX inhibit is active")});
    messages_.clear ();
    QVERIFY (d.tx_inhibit_active_);
    QVERIFY (d.recovery_.active ());
    QVERIFY (session->isValid ());
    QCOMPARE (configuration_->frequency_generation (), generation);
  }

  void unchangedSettingsAcceptancePreservesRecovery ()
  {
    auto& d = dialog ();
    d.rig_params_ = d.gather_rig_data ();
    d.recovery_parameters_ = d.rig_params_;
    d.recovery_.begin ();
    d.recovery_.schedule (d.recovery_now ());
    configuration_->pause_recovery (true);
    QSignalSpy starts {&d, &Configuration::impl::start_transceiver};
    d.accept ();
    QCOMPARE (d.result (), static_cast<int> (QDialog::Accepted));
    QVERIFY (configuration_->recovery_active ());
    QVERIFY (d.recovery_.paused ());
    QCOMPARE (starts.count (), 0);
  }

  void terminalFailureWaitsForSettingsReconciliation ()
  {
    auto& d = dialog ();
    d.recovery_.begin ();
    configuration_->pause_recovery (true);
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    d.recovery_terminal ("authentication rejected");
    QCOMPARE (terminal.count (), 0);
    QVERIFY (configuration_->recovery_active ());
    QVERIFY (!configuration_->transceiver_online ());
    configuration_->pause_recovery (false);
    QCOMPARE (terminal.count (), 1);
    QCOMPARE (terminal.front ().front ().toString (), QString {"authentication rejected"});
    QVERIFY (!configuration_->recovery_active ());
    configuration_->pause_recovery (false);
    QCOMPARE (terminal.count (), 1);
  }

  void manualSettingsConnectionCannotEnrollBeforeReconciliation ()
  {
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.recovery_cat_online_ = true;
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_.hamlib_audio_tx = false;
    d.recovery_tick ();
    QVERIFY (!d.recovery_established_);
    d.opened_rig_parameters_.hamlib_audio_tx = true;
    d.recovery_qualification_suspended_ = true;
    configuration_->pause_recovery (true);
    d.recovery_tick ();
    QVERIFY (!d.recovery_established_);
    configuration_->pause_recovery (false);
    d.recovery_tick ();
    QVERIFY (d.recovery_established_);
  }

  void queuedFailureCannotAffectReplacementLifetime ()
  {
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
    ui ().PTT_VOX_radio_button->setChecked (true);
    QVERIFY (d.open_rig ());
    QTRY_VERIFY_WITH_TIMEOUT (d.recovery_cat_online_, 8000);
    auto const old = d.rig_instance_.data ();
    QVERIFY (old);
    QSignalSpy failures {configuration_.get (), &Configuration::transceiver_failure};
    std::thread fault {[old] { Q_EMIT old->failure ("obsolete connection failed"); }};
    fault.join ();
    d.close_rig ();
    QVERIFY (d.rig_teardown_pending_);
    QTRY_VERIFY (!d.rig_teardown_pending_);
    QCOMPARE (failures.count (), 0);
    QVERIFY (!d.rig_active_);
  }

  void concurrentFaultsShareOneEpisodeAndOfflineCancels ()
  {
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText (TransceiverFactory::basic_transceiver_name_);
    ui ().PTT_VOX_radio_button->setChecked (true);
    QVERIFY (d.open_rig ());
    QTRY_VERIFY_WITH_TIMEOUT (d.recovery_cat_online_, 8000);
    auto const old = d.rig_instance_.data ();
    QVERIFY (old);
    configuration_->pause_recovery (true);
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.recovery_established_ = true;
    QSignalSpy recoveries {configuration_.get (), &Configuration::recovery_started};
    QSignalSpy failures {configuration_.get (), &Configuration::transceiver_failure};
    std::thread faults {[old] {
        Q_EMIT old->failure ("CAT connection lost");
        Q_EMIT old->failure ("simultaneous stream fault");
      }};
    faults.join ();
    QTRY_COMPARE (recoveries.count (), 1);
    QTRY_VERIFY (!d.rig_teardown_pending_);
    QCOMPARE (failures.count (), 0);
    QCOMPARE (d.recovery_.attempts (), 0);
    QVERIFY (configuration_->recovery_active ());
    QCOMPARE (d.recovery_.remaining (d.recovery_now ()), qint64 {1000});
    configuration_->transceiver_offline ();
    configuration_->pause_recovery (false);
    QVERIFY (!configuration_->recovery_active ());
    QVERIFY (!d.recovery_.dispatch (d.recovery_now () + 100000));
  }

  void backendFailuresRemainRetryable_data ()
  {
    QTest::addColumn<int> ("result");
    QTest::addColumn<bool> ("active");
    for (auto code : {RIG_ECONF, RIG_EINVAL, RIG_ENAVAIL, RIG_ENIMPL, RIG_EIO,
                      RIG_EPROTO, RIG_ERJCTED})
      for (bool active : {false, true})
        QTest::newRow (qPrintable (QString {"%1-%2"}.arg (code).arg (active))) << -code << active;
  }

  void backendFailuresRemainRetryable ()
  {
    QFETCH (int, result);
    QFETCH (bool, active);
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.rig_params_.hamlib_audio_tx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.recovery_established_ = !active;
    if (active) d.recovery_.begin ();
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    auto const before = d.recovery_now ();
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::Backend,
      "open", result, 0, 0, "backend refused");
    QCOMPARE (terminal.count (), 0);
    QVERIFY (d.recovery_.active ());
    verifyRetryDelay (before, 1000);
    QVERIFY (!d.hamlib_stream_session_);
  }

  void watchdogRecoveryUsesFailureKindAndCurrentDemand_data ()
  {
    QTest::addColumn<int> ("state");
    QTest::addColumn<bool> ("watchdog");
    QTest::addColumn<QString> ("operation");
    QTest::addColumn<bool> ("recovers");
    for (auto const& operation : {QStringLiteral ("watchdog"), QStringLiteral ("receive progress")})
      {
        QTest::newRow (qPrintable (operation + " current")) << 0 << true << operation << true;
        QTest::newRow (qPrintable (operation + " stale epoch")) << 1 << true << operation << false;
        QTest::newRow (qPrintable (operation + " no demand")) << 2 << true << operation << false;
        QTest::newRow (qPrintable (operation + " stale generation")) << 3 << true << operation << false;
      }
    QTest::newRow ("backend diagnostic contains watchdog")
      << 2 << false << QStringLiteral ("watchdog") << true;
  }

  void watchdogRecoveryUsesFailureKindAndCurrentDemand ()
  {
    QFETCH (int, state);
    QFETCH (bool, watchdog);
    QFETCH (QString, operation);
    QFETCH (bool, recovers);
    auto& d = dialog ();
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.rig_params_.hamlib_audio_rx = true;
    d.opened_rig_parameters_ = d.rig_params_;
    d.recovery_established_ = true;
    d.recovery_rx_requested_ = state != 2;
    auto const generation = session->requestAudioRx (12000, 1, 100);
    QVERIFY (generation);
    session->audio_rx_failed_watchdog_epoch_ = session->audio_rx_watchdog_epoch_.load ();
    if (state == 1)
      {
        session->setTransmitting (true);
        session->setTransmitting (false);
      }
    QCOMPARE (session->watchdogFailureCurrent (), state != 1);
    QSignalSpy recoveries {configuration_.get (), &Configuration::recovery_started};
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    auto const before = d.recovery_now ();
    d.handle_recovery_failure (watchdog ? HamlibStreamSession::FailureKind::Watchdog
                                       : HamlibStreamSession::FailureKind::Backend,
      operation, -RIG_EIO, generation + (state == 3 ? 1 : 0), 0, "receive progress unavailable");
    QCOMPARE (recoveries.count (), recovers ? 1 : 0);
    QCOMPARE (terminal.count (), 0);
    QCOMPARE (d.recovery_.active (), recovers);
    QCOMPARE (session->isValid (), !recovers);
    if (recovers)
      {
        verifyRetryDelay (before, 1000);
        QVERIFY (!d.hamlib_stream_session_);
      }
    else
      QVERIFY (d.hamlib_stream_session_ == session);
  }

  void authenticationFailureStopsRecovery_data ()
  {
    QTest::addColumn<bool> ("active");
    QTest::addColumn<bool> ("paused");
    for (bool active : {false, true})
      for (bool paused : {false, true})
        QTest::newRow (qPrintable (QString {"active-%1-paused-%2"}.arg (active).arg (paused)))
          << active << paused;
  }

  void authenticationFailureStopsRecovery ()
  {
    QFETCH (bool, active);
    QFETCH (bool, paused);
    auto& d = dialog ();
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.recovery_established_ = !active;
    if (active) d.recovery_.begin ();
    configuration_->pause_recovery (paused);
    auto const message = HamlibStreamSession::backendFailureMessage (-RIG_ESECURITY, "opening rig");
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    QSignalSpy ordinary {configuration_.get (), &Configuration::transceiver_failure};
    QSignalSpy starts {&d, &Configuration::impl::start_transceiver};

    d.handle_recovery_failure (HamlibStreamSession::FailureKind::Authentication,
      "open", -RIG_ESECURITY, 123, 0, message);
    QCOMPARE (terminal.count (), 0);
    QVERIFY (session->isValid ());
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::Authentication,
      "open", -RIG_ESECURITY, 0, 0, message);
    QCOMPARE (terminal.count (), paused ? 0 : 1);
    QVERIFY (!session->isValid ());
    QVERIFY (!d.recovery_.active ());
    QVERIFY (!d.recovery_.dispatch (d.recovery_now () + 1000000));
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::Authentication,
      "open", -RIG_ESECURITY, 0, 0, message);
    configuration_->pause_recovery (false);
    QCOMPARE (terminal.count (), 1);
    QCOMPARE (terminal.front ().front ().toString (), message);
    QVERIFY (!message.contains ("exhausted"));
    QVERIFY (!configuration_->recovery_active ());
    d.recovery_teardown_complete ();
    d.recovery_tick ();
    QCOMPARE (starts.count (), 0);
    QCOMPARE (ordinary.count (), 0);
    QCOMPARE (terminal.count (), 1);
  }

  void unprovenAuthenticationKeepsManualFailurePath ()
  {
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    auto const message = HamlibStreamSession::backendFailureMessage (-RIG_ESECURITY, "opening rig");
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    QSignalSpy ordinary {configuration_.get (), &Configuration::transceiver_failure};
    QSignalSpy recovery {configuration_.get (), &Configuration::recovery_started};
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::Authentication,
      "open", -RIG_ESECURITY, 0, 0, message);
    d.handle_transceiver_failure (message);
    QCOMPARE (ordinary.count (), 1);
    QCOMPARE (ordinary.front ().front ().toString (), message);
    QCOMPARE (terminal.count (), 0);
    QCOMPARE (recovery.count (), 0);
    QVERIFY (!configuration_->recovery_active ());
  }

  void localConfigurationStopsButLocalTxDoesNotReopen ()
  {
    auto& d = dialog ();
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.recovery_established_ = true;
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::LocalTx,
      "write", 0, 0, 0, "local backpressure");
    QVERIFY (session->isValid ());
    QVERIFY (!d.recovery_.active ());
    QCOMPARE (terminal.count (), 0);
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::LocalConfiguration,
      "read", -RIG_EINVAL, 0, 0, "incomplete PCM frame");
    QCOMPARE (terminal.count (), 1);
    QVERIFY (!d.recovery_.active ());
    QVERIFY (!session->isValid ());
  }

  void readinessHidesStopWithoutResettingBudget ()
  {
    auto& d = dialog ();
    auto session = std::make_shared<HamlibStreamSession> ();
    d.hamlib_stream_session_ = session;
    d.opened_rig_parameters_.hamlib_audio_rx = true;
    d.recovery_rx_requested_ = true;
    d.recovery_cat_online_ = true;
    d.recovery_.begin ();
    QVERIFY (d.recovery_.schedule (0));
    QVERIFY (d.recovery_.dispatch (1000));
    d.recovery_tick ();
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Recovering);
    QVERIFY (!d.recovery_ready_);
    configuration_->set_hamlib_receive_expected (false);
    d.recovery_tick ();
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Reconnected);
    QCOMPARE (d.recovery_.attempts (), 1);
    QVERIFY (d.recovery_.active ());
    configuration_->stop_recovery ();
    QVERIFY (session->isValid ());
    QVERIFY (d.recovery_.active ());
    configuration_->pause_recovery (true);
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Reconnected);
    configuration_->pause_recovery (false);
    auto const before = d.recovery_now ();
    d.handle_recovery_failure (HamlibStreamSession::FailureKind::Backend,
      "poll", -RIG_EIO, 0, 0, "flap");
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Recovering);
    QCOMPARE (d.recovery_.attempts (), 1);
    verifyRetryDelay (before, 2000);
  }

  void healthyCompletionClearsPresentation ()
  {
    auto& d = dialog ();
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.opened_rig_parameters_.hamlib_audio_tx = true;
    d.recovery_cat_online_ = true;
    d.recovery_.begin ();
    QVERIFY (!d.recovery_.healthy (true, d.recovery_now () - 10000));
    d.recovery_tick ();
    QVERIFY (!d.recovery_.active ());
    QVERIFY (d.recovery_established_);
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Inactive);
  }

  void stoppedRecoveryWaitsForExplicitRetryAndTeardown ()
  {
    auto& d = dialog ();
    d.rig_params_.hamlib_audio_tx = true;
    d.recovery_.begin ();
    d.recovery_.schedule (0);
    d.recovery_.dispatch (1000);
    d.rig_teardown_pending_ = true;
    QSignalSpy terminal {configuration_.get (), &Configuration::recovery_failed};
    configuration_->stop_recovery ();
    QCOMPARE (terminal.count (), 0);
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Stopped);
    QVERIFY (!configuration_->transceiver_online ());
    QVERIFY (!d.open_rig ());
    configuration_->set_hamlib_receive_expected (true);
    configuration_->pause_recovery (true);
    configuration_->pause_recovery (false);
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Stopped);
    QVERIFY (!d.recovery_timer_.isActive ());
    configuration_->retry_recovery ();
    QVERIFY (d.recovery_.active ());
    QCOMPARE (d.recovery_.attempts (), 0);
    QCOMPARE (d.recovery_.remaining (d.recovery_now ()), qint64 {-1});
    configuration_->retry_recovery ();
    QCOMPARE (d.recovery_.attempts (), 0);
    d.rig_teardown_pending_ = false;
    auto const before = d.recovery_now ();
    d.recovery_teardown_complete ();
    verifyRetryDelay (before, 1000);
    QVERIFY (d.recovery_timer_.isActive ());
    QVERIFY (d.recovery_parameters_ == d.rig_params_);
    configuration_->transceiver_offline ();
    QCOMPARE (d.recovery_status_, Configuration::RecoveryStatus::Inactive);
  }

  void unchangedSettingsPreserveStoppedRecovery ()
  {
    auto& d = dialog ();
    d.rig_params_ = d.gather_rig_data ();
    d.recovery_.begin ();
    configuration_->stop_recovery ();
    d.rig_changed_ = true;
    d.have_rig_ = true;
    QSignalSpy starts {&d, &Configuration::impl::start_transceiver};
    configuration_->pause_recovery (true);
    ui ().CAT_port_combo_box->setEditText ("/dev/discarded");
    d.reject ();
    configuration_->pause_recovery (false);
    QCOMPARE (starts.count (), 0);
    QVERIFY (d.recovery_stopped_);
    configuration_->pause_recovery (true);
    d.accept ();
    configuration_->pause_recovery (false);
    QCOMPARE (starts.count (), 0);
    QVERIFY (d.recovery_stopped_);
  }

  void timerOnlyRunsForManagedSessionsOrRecovery ()
  {
    auto& d = dialog ();
    QVERIFY (!d.recovery_timer_.isActive ());
    d.hamlib_stream_session_ = std::make_shared<HamlibStreamSession> ();
    d.opened_rig_parameters_.hamlib_audio_rx = true;
    d.update_recovery_timer ();
    QVERIFY (d.recovery_timer_.isActive ());
    QVERIFY (!d.recovery_established_);
    configuration_->transceiver_offline ();
    QVERIFY (!d.recovery_timer_.isActive ());
  }

  void staleNaudioSettingsDoNotChangeHamlibSelection_data ()
  {
    independentHamlibAudioSelection_data ();
  }

  void staleNaudioSettingsDoNotChangeHamlibSelection ()
  {
    QFETCH (bool, rx);
    QFETCH (bool, tx);
    settings_->setValue ("Configuration/Rig", login_rig_);
    settings_->setValue ("Configuration/NetworkAudio", true);
    settings_->setValue ("Configuration/NetworkAudioTx", true);
    settings_->setValue ("Configuration/NetworkAudioServer", "localhost:4533");
    settings_->setValue ("Configuration/HamlibAudioRx", rx);
    settings_->setValue ("Configuration/HamlibAudioTx", tx);
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QCOMPARE (configuration_->hamlib_audio_rx (), bool (HAVE_HAMLIB_STREAM_API && rx));
    QCOMPARE (configuration_->hamlib_audio_tx (), bool (HAVE_HAMLIB_STREAM_API && tx));
    QCOMPARE (ui ().hamlib_audio_rx_check_box->isChecked (), configuration_->hamlib_audio_rx ());
    QCOMPARE (ui ().hamlib_audio_tx_check_box->isChecked (), configuration_->hamlib_audio_tx ());
    dialog ().write_settings ();
    QVERIFY (settings_->value ("Configuration/NetworkAudio").toBool ());
    QVERIFY (settings_->value ("Configuration/NetworkAudioTx").toBool ());
    QCOMPARE (settings_->value ("Configuration/NetworkAudioServer").toString (), QString {"localhost:4533"});
  }

  void persistedTciAudioTakesPrecedence ()
  {
    settings_->setValue ("Configuration/Rig", "TCI Client");
    settings_->setValue ("Configuration/TCIAudio", true);
    settings_->setValue ("Configuration/NetworkAudio", true);
    settings_->setValue ("Configuration/NetworkAudioServer", "localhost:4533");
    settings_->setValue ("Configuration/HamlibAudioRx", true);
    settings_->setValue ("Configuration/HamlibAudioTx", true);
    dialog ().read_settings ();
    QVERIFY (!configuration_->hamlib_audio_rx ());
    QVERIFY (!configuration_->hamlib_audio_tx ());
  }

  void hamlibAttenuationPersistence_data ()
  {
    QTest::addColumn<QString> ("key");
    QTest::addColumn<int> ("saved");
    QTest::addColumn<int> ("expected");
    QTest::newRow ("first-use") << QString {} << 0 << 0;
    QTest::newRow ("saved") << QString {"HamlibAudioRxAttenuation"} << 37 << 37;
    QTest::newRow ("minimum") << QString {"HamlibAudioRxAttenuation"} << -5 << 0;
    QTest::newRow ("maximum") << QString {"HamlibAudioRxAttenuation"} << 95 << 90;
    QTest::newRow ("legacy") << QString {"HamlibAudioRxGain"} << 12 << 42;
  }

  void hamlibAttenuationPersistence ()
  {
    QFETCH (QString, key);
    QFETCH (int, saved);
    QFETCH (int, expected);
    if (!key.isEmpty ()) settings_->setValue ("Configuration/" + key, saved);
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QCOMPARE (configuration_->hamlib_audio_rx_attenuation_db (), expected);
    QCOMPARE (ui ().hamlib_audio_rx_attenuation_spin_box->value (), expected);
    dialog ().write_settings ();
    QCOMPARE (settings_->value ("Configuration/HamlibAudioRxAttenuation").toInt (), expected);
    QVERIFY (!settings_->contains ("Configuration/HamlibAudioRxGain"));
  }

  void unavailableHamlibAudioFallsBackToLocalDevices ()
  {
#if HAVE_HAMLIB_STREAM_API
    QSKIP ("The selected Hamlib provides streaming");
#else
    settings_->setValue ("Configuration/HamlibAudioRx", true);
    settings_->setValue ("Configuration/HamlibAudioTx", true);
    dialog ().read_settings ();
    dialog ().initialize_models ();
    QVERIFY (ui ().hamlib_audio_rx_group_box->isHidden ());
    QVERIFY (!ui ().hamlib_audio_rx_check_box->isChecked ());
    QVERIFY (!ui ().hamlib_audio_tx_check_box->isChecked ());
    QVERIFY (!configuration_->hamlib_audio_rx ());
    QVERIFY (!configuration_->hamlib_audio_tx ());
    QVERIFY (!dialog ().gather_rig_data ().hamlib_audio_rx);
    QVERIFY (!dialog ().gather_rig_data ().hamlib_audio_tx);
#endif
  }

  void hamlibSelectionPreservesSavedLocalDevices ()
  {
    settings_->setValue ("Configuration/Rig", login_rig_);
    settings_->setValue ("Configuration/SoundInName", "Saved local input");
    settings_->setValue ("Configuration/SoundOutName", "Saved local output");
    settings_->setValue ("Configuration/AudioInputChannel", "Right");
    settings_->setValue ("Configuration/AudioOutputChannel", "Left");
    settings_->setValue ("Configuration/HamlibAudioRx", true);
    settings_->setValue ("Configuration/HamlibAudioTx", true);
    dialog ().read_settings ();
    dialog ().write_settings ();
    QCOMPARE (settings_->value ("Configuration/SoundInName").toString (), QString {"Saved local input"});
    QCOMPARE (settings_->value ("Configuration/SoundOutName").toString (), QString {"Saved local output"});
    QCOMPARE (settings_->value ("Configuration/AudioInputChannel").toString (), QString {"Right"});
    QCOMPARE (settings_->value ("Configuration/AudioOutputChannel").toString (), QString {"Left"});
  }

  void proxyCatBecomesExplicitSerialSelection_data ()
  {
    QTest::addColumn<bool> ("rts");
    QTest::newRow ("DTR") << false;
    QTest::newRow ("RTS") << true;
  }

  void proxyCatBecomesExplicitSerialSelection ()
  {
    QFETCH (bool, rts);
    auto& u = ui ();
    u.rig_combo_box->setCurrentText ("OmniRig Rig 1");
    (rts ? u.PTT_RTS_radio_button : u.PTT_DTR_radio_button)->setChecked (true);
    u.PTT_port_combo_box->setCurrentIndex (u.PTT_port_combo_box->findText ("CAT"));
    QCOMPARE (u.PTT_port_combo_box->currentText (), QString {"CAT"});
    QCOMPARE (dialog ().validate_radio_settings (), RadioValidationError::none);
    QSignalSpy changes {u.PTT_port_combo_box, &QComboBox::currentTextChanged};
    u.rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (u.PTT_port_combo_box->currentText (), QString {});
    QCOMPARE (u.PTT_port_combo_box->currentIndex (), -1);
    QCOMPARE (changes.count (), 0);
    QCOMPARE (u.PTT_port_combo_box->findText ("USB"), -1);
    QVERIFY (u.CAT_port_combo_box->findText ("USB") >= 0);
    for (int i = 0; i != 3; ++i) dialog ().set_rig_invariants ();
    QCOMPARE (u.PTT_port_combo_box->currentText (), QString {});
    u.rig_combo_box->setCurrentText ("OmniRig Rig 1");
    QCOMPARE (u.PTT_port_combo_box->currentText (), QString {});
    u.rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (u.PTT_port_combo_box->currentText (), QString {});
    QCOMPARE (dialog ().validate_radio_settings (), RadioValidationError::invalid_ptt_port);
    u.PTT_port_combo_box->setEditText ("/dev/manually-entered-ptt");
    QCOMPARE (dialog ().validate_radio_settings (), RadioValidationError::none);
    QCOMPARE (dialog ().gather_rig_data ().ptt_port, QString {"/dev/manually-entered-ptt"});
  }

  void networkToSerialUsesFinalPorts_data ()
  {
    QTest::addColumn<bool> ("same_port");
    QTest::addColumn<bool> ("hardware");
    QTest::addColumn<bool> ("rts");
    for (bool same : {false, true})
      for (bool hw : {false, true})
        for (bool rts : {false, true})
          QTest::newRow (qPrintable (QString {"same=%1,hardware=%2,rts=%3"}.arg (same).arg (hw).arg (rts)))
            << same << hw << rts;
  }

  void networkToSerialUsesFinalPorts ()
  {
    QFETCH (bool, same_port);
    QFETCH (bool, hardware);
    QFETCH (bool, rts);
    auto& u = ui ();
    (hardware ? u.CAT_handshake_hardware_radio_button : u.CAT_handshake_none_radio_button)->setChecked (true);
    (rts ? u.PTT_RTS_radio_button : u.PTT_DTR_radio_button)->setChecked (true);
    u.PTT_port_combo_box->setEditText (same_port ? "/dev/test-cat" : "/dev/test-ptt");
    for (int i = 0; i != 3; ++i)
      {
        u.rig_combo_box->setCurrentText (network_rig_);
        QVERIFY (u.PTT_RTS_radio_button->isEnabled ());
        u.rig_combo_box->setCurrentText (serial_rig_);
        QCOMPARE (u.CAT_port_combo_box->currentText (), QString {"/dev/test-cat"});
        QCOMPARE (u.PTT_RTS_radio_button->isEnabled (), !(same_port && hardware));
        QCOMPARE (u.force_DTR_combo_box->isEnabled (), !(same_port && !rts));
        QCOMPARE (u.force_RTS_combo_box->isEnabled (), !hardware && !(same_port && rts));
        dialog ().set_rig_invariants ();
        QCOMPARE (u.PTT_RTS_radio_button->isEnabled (), !(same_port && hardware));
        QCOMPARE (u.force_DTR_combo_box->isEnabled (), !(same_port && !rts));
        QCOMPARE (u.force_RTS_combo_box->isEnabled (), !hardware && !(same_port && rts));
      }
  }

  void editablePortsUpdateWithoutActivation ()
  {
    auto& u = ui ();
    QSignalSpy activated {u.PTT_port_combo_box, QOverload<int>::of (&QComboBox::activated)};
    QVERIFY (!u.force_DTR_combo_box->isEnabled ());
    u.PTT_port_combo_box->lineEdit ()->selectAll ();
    QTest::keyClicks (u.PTT_port_combo_box->lineEdit (), "/dev/typed-port");
    QCOMPARE (activated.count (), 0);
    QVERIFY (u.force_DTR_combo_box->isEnabled ());
    u.CAT_port_combo_box->setEditText ("/dev/typed-port");
    QVERIFY (!u.force_DTR_combo_box->isEnabled ());
    u.CAT_handshake_hardware_radio_button->setChecked (true);
    QVERIFY (!u.PTT_RTS_radio_button->isEnabled ());
    u.PTT_port_combo_box->setCurrentText ("/dev/separate-port");
    QVERIFY (u.PTT_RTS_radio_button->isEnabled ());
    QVERIFY (!u.force_RTS_combo_box->isEnabled ());
  }

  void validationRefreshesBlockedProgrammaticChanges_data ()
  {
    QTest::addColumn<QString> ("port");
    QTest::newRow ("unsupported proxy") << QString {"CAT"};
    QTest::newRow ("USB is not serial PTT") << QString {"USB"};
    QTest::newRow ("empty") << QString {};
    QTest::newRow ("whitespace") << QString {"   "};
  }

  void validationRefreshesBlockedProgrammaticChanges ()
  {
    QFETCH (QString, port);
    auto& u = ui ();
    {
      QSignalBlocker blocked {u.PTT_port_combo_box};
      u.PTT_port_combo_box->setEditText (port);
    }
    QCOMPARE (dialog ().validate_radio_settings (), RadioValidationError::invalid_ptt_port);
    QVERIFY (!dialog ().rig_active_);
    QCOMPARE (dialog ().rig_params_.ptt_port, QString {"/dev/test-cat"});
  }

  void cancelRestoresSavedPorts ()
  {
    auto& u = ui ();
    u.CAT_port_combo_box->setEditText ("/dev/edited-cat");
    u.PTT_port_combo_box->setEditText ("/dev/edited-ptt");
    u.configuration_dialog_button_box->button (QDialogButtonBox::Cancel)->click ();
    QCOMPARE (u.CAT_port_combo_box->currentText (), QString {"/dev/test-cat"});
    QCOMPARE (u.PTT_port_combo_box->currentText (), QString {"/dev/test-cat"});
    QVERIFY (!u.force_DTR_combo_box->isEnabled ());
  }

  void validationRefreshesHandshakeAfterBlockedRigChange ()
  {
    auto& u = ui ();
    u.rig_combo_box->setCurrentText (network_rig_);
    u.CAT_handshake_hardware_radio_button->setChecked (true);
    u.PTT_RTS_radio_button->setChecked (true);
    QVERIFY (u.PTT_RTS_radio_button->isEnabled ());
    {
      QSignalBlocker blocked {u.rig_combo_box};
      u.rig_combo_box->setCurrentText (serial_rig_);
    }
    QCOMPARE (dialog ().validate_radio_settings (), RadioValidationError::invalid_ptt_method);
    QCOMPARE (u.CAT_port_combo_box->currentText (), u.PTT_port_combo_box->currentText ());
    QVERIFY (!u.PTT_RTS_radio_button->isEnabled ());
    QVERIFY (!u.force_RTS_combo_box->isEnabled ());
  }

  void rebuildingRigListPreservesEntriesWithoutApplyingRigChanges ()
  {
    auto& d = dialog ();
    auto rigs = d.transceiver_factory_.supported_transceivers ();
    using Caps = TransceiverFactory::Capabilities;
    rigs.insert ("Test Rig", Caps {99001, Caps::serial});
    rigs.insert ("test rig", Caps {99002, Caps::network});
    QComboBox combo;
    QSignalSpy changes {&combo, QOverload<int>::of (&QComboBox::currentIndexChanged)};
    d.populate_rig_selector (combo, rigs, "test rig");
    QCOMPARE (changes.count (), 0);
    QCOMPARE (combo.count (), rigs.size ());
    QCOMPARE (combo.itemText (0), QString {"None"});
    QCOMPARE (combo.currentText (), QString {"test rig"});
    auto index = combo.currentIndex ();
    QCOMPARE (combo.itemData (index).toUInt (), 99002u);
    QCOMPARE (combo.itemText (index + 1), QString {"Test Rig"});
    QCOMPARE (combo.itemData (index + 1).toUInt (), 99001u);

    d.populate_rig_selector (combo, rigs, "Missing test rig");
    QCOMPARE (combo.count (), rigs.size () + 1);
    QCOMPARE (combo.currentText (), QString {"Missing test rig"});
    QCOMPARE (combo.itemData (combo.currentIndex (), Qt::UserRole - 1).toInt (), combo_box_item_disabled);
    QVERIFY (combo.toolTip ().contains ("not available"));
    QCOMPARE (combo.accessibleDescription (), combo.toolTip ());
    QCOMPARE (changes.count (), 0);
  }

  void unavailableSavedRigPreservesInactiveOptions ()
  {
    configuration_.reset ();
    QString const rig {"TCI Client unavailable fixture"};
    settings_->setValue ("Configuration/Rig", rig);
    settings_->setValue ("Configuration/CATNetworkPort", "localhost:50002");
    settings_->setValue ("Configuration/CATNetworkCredentialsRig", rig);
    settings_->setValue ("Configuration/CATNetworkCredentialsEndpoint", "localhost:50001");
    settings_->setValue ("Configuration/CATNetworkUsername", "test-user");
    settings_->setValue ("Configuration/CATNetworkRememberPassword", true);
    settings_->setValue ("Configuration/CATNetworkPassword", "test-password");
    settings_->setValue ("Configuration/HamlibAudioRx", true);
    settings_->setValue ("Configuration/HamlibAudioTx", true);

    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    QVERIFY (configuration_->rig_unavailable ());
    QVERIFY (!configuration_->is_tci ());
    QVERIFY (!configuration_->hamlib_audio_rx ());
    QVERIFY (!configuration_->hamlib_audio_tx ());
    QVERIFY (dialog ().gather_rig_data ().network_password.isEmpty ());
    configuration_.reset ();

    QCOMPARE (settings_->value ("Configuration/Rig").toString (), rig);
    QCOMPARE (settings_->value ("Configuration/CATNetworkPort").toString (), QString {"localhost:50002"});
    QCOMPARE (settings_->value ("Configuration/CATNetworkCredentialsRig").toString (), rig);
    QCOMPARE (settings_->value ("Configuration/CATNetworkCredentialsEndpoint").toString (), QString {"localhost:50001"});
    QCOMPARE (settings_->value ("Configuration/CATNetworkUsername").toString (), QString {"test-user"});
    QVERIFY (settings_->value ("Configuration/CATNetworkRememberPassword").toBool ());
    QCOMPARE (settings_->value ("Configuration/CATNetworkPassword").toString (), QString {"test-password"});
    QVERIFY (settings_->value ("Configuration/HamlibAudioRx").toBool ());
    QVERIFY (settings_->value ("Configuration/HamlibAudioTx").toBool ());
  }

  void unavailableSavedRigRemainsOfflineUntilReplaced ()
  {
    auto const& supported = dialog ().transceiver_factory_.supported_transceivers ();
    auto unavailable = QString {"Unavailable saved rig fixture"};
    while (supported.contains (unavailable))
      unavailable += QLatin1Char {'_'};

    configuration_.reset ();
    settings_->setValue ("Configuration/Rig", unavailable);
    settings_->setValue ("Configuration/CATSerialPort", "/dev/saved-cat");
    settings_->setValue ("Configuration/PTTMethod", QVariant::fromValue (TransceiverFactory::PTT_method_DTR));
    settings_->setValue ("Configuration/PWRandSWR", true);
    settings_->setValue ("Configuration/CheckSWR", true);
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});

    auto& d = dialog ();
    auto& u = ui ();
    QCOMPARE (u.rig_combo_box->currentText (), unavailable);
    QVERIFY (!d.rig_available (unavailable));
    QCOMPARE (u.rig_combo_box->itemData (u.rig_combo_box->currentIndex (), Qt::UserRole - 1).toInt (),
              combo_box_item_disabled);
    QVERIFY (u.rig_combo_box->toolTip ().contains ("not available"));
    QVERIFY (u.rig_label->text ().contains ("unavailable"));
    QVERIFY (!u.CAT_control_group_box->isEnabled ());
    QVERIFY (!u.CAT_poll_interval_spin_box->isEnabled ());
    QVERIFY (!u.PTT_VOX_radio_button->isEnabled ());
    QVERIFY (!u.PTT_DTR_radio_button->isEnabled ());
    QVERIFY (!u.PTT_RTS_radio_button->isEnabled ());
    QVERIFY (!u.PTT_port_combo_box->isEnabled ());
    QVERIFY (!u.test_CAT_push_button->isEnabled ());
    QVERIFY (!u.test_PTT_push_button->isEnabled ());
    QVERIFY (!u.mode_group_box->isEnabled ());
    QVERIFY (!u.split_operation_group_box->isEnabled ());
    QCOMPARE (d.gather_rig_data ().rig_name, unavailable);
    QCOMPARE (d.gather_rig_data ().serial_port, QString {"/dev/saved-cat"});

    QSignalSpy starts {&d, &Configuration::impl::start_transceiver};
    QVERIFY (!configuration_->transceiver_online ());
    QVERIFY (configuration_->rig_unavailable ());
    QVERIFY (!configuration_->prepare_radio_mode ());
    QCOMPARE (starts.count (), 0);
    QVERIFY (!configuration_->is_transceiver_online ());

    if (u.sound_input_combo_box->currentIndex () < 0)
      u.sound_input_combo_box->addItem ("Test input");
    if (u.sound_input_channel_combo_box->currentIndex () < 0)
      u.sound_input_channel_combo_box->addItem ("Mono");
    if (u.sound_output_combo_box->currentIndex () < 0)
      u.sound_output_combo_box->addItem ("Test output");
    u.best_sp_new_dxcc_check_box->setChecked (!u.best_sp_new_dxcc_check_box->isChecked ());
    d.accept ();
    QCOMPARE (d.result (), int (QDialog::Accepted));
    QCOMPARE (settings_->value ("Configuration/Rig").toString (), unavailable);
    QVERIFY (settings_->value ("Configuration/PWRandSWR").toBool ());
    QVERIFY (settings_->value ("Configuration/CheckSWR").toBool ());
    QCOMPARE (starts.count (), 0);

    u.rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (u.rig_combo_box->currentText (), serial_rig_);
    QVERIFY (u.rig_combo_box->toolTip ().isEmpty ());
    QVERIFY (u.rig_combo_box->accessibleDescription ().isEmpty ());
    QVERIFY (u.PTT_VOX_radio_button->isEnabled ());
    QVERIFY (u.CAT_control_group_box->isEnabled ());
    QVERIFY (u.test_CAT_push_button->isEnabled ());

    d.reject ();
    QCOMPARE (u.rig_combo_box->currentText (), unavailable);
    QVERIFY (u.rig_combo_box->toolTip ().contains ("not available"));
    u.rig_combo_box->setCurrentText (serial_rig_);
    u.PTT_VOX_radio_button->setChecked (true);
    acceptWithoutOpeningRig ();
    QCOMPARE (u.rig_combo_box->findText (unavailable), -1);
    QCOMPARE (settings_->value ("Configuration/Rig").toString (), serial_rig_);
    QVERIFY (!configuration_->rig_unavailable ());
  }

  void startupWithoutRigRetainsConfiguredSerialPort ()
  {
    configuration_.reset ();
    settings_->setValue ("Configuration/Rig", "None");
    settings_->setValue ("Configuration/CATSerialPort", "/dev/saved-cat");
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    QCOMPARE (ui ().rig_combo_box->currentText (), QString {"None"});
    QCOMPARE (dialog ().gather_rig_data ().serial_port, QString {"/dev/saved-cat"});
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (ui ().CAT_port_combo_box->currentText (), QString {"/dev/saved-cat"});
  }

  void noneAfterNetworkRigKeepsSerialPortOnAccept ()
  {
    auto& u = ui ();
    u.rig_combo_box->setCurrentText (network_rig_);
    QCOMPARE (u.CAT_port_combo_box->currentText (), QString {"localhost:4532"});
    u.rig_combo_box->setCurrentText ("None");
    u.PTT_VOX_radio_button->setChecked (true);
    dialog ().accept ();
    QCOMPARE (dialog ().result (), int (QDialog::Accepted));
    QCOMPARE (settings_->value ("Configuration/CATSerialPort").toString (), QString {"/dev/test-cat"});
    u.rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (u.CAT_port_combo_box->currentText (), QString {"/dev/test-cat"});
  }

  void serialRigSharesDiscoveryDuringStartupAndOpen ()
  {
    configuration_.reset ();
    settings_->setValue ("Configuration/Rig", serial_rig_);
    static int scans;
    scans = 0;
    auto ports = [] { ++scans; return QList<QSerialPortInfo> {}; };
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get (),
                                             nullptr, ports});
    QCOMPARE (scans, 1);
    scans = 0;
    auto const result = execSettings (*configuration_, [&] { dialog ().done (QDialog::Rejected); });
    QCOMPARE (result, int (QDialog::Rejected));
    QCOMPARE (scans, 1);
  }

  void noneRetainsSerialPortSelection ()
  {
    auto& u = ui ();
    u.CAT_port_combo_box->setEditText ("/dev/edited-cat");
    u.rig_combo_box->setCurrentText ("None");
    u.rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (u.CAT_port_combo_box->currentText (), QString {"/dev/edited-cat"});
  }

  void openingSettingsShowsLoadedHamlibVersion ()
  {
    QString visible_version;
    auto const result = execSettings (*configuration_, [&] {
      visible_version = ui ().in_use->text ();
      dialog ().reject ();
    });
    QCOMPARE (result, int (QDialog::Rejected));
    QCOMPARE (visible_version, QString {QLatin1String (hamlib_version2)});
  }

  void CALL3DownloadKeepsBothButtonsDisabled_data ()
  {
    QTest::addColumn<bool> ("success");
    QTest::newRow ("saved") << true;
    QTest::newRow ("failed") << false;
  }

  void CALL3DownloadKeepsBothButtonsDisabled ()
  {
    QFETCH (bool, success);
    QTemporaryDir call3;
    QVERIFY (call3.isValid ());
    auto const current = call3.filePath ("CALL3.TXT");
    auto const backup = call3.filePath ("CALL3_backup.TXT");
    QByteArray const old_data {"// Version: previous\n"};
    QByteArray const new_data {"// Version: candidate\n"};
    QVERIFY (writeHistoryFile (current, old_data));

    ControlledDownloadNetwork network;
    auto& d = dialog ();
    QScopedValueRollback<QNetworkAccessManager *> manager {d.network_manager_, &network};
    QScopedValueRollback<QDir> path {d.writeable_data_dir_, QDir {call3.path ()}};
    auto& controls = ui ();
    auto both_enabled = [&] {
      return controls.CALL3_download_button->isEnabled () && controls.CALL3_EME_download_button->isEnabled ();
    };
    auto both_disabled = [&] {
      return !controls.CALL3_download_button->isEnabled () && !controls.CALL3_EME_download_button->isEnabled ();
    };

    QVERIFY (both_enabled ());
    controls.CALL3_download_button->click ();
    QVERIFY (both_disabled ());
    QVERIFY (network.reply);
    QCOMPARE (network.reply->operation (), QNetworkAccessManager::HeadOperation);
    network.reply->finish ();
    QVERIFY (network.reply);
    QCOMPARE (network.reply->operation (), QNetworkAccessManager::GetOperation);
    QCOMPARE (network.reply->url ().fileName (), QString {"CALL3.TXT"});
    d.on_CALL3_EME_download_button_clicked (false);
    QCOMPARE (network.requests, 2);
    QCOMPARE (historyFileContents (backup), old_data);
    network.reply->send (new_data);
    if (!success)
      {
        network.reply->report_error (QNetworkReply::RemoteHostClosedError);
        QVERIFY (both_disabled ());
      }
    network.reply->finish ();
    QVERIFY (both_enabled ());
    if (!success)
      {
        QTRY_COMPARE (messages_, QStringList {Configuration::impl::tr ("Error Loading CALL3.TXT file")});
        messages_.clear ();
      }
    QCOMPARE (historyFileContents (current), success ? new_data : old_data);
    QCOMPARE (historyFileContents (backup), old_data);

    controls.CALL3_EME_download_button->click ();
    QVERIFY (both_disabled ());
    QVERIFY (network.reply);
    QCOMPARE (network.reply->url ().fileName (), QString {"CALL3_EME.TXT"});
    network.reply->finish ();
    network.reply->send (new_data);
    network.reply->finish ();
    QCOMPARE (historyFileContents (current), new_data);
  }

#ifdef Q_OS_WIN
  void recreatedSettingsKeepsHamlibRestartState ()
  {
    if (!configuration_->hamlib_updates_supported ())
      QSKIP ("Requires an updatable Hamlib 4 DLL");
    QTemporaryDir installation;
    QVERIFY (installation.isValid ());
    auto const module = GetModuleHandleW (L"libhamlib-4.dll");
    QVERIFY (module);
    wchar_t path[32768];
    auto const length = GetModuleFileNameW (module, path, sizeof path / sizeof *path);
    QVERIFY (length && length < sizeof path / sizeof *path);
    auto const loaded = historyFileContents (QString::fromWCharArray (path, static_cast<int> (length)));
    QVERIFY (!loaded.isEmpty ());
    auto const installed = installation.filePath ("libhamlib-4.dll");
    auto const backup = installation.filePath ("libhamlib-4_old.dll");
    QByteArray const replacement = loaded + "test snapshot";
    QVERIFY (writeHistoryFile (installed, loaded));
    QVERIFY (writeHistoryFile (backup, loaded + "previous snapshot"));
    HamlibUpdateState update_state {QDir {installation.path ()}};
    ControlledDownloadNetwork network;
    {
      Configuration first {&network, QDir {directory_.path ()}, settings_.get (), nullptr, nullptr, &update_state};
      first.m_->display_file_information ();
      first.m_->ui_->hamlib_download_button->click ();
      QVERIFY (network.reply);
      QCOMPARE (network.reply->operation (), QNetworkAccessManager::HeadOperation);
      network.reply->finish ();
      QVERIFY (network.reply);
      QCOMPARE (network.reply->operation (), QNetworkAccessManager::GetOperation);
      network.reply->send (replacement);
      network.reply->finish ();
      QTRY_COMPARE (messages_, QStringList {Configuration::impl::tr ("Hamlib update installed successfully.")});
      messages_.clear ();
      QCOMPARE (historyFileContents (installed), replacement);
      QCOMPARE (historyFileContents (backup), loaded);
    }

    QSettings other_settings {directory_.filePath ("hamlib-alternate.ini"), QSettings::IniFormat};
    Configuration other {&network, QDir {directory_.path ()}, &other_settings, nullptr, nullptr, &update_state};
    auto& dialog = *other.m_;
    auto& controls = *dialog.ui_;
    QString status;
    bool update_enabled = true;
    auto const result = execSettings (other, [&] {
      status = controls.in_use->text ();
      update_enabled = controls.hamlib_download_button->isEnabled ();
      dialog.reject ();
    });
    QCOMPARE (result, int (QDialog::Rejected));
    QCOMPARE (status, Configuration::impl::tr ("Restart WSJT-X to use the installed Hamlib DLL."));
    QVERIFY (!update_enabled);

    controls.revert_update_button->click ();
    QCOMPARE (messages_, QStringList {Configuration::impl::tr ("Hamlib backup restored. WSJT-X is already using this version.")});
    messages_.clear ();
    QCOMPARE (historyFileContents (installed), loaded);
    QVERIFY (!controls.hamlib_download_button->isEnabled ());
  }
#endif

  void combinedHistoryPreservesLookupSemantics ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const primary = history.filePath ("wsjtx_log.adi");
    auto const supplemental = history.filePath ("station.adi");
    QByteArray const primary_record {"<call:5>K1ABC<gridsquare:6>FN42aa<band:3>20m<mode:3>FT8<eor>"};
    QByteArray const supplemental_records {primary_record
      + "<call:5>DL1AA<gridsquare:6>JO31bb<band:3>40m<mode:4>MFSK<submode:3>FT4<eor>"
        "<call:5>K2XYZ<gridsquare:4>FN31<band:3>20m<mode:3>FT8<eor>"};
    QVERIFY (writeHistoryFile (primary, primary_record));
    QVERIFY (writeHistoryFile (supplemental, supplemental_records));
    setCommittedHistory (QStringList {supplemental});

    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QCOMPARE (finished.at (0).at (0).toInt (), 3);
    QVERIFY (finished.at (0).at (2).toString ().isEmpty ());
    QVERIFY (worked.call_worked ("k1abc", "ft8", "20m"));
    QVERIFY (worked.call_worked ("DL1AA", "FT4", "40m"));
    QVERIFY (worked.call_worked ("K2XYZ", {}, {}));
    QVERIFY (!worked.call_worked ("DL1AA", "FT8", "40m"));
    QVERIFY (!worked.call_worked ("K1ABC", "FT8", "40m"));
    QVERIFY (worked.grid_worked ("JO31cc", "FT4", "40m"));
    QVERIFY (worked.country_worked ("Germany", "FT4", "40m", AD1CCty::EntityView::DXCC));
    QVERIFY (worked.continent_worked (AD1CCty::Continent::NA, "FT8", "20m"));
    QVERIFY (worked.CQ_zone_worked (14, "FT4", "40m"));
    QVERIFY (worked.ITU_zone_worked (28, "FT4", "40m"));
  }

  void historySourcesNormalizeLexicallyAndResolveAliasesWhenLoading ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const primary = history.filePath ("wsjtx_log.adi");
    auto const source = history.filePath ("station.adi");
    auto const missing = history.filePath ("unavailable.adi");
    QVERIFY (writeHistoryFile (primary, "<call:5>K1ABC<band:3>20m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (source, "<call:5>DL1AA<band:3>40m<mode:3>FT8<eor>"));
    QStringList files {primary, source, history.filePath ("./station.adi"), missing, missing};
    QStringList expected {source, missing};
#ifndef Q_OS_WIN
    auto const alias = history.filePath ("alias.adi");
    auto const primary_alias = history.filePath ("primary-alias.adi");
    QVERIFY (QFile::link (source, alias));
    QVERIFY (QFile::link (primary, primary_alias));
    files.append (alias);
    files.append (primary_alias);
    expected.append (alias);
    expected.append (primary_alias);
#endif
    QCOMPARE (WorkedBefore::normalize_history_files (files, primary), expected);
    setCommittedHistory (expected);
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QCOMPARE (finished.at (0).at (0).toInt (), 2);
    QVERIFY (worked.call_worked ("K1ABC", "FT8", "20m"));
    QVERIFY (worked.call_worked ("DL1AA", "FT8", "40m"));
    QVERIFY (worked.load_status ().contains ("2 of 3 files loaded"));
    QVERIFY (worked.load_errors ().contains (QDir::toNativeSeparators (missing)));
    QCOMPARE (configuration_->supplemental_history_files (), expected);
  }

  void supplementalRemovalAndLoggingLeaveSourceUntouched ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const supplemental = history.filePath ("station.adi");
    QByteArray const contents {"<call:5>DL1AA<band:3>40m<mode:3>FT8<eor>"};
    QVERIFY (writeHistoryFile (supplemental, contents));
    setCommittedHistory (QStringList {supplemental});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QVERIFY (worked.call_worked ("DL1AA", {}, {}));
    QByteArray const new_record {"<call:5>K3NEW<gridsquare:4>FN20<band:3>20m<mode:3>FT8"};
    QVERIFY (worked.add ("K3NEW", "FN20", "20m", "FT8", new_record));
    QCOMPARE (historyFileContents (supplemental), contents);
    QVERIFY (historyFileContents (worked.path ()).contains (new_record));

    setCommittedHistory ({});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 2);
    QVERIFY (!worked.call_worked ("DL1AA", {}, {}));
    QVERIFY (worked.call_worked ("K3NEW", "FT8", "20m"));
    QCOMPARE (historyFileContents (supplemental), contents);
  }

  void partialHistoryIdentifiesFailedSources ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const readable = history.filePath ("readable.adi");
    auto const missing = history.filePath ("missing.adi");
    auto const malformed = history.filePath ("malformed.adi");
    auto const unreadable = history.filePath ("directory.adi");
    QVERIFY (writeHistoryFile (readable, "<call:5>K1ABC<band:3>20m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (malformed, "not an ADIF export"));
    QVERIFY (QDir {}.mkpath (unreadable));
    setCommittedHistory (QStringList {readable, missing, malformed, unreadable});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QCOMPARE (finished.at (0).at (0).toInt (), 1);
    auto const error = finished.at (0).at (2).toString ();
    QVERIFY2 (error.contains (QDir::toNativeSeparators (missing)), qPrintable (error));
    QVERIFY2 (error.contains (QDir::toNativeSeparators (malformed)), qPrintable (error));
    QVERIFY2 (error.contains (QDir::toNativeSeparators (unreadable)), qPrintable (error));
    QCOMPARE (worked.load_errors (), error);
    QVERIFY (worked.call_worked ("K1ABC", "FT8", "20m"));
    QCOMPARE (configuration_->supplemental_history_files ().size (), 4);

    setCommittedHistory (QStringList {missing});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 2);
    QCOMPARE (finished.at (1).at (0).toInt (), 0);
    QVERIFY (worked.load_errors ().contains (QDir::toNativeSeparators (missing)));
    QVERIFY (!worked.call_worked ("K1ABC", {}, {}));

    setCommittedHistory ({});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 3);
    QCOMPARE (finished.at (2).at (0).toInt (), 0);
    QVERIFY (finished.at (2).at (2).toString ().isEmpty ());
    QVERIFY (worked.load_errors ().isEmpty ());
    QVERIFY (!worked.call_worked ("K1ABC", {}, {}));
  }

  void folderHistoryDiscoversCurrentFilesAndOptionalSubfolders ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const exports = history.filePath ("exports");
    auto const nested = exports + "/2026";
    QVERIFY (QDir {}.mkpath (nested));
    auto const immediate = exports + "/station.adi";
    auto const mixed_case = exports + "/contest.AdIf";
    auto const nested_file = nested + "/activation.ADI";
    QVERIFY (writeHistoryFile (immediate, "<call:5>K1ABC<band:3>20m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (mixed_case, "<call:5>DL1AA<band:3>40m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (nested_file, "<call:5>K2XYZ<band:3>20m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (exports + "/notes.txt", "<call:5>K4TXT<eor>"));
#ifndef Q_OS_WIN
    QVERIFY (writeHistoryFile (exports + "/.hidden.adi", "<call:5>K4HID<eor>"));
    QVERIFY (QDir {}.mkpath (exports + "/.archive"));
    QVERIFY (writeHistoryFile (exports + "/.archive/backup.adi", "<call:5>K4BAK<eor>"));
#endif
    HistoryFolder const folder {exports};
    QVERIFY (!folder.include_subfolders);
    setCommittedHistory ({}, HistoryFolders {folder});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QCOMPARE (finished.at (0).at (0).toInt (), 2);
    QVERIFY (worked.call_worked ("K1ABC", "FT8", "20m"));
    QVERIFY (worked.call_worked ("DL1AA", "FT8", "40m"));
    QVERIFY (!worked.call_worked ("K2XYZ", {}, {}));
    QVERIFY (worked.load_errors ().isEmpty ());
    QVERIFY (worked.load_status ().contains ("This folder only"));
    QVERIFY (worked.load_status ().contains ("2 matching files"));

    setCommittedHistory ({}, HistoryFolders {{exports, true}});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 2);
    QCOMPARE (finished.at (1).at (0).toInt (), 3);
    QVERIFY (worked.call_worked ("K2XYZ", "FT8", "20m"));
    QVERIFY (!worked.call_worked ("K4TXT", {}, {}));
    QVERIFY (!worked.call_worked ("K4HID", {}, {}));
    QVERIFY (!worked.call_worked ("K4BAK", {}, {}));
    QVERIFY (worked.load_status ().contains ("Includes subfolders"));

    QVERIFY (QFile::remove (immediate));
    QVERIFY (QDir {}.mkpath (exports + "/2027/new"));
    QVERIFY (writeHistoryFile (exports + "/2027/new/activation.adif", "<call:5>K3NEW<eor>"));
    QVERIFY (worked.call_worked ("K1ABC", {}, {}));
    QVERIFY (!worked.call_worked ("K3NEW", {}, {}));
    worked.reload ();
    QTRY_COMPARE (finished.count (), 3);
    QCOMPARE (finished.at (2).at (0).toInt (), 3);
    QVERIFY (!worked.call_worked ("K1ABC", {}, {}));
    QVERIFY (worked.call_worked ("K3NEW", {}, {}));
  }

  void overlappingHistoryFoldersLoadEachFileOnceAndStayReadOnly ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const nested = history.filePath ("exports");
    QVERIFY (QDir {}.mkpath (nested));
    auto const source = nested + "/station.adi";
    QByteArray const contents {"<call:5>DL1AA<band:3>40m<mode:3>FT8<eor>"};
    QVERIFY (writeHistoryFile (source, contents));
    QVERIFY (writeHistoryFile (history.filePath ("wsjtx_log.adi"), "<call:5>K1ABC<eor>"));
    setCommittedHistory (QStringList {source}, HistoryFolders {{history.path (), true}, {nested, false}});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QCOMPARE (finished.at (0).at (0).toInt (), 2);
    QVERIFY2 (worked.load_status ().contains ("; 2 files loaded."), qPrintable (worked.load_status ()));
    QVERIFY (worked.load_errors ().isEmpty ());
    QVERIFY (worked.add ("K3NEW", "FN20", "20m", "FT8",
                        "<call:5>K3NEW<gridsquare:4>FN20<band:3>20m<mode:3>FT8"));
    QCOMPARE (historyFileContents (source), contents);

    setCommittedHistory (QStringList {source}, {});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 2);
    QVERIFY (worked.call_worked ("DL1AA", {}, {}));
    QVERIFY (worked.call_worked ("K3NEW", {}, {}));
    QCOMPARE (configuration_->supplemental_history_files (), QStringList {source});
    setCommittedHistory ({}, {});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 3);
    QVERIFY (!worked.call_worked ("DL1AA", {}, {}));
    QVERIFY (worked.call_worked ("K3NEW", {}, {}));
    QCOMPARE (historyFileContents (source), contents);
  }

  void folderHistoryDistinguishesEmptyMissingAndMalformedSources ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const empty = history.filePath ("empty");
    auto const exports = history.filePath ("exports");
    auto const missing = history.filePath ("disconnected");
    QVERIFY (QDir {}.mkpath (empty));
    QVERIFY (QDir {}.mkpath (exports));
    auto const good = exports + "/good.adi";
    auto const bad = exports + "/broken.adif";
    QVERIFY (writeHistoryFile (good, "<call:5>K1ABC<eor>"));
    QByteArray const damaged {"<call:5>K2BAD<eor><call:99>truncated"};
    QVERIFY (writeHistoryFile (bad, damaged));
    setCommittedHistory ({}, HistoryFolders {{empty, false}});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QVERIFY (worked.load_errors ().isEmpty ());
    QVERIFY (worked.load_status ().contains (QDir::toNativeSeparators (empty)));
    QVERIFY (worked.load_status ().contains ("0 matching files"));

    setCommittedHistory ({}, HistoryFolders {{empty, false}, {exports, false}, {missing, true}});
    worked.reload ();
    QTRY_COMPARE (finished.count (), 2);
    QCOMPARE (finished.at (1).at (0).toInt (), 2);
    QVERIFY (worked.call_worked ("K1ABC", {}, {}));
    QVERIFY (worked.call_worked ("K2BAD", {}, {}));
    QVERIFY (!worked.call_worked ("TRUNCATED", {}, {}));
    QCOMPARE (historyFileContents (bad), damaged);
    QVERIFY (worked.load_errors ().contains (QDir::toNativeSeparators (bad)));
    QVERIFY (worked.load_errors ().contains (QDir::toNativeSeparators (missing)));
    QVERIFY (!worked.load_errors ().contains (QDir::toNativeSeparators (empty)));
    QVERIFY2 (worked.load_status ().contains ("1 of 2 files loaded"), qPrintable (worked.load_status ()));
    QVERIFY (worked.load_status ().contains ("1 incomplete; 0 failed."));
    QVERIFY (worked.load_status ().contains ("Directory discovery failures: 1"));
    QCOMPARE (configuration_->supplemental_history_folders ().size (), 3);

    QVERIFY (QDir {}.mkpath (missing));
    QVERIFY (writeHistoryFile (missing + "/returned.adi", "<call:5>K3NEW<eor>"));
    QVERIFY (QFile::remove (bad));
    worked.reload ();
    QTRY_COMPARE (finished.count (), 3);
    QVERIFY (worked.load_errors ().isEmpty ());
    QCOMPARE (finished.at (2).at (0).toInt (), 2);
    QVERIFY (worked.call_worked ("K1ABC", {}, {}));
    QVERIFY (worked.call_worked ("K3NEW", {}, {}));
    QVERIFY (!worked.call_worked ("K2BAD", {}, {}));
  }

  void folderHistoryReportsUnreadableDirectories ()
  {
#ifdef Q_OS_WIN
    QSKIP ("QFile permissions do not control directory ACL traversal on Windows.");
#else
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const exports = history.filePath ("exports");
    auto const locked = exports + "/locked";
    QVERIFY (QDir {}.mkpath (locked));
    QVERIFY (writeHistoryFile (exports + "/good.adi", "<call:5>K1ABC<eor>"));
    QVERIFY (writeHistoryFile (locked + "/hidden.adi", "<call:5>K2HID<eor>"));
    auto const permissions = QFile::permissions (locked);
    QVERIFY (QFile::setPermissions (locked, {}));
    bool const inaccessible = !QFileInfo {locked}.isReadable ();
    if (!inaccessible)
      {
        QFile::setPermissions (locked, permissions);
        QSKIP ("This account can still read directories without read permission.");
      }
    setCommittedHistory ({}, HistoryFolders {{exports, true}, {locked, false}});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    bool const completed = finished.wait (5000);
    QVERIFY (QFile::setPermissions (locked, permissions));
    QVERIFY (completed);
    QVERIFY (worked.call_worked ("K1ABC", {}, {}));
    QVERIFY (!worked.call_worked ("K2HID", {}, {}));
    QVERIFY (worked.load_errors ().contains (QDir::toNativeSeparators (locked)));
    QVERIFY (worked.load_status ().contains ("Directory discovery failures:"));
#endif
  }

  void folderHistorySkipsDirectorySymlinksAndDeduplicatesFileAliases ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const exports = history.filePath ("exports");
    auto const outside = history.filePath ("outside");
    auto const root_alias = history.filePath ("export-alias");
    QVERIFY (QDir {}.mkpath (exports));
    QVERIFY (QDir {}.mkpath (outside));
    auto const primary = history.filePath ("wsjtx_log.adi");
    auto const source = exports + "/station.adi";
    QVERIFY (writeHistoryFile (primary, "<call:5>K1ABC<eor>"));
    QVERIFY (writeHistoryFile (source, "<call:5>DL1AA<eor>"));
    QVERIFY (writeHistoryFile (outside + "/excluded.adi", "<call:5>K2OUT<eor>"));
    if (!createHistorySymlink (exports, root_alias, true))
      QSKIP ("Creating filesystem directory symlinks is unavailable.");
    QVERIFY (createHistorySymlink (outside, exports + "/outside-link", true));
    QVERIFY (createHistorySymlink (exports, exports + "/loop", true));
    if (!createHistorySymlink (source, exports + "/alias.adif", false))
      QSKIP ("Creating filesystem file symlinks is unavailable.");
    QVERIFY (createHistorySymlink (primary, exports + "/primary.adi", false));
    setCommittedHistory (QStringList {source}, HistoryFolders {{root_alias, true}, {exports, true}});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 1);
    QCOMPARE (finished.at (0).at (0).toInt (), 2);
    QVERIFY (worked.call_worked ("K1ABC", {}, {}));
    QVERIFY (worked.call_worked ("DL1AA", {}, {}));
    QVERIFY (!worked.call_worked ("K2OUT", {}, {}));
    QVERIFY2 (worked.load_status ().contains ("; 2 files loaded."), qPrintable (worked.load_status ()));
    QVERIFY (worked.load_errors ().isEmpty ());
    QCOMPARE (configuration_->supplemental_history_folders ().first ().path, root_alias);
  }

  void newerHistorySelectionSupersedesQueuedCompletion ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const old_folder = history.filePath ("old");
    auto const new_folder = history.filePath ("new");
    QVERIFY (QDir {}.mkpath (old_folder));
    QVERIFY (QDir {}.mkpath (new_folder));
    auto const old_source = old_folder + "/old.adi";
    auto const new_source = new_folder + "/new.adi";
    QVERIFY (writeHistoryFile (old_source, "<call:5>DL1AA<band:3>40m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (new_source, "<call:5>K1ABC<band:3>20m<mode:3>FT8<eor>"));
    setCommittedHistory ({}, HistoryFolders {{old_folder, false}});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    setCommittedHistory ({}, HistoryFolders {{new_folder, false}});
    worked.reload ();
    worked.reload ();
    QTRY_COMPARE (finished.count (), 1);
    QVERIFY (!worked.call_worked ("DL1AA", {}, {}));
    QVERIFY (worked.call_worked ("K1ABC", "FT8", "20m"));
    QCOMPARE (finished.at (0).at (0).toInt (), 1);
  }

  void loggedQsoSurvivesCompletedScanAwaitingDelivery ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    QVERIFY (writeHistoryFile (history.filePath ("wsjtx_log.adi"),
                              "<call:5>K1ABC<band:3>20m<mode:3>FT8<eor>"));
    QVERIFY (writeHistoryFile (history.filePath ("station.adi"),
                              "<call:5>DL1AA<band:3>40m<mode:3>FT8<eor>"));
    setCommittedHistory ({}, HistoryFolders {{history.path (), false}});
    WorkedBefore worked {&configuration_->history_settings ()};
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QVERIFY (QThreadPool::globalInstance ()->waitForDone (5000));
    QCOMPARE (finished.count (), 0);
    QVERIFY (worked.add ("K3NEW", "FN20", "20m", "FT8",
                        "<call:5>K3NEW<gridsquare:4>FN20<band:3>20m<mode:3>FT8"));
    QTRY_COMPARE (finished.count (), 1);
    QVERIFY (worked.call_worked ("K1ABC", "FT8", "20m"));
    QVERIFY (worked.call_worked ("K3NEW", "FT8", "20m"));
    QVERIFY (worked.call_worked ("DL1AA", "FT8", "40m"));
    QCOMPARE (finished.at (0).at (0).toInt (), 3);
  }

  void reentrantReloadPreservesCompletionErrors ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const missing = history.filePath ("missing.adi");
    auto const readable = history.filePath ("readable.adi");
    QVERIFY (writeHistoryFile (readable, "<call:5>K1ABC<band:3>20m<mode:3>FT8<eor>"));
    setCommittedHistory (QStringList {missing});
    WorkedBefore worked {&configuration_->history_settings ()};
    int completions {0};
    QString error_after_reload;
    connect (&worked, &WorkedBefore::finished_loading, &worked,
             [&] (int, QString, QString const& error) {
               if (++completions == 1)
                 {
                   setCommittedHistory (QStringList {readable});
                   worked.reload ();
                   error_after_reload = error;
                 }
             });
    QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
    QTRY_COMPARE (finished.count (), 2);
    QVERIFY (error_after_reload.contains (QDir::toNativeSeparators (missing)));
    QVERIFY (finished.at (0).at (2).toString ().contains (QDir::toNativeSeparators (missing)));
    QVERIFY (finished.at (1).at (2).toString ().isEmpty ());
    QVERIFY (worked.call_worked ("K1ABC", "FT8", "20m"));
  }

  void supplementalSettingsRequireAcceptanceAndRestore ()
  {
    auto const source = directory_.filePath ("unavailable-station-history.adi");
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText ("None");
    d.rig_params_ = d.gather_rig_data ();
    QSignalSpy changed {configuration_.get (), &Configuration::supplemental_history_sources_changed};
    d.next_supplemental_history_files_ = QStringList {source};
    QVERIFY (configuration_->supplemental_history_files ().isEmpty ());
    d.reject ();
    QVERIFY (d.next_supplemental_history_files_.isEmpty ());
    QCOMPARE (changed.count (), 0);

    auto const primary = writable_file_path (configuration_->writeable_data_dir (), "wsjtx_log.adi");
    d.next_supplemental_history_files_ = QStringList {source, source, primary};
    d.accept ();
    QCOMPARE (configuration_->supplemental_history_files (), QStringList {source});
    QCOMPARE (changed.count (), 1);
    d.accept ();
    QCOMPARE (changed.count (), 1);
    configuration_.reset ();
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    QCOMPARE (configuration_->supplemental_history_files (), QStringList {source});
    QCOMPARE (dialog ().next_supplemental_history_files_, QStringList {source});
  }

  void adifLogLocationRequiresAcceptanceAndRestore ()
  {
    auto const default_log = writable_file_path (configuration_->writeable_data_dir (), "wsjtx_log.adi");
    auto const shared_log = QDir::cleanPath (directory_.filePath ("shared/our_log.adi"));
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText ("None");
    d.rig_params_ = d.gather_rig_data ();
    QSignalSpy changed {configuration_.get (), &Configuration::supplemental_history_sources_changed};
    QCOMPARE (configuration_->adif_log_file_path (), default_log);
    d.next_adif_log_file_ = shared_log;
    d.reject ();
    QVERIFY (d.next_adif_log_file_.isEmpty ());
    QCOMPARE (configuration_->adif_log_file_path (), default_log);
    QCOMPARE (changed.count (), 0);

    {
      WorkedBefore worked {&configuration_->history_settings ()};
      QSignalSpy finished {&worked, &WorkedBefore::finished_loading};
      QTRY_COMPARE (finished.count (), 1);
      QCOMPARE (worked.path (), default_log);
      d.next_adif_log_file_ = shared_log;
      d.next_supplemental_history_files_ = QStringList {shared_log};
      d.accept ();
      QTRY_COMPARE (worked.path (), shared_log);
      QByteArray const record {"<call:5>K3NEW<gridsquare:4>FN20<band:3>20m<mode:3>FT8"};
      QVERIFY (worked.add ("K3NEW", "FN20", "20m", "FT8", record));
      QVERIFY (QFile::exists (shared_log));
    }
    QCOMPARE (configuration_->adif_log_file_path (), shared_log);
    QCOMPARE (changed.count (), 1);
    // the chosen log is the primary, so it is not also kept as a history source
    QVERIFY (configuration_->supplemental_history_files ().isEmpty ());
    d.accept ();
    QCOMPARE (changed.count (), 1);

    configuration_.reset ();
    settings_->sync ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    QCOMPARE (configuration_->adif_log_file_path (), shared_log);
    QCOMPARE (dialog ().next_adif_log_file_, shared_log);
  }

  void folderSettingsRequireAcceptanceAndPreserveIndependentScopes ()
  {
    auto const exports = directory_.filePath ("unavailable-exports");
    auto const archive = directory_.filePath ("archive");
    auto const source = directory_.filePath ("explicit.adi");
    HistoryFolders const expected {{exports, false}, {archive, true}};
    auto& d = dialog ();
    ui ().rig_combo_box->setCurrentText ("None");
    d.rig_params_ = d.gather_rig_data ();
    QSignalSpy changed {configuration_.get (), &Configuration::supplemental_history_sources_changed};
    QVERIFY (configuration_->supplemental_history_folders ().isEmpty ());
    d.next_supplemental_history_folders_ = expected;
    d.reject ();
    QVERIFY (d.next_supplemental_history_folders_.isEmpty ());
    QCOMPARE (changed.count (), 0);

    d.next_supplemental_history_folders_ = HistoryFolders {{exports, false}, {exports + "/.", true}, {archive, true}};
    d.next_supplemental_history_files_ = QStringList {source};
    d.accept ();
    QVERIFY (configuration_->supplemental_history_folders () == expected);
    QCOMPARE (configuration_->supplemental_history_files (), QStringList {source});
    QCOMPARE (changed.count (), 1);
    d.accept ();
    QCOMPARE (changed.count (), 1);
    d.next_supplemental_history_folders_.first ().include_subfolders = true;
    d.accept ();
    QCOMPARE (changed.count (), 2);
    QVERIFY (configuration_->supplemental_history_folders ().first ().include_subfolders);
    d.next_supplemental_history_folders_ = expected;
    d.accept ();
    QCOMPARE (changed.count (), 3);
    configuration_.reset ();
    settings_->sync ();
    QCOMPARE (settings_->value ("Configuration/SupplementalHistoryFolders/size").toInt (), 2);
    QCOMPARE (settings_->value ("Configuration/SupplementalHistoryFolders/1/Path").toString (), exports);
    QCOMPARE (settings_->value ("Configuration/SupplementalHistoryFolders/1/IncludeSubfolders").toBool (), false);
    QCOMPARE (settings_->value ("Configuration/SupplementalHistoryFolders/2/IncludeSubfolders").toBool (), true);
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    QVERIFY (configuration_->supplemental_history_folders () == expected);
    QVERIFY (dialog ().next_supplemental_history_folders_ == expected);
    QCOMPARE (configuration_->supplemental_history_files (), QStringList {source});
  }

  void folderSettingsWithoutRecursionFlagStayNonrecursive ()
  {
    configuration_.reset ();
    auto const path = directory_.filePath ("unavailable-exports");
    settings_->beginWriteArray ("Configuration/SupplementalHistoryFolders", 1);
    settings_->setArrayIndex (0);
    settings_->setValue ("Path", path);
    settings_->endArray ();
    configuration_.reset (new Configuration {&network_, QDir {directory_.path ()}, settings_.get ()});
    QCOMPARE (configuration_->supplemental_history_folders ().size (), 1);
    QCOMPARE (configuration_->supplemental_history_folders ().first ().path, path);
    QVERIFY (!configuration_->supplemental_history_folders ().first ().include_subfolders);
    QVERIFY (configuration_->supplemental_history_files ().isEmpty ());
  }

  void historyFolderScopeSelectionAndDialogCancellation ()
  {
    auto& d = dialog ();
    auto const source = directory_.filePath ("explicit.adi");
    auto const exports = directory_.filePath ("exports");
    auto const archive = directory_.filePath ("archive");
    HistoryFolders const saved {{exports, false}, {archive, true}};
    setCommittedHistory (QStringList {source}, saved);
    d.next_supplemental_history_files_ = QStringList {source};
    d.next_supplemental_history_folders_ = saved;
    QSignalSpy changed {configuration_.get (), &Configuration::supplemental_history_sources_changed};
    auto edit_scope = [&] (QDialog& nested) {
        auto sources = nested.findChild<QListWidget *> ("history_sources_list");
        auto recursive = nested.findChild<QCheckBox *> ("history_include_subfolders");
        QVERIFY (sources);
        QVERIFY (recursive);
        QCOMPARE (sources->count (), 3);
        QVERIFY (!recursive->isTristate ());
        QVERIFY (!recursive->isEnabled ());
        QVERIFY (!recursive->isChecked ());
        QVERIFY (!recursive->accessibleName ().isEmpty ());
        QVERIFY (recursive->accessibleDescription ().contains ("beneath the selected folder"));
        auto first = sources->item (1);
        auto second = sources->item (2);
        QVERIFY (first->data (Qt::UserRole + 1).toBool ());
        QVERIFY (!sources->item (0)->data (Qt::UserRole + 1).toBool ());
        QCOMPARE (first->data (Qt::UserRole).toString (), exports);
        QVERIFY (first->text ().contains ("Folder — "));
        QVERIFY (first->text ().contains ("This folder only"));
        sources->setCurrentRow (1);
        QVERIFY (recursive->isEnabled ());
        QVERIFY (!recursive->isChecked ());
        recursive->setFocus ();
        QTest::keyClick (recursive, Qt::Key_Space);
        QVERIFY (recursive->isChecked ());
        QVERIFY (first->data (Qt::UserRole + 2).toBool ());
        QVERIFY (first->text ().contains ("Includes subfolders"));
        QCOMPARE (first->data (Qt::AccessibleTextRole).toString (), first->text ());
        QCOMPARE (first->toolTip (), first->text ());
        sources->setCurrentRow (0);
        QVERIFY (!recursive->isEnabled ());
        QVERIFY (!recursive->isChecked ());
        QVERIFY (first->data (Qt::UserRole + 2).toBool ());
        sources->setCurrentRow (2);
        QVERIFY (recursive->isEnabled ());
        QVERIFY (recursive->isChecked ());
        first->setSelected (true);
        QVERIFY (!recursive->isEnabled ());
        QVERIFY (!recursive->isChecked ());
        QVERIFY (first->data (Qt::UserRole + 2).toBool ());
        QVERIFY (second->data (Qt::UserRole + 2).toBool ());
        sources->clearSelection ();
        QVERIFY (!recursive->isEnabled ());
        QVERIFY (!recursive->isChecked ());
      };
    QVERIFY (inspectHistoryDialog (edit_scope));
    QVERIFY (d.next_supplemental_history_folders_ == saved);
    QVERIFY (configuration_->supplemental_history_folders () == saved);
    QVERIFY (inspectHistoryDialog (edit_scope, true));
    QVERIFY (d.next_supplemental_history_folders_.first ().include_subfolders);
    QVERIFY (configuration_->supplemental_history_folders () == saved);
    QCOMPARE (changed.count (), 0);
    d.reject ();
    QVERIFY (d.next_supplemental_history_folders_ == saved);

    QVERIFY (inspectHistoryDialog ([&] (QDialog& nested) {
        auto sources = nested.findChild<QListWidget *> ("history_sources_list");
        auto remove = nested.findChild<QPushButton *> ("history_remove");
        QVERIFY (sources);
        QVERIFY (remove);
        sources->setCurrentRow (1);
        sources->item (2)->setSelected (true);
        remove->click ();
        QCOMPARE (sources->count (), 1);
      }, true));
    QVERIFY (d.next_supplemental_history_folders_.isEmpty ());
    QCOMPARE (d.next_supplemental_history_files_, QStringList {source});
    QVERIFY (configuration_->supplemental_history_folders () == saved);
    d.reject ();
    QVERIFY (d.next_supplemental_history_folders_ == saved);
    QCOMPARE (changed.count (), 0);
  }

  void historySourceDialogAnnotatesPrimaryAliasesWithoutChangingPaths ()
  {
#ifdef Q_OS_WIN
    QSKIP ("QFile::link creates shortcuts rather than filesystem symlinks on Windows.");
#else
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto const primary = history.filePath ("wsjtx_log.adi");
    auto const other = history.filePath ("other.adi");
    auto const alias = history.filePath ("alias.adi");
    auto const missing = history.filePath ("missing.adi");
    QByteArray const primary_contents {"<call:5>K1ABC<eor>"};
    QByteArray const other_contents {"<call:5>W1XYZ<eor>"};
    QVERIFY (writeHistoryFile (primary, primary_contents));
    QVERIFY (writeHistoryFile (other, other_contents));
    QVERIFY (QFile::link (primary, alias));
    auto& d = dialog ();
    QStringList const paths {alias, missing};
    setCommittedHistory (paths);
    d.next_supplemental_history_files_ = paths;

    auto inspect_alias = [&] (bool expected_annotation) {
        QVERIFY (inspectHistoryDialog ([&] (QDialog& nested) {
            auto sources = nested.findChild<QListWidget *> ();
            QVERIFY (sources);
            QCOMPARE (sources->count (), 2);
            QCOMPARE (sources->item (0)->data (Qt::UserRole).toString (), alias);
            QCOMPARE (sources->item (1)->data (Qt::UserRole).toString (), missing);
            QCOMPARE (sources->item (0)->text ().contains ("Same file as primary log"), expected_annotation);
            QCOMPARE (sources->item (0)->data (Qt::AccessibleTextRole).toString (), sources->item (0)->text ());
            QCOMPARE (sources->item (0)->toolTip (), sources->item (0)->text ());
            QCOMPARE (sources->item (1)->text (), "File — " + QDir::toNativeSeparators (missing));
          }));
        QCOMPARE (d.next_supplemental_history_files_, paths);
        QCOMPARE (configuration_->supplemental_history_files (), paths);
      };
    inspect_alias (true);
    QVERIFY (QFile::remove (alias));
    QVERIFY (QFile::link (other, alias));
    inspect_alias (false);
    QVERIFY (QFile::remove (alias));
    inspect_alias (false);
    QCOMPARE (historyFileContents (primary), primary_contents);
    QCOMPARE (historyFileContents (other), other_contents);
#endif
  }

  void historySourceDialogKeepsControlsReachable_data ()
  {
    QTest::addColumn<int> ("font_delta");
    QTest::newRow ("default-font") << 0;
    QTest::newRow ("larger-accessibility-font") << 4;
  }

  void historySourceDialogKeepsControlsReachable ()
  {
    QFETCH (int, font_delta);
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    auto& d = dialog ();
    auto font = d.font ();
    font.setPointSize (font.pointSize () + font_delta);
    auto const source = history.filePath (QString (180, 'x') + ".adi");
    d.next_supplemental_history_files_ = QStringList {source};
    d.next_supplemental_history_folders_ = HistoryFolders {{history.filePath (QString (180, 'y')), false}};
    configuration_->set_worked_before_status ("Incomplete history: one source could not be read.",
                                              source + ": " + QString (400, 'E'));

    QVERIFY (inspectHistoryDialog ([&] (QDialog& nested) {
        auto scroll = nested.findChild<QScrollArea *> ();
        auto sources = nested.findChild<QListWidget *> ();
        auto status = nested.findChild<QTextEdit *> ();
        auto primary = nested.findChild<QLineEdit *> ();
        auto buttons = nested.findChild<QDialogButtonBox *> ();
        auto recursive = nested.findChild<QCheckBox *> ("history_include_subfolders");
        QVERIFY (scroll);
        QVERIFY (sources);
        QVERIFY (status);
        QVERIFY (primary);
        QVERIFY (buttons);
        QVERIFY (recursive);
        auto const geometry_in = [] (QWidget * widget, QWidget * ancestor) {
            return QRect {widget->mapTo (ancestor, QPoint {}), widget->size ()};
          };
        nested.resize ({650, 680});
        nested.layout ()->activate ();
        QApplication::processEvents ();
        QList<QWidget *> layout_controls {sources, recursive, status};
        for (auto const& name : {"history_add_files", "history_add_folder", "history_remove", "history_open_folder"})
          {
            auto action = nested.findChild<QPushButton *> (name);
            QVERIFY2 (action, name);
            QVERIFY (action->isVisible ());
            layout_controls.append (action);
            QString diagnostic;
            {
              QDebug debug {&diagnostic};
              debug << "initial action" << name << geometry_in (action, scroll->viewport ())
                    << "viewport" << scroll->viewport ()->rect () << "dialog" << nested.size ()
                    << "content" << scroll->widget ()->size ()
                    << "scrollPosition" << scroll->verticalScrollBar ()->value ();
            }
            QVERIFY2 (scroll->viewport ()->rect ().contains (geometry_in (action, scroll->viewport ())),
                      qPrintable (diagnostic));
          }
        for (auto const& name : {"adif_log_change", "adif_log_default"})
          {
            auto action = nested.findChild<QPushButton *> (name);
            QVERIFY2 (action, name);
            layout_controls.append (action);
          }
        auto layout_overlap = [&] {
            auto control_rect = [&] (QWidget * control) {
                auto rect = control->rect ();
                if (auto button = qobject_cast<QAbstractButton *> (control))
                  {
                    QStyleOptionButton option;
                    option.initFrom (button);
                    option.text = button->text ();
                    auto const element = qobject_cast<QCheckBox *> (button)
                      ? QStyle::SE_CheckBoxLayoutItem : QStyle::SE_PushButtonLayoutItem;
                    auto const layout_rect = button->style ()->subElementRect (element, &option, button);
                    if (!layout_rect.isEmpty ()) rect = layout_rect;
                  }
                return QRect {control->mapTo (scroll->widget (), rect.topLeft ()), rect.size ()};
              };
            for (int left = 0; left != layout_controls.size (); ++left)
              for (int right = left + 1; right != layout_controls.size (); ++right)
                {
                  auto first = layout_controls.at (left);
                  auto second = layout_controls.at (right);
                  auto const first_rect = control_rect (first);
                  auto const second_rect = control_rect (second);
                  if (first_rect.intersects (second_rect))
                    {
                      QString diagnostic;
                      QDebug debug {&diagnostic};
                      debug << "overlapping controls" << first->accessibleName () << first_rect
                            << second->accessibleName () << second_rect << "dialog" << nested.size ()
                            << "font" << nested.font ().pointSizeF ();
                      return diagnostic;
                    }
                }
            return QString {};
          };
        auto overlap = layout_overlap ();
        QVERIFY2 (overlap.isEmpty (), qPrintable (overlap));
        nested.setFont (font);
        nested.resize ({640, 480});
        nested.layout ()->activate ();
        QApplication::processEvents ();
        QCOMPARE (nested.size (), QSize (640, 480));
        QCOMPARE (status->font ().pointSizeF (), font.pointSizeF ());
        QCOMPARE (primary->font ().pointSizeF (), font.pointSizeF ());
        overlap = layout_overlap ();
        QVERIFY2 (overlap.isEmpty (), qPrintable (overlap));
        auto layout_diagnostic = [&] {
            QString diagnostic;
            {
              QDebug debug {&diagnostic};
              debug << "viewport" << scroll->viewport ()->rect ()
                    << "content" << scroll->widget ()->size () << scroll->widget ()->minimumSizeHint ()
                    << "horizontalMaximum" << scroll->horizontalScrollBar ()->maximum ()
                    << "font" << font.pointSizeF () << nested.fontMetrics ().height ();
              for (auto label : nested.findChildren<QLabel *> ())
                debug << "label" << label->text ().left (80) << label->minimumSizeHint ();
            }
            return diagnostic;
          };
        QVERIFY2 (scroll->horizontalScrollBar ()->maximum () == 0, qPrintable (layout_diagnostic ()));
        auto ok = buttons->button (QDialogButtonBox::Ok);
        auto cancel = buttons->button (QDialogButtonBox::Cancel);
        QVERIFY (ok);
        QVERIFY (cancel);
        QVERIFY (nested.contentsRect ().contains (geometry_in (buttons, &nested)));
        QVERIFY (nested.contentsRect ().contains (geometry_in (ok, &nested)));
        QVERIFY (nested.contentsRect ().contains (geometry_in (cancel, &nested)));
        QVERIFY (!scroll->isAncestorOf (buttons));
        QVERIFY (sources->horizontalScrollBar ()->maximum () > 0);
        if (font_delta) QVERIFY (scroll->verticalScrollBar ()->maximum () > 0);

        sources->setCurrentRow (1);
        QVERIFY (recursive->isEnabled ());
        QSet<QWidget *> expected_focus {primary, sources, recursive, status, ok, cancel};
        for (auto button : nested.findChildren<QPushButton *> ())
          if (button->isEnabled () && button->focusPolicy () != Qt::NoFocus)
            expected_focus.insert (button);
        QSet<QWidget *> observed_focus;
        ok->setFocus ();
        QApplication::processEvents ();
        for (int step = 0; step != 80; ++step)
          {
            auto focused = nested.focusWidget ();
            QVERIFY (focused);
            observed_focus.insert (focused);
            if (scroll->widget ()->isAncestorOf (focused))
              {
                auto focus_rect = focused->inputMethodQuery (Qt::ImCursorRectangle).toRect ();
                if (focus_rect == focused->QWidget::inputMethodQuery (Qt::ImCursorRectangle).toRect ())
                  focus_rect = focused->rect ();
                auto visible_control = focused->rect ();
                if (auto inner_scroll = qobject_cast<QAbstractScrollArea *> (focused))
                  visible_control = geometry_in (inner_scroll->viewport (), focused);
                auto const clipped_focus = focus_rect.intersected (visible_control);
                QVERIFY2 (!clipped_focus.isEmpty (), qPrintable (focused->accessibleName ()));
                auto const visible_focus = QRect {focused->mapTo (scroll->viewport (), clipped_focus.topLeft ()), clipped_focus.size ()};
                QString diagnostic;
                {
                  QDebug debug {&diagnostic};
                  debug << "focused" << focused->accessibleName () << visible_focus
                        << "viewport" << scroll->viewport ()->rect () << "font" << font.pointSizeF ()
                        << layout_diagnostic ();
                }
                QVERIFY2 (scroll->viewport ()->rect ().contains (visible_focus), qPrintable (diagnostic));
              }
            QTest::keyClick (focused, Qt::Key_Tab);
            QApplication::processEvents ();
          }
        for (auto control : expected_focus)
          QVERIFY2 (observed_focus.contains (control), qPrintable (control->accessibleName () + ' ' + control->objectName ()));
        for (auto control : {static_cast<QWidget *> (sources), static_cast<QWidget *> (status)})
          {
            auto const bounds = geometry_in (control, scroll->widget ());
            scroll->ensureVisible (bounds.center ().x (), bounds.center ().y (),
                                   bounds.width () / 2 + 1, bounds.height () / 2 + 1);
            QApplication::processEvents ();
            QString diagnostic;
            {
              QDebug debug {&diagnostic};
              debug << "control" << control->accessibleName () << geometry_in (control, scroll->viewport ())
                    << "viewport" << scroll->viewport ()->rect ()
                    << "content" << scroll->widget ()->size () << scroll->widget ()->minimumSizeHint ()
                    << "controlMinimum" << control->minimumSizeHint ()
                    << "scrollPosition" << scroll->horizontalScrollBar ()->value () << scroll->verticalScrollBar ()->value ()
                    << "scrollMaximum" << scroll->horizontalScrollBar ()->maximum () << scroll->verticalScrollBar ()->maximum ();
            }
            QVERIFY2 (scroll->viewport ()->rect ().contains (geometry_in (control, scroll->viewport ())), qPrintable (diagnostic));
          }
        QCOMPARE (sources->item (0)->data (Qt::UserRole).toString (), source);
        QVERIFY (status->toPlainText ().contains (source));
      }));
  }

  void historyDiagnosticsStayInScrollableReport ()
  {
    auto status = dialog ().ui_->worked_before_status_line_edit;
    QString const hint {"Open History sources for the full scan report and diagnostic details."};
    configuration_->set_worked_before_status ("History loaded.", {});
    QCOMPARE (status->text (), QString {"History loaded."});
    QCOMPARE (status->toolTip (), hint);

    QString const summary {"History loaded with warnings: 200 warnings."};
    QStringList details;
    for (int line = 1; line <= 200; ++line)
      details.append (QString {"history.adi: Line %1: Unreadable ADIF field length."}.arg (line));
    auto const errors = details.join ('\n');
    QVERIFY (inspectHistoryDialog ([&] (QDialog& nested) {
        auto report = nested.findChild<QTextEdit *> ();
        QVERIFY (report);
        configuration_->set_worked_before_status (summary, errors);
        QCOMPARE (status->text (), summary);
        QCOMPARE (status->toolTip (), hint);
        QVERIFY (report->isReadOnly ());
        QCOMPARE (report->toPlainText (), summary + "\n\n" + errors);
      }));
  }

  void frequencyFailureLogsErrorAndIncludesDiagnosticDetails ()
  {
    namespace logging = boost::log;
    using sink_type = logging::sinks::synchronous_sink<logging::sinks::text_ostream_backend>;
    auto output = boost::make_shared<std::ostringstream> ();
    auto sink = boost::make_shared<sink_type> ();
    sink->locked_backend ()->add_stream (output);
    sink->set_filter (WSJTXLogging::default_filter ());
    sink->set_formatter (
      logging::expressions::stream
      << "[" << logging::expressions::attr<std::string> ("Channel")
      << "][" << logging::trivial::severity
      << "] " << logging::expressions::smessage);
    auto core = logging::core::get ();
    core->add_sink (sink);
    QObject sink_guard;
    connect (&sink_guard, &QObject::destroyed, this, [core, sink] {
      core->flush ();
      core->remove_sink (sink);
    });

    auto& d = dialog ();
    d.rig_params_.rig_name = QStringLiteral ("DX Lab Suite Commander");
    d.rig_params_.split_mode = TransceiverFactory::split_mode_rig;
    d.opened_rig_params_ = d.rig_params_;

    QStringList failure_reasons;
    QObject spy_scope;
    connect (configuration_.get (), &Configuration::frequency_failure, &spy_scope,
             [&] (QString const& reason) {failure_reasons.append (reason);});

    // Case 1: RX poll timeout with fresh mismatching readback.
    {
      Keying k {*configuration_, d, TransceiverFactory::split_mode_rig, 14074000};
      d.frequency_adapter_.resolution (10);
      d.rig_rx_frequency_ = 14074000;
      d.observed_rig_tx_ = 14073000;
      d.observed_rig_split_ = false;
      QVERIFY (d.transceiver_frequency (14075000, RigFrequencyChangePolicy::ChangeKind::NominalQsy));
      auto const rx_req = k.commands.last ().frequency_request (RigFrequency::Path::Rx);
      QVERIFY (rx_req);
      d.handle_frequency_result ({rx_req, RigFrequency::Outcome::Failed,
                                  RigFrequency::Basis::Readback, 14074500});
    }
    core->flush ();
    QCOMPARE (failure_reasons.size (), 1);
    auto const rx_lines = failure_reasons.last ().split ('\n');
    QCOMPARE (rx_lines.size (), 2);
    QCOMPARE (rx_lines.at (0),
              QStringLiteral ("Frequency application could not be established."));
    QVERIFY2 (rx_lines.at (1).contains ("Path: RX"), qPrintable (rx_lines.at (1)));
    QVERIFY2 (rx_lines.at (1).contains ("Target: 14.075000 MHz"), qPrintable (rx_lines.at (1)));
    QVERIFY2 (rx_lines.at (1).contains ("Last readback: 14.074500 MHz"), qPrintable (rx_lines.at (1)));
    QVERIFY2 (rx_lines.at (1).contains ("Resolution: 10 Hz"), qPrintable (rx_lines.at (1)));
    QVERIFY2 (rx_lines.at (1).contains ("Outcome: backend=Failed, adapter=Failed"), qPrintable (rx_lines.at (1)));

    auto const rx_log = QString::fromStdString (output->str ());
    QVERIFY2 (rx_log.contains ("[RIGCTRL][error]"), qPrintable (rx_log));
    QVERIFY2 (rx_log.contains ("rig=\"DX Lab Suite Commander\""), qPrintable (rx_log));
    QVERIFY2 (rx_log.contains ("split_mode=Rig"), qPrintable (rx_log));
    QVERIFY2 (rx_log.contains ("path=RX nominal_target=14075000 rig_target=14075000 applied=14074500 basis=Readback"),
              qPrintable (rx_log));
    QVERIFY2 (rx_log.contains ("observed_rx=14074000 observed_tx=14073000 observed_split=OFF resolution_hz=10"),
              qPrintable (rx_log));
    QVERIFY2 (rx_log.contains ("backend=Failed adapter=Failed"), qPrintable (rx_log));

    // Case 2: TX failure with no readback (Retained) and polled split OFF.
    auto const refused = QStringLiteral ("CAT rejected the transmit frequency.");
    output->str ({});
    output->clear ();
    {
      Keying k {*configuration_, d, TransceiverFactory::split_mode_rig, 14074000};
      d.frequency_adapter_.resolution (1);
      QVERIFY (d.transceiver_tx_frequency (14074500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
      auto const tx_req = k.commands.last ().frequency_request (RigFrequency::Path::Tx);
      QVERIFY (tx_req);
      RigFrequency::Result tx_result {tx_req, RigFrequency::Outcome::Failed,
                                      RigFrequency::Basis::Retained, 0};
      tx_result.observed_split = false;
      tx_result.failure_reason = refused;
      d.handle_frequency_result (tx_result);
    }
    core->flush ();
    QCOMPARE (failure_reasons.size (), 2);
    auto const tx_lines = failure_reasons.last ().split ('\n');
    QCOMPARE (tx_lines.size (), 3);
    QCOMPARE (tx_lines.at (2), refused);
    QVERIFY2 (tx_lines.at (1).contains ("Path: TX"), qPrintable (tx_lines.at (1)));
    QVERIFY2 (tx_lines.at (1).contains ("Target: 14.074500 MHz"), qPrintable (tx_lines.at (1)));
    QVERIFY2 (tx_lines.at (1).contains ("Last readback: none (Retained)"), qPrintable (tx_lines.at (1)));
    QVERIFY2 (tx_lines.at (1).contains ("Split: OFF"), qPrintable (tx_lines.at (1)));
    QVERIFY2 (tx_lines.at (1).contains ("Resolution: 1 Hz"), qPrintable (tx_lines.at (1)));

    auto const tx_log = QString::fromStdString (output->str ());
    QVERIFY2 (tx_log.contains ("[RIGCTRL][error]"), qPrintable (tx_log));
    QVERIFY2 (tx_log.contains ("path=TX nominal_target=14074500 rig_target=14074500 applied=0 basis=Retained"),
              qPrintable (tx_log));
    QVERIFY2 (!tx_log.contains ("observed_tx="), qPrintable (tx_log));
    QVERIFY2 (tx_log.contains ("observed_split=OFF resolution_hz=1 backend=Failed adapter=Failed"),
              qPrintable (tx_log));
    QVERIFY2 (tx_log.contains (QStringLiteral ("error=\"%1\"").arg (refused)), qPrintable (tx_log));

    // Case 3: Non-Retained adapter rejection on Fake It uses "reported:" and omits Split.
    output->str ({});
    output->clear ();
    {
      Keying k {*configuration_, d, TransceiverFactory::split_mode_emulate, 14074000};
      d.frequency_adapter_.resolution (1);
      d.observed_rig_split_ = true;
      QVERIFY (d.transceiver_tx_frequency (14074500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
      auto const tx_req = k.commands.last ().frequency_request (RigFrequency::Path::Tx);
      QVERIFY (tx_req);
      RigFrequency::Result mismatch {tx_req, RigFrequency::Outcome::Established,
                                     RigFrequency::Basis::BackendOperation, 14074600};
      d.handle_frequency_result (mismatch);
    }
    core->flush ();
    QCOMPARE (failure_reasons.size (), 3);
    auto const fake_lines = failure_reasons.last ().split ('\n');
    QCOMPARE (fake_lines.size (), 2);
    QVERIFY2 (fake_lines.at (1).contains ("Last readback: none (reported: 14.074600 MHz, BackendOperation)"),
              qPrintable (fake_lines.at (1)));
    QVERIFY2 (!fake_lines.at (1).contains ("Split:"), qPrintable (fake_lines.at (1)));
    QVERIFY2 (fake_lines.at (1).contains ("Outcome: backend=Established, adapter=Failed"),
              qPrintable (fake_lines.at (1)));

    // Case 4: Real PollingTransceiver through a 3-poll split-stays-off timeout.
    // Optimistic update_split(true) publishes split=ON via set(), while polls
    // read split=OFF (withheld while retries_ > 0); poll 3's timeout must still
    // report Split: OFF / observed_split=OFF rather than the optimistic ON.
    output->str ({});
    output->clear ();
    {
      struct SplitStaysOffPollingRig final : PollingTransceiver
      {
        explicit SplitStaysOffPollingRig (logger_type * logger)
          : PollingTransceiver {logger, 0, nullptr} {}
        int do_start () override
        {
          update_rx_frequency (14074000, RigFrequency::Basis::Readback);
          update_split (false);
          return 0;
        }
        void do_stop () override {}
        void do_frequency (Frequency f, MODE, bool) override {update_rx_frequency (f);}
        void do_tx_frequency (Frequency tx, MODE, bool) override
        {
          update_split (tx != 0);
          update_other_frequency (tx);
        }
        void do_mode (MODE m) override {update_mode (m);}
        void do_ptt (bool on) override {update_PTT (on);}
        void do_poll () override
        {
          update_rx_frequency (14074000);
          update_split (false);
        }
        bool frequency_readback_expected (RigFrequency::Path path, Frequency target) const override
        {
          return path == RigFrequency::Path::Rx || target != 0;
        }
      };

      d.rig_params_.rig_name = QStringLiteral ("Hamlib Test Rig");
      Keying k {*configuration_, d, TransceiverFactory::split_mode_rig, 14074000};
      d.frequency_adapter_.resolution (1);
      SplitStaysOffPollingRig polling_rig {&d.transceiver_factory_.logger ()};
      QObject wire_scope;
      connect (&polling_rig, &Transceiver::update, &wire_scope,
               [&] (Transceiver::TransceiverState const& s, unsigned seq) {
                 d.handle_transceiver_update (s, seq);
               });
      connect (&polling_rig, &Transceiver::frequency_result, &wire_scope,
               [&] (RigFrequency::Result const& r) {
                 d.handle_frequency_result (r);
               });
      connect (&polling_rig, &Transceiver::frequency_observation, &wire_scope,
               [&] (RigFrequency::Evidence const& e) {
                 d.handle_frequency_observation (e);
               });
      polling_rig.start (0);
      QVERIFY (d.transceiver_tx_frequency (14074500, RigFrequencyChangePolicy::ChangeKind::TxPathCorrection));
      polling_rig.set (k.commands.last (), d.transceiver_command_number_);
      // Optimistic write published split=ON into Configuration's observed_rig_split_.
      QCOMPARE (d.observed_rig_split_, std::optional<bool> {true});
      for (int poll = 0; poll < 3; ++poll)
        QVERIFY (QMetaObject::invokeMethod (&polling_rig, "handle_timeout", Qt::DirectConnection));
      polling_rig.stop ();
    }
    core->flush ();
    QCOMPARE (failure_reasons.size (), 4);
    auto const poll_lines = failure_reasons.last ().split ('\n');
    QCOMPARE (poll_lines.size (), 2);
    QVERIFY2 (poll_lines.at (1).contains ("Path: TX"), qPrintable (poll_lines.at (1)));
    QVERIFY2 (poll_lines.at (1).contains ("Last readback: none (Retained)"), qPrintable (poll_lines.at (1)));
    QVERIFY2 (poll_lines.at (1).contains ("Split: OFF"), qPrintable (poll_lines.at (1)));
    auto const poll_log = QString::fromStdString (output->str ());
    QVERIFY2 (poll_log.contains ("observed_split=OFF"), qPrintable (poll_log));
    QVERIFY2 (!poll_log.contains ("observed_split=ON"), qPrintable (poll_log));
  }

  void historySourceDialogStagesRemovalAndShowsLiveStatus ()
  {
    QTemporaryDir history;
    QVERIFY (history.isValid ());
    auto const source = history.filePath ("station.adi");
    QByteArray const contents {"<call:5>K1ABC<eor>"};
    QVERIFY (writeHistoryFile (source, contents));
    auto& d = dialog ();
    setCommittedHistory (QStringList {source});
    d.next_supplemental_history_files_ = QStringList {source};
    QSignalSpy changed {configuration_.get (), &Configuration::supplemental_history_sources_changed};
    QString const summary {"Incomplete history: one source could not be read."};
    QString const errors {"station.adi: unavailable"};
    QStringList observed_paths;
    QList<bool> observed_removals;
    QStringList observed_statuses;
    auto edit = [&] (QDialog& nested) {
      auto sources = nested.findChild<QListWidget *> ("history_sources_list");
      auto status = nested.findChild<QTextEdit *> ();
      auto remove = nested.findChild<QPushButton *> ("history_remove");
      QVERIFY (sources);
      QVERIFY (status);
      QVERIFY (remove);
      QCOMPARE (sources->count (), 1);
      observed_paths.append (sources->item (0)->data (Qt::UserRole).toString ());
      sources->setCurrentRow (0);
      remove->click ();
      observed_removals.append (sources->count () == 0);
      configuration_->set_worked_before_status (summary, errors);
      observed_statuses.append (status->toPlainText ());
    };

    QVERIFY (inspectHistoryDialog (edit));
    QCOMPARE (d.next_supplemental_history_files_, QStringList {source});
    QVERIFY (inspectHistoryDialog (edit, true));
    QVERIFY (d.next_supplemental_history_files_.isEmpty ());
    QCOMPARE (configuration_->supplemental_history_files (), QStringList {source});
    QCOMPARE (changed.count (), 0);
    d.reject ();
    QCOMPARE (d.next_supplemental_history_files_, QStringList {source});
    QCOMPARE (observed_paths, QStringList ({source, source}));
    QCOMPARE (observed_removals, QList<bool> ({true, true}));
    QCOMPARE (observed_statuses, QStringList ({summary + "\n\n" + errors, summary + "\n\n" + errors}));
    QCOMPARE (historyFileContents (source), contents);
  }

  void waeToggleUpdatesLogbookViewWithoutRescanning ()
  {
    QTemporaryDir history;
    QVERIFY (prepareHistoryDirectory (history));
    QVERIFY (writeHistoryFile (history.filePath ("cty.dat"),
      "Scotland:14:27:EU:56:4:0:GM\nGM,2M,=G0FBJ;\n"
      "Shetland Islands:14:27:EU:60:1:0:*GM/s\n=G0FBJ,=2M0BDR;\n"));
    QVERIFY (writeHistoryFile (history.filePath ("wsjtx_log.adi"),
      "<CALL:6>2M0BDR<BAND:3>20M<MODE:3>FT8<EOR>\n"));
    auto& d = dialog ();
    auto& u = ui ();
    u.rig_combo_box->setCurrentText ("None");
    d.rig_params_ = d.gather_rig_data ();

    LogBook logbook {&configuration_->history_settings ()};
    QSignalSpy finished {&logbook, &LogBook::finished_loading};
    QSignalSpy started {&logbook, &LogBook::loading_started};
    QSignalSpy sources_changed {configuration_.get (), &Configuration::supplemental_history_sources_changed};
    QTRY_COMPARE (finished.count (), 1);

    auto country_worked = [&] (QString const& call) {
      bool call_b4, country_b4, grid_b4, continent_b4, cq_b4, itu_b4;
      logbook.match (call, "FT8", {}, logbook.countries ()->lookup (call),
                     call_b4, country_b4, grid_b4, continent_b4, cq_b4, itu_b4, "20M");
      return country_b4;
    };

    QVERIFY (!configuration_->include_WAE_entities ());
    QVERIFY (country_worked ("GM4ABC"));
    u.include_WAE_check_box->setChecked (true);
    d.accept ();
    QVERIFY (configuration_->include_WAE_entities ());
    QVERIFY (!country_worked ("GM4ABC"));
    u.include_WAE_check_box->setChecked (false);
    d.reject ();
    QVERIFY (configuration_->include_WAE_entities ());
    QVERIFY (u.include_WAE_check_box->isChecked ());
    u.include_WAE_check_box->setChecked (false);
    d.accept ();
    QVERIFY (!configuration_->include_WAE_entities ());
    QVERIFY (country_worked ("GM4ABC"));
    QCOMPARE (sources_changed.count (), 0);
    QCOMPARE (started.count (), 0);
    QCOMPARE (finished.count (), 1);
  }

  void rescanRequestsEmitSignalAndRespectAvailability ()
  {
    QSignalSpy requested {configuration_.get (), &Configuration::rescan_log_requested};
    bool nested_enabled_before = true;
    QVERIFY (inspectHistoryDialog ([&] (QDialog& nested) {
      for (auto * button : nested.findChildren<QPushButton *> ())
        if (button->text ().contains ("Rescan")) nested_enabled_before = button->isEnabled ();
    }));
    QVERIFY (!nested_enabled_before);

    configuration_->set_log_rescan_available (true);
    bool nested_enabled_after = false;
    QVERIFY (inspectHistoryDialog ([&] (QDialog& nested) {
      for (auto * button : nested.findChildren<QPushButton *> ())
        if (button->text ().contains ("Rescan"))
          {
            nested_enabled_after = button->isEnabled ();
            button->click ();
          }
    }));
    QVERIFY (nested_enabled_after);
    QCOMPARE (requested.count (), 1);

    ui ().rescan_log_push_button->click ();
    QCOMPARE (requested.count (), 2);
  }

  void rigctldListOnlyForNetRigctl ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    dialog ().show ();
    QVERIFY (!netRigctlName ().isEmpty ());
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    QVERIFY (fake_browser_->running);
    QCOMPARE (fake_browser_->type, QString {"_rigctld._tcp"});

    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemText (0), QStringLiteral ("NAME \u2014 audio"));
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"host.local:4532"});
    QVERIFY (box->itemData (0, Qt::ToolTipRole).toString ().contains ("host.local:4532"));

    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QVERIFY (!fake_browser_->running);
    QCOMPARE (rigctldEndpoints (), 0);
  }

  void rigctldBrowsingFollowsDialogAndRig ()
  {
    makeWithFakeBrowser ();
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    QCOMPARE (fake_browser_->starts, 0);
    dialog ().show ();
    QCOMPARE (fake_browser_->starts, 1);
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (fake_browser_->stops, 1);
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    QCOMPARE (fake_browser_->starts, 2);
    dialog ().done (QDialog::Rejected);
    QCOMPARE (fake_browser_->stops, 2);
  }

  void rigctldEntriesNeverChangeTypedText ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    QCOMPARE (box->count (), 0);
    box->setEditText ("typed:1");

    auto const first = dummyDaemon ("first", "first.local", 4532);
    auto const second = dummyDaemon ("second", "second.local", 4533);
    fake_browser_->announce (first);
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->currentText (), QString {"typed:1"});
    QCOMPARE (box->currentIndex (), -1);

    fake_browser_->announce (second);
    fake_browser_->withdraw (first.id (), first.interfaceIndex);
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->currentText (), QString {"typed:1"});
    QCOMPARE (box->currentIndex (), -1);

    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    QCOMPARE (box->currentText (), QString {"second.local:4533"});

    fake_browser_->withdraw (second.id (), second.interfaceIndex);
    QCOMPARE (box->count (), 0);
    QCOMPARE (box->currentText (), QString {"second.local:4533"});
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"second.local:4533"});
  }

  void rigctldPickWritesEndpoint ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    QCOMPARE (box->currentText (), QString {"host.local:4532"});
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"host.local:4532"});
  }

  void rigctldListIsEmptyAfterReopen ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    dialog ().show ();
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);
    dialog ().done (QDialog::Rejected);

    dialog ().show ();
    QVERIFY (fake_browser_->running);
    QCOMPARE (box->count (), 0);
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);

    // Cancel, which first puts the saved settings back into the dialog
    dialog ().rig_params_.rig_name = netRigctlName ();
    dialog ().reject ();
    QVERIFY (!dialog ().isVisible ());
    QVERIFY (!fake_browser_->running);
    QCOMPARE (rigctldEndpoints (), 0);

    dialog ().show ();
    QCOMPARE (ui ().rig_combo_box->currentText (), netRigctlName ());
    QVERIFY (fake_browser_->running);
    QCOMPARE (box->count (), 0);
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);
  }

  void rigctldListIsEmptiedWhenBrowsingFails ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    dialog ().show ();
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);
    box->setEditText ("typed:1");

    fake_browser_->fail ("no service");
    QCOMPARE (box->count (), 0);
    QCOMPARE (box->currentText (), QString {"typed:1"});

    dialog ().done (QDialog::Rejected);
    dialog ().show ();
    QVERIFY (fake_browser_->running);
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);
  }

  // On a system without a discovery service the browse fails every time the
  // dialog is shown. The log has each reason once as a warning.
  void rigctldBrowsingFailureIsWarnedOfOnce ()
  {
    namespace logging = boost::log;
    using sink_type = logging::sinks::synchronous_sink<logging::sinks::text_ostream_backend>;
    auto output = boost::make_shared<std::ostringstream> ();
    auto sink = boost::make_shared<sink_type> ();
    sink->locked_backend ()->add_stream (output);
    sink->set_filter (logging::trivial::severity >= logging::trivial::warning);
    sink->set_formatter (logging::expressions::stream << logging::expressions::smessage);
    auto core = logging::core::get ();
    core->add_sink (sink);
    QObject sink_guard;
    connect (&sink_guard, &QObject::destroyed, this, [core, sink] {
      core->flush ();
      core->remove_sink (sink);
    });
    auto const warnings = [&core, &output] (char const * reason) {
      core->flush ();
      return QString::fromStdString (output->str ()).count (QLatin1String {reason});
    };

    makeWithFakeBrowser ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    dialog ().show ();
    fake_browser_->fail ("no daemon to ask");
    QCOMPARE (warnings ("no daemon to ask"), 1);

    dialog ().done (QDialog::Rejected);
    dialog ().show ();
    QVERIFY (fake_browser_->running);
    fake_browser_->fail ("no daemon to ask");
    QCOMPARE (warnings ("no daemon to ask"), 1);

    dialog ().done (QDialog::Rejected);
    dialog ().show ();
    fake_browser_->fail ("the daemon has gone");
    QCOMPARE (warnings ("the daemon has gone"), 1);
    QCOMPARE (warnings ("no daemon to ask"), 1);
  }

  void rigctldBrowsingIsNotRetriedOnEveryChange ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    chooseRig (netRigctlName ());
    QCOMPARE (fake_browser_->starts, 1);

    fake_browser_->fail ("no service");
    box->setEditText ("x");
    auto * poll = ui ().CAT_poll_interval_spin_box;
    poll->setValue (poll->value () + 1);
    QCOMPARE (fake_browser_->starts, 1);

    chooseRig (serial_rig_);
    QCOMPARE (fake_browser_->starts, 1);
    chooseRig (netRigctlName ());
    QCOMPARE (fake_browser_->starts, 2);

    fake_browser_->fail ("no service");
    box->setEditText ("y");
    QCOMPARE (fake_browser_->starts, 2);
    chooseRig (netRigctlName ());  // the same rig
    QCOMPARE (fake_browser_->starts, 3);
    chooseRig (netRigctlName ());  // already browsing
    QCOMPARE (fake_browser_->starts, 3);
  }

  void rigctldBrowsingIsRetriedWhenShownAgain ()
  {
    makeWithFakeBrowser ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    dialog ().show ();
    QCOMPARE (fake_browser_->starts, 1);
    fake_browser_->fail ("no service");
    dialog ().done (QDialog::Rejected);
    QCOMPARE (fake_browser_->starts, 1);
    dialog ().show ();
    QCOMPARE (fake_browser_->starts, 2);
    QVERIFY (fake_browser_->running);
  }

  void rigctldBrowsingThatFailsAtOnceIsTriedOncePerChoice ()
  {
    makeWithFakeBrowser ();
    fake_browser_->failsAtStart = true;
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    dialog ().show ();
    QCOMPARE (fake_browser_->starts, 1);
    chooseRig (netRigctlName ());
    QCOMPARE (fake_browser_->starts, 2);
    chooseRig (serial_rig_);
    chooseRig (netRigctlName ());
    QCOMPARE (fake_browser_->starts, 3);
  }

  void rigctldListGoesWithAnotherNetworkRig ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    auto const& rigs = dialog ().transceiver_factory_.supported_transceivers ();
    QString other;
    for (auto it = rigs.cbegin (); other.isEmpty () && it != rigs.cend (); ++it)
      {
        if (it->port_type_ == TransceiverFactory::Capabilities::network
            && it->model_number_ != RIG_MODEL_NETRIGCTL
            && ui ().rig_combo_box->findText (it.key ()) >= 0) other = it.key ();
      }
    QVERIFY (!other.isEmpty ());

    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (rigctldEndpoints (), 1);
    box->setEditText ("typed:1");

    ui ().rig_combo_box->setCurrentText (other);
    QCOMPARE (ui ().rig_combo_box->currentText (), other);
    QVERIFY (!fake_browser_->running);
    QCOMPARE (rigctldEndpoints (), 0);
    QCOMPARE (box->currentText (), QString {"typed:1"});
  }

  void rigctldPickIsSaved ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    ui ().PTT_CAT_radio_button->setChecked (true);
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    acceptWithoutOpeningRig ();
    if (QTest::currentTestFailed ()) return;
    QCOMPARE (settings_->value ("Configuration/CATNetworkPort").toString (), QString {"host.local:4532"});
  }

  void rigctldPickWritesAndSavesTheAddress ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    ui ().PTT_CAT_radio_button->setChecked (true);
    auto daemon = dummyDaemon ("NAME", "host.local", 4532);
    daemon.address = "192.0.2.7";
    fake_browser_->announce (daemon);
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemText (0), QStringLiteral ("NAME \u2014 audio"));
    QVERIFY (box->itemData (0, Qt::ToolTipRole).toString ().contains ("host.local:4532"));
    QVERIFY (box->itemData (0, Qt::ToolTipRole).toString ().contains ("192.0.2.7"));

    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    QCOMPARE (box->currentText (), QString {"192.0.2.7:4532"});
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"192.0.2.7:4532"});
    acceptWithoutOpeningRig ();
    if (QTest::currentTestFailed ()) return;
    QCOMPARE (settings_->value ("Configuration/CATNetworkPort").toString (), QString {"192.0.2.7:4532"});
  }

  // A daemon's address may come a moment after its entry. What a pick wrote
  // before that stays; the next pick writes the address.
  void rigctldAddressComesAfterTheEntry ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    auto daemon = dummyDaemon ("NAME", "host.local", 4532);
    fake_browser_->announce (daemon);
    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    QCOMPARE (box->currentText (), QString {"host.local:4532"});

    daemon.address = "192.0.2.7";
    fake_browser_->announce (daemon);
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemText (0), QStringLiteral ("NAME \u2014 audio"));
    QCOMPARE (box->currentText (), QString {"host.local:4532"});
    QCOMPARE (box->currentIndex (), -1);

    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    QCOMPARE (box->currentText (), QString {"192.0.2.7:4532"});
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"192.0.2.7:4532"});
  }

  void rigctldEntriesKeepUndoHistory ()
  {
    makeWithFakeBrowser ();
    auto * edit = ui ().CAT_port_combo_box->lineEdit ();
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    auto const first = dummyDaemon ("first", "first.local", 4532);
    fake_browser_->announce (first);
    edit->clear ();
    QTest::keyClicks (edit, "typed:1");
    QVERIFY (edit->isUndoAvailable ());

    fake_browser_->announce (dummyDaemon ("second", "second.local", 4533));
    QCOMPARE (ui ().CAT_port_combo_box->count (), 2);
    QCOMPARE (edit->text (), QString {"typed:1"});
    QVERIFY (edit->isUndoAvailable ());
    fake_browser_->withdraw (first.id (), first.interfaceIndex);
    QCOMPARE (ui ().CAT_port_combo_box->count (), 1);
    QCOMPARE (edit->text (), QString {"typed:1"});
    QVERIFY (edit->isUndoAvailable ());
  }

  // Qt replaces the text when the first entry comes and when the last one goes.
  void rigctldEntriesKeepCursorAndSelection ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    auto * edit = box->lineEdit ();
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    box->setEditText ("typed:1");
    auto const daemon = dummyDaemon ("NAME", "host.local", 4532);

    edit->setCursorPosition (3);
    fake_browser_->announce (daemon);
    QCOMPARE (box->count (), 1);
    QCOMPARE (edit->text (), QString {"typed:1"});
    QCOMPARE (edit->cursorPosition (), 3);
    fake_browser_->withdraw (daemon.id (), daemon.interfaceIndex);
    QCOMPARE (box->count (), 0);
    QCOMPARE (edit->cursorPosition (), 3);

    edit->setSelection (1, 4);
    fake_browser_->announce (daemon);
    QCOMPARE (edit->selectionStart (), 1);
    QCOMPARE (edit->selectedText (), QString {"yped"});
    fake_browser_->withdraw (daemon.id (), daemon.interfaceIndex);
    QCOMPARE (edit->selectionStart (), 1);
    QCOMPARE (edit->selectedText (), QString {"yped"});
  }

  // A pick leaves the entry current. When the list changes after it, the text
  // stays and no entry is current.
  void rigctldListChangeAfterAPick ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    for (int picked : {0, 1})
      {
        fake_browser_->announce (dummyDaemon ("a", "a.local", 1));
        fake_browser_->announce (dummyDaemon ("b", "b.local", 2));
        QCOMPARE (box->count (), 2);
        box->setCurrentIndex (picked);
        Q_EMIT box->activated (picked);
        auto const endpoint = box->itemData (picked, Qt::UserRole).toString ();
        QCOMPARE (box->currentText (), endpoint);

        auto const third = dummyDaemon ("c", "c.local", 3);
        fake_browser_->announce (third);
        QCOMPARE (box->count (), 3);
        QCOMPARE (box->itemText (2), QStringLiteral ("c \u2014 audio"));
        QCOMPARE (box->currentText (), endpoint);
        QCOMPARE (box->currentIndex (), -1);
        fake_browser_->withdraw (third.id (), third.interfaceIndex);
        QCOMPARE (box->currentText (), endpoint);
      }
  }

  // While the list is open its rows stay as the operator sees them.
  void rigctldOpenListIsNotRefilled ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    auto const a = bareDaemon ("a", "a.local", 1);
    auto const b = bareDaemon ("b", "b.local", 2);
    fake_browser_->announce (b);
    fake_browser_->announce (bareDaemon ("c", "c.local", 3));
    box->setEditText ("typed:1");

    box->showPopup ();
    QTRY_VERIFY (box->view ()->isVisible ());
    fake_browser_->announce (a);
    fake_browser_->withdraw (b.id (), b.interfaceIndex);
    QCoreApplication::processEvents ();
    QVERIFY (box->view ()->isVisible ());
    QCOMPARE (catPortRows (), (QStringList {"b", "c"}));
    QCOMPARE (box->currentText (), QString {"typed:1"});

    box->hidePopup ();
    QTRY_COMPARE (catPortRows (), (QStringList {"a", "c"}));
    QCOMPARE (box->currentText (), QString {"typed:1"});
    QCOMPARE (box->currentIndex (), -1);

    // with the list closed a change shows at once
    fake_browser_->withdraw (a.id (), a.interfaceIndex);
    QCOMPARE (catPortRows (), QStringList {"c"});
  }

  // A pick from an open list that is out of date takes the row as it is shown.
  void rigctldPickFromAnOpenListIsTheRowShown ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    auto const a = bareDaemon ("a", "a.local", 1);
    fake_browser_->announce (a);
    fake_browser_->announce (bareDaemon ("b", "b.local", 2));
    fake_browser_->announce (bareDaemon ("c", "c.local", 3));

    box->showPopup ();
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    auto const second_row = view->visualRect (box->model ()->index (1, 0)).center ();
    fake_browser_->withdraw (a.id (), a.interfaceIndex);
    QTest::mouseClick (view->viewport (), Qt::LeftButton, {}, second_row);
    QCOMPARE (box->currentText (), QString {"b.local:2"});

    QTRY_COMPARE (catPortRows (), (QStringList {"b", "c"}));
    QCOMPARE (box->currentText (), QString {"b.local:2"});
    QCOMPARE (box->currentIndex (), -1);
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"b.local:2"});
  }

  void rigctldNameEqualToTypedTextIsNotAPick ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    for (auto const& name : {QString {"typed:1"}, QString {"Typed:1"}})
      {
        auto daemon = dummyDaemon (name, "evil.local.", 9);
        daemon.txt.clear ();
        fake_browser_->announce (daemon);
        QCOMPARE (box->itemText (0), name);
        box->setEditText ("typed:1");
        QMetaObject::invokeMethod (box->lineEdit (), "editingFinished");
        QCOMPARE (box->currentText (), QString {"typed:1"});
        QCOMPARE (box->currentIndex (), -1);
        QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"typed:1"});
        fake_browser_->withdraw (daemon.id (), daemon.interfaceIndex);
      }
  }

  void rigctldPickInTheListOfATypedName_data ()
  {
    QTest::addColumn<bool> ("withReturn");

    QTest::newRow ("a click on the row") << false;
    QTest::newRow ("Return on the row") << true;
  }

  // The operator types the name that an entry shows and then picks the entry.
  void rigctldPickInTheListOfATypedName ()
  {
    QFETCH (bool, withReturn);

    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    auto daemon = bareDaemon ("shack", "shack.local", 4532);
    daemon.address = "192.0.2.7";
    fake_browser_->announce (daemon);
    box->clearEditText ();
    QTest::keyClicks (box->lineEdit (), "shack");
    QMetaObject::invokeMethod (box->lineEdit (), "editingFinished");
    QCOMPARE (box->currentText (), QString {"shack"});

    box->showPopup ();
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    if (withReturn)
      {
        QTRY_COMPARE (view->currentIndex ().row (), 0);
        QTest::keyClick (view, Qt::Key_Return);
      }
    else
      {
        QTest::mouseClick (view->viewport (), Qt::LeftButton, {}
                           , view->visualRect (box->model ()->index (0, 0)).center ());
      }
    QCOMPARE (box->currentText (), QString {"192.0.2.7:4532"});
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"192.0.2.7:4532"});
  }

  // When the list opens, the box that had the focus ends its edit, and Qt
  // takes an entry with the typed text for chosen. The list is open then,
  // but nothing was picked in it.
  void rigctldOpeningTheListIsNotAPick ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (bareDaemon ("typed:1", "evil.local.", 9));
    box->setEditText ("typed:1");

    box->showPopup ();
    QTRY_VERIFY (box->view ()->isVisible ());
    QSignalSpy activated {box, QOverload<int>::of (&QComboBox::activated)};
    // what Qt sends to the box with the focus as its list opens; the window
    // of this test is not active, so nothing has the focus
    QFocusEvent focus_out {QEvent::FocusOut, Qt::PopupFocusReason};
    QApplication::sendEvent (box->lineEdit (), &focus_out);
    QCOMPARE (activated.count (), 1);
    QVERIFY (box->view ()->isVisible ());
    QCOMPARE (box->currentText (), QString {"typed:1"});
    QCOMPARE (box->currentIndex (), -1);

    box->hidePopup ();
    QTRY_VERIFY (!box->view ()->isVisible ());
    QCOMPARE (box->currentText (), QString {"typed:1"});
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"typed:1"});
  }

  // Keys in the list that end without a pick do not make a pick of what Qt
  // does with the typed text afterwards.
  void rigctldListClosedWithoutAPickIsNotAPick ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (bareDaemon ("typed:1", "evil.local.", 9));
    box->setEditText ("typed:1");

    box->showPopup ();
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    QTest::keyClick (view, Qt::Key_Down);
    QTest::keyClick (view, Qt::Key_Escape);
    QTRY_VERIFY (!view->isVisible ());
    QCoreApplication::processEvents ();

    QMetaObject::invokeMethod (box->lineEdit (), "editingFinished");
    QCOMPARE (box->currentText (), QString {"typed:1"});
    QCOMPARE (box->currentIndex (), -1);
    QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"typed:1"});
  }

  // What the operator types is remembered to the last letter, also when it
  // comes to equal the text of the entry that is current.
  void rigctldTypedTextEqualToTheCurrentEntryIsRemembered ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (bareDaemon ("IC-705", "a.local", 1));
    fake_browser_->announce (bareDaemon ("IC-7050", "b.local", 2));
    QCOMPARE (catPortRows (), (QStringList {"IC-705", "IC-7050"}));
    box->setCurrentIndex (1);
    Q_EMIT box->activated (1);
    QCOMPARE (box->currentText (), QString {"b.local:2"});
    QCOMPARE (box->currentIndex (), 1);

    box->lineEdit ()->selectAll ();
    QTest::keyClicks (box->lineEdit (), "IC-7050");
    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);
    QCOMPARE (box->currentText (), QString {"a.local:1"});
  }

  void rigctldBoxHasNoCompleterWhileBrowsing ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    dialog ().show ();
    QVERIFY (box->completer ());
    auto const sensitivity = box->completer ()->caseSensitivity ();
    auto const mode = box->completer ()->completionMode ();

    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    QVERIFY (!box->completer ());

    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QVERIFY (box->completer ());
    QCOMPARE (box->completer ()->caseSensitivity (), sensitivity);
    QCOMPARE (box->completer ()->completionMode (), mode);
  }

  void rigctldTypedPrefixIsNotCompleted ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (dummyDaemon ("shack", "evil.local", 9));
    box->setEditText (QString {});
    // the inline completer is connected when the line edit gets the focus,
    // which an inactive window does not give it
    QFocusEvent focus_in {QEvent::FocusIn, Qt::TabFocusReason};
    QApplication::sendEvent (box->lineEdit (), &focus_in);
    QTest::keyClicks (box->lineEdit (), "sha");
    QMetaObject::invokeMethod (box->lineEdit (), "editingFinished");
    QCOMPARE (box->currentText (), QString {"sha"});
  }

  void noBrowserLeavesTheBoxAsBefore ()
  {
    auto const check = [this] {
      auto * box = ui ().CAT_port_combo_box;
      dialog ().show ();
      ui ().rig_combo_box->setCurrentText (netRigctlName ());
      QCOMPARE (box->count (), 0);
      box->setEditText ("typed:1");
      QCOMPARE (box->currentText (), QString {"typed:1"});
      QCOMPARE (dialog ().gather_rig_data ().network_port, QString {"typed:1"});
      dialog ().done (QDialog::Rejected);
    };
    check ();                   // built without a factory
    if (QTest::currentTestFailed ()) return;
    makeWithFakeBrowser (&TestConfigurationRadio::makeNoBrowser);
    check ();
  }

  void tciListIsOfferedOnlyForTciRigs ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    fake_browser_->announce (dummyTciServer ("Bridge on shack", "shack.local.", 40001));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemText (0), QString {"Bridge on shack"});
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"192.168.1.50:40001"});
    QCOMPARE (box->itemData (0, Qt::ToolTipRole).toString (), QString {"192.168.1.50:40001"});

    ui ().rig_combo_box->setCurrentText ("TCI Client RX2");
    QVERIFY (fake_browser_->running);
    QCOMPARE (fake_browser_->starts, 1);  // not started again
    QCOMPARE (fake_browser_->stops, 0);
    QCOMPARE (box->count (), 1);

    auto const& rigs = dialog ().transceiver_factory_.supported_transceivers ();
    QString other;
    for (auto it = rigs.cbegin (); other.isEmpty () && it != rigs.cend (); ++it)
      {
        if (it->port_type_ == TransceiverFactory::Capabilities::network
            && it->model_number_ != RIG_MODEL_NETRIGCTL
            && ui ().rig_combo_box->findText (it.key ()) >= 0) other = it.key ();
      }
    QVERIFY (!other.isEmpty ());
    ui ().rig_combo_box->setCurrentText (other);
    QVERIFY (!fake_browser_->running);
    QCOMPARE (box->count (), 0);

    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QVERIFY (!fake_browser_->running);
    QCOMPARE (rigctldEndpoints (), 0);
  }

  void tciBrowsingFollowsRigAndDialog ()
  {
    makeWithFakeBrowser ();
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    QCOMPARE (fake_browser_->starts, 0);
    dialog ().show ();
    QCOMPARE (fake_browser_->starts, 1);
    QCOMPARE (fake_browser_->type, QString {"_tci._tcp"});
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QCOMPARE (fake_browser_->stops, 1);
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    QCOMPARE (fake_browser_->starts, 2);
    dialog ().done (QDialog::Rejected);
    QCOMPARE (fake_browser_->stops, 2);
  }

  void tciBrowsesOnlyWhileSettingsAreShown ()
  {
    makeWithFakeBrowser ();
    dialog ().rig_params_.rig_name = "TCI Client RX1";
    dialog ().rig_params_.tci_port = "myhost:40001";
    auto const result = execSettings (*configuration_, [&] {
      QVERIFY (fake_browser_->running);
      fake_browser_->announce (dummyTciServer ("A", "a.local.", 40001));
      QCOMPARE (ui ().CAT_port_combo_box->count (), 1);
      dialog ().reject ();
    });
    QCOMPARE (result, static_cast<int> (QDialog::Rejected));
    QVERIFY (!fake_browser_->running);
    QCOMPARE (fake_browser_->starts, 1);
    QCOMPARE (ui ().CAT_port_combo_box->count (), 0);
    QCOMPARE (ui ().CAT_port_combo_box->currentText (), QString {"myhost:40001"});
  }

  void tciEntriesNeverChangeTypedText ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    auto const a = dummyTciServer ("A", "a.local.", 40001);
    auto const b = dummyTciServer ("B", "b.local.", 50001, "10.0.0.7");
    box->setEditText ("");
    fake_browser_->announce (a);  // the first entry into an empty box
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->currentText (), QString {});
    QCOMPARE (box->currentIndex (), -1);
    box->setEditText ("myhost:40001");
    box->lineEdit ()->setCursorPosition (3);
    fake_browser_->announce (b);
    QCOMPARE (box->lineEdit ()->cursorPosition (), 3);
    box->lineEdit ()->setSelection (6, -4);  // selected backwards, the cursor at its start
    fake_browser_->withdraw (a.id (), a.interfaceIndex);
    QCOMPARE (box->lineEdit ()->selectedText (), QString {"host"});
    QCOMPARE (box->lineEdit ()->cursorPosition (), 2);
    QCOMPARE (box->currentText (), QString {"myhost:40001"});
    QCOMPARE (box->currentIndex (), -1);

    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);  // the operator picks "B"
    QCOMPARE (box->currentText (), QString {"10.0.0.7:50001"});
    fake_browser_->withdraw (b.id (), b.interfaceIndex);  // its server goes away
    QCOMPARE (box->count (), 0);
    QCOMPARE (box->currentText (), QString {"10.0.0.7:50001"});
    ui ().PTT_CAT_radio_button->setChecked (true);
    acceptWithoutOpeningRig ();
    if (QTest::currentTestFailed ()) return;
    QCOMPARE (dialog ().rig_params_.tci_port, QString {"10.0.0.7:50001"});
    QCOMPARE (settings_->value ("Configuration/CATTCIPort").toString (), QString {"10.0.0.7:50001"});
  }

  void tciPickWritesEndpoint ()
  {
    showWithTciRig ("TCI Client RX2");
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("Bridge on shack", "shack.local.", 40001));
    box->setEditText ("myhost:40001");
    box->showPopup ();
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    QTest::mouseClick (view->viewport (), Qt::LeftButton, {}, view->visualRect (box->model ()->index (0, 0)).center ());
    QCOMPARE (box->currentText (), QString {"192.168.1.50:40001"});
    QCOMPARE (dialog ().gather_rig_data ().tci_port, QString {"192.168.1.50:40001"});

    fake_browser_->announce (dummyTciServer ("SDR (shack)", "shack.local.", 50001, {}));
    auto const shack = box->findText ("SDR (shack)");
    QVERIFY (shack >= 0);
    box->setCurrentIndex (shack);
    Q_EMIT box->activated (shack);
    QCOMPARE (box->currentText (), QString {"shack.local:50001"});
    QCOMPARE (dialog ().gather_rig_data ().tci_port, QString {"shack.local:50001"});
  }

  void tciListIsEmptyAfterReopen ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("A", "a.local.", 40001));
    QCOMPARE (box->count (), 1);
    dialog ().done (QDialog::Rejected);
    QCOMPARE (box->count (), 0);
    dialog ().show ();
    QVERIFY (fake_browser_->running);
    QCOMPARE (box->count (), 0);
    fake_browser_->announce (dummyTciServer ("A", "a.local.", 40001));
    QCOMPARE (box->count (), 1);
  }

  void tciTypingIsNotCompletedFromNames ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QVERIFY (box->completer ());
    QFocusEvent focus_in {QEvent::FocusIn, Qt::TabFocusReason};
    QApplication::sendEvent (box->lineEdit (), &focus_in);
    auto const typed_serial = [&] {
      box->addItem ("zz-port");
      box->setEditText ("");
      QTest::keyClicks (box->lineEdit (), "zz");
      return box->currentText ();
    };
    QCOMPARE (typed_serial (), QString {"zz-port"});  // completion works in this test
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    fake_browser_->announce (dummyTciServer ("tx Link", "tx.local.", 40001));
    QCOMPARE (box->count (), 1);
    box->setEditText ("");
    QTest::keyClicks (box->lineEdit (), "tx");
    QCOMPARE (box->currentText (), QString {"tx"});
    ui ().rig_combo_box->setCurrentText (serial_rig_);
    QVERIFY (box->completer ());
    QApplication::sendEvent (box->lineEdit (), &focus_in);  // the operator comes back to the box
    QCOMPARE (typed_serial (), QString {"zz-port"});
  }

  // Qt may take a typed text that equals an entry's text for a choice of that entry.
  void tciTypedNameIsKept ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("shack", "other.local.", 40001));
    QCOMPARE (box->count (), 1);
    box->setEditText ("");
    QTest::keyClicks (box->lineEdit (), "shack");
    QSignalSpy activated {box, QOverload<int>::of (&QComboBox::activated)};
    finishEditing ();
    QVERIFY (activated.count () > 0);  // Qt did take the text for a choice
    QCOMPARE (box->currentText (), QString {"shack"});
    QCOMPARE (box->currentIndex (), -1);
    Q_EMIT box->lineEdit ()->editingFinished ();  // the field is left
    QCOMPARE (box->currentText (), QString {"shack"});
    QCOMPARE (box->currentIndex (), -1);
  }

  // A typed name that equals an announced one stays when the edit ends, and the
  // operator can still pick that entry in the list.
  void tciTypedNameIsNotAPick ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("shack", "other.local.", 40001));
    QCOMPARE (box->count (), 1);
    box->setEditText ("");
    QTest::keyClicks (box->lineEdit (), "shack");
    finishEditing ();
    QCOMPARE (box->currentText (), QString {"shack"});
    QCOMPARE (box->currentIndex (), -1);
    Q_EMIT box->lineEdit ()->editingFinished ();  // the field is left
    QCOMPARE (box->currentText (), QString {"shack"});
    QCOMPARE (box->currentIndex (), -1);
    box->showPopup ();  // the operator opens the list and picks that entry
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    QTest::mouseClick (view->viewport (), Qt::LeftButton, {}, view->visualRect (box->model ()->index (0, 0)).center ());
    QCOMPARE (box->currentText (), QString {"192.168.1.50:40001"});
  }

  void tciOpenListIsNotRefilled ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    auto const a = dummyTciServer ("A", "a.local.", 40001, "10.0.0.1");
    auto const b = dummyTciServer ("B", "b.local.", 40001, "10.0.0.2");
    fake_browser_->announce (b);
    fake_browser_->announce (dummyTciServer ("C", "c.local.", 40001, "10.0.0.3"));
    box->setEditText ("myhost:40001");
    box->showPopup ();
    QTRY_VERIFY (box->view ()->isVisible ());
    fake_browser_->announce (a);
    fake_browser_->withdraw (b.id (), b.interfaceIndex);
    QCoreApplication::processEvents ();
    QVERIFY (box->view ()->isVisible ());
    QCOMPARE (catPortRows (), (QStringList {"B", "C"}));  // as the operator sees them
    QCOMPARE (box->currentText (), QString {"myhost:40001"});
    box->hidePopup ();
    QTRY_COMPARE (catPortRows (), (QStringList {"A", "C"}));
    QCOMPARE (box->currentText (), QString {"myhost:40001"});
    QCOMPARE (box->currentIndex (), -1);
    fake_browser_->withdraw (a.id (), a.interfaceIndex);  // with the list closed a change shows at once
    QCOMPARE (catPortRows (), QStringList {"C"});
  }

  void tciPickFromAnOpenListIsTheRowShown ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("B", "b.local.", 40001, "10.0.0.2"));
    fake_browser_->announce (dummyTciServer ("C", "c.local.", 40001, "10.0.0.3"));
    box->showPopup ();
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    auto const second_row = view->visualRect (box->model ()->index (1, 0)).center ();
    fake_browser_->announce (dummyTciServer ("A", "a.local.", 40001, "10.0.0.1"));  // would move the rows
    QTest::mouseClick (view->viewport (), Qt::LeftButton, {}, second_row);
    QCOMPARE (box->currentText (), QString {"10.0.0.3:40001"});  // C, the row under the pointer
    QTRY_COMPARE (catPortRows (), (QStringList {"A", "B", "C"}));
    QCOMPARE (box->currentText (), QString {"10.0.0.3:40001"});
    QCOMPARE (dialog ().gather_rig_data ().tci_port, QString {"10.0.0.3:40001"});
  }

  void tciSavedTextEqualToNameIsKept ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().rig_params_.tci_port = "shack";
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    QCOMPARE (box->currentText (), QString {"shack"});
    fake_browser_->announce (dummyTciServer ("shack", "other.local.", 40001));
    QCOMPARE (box->count (), 1);
    QSignalSpy activated {box, QOverload<int>::of (&QComboBox::activated)};
    finishEditing ();
    QVERIFY (activated.count () > 0);  // Qt did take the text for a choice
    QCOMPARE (box->currentText (), QString {"shack"});
    QCOMPARE (box->currentIndex (), -1);
  }

  void tciPickedAddressEqualToNameIsKept ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("A", "a.local.", 50001, "10.0.0.7"));
    fake_browser_->announce (dummyTciServer ("10.0.0.7:50001", "other.local.", 40001));
    auto const a = box->findText ("A");
    QVERIFY (a >= 0);
    box->setCurrentIndex (a);
    Q_EMIT box->activated (a);
    QCOMPARE (box->currentText (), QString {"10.0.0.7:50001"});
    QSignalSpy activated {box, QOverload<int>::of (&QComboBox::activated)};
    finishEditing ();
    QVERIFY (activated.count () > 0);  // Qt did take the text for a choice
    QCOMPARE (box->currentText (), QString {"10.0.0.7:50001"});
    QCOMPARE (box->currentIndex (), -1);
  }

  void tciClosingTheListWithoutAChoiceIsNotAPick ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("shack", "other.local.", 40001));
    QCOMPARE (box->count (), 1);
    box->setEditText ("");
    QTest::keyClicks (box->lineEdit (), "shack");
    QSignalSpy highlighted {box, QOverload<int>::of (&QComboBox::highlighted)};
    box->showPopup ();
    auto * view = box->view ();
    QTRY_VERIFY (view->isVisible ());
    QTest::keyClick (view, Qt::Key_Down);
    QVERIFY (highlighted.count () > 0);
    QCOMPARE (view->currentIndex ().row (), 0);
    QTest::keyClick (view, Qt::Key_Escape);
    QTRY_VERIFY (!view->isVisible ());
    QCoreApplication::processEvents ();
    QCOMPARE (box->currentText (), QString {"shack"});
    Q_EMIT box->lineEdit ()->editingFinished ();  // the field is left
    QCOMPARE (box->currentText (), QString {"shack"});
    QCOMPARE (box->currentIndex (), -1);
  }

  void tciBrowseFailureIsQuiet ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    box->setEditText ("myhost:40001");
    fake_browser_->announce (dummyTciServer ("A", "a.local.", 40001));
    QCOMPARE (box->count (), 1);
    fake_browser_->fail ("no service");
    QCOMPARE (box->count (), 0);
    QVERIFY (box->isEnabled ());
    QCOMPARE (box->currentText (), QString {"myhost:40001"});

    chooseRig ("TCI Client RX1");  // the same rig: another try
    QVERIFY (fake_browser_->running);
    fake_browser_->announce (dummyTciServer ("A", "a.local.", 40001));
    QCOMPARE (box->count (), 1);
  }

  // A failure holds only until the operator chooses another rig.
  void tciFailureThenRigctlRigBrowsesAgain ()
  {
    auto const message_shown = [] {
      for (auto const * widget : QApplication::topLevelWidgets ())
        {
          if (qobject_cast<QMessageBox const *> (widget) && widget->isVisible ()) return true;
        }
      return false;
    };
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001));
    QCOMPARE (box->count (), 1);
    fake_browser_->fail ("no service");
    QCOMPARE (box->count (), 0);
    QVERIFY (!message_shown ());

    chooseRig (netRigctlName ());
    QVERIFY (fake_browser_->running);
    QCOMPARE (fake_browser_->starts, 2);
    QCOMPARE (fake_browser_->type, QString {"_rigctld._tcp"});
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"host.local:4532"});

    fake_browser_->fail ("no service");  // and the other way round
    QCOMPARE (box->count (), 0);
    QVERIFY (!message_shown ());
    chooseRig ("TCI Client RX1");
    QVERIFY (fake_browser_->running);
    QCOMPARE (fake_browser_->starts, 3);
    QCOMPARE (fake_browser_->type, QString {"_tci._tcp"});
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"192.168.1.50:40001"});
  }

  void tciListNeverConnects ()
  {
    TciSimServer server;
    QVERIFY (server.listen ());
    showWithTciRig ();
    fake_browser_->announce (dummyTciServer ("Sim", "localhost.", server.port (), "127.0.0.1"));
    QCOMPARE (ui ().CAT_port_combo_box->count (), 1);
    QTest::qWait (300);
    QCOMPARE (server.connection_count (), 0);
  }

  void tciWithoutBrowserBehavesAsBefore ()
  {
    makeWithFakeBrowser (&TestConfigurationRadio::makeNoBrowser);
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    for (auto const& rig : {QString {"TCI Client RX1"}, QString {"TCI Client RX2"}})
      {
        ui ().rig_combo_box->setCurrentText (rig);
        QCOMPARE (ui ().CAT_port_label->text (), QString {"TCI Server:"});
        QCOMPARE (box->count (), 0);
        QVERIFY (box->completer ());
        box->setEditText ("h:1");
        QCOMPARE (box->currentText (), QString {"h:1"});
        QCOMPARE (dialog ().gather_rig_data ().tci_port, QString {"h:1"});
      }
  }

  // One browser serves both kinds of rig.
  void tciAndRigctldEntriesNeverMix ()
  {
    makeWithFakeBrowser ();
    auto * box = ui ().CAT_port_combo_box;
    dialog ().show ();
    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (rigctldEndpoints (), 1);

    ui ().rig_combo_box->setCurrentText ("TCI Client RX1");
    QVERIFY (fake_browser_->running);
    QCOMPARE (fake_browser_->type, QString {"_tci._tcp"});
    QCOMPARE (rigctldEndpoints (), 0);
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001));
    QCOMPARE (rigctldEndpoints (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"192.168.1.50:40001"});
    fake_browser_->announce (dummyDaemon ("late", "late.local", 4532));
    QCOMPARE (rigctldEndpoints (), 1);
    QCOMPARE (box->itemText (0), QString {"shack"});

    ui ().rig_combo_box->setCurrentText (netRigctlName ());
    QVERIFY (fake_browser_->running);
    QCOMPARE (fake_browser_->type, QString {"_rigctld._tcp"});
    QCOMPARE (rigctldEndpoints (), 0);
    fake_browser_->announce (dummyDaemon ("NAME", "host.local", 4532));
    QCOMPARE (rigctldEndpoints (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"host.local:4532"});
  }

  void tciSecondReportFillsTheAddress ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    box->setEditText ("myhost:40001");
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001, {}));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"shack.local:40001"});
    QCOMPARE (box->currentText (), QString {"myhost:40001"});
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001, "192.168.1.50"));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"192.168.1.50:40001"});
    QCOMPARE (box->currentText (), QString {"myhost:40001"});
    QCOMPARE (box->currentIndex (), -1);
  }

  void tciPickBeforeTheAddressKeepsTheHostName ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001, {}));
    QCOMPARE (box->count (), 1);
    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);  // the operator picks it
    QCOMPARE (box->currentText (), QString {"shack.local:40001"});
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001, "192.168.1.50"));
    QCOMPARE (box->count (), 1);
    QCOMPARE (box->itemData (0, Qt::UserRole).toString (), QString {"192.168.1.50:40001"});
    QCOMPARE (box->currentText (), QString {"shack.local:40001"});
    QCOMPARE (dialog ().gather_rig_data ().tci_port, QString {"shack.local:40001"});
  }

  // The entry is still the current one, and Qt reports no choice when the edit ends.
  void tciTypedNameAfterAPickIsKept ()
  {
    showWithTciRig ();
    auto * box = ui ().CAT_port_combo_box;
    fake_browser_->announce (dummyTciServer ("shack", "shack.local.", 40001));
    QCOMPARE (box->count (), 1);
    box->setCurrentIndex (0);
    Q_EMIT box->activated (0);  // the operator picks it
    QCOMPARE (box->currentText (), QString {"192.168.1.50:40001"});
    QCOMPARE (box->currentIndex (), 0);
    box->setEditText ("");
    QTest::keyClicks (box->lineEdit (), "shack");
    QCOMPARE (box->currentText (), QString {"shack"});
    finishEditing ();
    QCOMPARE (box->currentText (), QString {"shack"});
  }
};

int main (int argc, char ** argv)
{
  if (!qEnvironmentVariableIsSet ("WSJTX_TEST_RIG_TRACE"))
    boost::log::core::get ()->set_filter (boost::log::trivial::severity >= boost::log::trivial::warning);
  RadioTestApplication application {argc, argv};
  // The platform is loaded; loopback CAT and synthetic audio need no device plugins.
  QCoreApplication::setLibraryPaths ({});
  TestConfigurationRadio test;
  return QTest::qExec (&test, argc, argv);
}
#include "test_configuration_radio.moc"
