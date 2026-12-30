#include <QtTest>

#include <QByteArray>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QHostAddress>
#include <QMutexLocker>
#include <QProcess>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QVector>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <thread>
#include <vector>

#include <boost/log/keywords/channel.hpp>

#include <hamlib/rig.h>
#include <hamlib/port.h>
#include "wsjtx_config.h"

#include "Audio/AudioDeviceInfo.hpp"
#include "Audio/AudioDevice.hpp"
#include "Audio/HamlibAudioInput.hpp"
#include "Audio/IqStreamRate.hpp"
#include "DecDataMutex.hpp"
#include "Detector/Detector.hpp"
#include "Transceiver/HamlibStreamSession.hpp"
#include "Transceiver/HamlibTransceiver.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "commons.h"
#include "widgets/itoneAndicw.h"

#ifndef WSJT_TEST_RIGCTLD
#define WSJT_TEST_RIGCTLD ""
#endif

namespace
{
  dec_data_t test_dec_data {};
  constexpr int pcm_fixture_attenuation_db {54};

  QByteArray pcmSamples (std::initializer_list<qint16> samples)
  {
    QByteArray pcm (static_cast<int> (samples.size () * sizeof (qint16)),
                    Qt::Uninitialized);
    auto offset = 0;
    for (auto sample: samples)
      {
        std::memcpy (pcm.data () + offset, &sample, sizeof sample);
        offset += sizeof sample;
      }
    return pcm;
  }
}

dec_data_t& dec_data = test_dec_data;
decltype (foxcom_) foxcom_ {};
int volatile itone[MAX_NUM_SYMBOLS] {};

float gran ()
{
  return 0.F;
}

extern "C" void fil4_state_ (qint16 *, qint32 *, qint16 *, qint32 *, float *)
{
}

namespace
{
  class RecordingAudioSink final
    : public AudioDevice
  {
  public:
    QByteArray pcm;
    int resetCount {0};

    qint64 writeInputBlock (char const * data, qint64 size,
                            AudioInputBlockTiming const& timing) override
    {
      if (timing.unplaceable) return -1;
      pcm.append (QByteArray (int (timing.omittedFrames * sizeof (qint16)), '\0'));
      return write (data, size);
    }

    bool reset () override
    {
      ++resetCount;
      pcm.clear ();
      return isOpen ();
    }

  protected:
    qint64 readData (char *, qint64) override {return -1;}

    qint64 writeData (char const * data, qint64 size) override
    {
      pcm.append (data, static_cast<int> (size));
      return size;
    }
  };

  TransceiverFactory::ParameterPack dummyParameters ()
  {
    return {
      QStringLiteral ("None"),
      {}, {}, {}, {},
      0,
      TransceiverFactory::default_data_bits,
      TransceiverFactory::default_stop_bits,
      TransceiverFactory::handshake_default,
      false, false, false, false,
      TransceiverFactory::PTT_method_VOX,
      TransceiverFactory::TX_audio_source_front,
      TransceiverFactory::split_mode_none,
      {},
      0};
  }

  struct NetworkCredentialRig
  {
    static constexpr rig_model_t model = RIG_MAKE_MODEL (RIG_DUMMY, 999);
    static NetworkCredentialRig * active;
    rig_caps caps {};
    confparams options[4] {};
    QMap<QString, QByteArray> values;
    RIG * configured_rig {nullptr};
    bool reject {false};
    int registration {-RIG_EINVAL};
    int (*initialize) (RIG *) {nullptr};

    NetworkCredentialRig (bool username = true, bool password = true,
                          rig_port_t port = RIG_PORT_NETWORK)
    {
      std::unique_ptr<RIG, decltype (&rig_cleanup)> dummy {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
      if (!dummy) return;
      caps = *dummy->caps;
      caps.rig_model = model;
      caps.model_name = "Network credential fixture";
      caps.mfg_name = "Unit test";
      caps.port_type = port;
      initialize = caps.rig_init;
      caps.rig_init = [] (RIG * rig) -> int {
        active->configured_rig = rig;
        auto const result = active->initialize (rig);
        if (result == RIG_OK)
          static_cast<hamlib_port_t *> (rig_data_pointer (rig, RIG_PTRX_RIGPORT))->type.rig
            = active->caps.port_type;
        return result;
      };
      int count {0};
      auto add = [&] (char const * name, token_t token) {
        auto& option = options[count++];
        option.token = token;
        option.name = option.label = option.tooltip = name;
        option.dflt = "";
        option.type = RIG_CONF_STRING;
      };
      if (username) add ("net_username", 101);
      if (password) add ("net_password", 102);
#if HAVE_HAMLIB_STREAM_API
      if (port == RIG_PORT_CUSTOM) add ("k4_password_file", 103);
#endif
      caps.cfgparams = options;
      caps.set_conf = [] (RIG *, token_t token, char const * value) -> int {
        if (active->reject) return -RIG_ESECURITY;
        for (auto const& option : active->options)
          if (option.name && option.token == token) active->values[option.name] = value;
        return RIG_OK;
      };
      active = this;
      registration = rig_register (&caps);
    }

    QByteArray endpoint () const
    {
      if (!configured_rig) return {};
      char value[1024] {};
      auto const path = rig_token_lookup (configured_rig, "rig_pathname");
#if HAVE_HAMLIB_GET_CONF2
      auto const result = rig_get_conf2 (configured_rig, path, value, sizeof value);
#else
      auto const result = rig_get_conf (configured_rig, path, value);
#endif
      return result == RIG_OK ? QByteArray {value} : QByteArray {};
    }

    ~NetworkCredentialRig ()
    {
      if (registration == RIG_OK) rig_unregister (model);
      active = nullptr;
    }
  };
  NetworkCredentialRig * NetworkCredentialRig::active {nullptr};

#if HAVE_HAMLIB_STREAM_API
  struct ScriptedRx
  {
    static ScriptedRx * active;
    std::atomic_int permitted {0};
    std::atomic_int completed {0};
    std::atomic_int waiting {0};
    std::atomic_int zeroTimeoutReads {0};
    std::atomic_int blockingReads {0};
    std::atomic_bool timeoutIssued {false};
    quint32 dropped {0};
    quint64 extraDropped {0};
    quint8 flags {0};
    quint64 nextFrame {0};
    int lossIndex {5};
    int timeoutIndex {-1};
    int immediateDelayMs {0};

    static int read (RIG *, rig_stream_t *, void * buffer, size_t capacity,
                     size_t * bytes, int timeoutMs, rig_stream_read_info * info)
    {
      auto& state = *active;
      auto const index = state.completed.load ();
      if (!timeoutMs) ++state.zeroTimeoutReads;
      else ++state.blockingReads;
      if (index == state.timeoutIndex && !state.timeoutIssued.exchange (true))
        {
          *bytes = 0;
          return -RIG_ETIMEOUT;
        }
      if (index >= state.permitted.load ())
        {
          state.waiting = index;
          QElapsedTimer waiting;
          waiting.start ();
          while (index >= state.permitted.load () && waiting.elapsed () < timeoutMs)
            QThread::msleep (1);
          if (index >= state.permitted.load ())
            {
              *bytes = 0;
              return -RIG_ETIMEOUT;
            }
        }
      if (state.immediateDelayMs)
        QThread::msleep (state.immediateDelayMs);
      *bytes = std::min (capacity, size_t {480 * sizeof (qint16)});
      std::memset (buffer, 0, *bytes);
      *info = {};
      if (index == state.lossIndex)
        {
          info->dropped_samples = state.dropped;
          info->drop_flags = state.flags;
          state.nextFrame += quint64 {state.dropped} + state.extraDropped;
        }
      info->sample_index = state.nextFrame;
      state.nextFrame += *bytes / sizeof (qint16);
      ++state.completed;
      return RIG_OK;
    }
  };
  ScriptedRx * ScriptedRx::active {nullptr};

  TransceiverFactory::ParameterPack netrigctlParameters (QString endpoint)
  {
    auto parameters = dummyParameters ();
    parameters.network_port = std::move (endpoint);
    return parameters;
  }
#endif
}

class TestHamlibAudioInput final
  : public QObject
{
  Q_OBJECT

  QString original_application_;
  QString original_organization_;
  bool original_test_mode_ {false};
  std::unique_ptr<QTemporaryDir> configuration_directory_;

private slots:
  void initTestCase ()
  {
    original_application_ = QCoreApplication::applicationName ();
    original_organization_ = QCoreApplication::organizationName ();
    original_test_mode_ = QStandardPaths::isTestModeEnabled ();
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setOrganizationName ({});
    auto const parent = QStandardPaths::writableLocation (QStandardPaths::GenericConfigLocation);
    QVERIFY (QDir {}.mkpath (parent));
    configuration_directory_.reset (new QTemporaryDir {parent + "/test_hamlib_audio_input-XXXXXX"});
    QVERIFY (configuration_directory_->isValid ());
    QCoreApplication::setApplicationName (QFileInfo {configuration_directory_->path ()}.fileName ());
    QCOMPARE (QStandardPaths::writableLocation (QStandardPaths::AppConfigLocation),
              configuration_directory_->path ());
  }

  void cleanupTestCase ()
  {
    QCoreApplication::setApplicationName (original_application_);
    QCoreApplication::setOrganizationName (original_organization_);
    QStandardPaths::setTestModeEnabled (original_test_mode_);
    configuration_directory_.reset ();
  }

  void networkCredentialsRequireBothTokens_data ()
  {
    QTest::addColumn<bool> ("username");
    QTest::addColumn<bool> ("password");
    QTest::addColumn<bool> ("network");
    QTest::addColumn<bool> ("supported");
    QTest::newRow ("both network tokens") << true << true << true << true;
    QTest::newRow ("username only") << true << false << true << false;
    QTest::newRow ("password only") << false << true << true << false;
    QTest::newRow ("no tokens") << false << false << true << false;
    QTest::newRow ("serial transport") << true << true << false << false;
  }

  void networkCredentialsRequireBothTokens ()
  {
    QFETCH (bool, username);
    QFETCH (bool, password);
    QFETCH (bool, network);
    QFETCH (bool, supported);
    NetworkCredentialRig backend {username, password,
      network ? RIG_PORT_NETWORK : RIG_PORT_SERIAL};
    QCOMPARE (backend.registration, RIG_OK);
    static Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    auto parameters = dummyParameters ();
    parameters.network_port = QStringLiteral ("192.0.2.1:50001");
    parameters.network_username = QStringLiteral ("fixture-user");
    parameters.network_password = QStringLiteral ("  fixture-password  ");
    HamlibTransceiver rig {&logger, NetworkCredentialRig::model, parameters};
    QCOMPARE (backend.values.size (), supported ? 2 : 0);
    if (supported)
      {
        QCOMPARE (backend.values.value ("net_username"), parameters.network_username.toUtf8 ());
        QCOMPARE (backend.values.value ("net_password"), parameters.network_password.toUtf8 ());
      }
  }

  void networkCredentialsOverrideLegacySettings_data ()
  {
    QTest::addColumn<QString> ("username");
    QTest::addColumn<QString> ("password");
    QTest::newRow ("legacy fallback") << QString {} << QString {};
    QTest::newRow ("UI replaces both") << QStringLiteral ("new-user") << QStringLiteral ("  new-password  ");
    QTest::newRow ("UI clears legacy password") << QStringLiteral ("new-user") << QString {};
    QTest::newRow ("UI clears legacy username") << QString {} << QStringLiteral ("new-password");
  }

  void networkCredentialsOverrideLegacySettings ()
  {
    QFETCH (QString, username);
    QFETCH (QString, password);
    auto const application = QCoreApplication::applicationName ();
    auto const organization = QCoreApplication::organizationName ();
    auto const testMode = QStandardPaths::isTestModeEnabled ();
    auto restore = qScopeGuard ([=] {
      QCoreApplication::setApplicationName (application);
      QCoreApplication::setOrganizationName (organization);
      QStandardPaths::setTestModeEnabled (testMode);
    });
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setOrganizationName ({});
    auto const parent = QStandardPaths::writableLocation (QStandardPaths::GenericConfigLocation);
    QVERIFY (QDir {}.mkpath (parent));
    QTemporaryDir directory {parent + "/test_network_credentials-XXXXXX"};
    QVERIFY (directory.isValid ());
    QCoreApplication::setApplicationName (QFileInfo {directory.path ()}.fileName ());
    QCOMPARE (QStandardPaths::writableLocation (QStandardPaths::AppConfigLocation), directory.path ());
    QFile settings {directory.filePath ("hamlib_settings.json")};
    QVERIFY (settings.open (QFile::WriteOnly));
    QJsonObject credentials {{"net_username", "legacy-user"}, {"net_password", " legacy-password "},
                             {"rig_pathname", "192.0.2.2:50001"}};
    auto const json = QJsonDocument {QJsonObject {{"config", credentials}}}.toJson ();
    QCOMPARE (settings.write (json), qint64 (json.size ()));
    settings.close ();

    NetworkCredentialRig backend;
    QCOMPARE (backend.registration, RIG_OK);
    static Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    auto parameters = dummyParameters ();
    parameters.network_port = QStringLiteral ("192.0.2.1:50001");
    parameters.network_username = username;
    parameters.network_password = password;
    HamlibTransceiver rig {&logger, NetworkCredentialRig::model, parameters};
    bool const fallback = username.isEmpty () && password.isEmpty ();
    QCOMPARE (backend.endpoint (), fallback ? QByteArray {"192.0.2.2:50001"} : QByteArray {"192.0.2.1:50001"});
    QCOMPARE (backend.values.value ("net_username"), fallback ? QByteArray {"legacy-user"} : username.toUtf8 ());
    QCOMPARE (backend.values.value ("net_password"), fallback ? QByteArray {" legacy-password "} : password.toUtf8 ());
  }

  void networkCredentialsRequireAnExplicitEndpoint ()
  {
    NetworkCredentialRig backend;
    QCOMPARE (backend.registration, RIG_OK);
    static Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    auto parameters = dummyParameters ();
    parameters.network_port = QStringLiteral ("  ");
    parameters.network_username = QStringLiteral ("fixture-user");
    QString failure;
    try { HamlibTransceiver rig {&logger, NetworkCredentialRig::model, parameters}; }
    catch (std::exception const& error) { failure = QString::fromUtf8 (error.what ()); }
    QVERIFY (failure.contains ("network server in Settings > Radio"));
    QVERIFY (backend.values.isEmpty ());
  }

  void networkCredentialChangesRequireReconnection ()
  {
    auto original = dummyParameters ();
    auto changed = original;
    QVERIFY (original == changed);
    changed.network_username = QStringLiteral ("fixture-user");
    QVERIFY (original != changed);
    original = changed;
    changed.network_password = QStringLiteral ("fixture-password");
    QVERIFY (original != changed);
    original = changed;
    changed.network_password += QLatin1Char (' ');
    QVERIFY (original != changed);
  }

  void networkAuthenticationFailurePointsToRadioSettings ()
  {
    NetworkCredentialRig backend;
    QCOMPARE (backend.registration, RIG_OK);
    backend.reject = true;
    static Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    auto parameters = dummyParameters ();
    parameters.network_port = QStringLiteral ("192.0.2.1:50001");
    parameters.network_username = QStringLiteral ("fixture-user");
    parameters.network_password = QStringLiteral ("fixture-password");
    QString failure;
    try { HamlibTransceiver rig {&logger, NetworkCredentialRig::model, parameters}; }
    catch (std::exception const& error) { failure = QString::fromUtf8 (error.what ()); }
    QVERIFY (failure.contains ("Settings > Radio"));
    QVERIFY (failure.contains ("radio network settings"));
    QVERIFY (!failure.contains (parameters.network_username));
    QVERIFY (!failure.contains (parameters.network_password));
  }

  void startWaitsForResume ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input;
    RecordingAudioSink sink;
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    Q_EMIT session->audioRxOpened (0, 12000, 1, 0, QStringLiteral ("inactive"));
    Q_EMIT session->audioRxPcm (0, pcmSamples ({100, -100}), 0, 0);
    QCoreApplication::processEvents ();
    QVERIFY (!input.streamDescriptor ().isValid ());
    QVERIFY (sink.pcm.isEmpty ());

    input.resume ();
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, QStringLiteral ("active"));
    Q_EMIT session->audioRxPcm (1, pcmSamples ({100, -100}), 0, 0);
    QTRY_COMPARE (sink.pcm, pcmSamples ({100, -100}));
  }

#if HAVE_HAMLIB_STREAM_API
  void k4NetworkUsesNetworkEndpointAndRequiresCatForAudioTx ()
  {
    NetworkCredentialRig backend {false, true, RIG_PORT_CUSTOM};
    QCOMPARE (backend.registration, RIG_OK);
    backend.caps.macro_name = "RIG_MODEL_K4NET";
    QFile settings {configuration_directory_->filePath ("hamlib_settings.json")};
    QVERIFY (settings.open (QFile::WriteOnly));
    auto removeSettings = qScopeGuard ([&] {settings.remove ();});
    QByteArray const config {R"({"config":{"k4_password_file":"fixture-key-file"}})"};
    QCOMPARE (settings.write (config), config.size ());
    settings.close ();
    static Transceiver::logger_type logger {boost::log::keywords::channel = "TEST"};
    auto parameters = netrigctlParameters (QStringLiteral ("192.0.2.1:9204"));
    parameters.hamlib_audio_rx = true;
    {
      HamlibTransceiver rx {&logger, backend.model, parameters};
      QCOMPARE (backend.endpoint (), parameters.network_port.toLatin1 ());
      QCOMPARE (backend.values.value ("k4_password_file"), QByteArray {"fixture-key-file"});
      QVERIFY (!backend.values.contains ("net_password"));
    }
    parameters.hamlib_audio_tx = true;
    auto failure = [&] () -> QString {
      try { HamlibTransceiver rig {&logger, backend.model, parameters}; }
      catch (std::exception const& error) { return QString::fromUtf8 (error.what ()); }
      return {};
    };
    QVERIFY (failure ().contains ("CAT PTT"));
    parameters.ptt_type = TransceiverFactory::PTT_method_CAT;
    QCOMPARE (failure (), QString {});
    QVERIFY (settings.open (QFile::WriteOnly | QFile::Truncate));
    QByteArray const overridePtt {R"({"config":{"ptt_type":"None"}})"};
    QCOMPARE (settings.write (overridePtt), overridePtt.size ());
    settings.close ();
    QVERIFY (failure ().contains ("CAT PTT"));
    backend.caps.macro_name = "RIG_MODEL_OTHER";
    QVERIFY (failure ().contains ("Unsupported CAT type"));
  }
#endif

  void networkConnectionsAreConfigurableWithoutOpeningRadio ()
  {
    bool const integration = qEnvironmentVariableIntValue ("WSJTX_TEST_HAMLIB_INTEGRATION") == 1;
#if HAVE_HAMLIB_STREAM_API
    static Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    TransceiverFactory::Transceivers registry;
    HamlibTransceiver::register_transceivers (&logger, &registry);
    auto restoreDebug = qScopeGuard ([] {
      rig_set_debug_callback (nullptr, nullptr);
      rig_set_debug (RIG_DEBUG_NONE);
    });
    auto const network = registry.constFind (QStringLiteral ("Icom IC-9700 (Network)"));
    QVERIFY (network != registry.constEnd ());
    QCOMPARE (network->port_type_, TransceiverFactory::Capabilities::network);
    QCOMPARE (registry.value (QStringLiteral ("Icom IC-9700")).port_type_,
              TransceiverFactory::Capabilities::serial);
    QCOMPARE (registry.value (QStringLiteral ("None")).port_type_,
              TransceiverFactory::Capabilities::none);
    QVERIFY (network->has_network_credentials_);
    QVERIFY (!registry.value (QStringLiteral ("Icom IC-9700")).has_network_credentials_);
    QVERIFY (!registry.value (QStringLiteral ("None")).has_network_credentials_);
    // Construction configures Hamlib but must not contact or key a radio.
    auto parameters = netrigctlParameters (QStringLiteral ("192.0.2.1:50001"));
    HamlibTransceiver rig {&logger, network->model_number_, parameters};
    QVERIFY (rig.streamSession ());
    if (!integration) return;

#if HAVE_HAMLIB_IQ_API && defined (RIG_MODEL_SMARTSDR_IQ)
    QCOMPARE (network->model_number_, 3096u);
    auto const k4 = registry.value (QStringLiteral ("Elecraft K4 network (experimental)"));
    QCOMPARE (k4.model_number_, 2990u);
    QVERIFY (!k4.has_network_credentials_);
    std::unique_ptr<RIG, decltype (&rig_cleanup)> elecraft {rig_init (k4.model_number_), rig_cleanup};
    QVERIFY (elecraft);
    QVERIFY (rig_token_lookup (elecraft.get (), "k4_password_file") != RIG_CONF_END);
    auto const flex = registry.value (QStringLiteral ("FlexRadio SmartSDR"));
    QCOMPARE (flex.model_number_, 23013u);
    for (auto const& radio : {*network, k4, flex})
      {
        QCOMPARE (radio.port_type_, TransceiverFactory::Capabilities::network);
        QVERIFY (radio.has_CAT_PTT_);
        QVERIFY (radio.may_have_hamlib_audio_rx_);
        QVERIFY (radio.may_have_hamlib_audio_tx_);
        QVERIFY (!radio.may_have_radio_iq_);
      }
    auto const iq = registry.value (QStringLiteral ("FlexRadio (Receive IQ)"));
    QCOMPARE (iq.model_number_, 23014u);
    QVERIFY (iq.may_have_radio_iq_);
    // A saved dial uses the full RF frequency for radio-side transverters.
    for (auto model : {RIG_MODEL_SMARTSDR_A, RIG_MODEL_SMARTSDR, RIG_MODEL_SMARTSDR_IQ})
      {
        auto const * caps = rig_get_caps (model);
        QVERIFY (caps);
        for (auto ranges : {caps->rx_range_list1, caps->rx_range_list2})
          {
            QVERIFY (rig_get_range (ranges, 432174000., RIG_MODE_ALL));
            QVERIFY (rig_get_range (ranges, 10368100000., RIG_MODE_ALL));
          }
      }
    std::unique_ptr<RIG, decltype (&rig_cleanup)> receiver {rig_init (iq.model_number_), rig_cleanup};
    QVERIFY (receiver);
    QVERIFY (rig_token_lookup (receiver.get (), "iq_center") != RIG_CONF_END);
    auto stream = receiver->caps->stream_caps;
    QVERIFY (stream);
    while (stream->formats && stream->type != RIG_STREAM_TYPE_IQ_RX) ++stream;
    QVERIFY (stream->formats & RIG_STREAM_FORMAT_IQ_CF32);
    QCOMPARE (stream->channels[0], 1);
    for (auto hz : IqStreamRate::rates_hz)
      {
        auto rate = stream->sample_rates;
        while (*rate && *rate != hz) ++rate;
        QCOMPARE (*rate, hz);
      }
#else
    QFAIL ("The integration profile requires Hamlib IQ and the dedicated SmartSDR IQ model");
#endif
#else
    QVERIFY2 (!integration, "The integration profile requires Hamlib streaming");
    QSKIP ("Direct Hamlib network audio is disabled in this build.");
#endif
  }

  void diagnosticResetPreservesReceivedSamples ()
  {
    HamlibAudioInput input;
    RecordingAudioSink sink;

    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    sink.pcm = QByteArray {"received", 8};

    input.reset (true);

    QCOMPARE (sink.resetCount, 0);
    QCOMPARE (sink.pcm, QByteArray ("received", 8));
  }

  void staleSessionAndGenerationEventsAreIgnored ()
  {
    auto first = std::make_shared<HamlibStreamSession> ();
    auto second = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {pcm_fixture_attenuation_db};
    RecordingAudioSink sink;

    input.setSession (first);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT first->audioRxOpened (1, 12000, 1, 0, QStringLiteral ("first"));

    input.setSession (second);
    Q_EMIT second->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("second"));
    QTRY_VERIFY_WITH_TIMEOUT (input.streamDescriptor ().isValid (), 1000);
    QCOMPARE (input.streamDescriptor ().sample_rate_hz, 48000);

    Q_EMIT first->audioRxPcm (1, QByteArray {"old!", 4}, 0, 0);
    AudioInputBlockTiming staleTiming;
    staleTiming.unplaceable = true;
    staleTiming.locallyDrained = true;
    staleTiming.omittedFrames = std::numeric_limits<quint64>::max ();
    Q_EMIT first->audioRxPcm (1, QByteArray {"old!", 4}, 0, 0, staleTiming);
    Q_EMIT first->audioRxClosed (1);
    Q_EMIT second->audioRxPcm (2, QByteArray {"late", 4}, 0, 0);
    Q_EMIT second->audioRxClosed (2);
    QCoreApplication::processEvents ();
    QVERIFY (sink.pcm.isEmpty ());
    QVERIFY (input.streamDescriptor ().isValid ());

    Q_EMIT second->audioRxPcm (1, pcmSamples ({512, -1024}), 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, pcmSamples ({1, -2}), 1000);
  }

  void suspendResumeStartsFreshGeneration ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {pcm_fixture_attenuation_db};
    RecordingAudioSink sink;

    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("first"));
    Q_EMIT session->audioRxPcm (1, pcmSamples ({512, -1024}), 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, pcmSamples ({1, -2}), 1000);

    auto const descriptor = input.streamDescriptor ();
    input.suspend ();
    QVERIFY (input.streamDescriptor () == descriptor);
    Q_EMIT session->audioRxPcm (1, QByteArray {"late", 4}, 0, 0);

    input.resume ();
    QCOMPARE (sink.resetCount, 2);
    Q_EMIT session->audioRxOpened (2, 48000, 1, 0, QStringLiteral ("second"));
    QCoreApplication::processEvents ();
    QVERIFY (sink.pcm.isEmpty ());
    QVERIFY (input.streamDescriptor ().isValid ());

    Q_EMIT session->audioRxPcm (1, QByteArray {"stale", 5}, 0, 0);
    Q_EMIT session->audioRxPcm (2, pcmSamples ({1536, -2048}), 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, pcmSamples ({3, -4}), 1000);
  }

  void invalidationFencesAlreadyQueuedInputEvents ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    QSignalSpy errors {&input, &AudioInputSource::error};
    QSignalSpy statuses {&input, &AudioInputSource::status};
    Q_EMIT session->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("late open"));
    Q_EMIT session->audioRxPcm (1, pcmSamples ({123, -456}), 0, 0);
    Q_EMIT session->audioRxStatus (1, QStringLiteral ("late status"));
    Q_EMIT session->audioRxError (1, QStringLiteral ("late failure"));
    session->invalidate ();
    QCoreApplication::processEvents ();
    QVERIFY (sink.pcm.isEmpty ());
    QVERIFY (!input.streamDescriptor ().isValid ());
    QCOMPARE (errors.size (), 0);
    QCOMPARE (statuses.size (), 0);
  }

  void managedStreamErrorsDoNotEmitDuplicateSoundErrors ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    session->setRecoveryErrorsManaged (true);
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    QSignalSpy errors {&input, &AudioInputSource::error};
    Q_EMIT session->audioRxError (1, QStringLiteral ("owned stream failure"));
    QCoreApplication::processEvents ();
    QCOMPARE (errors.size (), 0);
    Q_EMIT session->audioRxOpened (1, 11025, 1, 0, QStringLiteral ("invalid format"));
    QTRY_COMPARE (errors.size (), 1);
    QVERIFY (errors.front ().at (0).toString ().contains (QStringLiteral ("unsupported")));
  }

  void attenuationUpdatesApplyWithoutRestartingStream ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    auto const source = pcmSamples ({-32768, 32767, -10000, 10000, -1, 0, 1});

    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("first"));
    Q_EMIT session->audioRxPcm (1, source, 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, source, 1000);

    auto const descriptor = input.streamDescriptor ();
    input.setAttenuationDb (20);
    Q_EMIT session->audioRxPcm (1, source, 0, 0);

    auto const attenuated = pcmSamples ({-3277, 3277, -1000, 1000, 0, 0, 0});
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, source + attenuated, 1000);
    input.setAttenuationDb (0);
    Q_EMIT session->audioRxPcm (1, source, 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, source + attenuated + source, 1000);
    QCOMPARE (input.streamDescriptor (), descriptor);
  }

  void attenuationBoundsPreventAmplification ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {-30};
    RecordingAudioSink sink;
    auto const source = pcmSamples ({-32768, 32767, -10000, 10000});

    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("first"));
    Q_EMIT session->audioRxPcm (1, source, 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, source, 1000);

    input.setAttenuationDb (120);
    Q_EMIT session->audioRxPcm (1, source, 0, 0);
    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm,
                               source + pcmSamples ({-1, 1, 0, 0}), 1000);
  }

  void suspensionPreservesDetectorSnapshotUntilResume ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    Detector detector {12000, 60, 4};
    detector.setBlockSize (4);
    ReceiveAudio received_block;
    connect (&detector, &Detector::audioBlock,
             this, [&] (ReceiveAudio block) {received_block = std::move (block);});
    HamlibAudioInput input {pcm_fixture_attenuation_db};
    connect (&input, &AudioInputSource::streamDescriptorChanged,
             &detector, &Detector::setStreamDescriptor);
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 1200, &detector, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, QStringLiteral ("first"));
    Q_EMIT session->audioRxPcm (1, pcmSamples ({512, 1024, 1536, 2048}),
                                0, 0);
    QCoreApplication::processEvents ();

    auto snapshot = [&] {
      return received_block
        ? QVector<qint16> {received_block->samples.begin (), received_block->samples.end ()}
        : QVector<qint16> {};
    };
    QVector<qint16> const received {1, 2, 3, 4};
    QCOMPARE (snapshot (), received);
    QVERIFY (received_block);
    QCOMPARE (received_block->source->epoch, received_block->epoch);

    input.suspend ();
    Q_EMIT session->audioRxPcm (1, QByteArray {"late", 4}, 0, 0);
    QCoreApplication::processEvents ();
    input.reset (true);
    QCOMPARE (snapshot (), received);
    QCOMPARE (received_block->source->epoch, received_block->epoch);

    input.resume ();
    QVERIFY (received_block->source->epoch != received_block->epoch);
    QCOMPARE (received_block->sourceFrames (), 0);
    received_block.reset ();
    detector.setBlockSize (2);
    Q_EMIT session->audioRxOpened (2, 12000, 1, 0, QStringLiteral ("second"));
    Q_EMIT session->audioRxPcm (1, QByteArray {"late", 4}, 0, 0);
    Q_EMIT session->audioRxPcm (2, pcmSamples ({2560, 3072}), 0, 0);
    QCoreApplication::processEvents ();
    QCOMPARE (snapshot (), (QVector<qint16> {5, 6}));
  }

  void monitorCycleReopensClosedStream ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {pcm_fixture_attenuation_db};
    RecordingAudioSink sink;

    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("first"));
    Q_EMIT session->audioRxClosed (1);
    QCoreApplication::processEvents ();
    QVERIFY (!input.streamDescriptor ().isValid ());

    input.suspend ();
    input.resume ();
    Q_EMIT session->audioRxOpened (2, 48000, 1, 0, QStringLiteral ("second"));
    Q_EMIT session->audioRxPcm (2, pcmSamples ({3584, -4096}), 0, 0);

    QTRY_COMPARE_WITH_TIMEOUT (sink.pcm, pcmSamples ({7, -8}), 1000);
    QVERIFY (input.streamDescriptor ().isValid ());
  }

  void stoppingDiscardsCatchupBeforeRestart_data ()
  {
    QTest::addColumn<bool> ("suspend");
    QTest::addColumn<bool> ("continuous");
    QTest::newRow ("periodic suspend") << true << false;
    QTest::newRow ("periodic stop") << false << false;
    QTest::newRow ("continuous suspend") << true << true;
    QTest::newRow ("continuous stop") << false << true;
  }

  void stoppingDiscardsCatchupBeforeRestart ()
  {
    QFETCH (bool, suspend);
    QFETCH (bool, continuous);
    auto session = std::make_shared<HamlibStreamSession> ();
    Detector detector {12000, 15., 1};
    detector.setBlockSize (240);
    if (continuous) detector.setReceivePolicy (ReceivePolicy::ContinuousJtty);
    JttyReceiveMailboxPtr mailbox;
    connect (&detector, &Detector::continuousAudioAvailable, this,
             [&] (JttyReceiveMailboxPtr source) { mailbox = source; });
    AudioInputTimingStatistics rejected;
    connect (&detector, &Detector::receiveTimingStatistics, this,
             [&] (AudioInputTimingStatistics stats) {
               if (stats.catchupRejected) rejected = stats;
             });
    HamlibAudioInput input {0};
    connect (&input, &AudioInputSource::streamDescriptorChanged,
             &detector, &Detector::setStreamDescriptor);
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 1200, &detector, 1);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 12000, 1, 0, QStringLiteral ("first"));
    std::array<short, 240> samples;
    samples.fill (1234);
    QByteArray const pcm {reinterpret_cast<char const *> (samples.data ()), 480};
    AudioInputBlockTiming timing;
    timing.sourcePositionValid = true;
    timing.locallyDrained = true;
    timing.arrivalUtcMs = 90020;
    timing.arrivalMonotonicNs = 1020000000;
    Q_EMIT session->audioRxPcm (1, pcm, 0, 0, timing);
    QCoreApplication::processEvents ();
    timing.firstFrame = 240;
    timing.arrivalUtcMs = 90340;
    timing.arrivalMonotonicNs = 1340000000;
    Q_EMIT session->audioRxPcm (1, pcm, 0, 0, timing);
    QCoreApplication::processEvents ();
    QCOMPARE (detector.timingStatistics ().catchupAttempts, quint64 (1));
    QCOMPARE (detector.timingStatistics ().discardedFrames, quint64 (0));
    detector.setInputStopReason (JttyReceiveReason::Transmission);
    if (suspend) input.suspend ();
    else input.stop ();
    QCOMPARE (rejected.catchupRejected, quint64 (1));
    QCOMPARE (rejected.discardedFrames, quint64 (240));
    if (continuous)
      {
        QVERIFY (mailbox);
        JttyReceiveEvent event;
        int ends = 0;
        while (mailbox->take (event))
          if (event.kind == JttyReceiveEvent::Kind::End)
            {
              QCOMPARE (event.reason, JttyReceiveReason::Transmission);
              QCOMPARE (event.firstSample, qint64 (240));
              ++ends;
            }
        QCOMPARE (ends, 1);
      }
    timing.firstFrame = 480;
    timing.locallyDrained = false;
    Q_EMIT session->audioRxPcm (1, pcm, 0, 0, timing);
    QCoreApplication::processEvents ();
    QCOMPARE (rejected.catchupRejected, quint64 (1));
    QCOMPARE (rejected.discardedFrames, quint64 (240));
    QCOMPARE (detector.timingStatistics ().catchupRejected, quint64 (suspend ? 1 : 0));
  }

  void sameRateSessionReplacementDiscardsOldPartialInput ()
  {
    auto first = std::make_shared<HamlibStreamSession> ();
    auto second = std::make_shared<HamlibStreamSession> ();
    Detector detector {12000, 60, 4};
    detector.setBlockSize (4);
    ReceiveAudio received;
    connect (&detector, &Detector::audioBlock, this,
             [&] (ReceiveAudio block) { received = std::move (block); });
    HamlibAudioInput input {0};
    connect (&input, &AudioInputSource::streamDescriptorChanged,
             &detector, &Detector::setStreamDescriptor);
    input.setSession (first);
    input.start (AudioDeviceInfo {}, 4800, &detector, 4);
    input.resume ();
    Q_EMIT first->audioRxOpened (1, 12000, 1, 0, QStringLiteral ("first"));
    Q_EMIT first->audioRxPcm (1, pcmSamples ({1, 2, 3}), 0, 0);
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QVERIFY (!received);

    input.setSession (second);
    QVERIFY (!input.streamDescriptor ().isValid ());
    Q_EMIT first->audioRxPcm (1, pcmSamples ({4}), 0, 0);
    Q_EMIT second->audioRxOpened (1, 12000, 1, 0, QStringLiteral ("second"));
    Q_EMIT second->audioRxPcm (1, pcmSamples ({11, 12, 13, 14}), 0, 0);
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QVERIFY (received);
    QCOMPARE (QVector<qint16> (received->samples.begin (), received->samples.end ()),
              (QVector<qint16> {11, 12, 13, 14}));
  }

  void countedLossRetainsPrefixAtOpenedRate_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::newRow ("native 12 kHz") << 12000;
    QTest::newRow ("48 kHz input") << 48000;
  }

  void countedLossRetainsPrefixAtOpenedRate ()
  {
    QFETCH (int, rate);
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, rate, 1, 0, QStringLiteral ("opened rate"));
    auto const source = pcmSamples ({100, -100});
    Q_EMIT session->audioRxPcm (1, source, 0, 0);
    Q_EMIT session->audioRxPcm (1, source, 30000, 0);
    auto const expected = source + QByteArray (60000, '\0') + source;
    QTRY_COMPARE (sink.pcm, expected);
    QCOMPARE (sink.resetCount, 1);
  }

  void unsupportedOpenedFormatRejectsPcm_data ()
  {
    QTest::addColumn<int> ("rate");
    QTest::addColumn<int> ("channels");
    QTest::newRow ("unsupported rate") << 44100 << 1;
    QTest::newRow ("unselected stereo receivers") << 12000 << 2;
  }

  void unsupportedOpenedFormatRejectsPcm ()
  {
    QFETCH (int, rate);
    QFETCH (int, channels);
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    QSignalSpy errors {&input, &AudioInputSource::error};
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, rate, channels, 0, QStringLiteral ("unsupported"));
    Q_EMIT session->audioRxPcm (1, pcmSamples ({100, -100}), 0, 0);
    QCoreApplication::sendPostedEvents (&input, QEvent::MetaCall);
    QCOMPARE (errors.size (), 1);
    QVERIFY (!input.streamDescriptor ().isValid ());
    QVERIFY (sink.pcm.isEmpty ());
  }

#if HAVE_HAMLIB_STREAM_API
  void networkInputPrefersSupportedNativeRate_data ()
  {
    QTest::addColumn<int> ("nativeRate");
    QTest::addColumn<bool> ("offerBoth");
    QTest::newRow ("12 kHz only") << 12000 << false;
    QTest::newRow ("48 kHz without conversion") << 48000 << false;
    QTest::newRow ("48 kHz with converted 12 kHz") << 48000 << true;
    QTest::newRow ("prefer native 12 kHz") << 12000 << true;
  }

  void networkInputPrefersSupportedNativeRate ()
  {
    QFETCH (int, nativeRate);
    QFETCH (bool, offerBoth);
    ScriptedRx script;
    ScriptedRx::active = &script;
    rig_set_debug (RIG_DEBUG_NONE);
    rig_caps caps {};
    rig_stream_caps streamCaps[2] {};
    auto& capability = streamCaps[0];
    capability.type = RIG_STREAM_TYPE_AUDIO_RX;
    capability.formats = capability.native_formats = RIG_STREAM_FORMAT_PCM_S16;
    capability.sample_rates[0] = offerBoth ? 12000 : nativeRate;
    capability.sample_rates[1] = offerBoth ? 48000 : 0;
    capability.native_sample_rates[0] = nativeRate;
    capability.native_sample_rates[1] = offerBoth && nativeRate == 12000 ? 48000 : 0;
    capability.channels[0] = capability.native_channels[0] = 1;
    capability.max_streams = 1;
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QVERIFY (rig);
    caps = *rig->caps;
    caps.stream_caps = streamCaps;
    caps.stream_open = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    caps.stream_close = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    caps.stream_read = &ScriptedRx::read;
    rig->caps = &caps;
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    auto session = std::make_shared<HamlibStreamSession> ();
    session->attach (rig.get ());
    RecordingAudioSink sink;
    HamlibAudioInput input {0};
    input.setSession (session);
    QSignalSpy opened {session.get (), &HamlibStreamSession::audioRxOpened};
    QSignalSpy errors {session.get (), &HamlibStreamSession::audioRxError};
    input.start (AudioDeviceInfo {}, 9600, &sink, 4);
    input.resume ();
    QTRY_COMPARE (opened.size (), 1);
    QTRY_VERIFY (input.streamDescriptor ().isValid ());
    QCOMPARE (input.streamDescriptor ().sample_rate_hz, nativeRate);
    QCOMPARE (opened.constFirst ().at (3).toInt (), int (RIG_STREAM_CONV_NONE));
    QCOMPARE (session->audio_rx_buffer_duration_ms_, 200);
    QCOMPARE (errors.size (), 0);
    session->detach ();
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
    rig.reset ();

    capability.sample_rates[0] = capability.native_sample_rates[0] = 12000;
    capability.sample_rates[1] = capability.native_sample_rates[1] = 0;
    rig.reset (rig_init (RIG_MODEL_DUMMY));
    QVERIFY (rig);
    rig->caps = &caps;
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    session->attach (rig.get ());
    input.suspend ();
    input.resume ();
    QTRY_COMPARE (opened.size (), 2);
    QTRY_COMPARE (input.streamDescriptor ().sample_rate_hz, 12000);
    QCOMPARE (errors.size (), 0);
    input.stop ();
    session->detach ();
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
  }

  void requestedRxStartsWhenSharedRigSessionAttaches ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, RIG_MODEL_DUMMY, dummyParameters ()};
    auto session = rig.streamSession ();
    QVERIFY (session);

    HamlibAudioInput input;
    input.setSession (session);
    RecordingAudioSink sink;
    QSignalSpy opened {session.get (), &HamlibStreamSession::audioRxOpened};
    QSignalSpy closed {session.get (), &HamlibStreamSession::audioRxClosed};
    QSignalSpy streamErrors {session.get (), &HamlibStreamSession::audioRxError};
    QSignalSpy failures {&rig, &Transceiver::failure};
    std::atomic_bool resumedOpened {false};
    std::atomic_bool resumedPcmBeforeOpen {false};
    connect (session.get (), &HamlibStreamSession::audioRxOpened, this,
             [&resumedOpened] (quint64 generation, int, int, int,
                               QString const&) {
               if (2 == generation) resumedOpened = true;
             }, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioRxPcm, this,
             [&resumedOpened, &resumedPcmBeforeOpen] (quint64 generation,
                                                       QByteArray const&,
                                                       quint32, quint8) {
               if (2 == generation && !resumedOpened)
                 {
                   resumedPcmBeforeOpen = true;
                 }
             }, Qt::DirectConnection);

    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    QVERIFY (!input.streamDescriptor ().isValid ());

    rig.start (1);

    QTRY_COMPARE_WITH_TIMEOUT (opened.size (), 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT (sink.pcm.size () >= 1920, 5000);
    auto const descriptor = input.streamDescriptor ();
    QCOMPARE (descriptor.sample_rate_hz, 48000);
    QCOMPARE (descriptor.sample_size_bits, 16);
    QCOMPARE (descriptor.channel_count, 1);
    QVERIFY (descriptor.sample_encoding
             == AudioStreamDescriptor::SampleEncoding::SignedInteger);
    QVERIFY (descriptor.channel_layout
             == AudioStreamDescriptor::ChannelLayout::Mono);
    QVERIFY (descriptor.can_report_discontinuities);
    QCOMPARE (sink.pcm.size () % 2, 0);
    QCOMPARE (streamErrors.size (), 0);
    QCOMPARE (failures.size (), 0);

    sink.pcm.clear ();
    input.suspend ();
    QCOMPARE (closed.size (), 0);
    input.resume ();
    QTRY_COMPARE_WITH_TIMEOUT (opened.size (), 2, 2000);
    QTRY_VERIFY_WITH_TIMEOUT (sink.pcm.size () >= 1920, 2000);
    QVERIFY (resumedOpened);
    QVERIFY (!resumedPcmBeforeOpen);
    QCOMPARE (closed.size (), 0);

    rig.stop ();

    QTRY_COMPARE_WITH_TIMEOUT (closed.size (), 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT (!input.streamDescriptor ().isValid (), 5000);
    QCOMPARE (streamErrors.size (), 0);
    QCOMPARE (failures.size (), 0);
  }

  void repeatedRxShutdownIsSafe ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, RIG_MODEL_DUMMY, dummyParameters ()};
    auto session = rig.streamSession ();
    QSignalSpy opened {session.get (), &HamlibStreamSession::audioRxOpened};
    QSignalSpy closed {session.get (), &HamlibStreamSession::audioRxClosed};
    QSignalSpy streamErrors {session.get (), &HamlibStreamSession::audioRxError};

    rig.start (1);

    constexpr int cycles {25};
    for (int cycle = 1; cycle <= cycles; ++cycle)
      {
        session->requestAudioRx (48000, 1, 100);
        QTRY_COMPARE_WITH_TIMEOUT (opened.size (), cycle, 2000);

        session->stopAudioRx ();
        QTRY_COMPARE_WITH_TIMEOUT (closed.size (), cycle, 2000);
      }

    rig.stop ();
    QCOMPARE (streamErrors.size (), 0);
  }

  void stalledAudioThreadBoundsRxQueueAndReportsCountedLoss ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, RIG_MODEL_DUMMY, dummyParameters ()};
    auto session = rig.streamSession ();
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    input.setSession (session);
    std::atomic_int delivered {0};
    std::atomic_bool overrun {false};
    std::atomic_bool unknownLoss {false};
    std::atomic<quint32> droppedFrames {0};
    connect (session.get (), &HamlibStreamSession::audioRxPcm, this,
      [&] (quint64, QByteArray const&, quint32 dropped, quint8 flags) {
        ++delivered;
        if (flags & RIG_STREAM_DROP_OVERRUN) overrun = true;
        if (flags & RIG_STREAM_DROP_UNSIZED) unknownLoss = true;
        droppedFrames += dropped;
      }, Qt::DirectConnection);
    rig.start (1);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    // Leave the consumer's event loop stopped while the RX worker continues.
    QTest::qSleep (300);
    QVERIFY (delivered.load () > 0);
    QVERIFY (delivered.load () <= 5);
    QTRY_VERIFY_WITH_TIMEOUT (overrun.load (), 2000);
    QVERIFY (droppedFrames.load () > 0);
    QVERIFY (!unknownLoss.load ());
    QCOMPARE (sink.resetCount, 1);
    input.stop ();
    rig.stop ();
  }

  void countedHandoffLossFillsSilenceWithoutReset ()
  {
    auto session = std::make_shared<HamlibStreamSession> ();
    HamlibAudioInput input {0};
    RecordingAudioSink sink;
    input.setSession (session);
    input.start (AudioDeviceInfo {}, 4800, &sink, 4);
    input.resume ();
    Q_EMIT session->audioRxOpened (1, 48000, 1, 0, QStringLiteral ("counted loss"));
    auto const source = pcmSamples ({100, -100});
    Q_EMIT session->audioRxPcm (1, source, 0, 0);
    Q_EMIT session->audioRxPcm (1, source, 480, RIG_STREAM_DROP_OVERRUN);
    QTRY_COMPARE (sink.pcm, source + QByteArray (960, '\0') + source);
    QCOMPARE (sink.resetCount, 1);
    auto const concealed = QByteArray (480, '\0') + source;
    Q_EMIT session->audioRxPcm (1, concealed, 120,
                               RIG_STREAM_DROP_GAP | RIG_STREAM_DROP_CONCEALED);
    QTRY_COMPARE (sink.pcm, source + QByteArray (960, '\0') + source
                   + QByteArray (240, '\0') + concealed);
    QCOMPARE (sink.resetCount, 1);
  }

  void rxHandoffPreservesLossMetadata_data ()
  {
    QTest::addColumn<quint32> ("dropped");
    QTest::addColumn<quint8> ("flags");
    QTest::addColumn<quint32> ("expected");
    QTest::addColumn<bool> ("unknown");
    QTest::addColumn<bool> ("boundedNetwork");
    QTest::addColumn<bool> ("networkProvider");
    QTest::addColumn<bool> ("timeoutBeforeLoss");
    QTest::newRow ("counted") << quint32 {17} << quint8 (RIG_STREAM_DROP_GAP)
      << quint32 {497} << false << false << false << false;
    QTest::newRow ("unknown") << quint32 {17}
      << quint8 (RIG_STREAM_DROP_LINK | RIG_STREAM_DROP_UNSIZED)
      << quint32 {497} << true << false << false << false;
    QTest::newRow ("saturated") << std::numeric_limits<quint32>::max ()
      << quint8 (RIG_STREAM_DROP_GAP) << std::numeric_limits<quint32>::max ()
      << true << false << false << false;
    QTest::newRow ("network hole below clamp") << quint32 {479999}
      << quint8 (RIG_STREAM_DROP_GAP) << quint32 {480479} << false << false << true << false;
    QTest::newRow ("bounded network position") << quint32 {480000}
      << quint8 (RIG_STREAM_DROP_GAP) << quint32 {480480} << false << true << true << false;
    QTest::newRow ("large generic counted position") << quint32 {960000}
      << quint8 (RIG_STREAM_DROP_GAP) << quint32 {960480} << false << false << false << false;
    QTest::newRow ("timeout followed by counted handoff loss") << quint32 {48000}
      << quint8 (RIG_STREAM_DROP_GAP) << quint32 {48480} << false << false << false << true;
  }

  void rxHandoffPreservesLossMetadata ()
  {
    QFETCH (quint32, dropped);
    QFETCH (quint8, flags);
    QFETCH (quint32, expected);
    QFETCH (bool, unknown);
    QFETCH (bool, boundedNetwork);
    QFETCH (bool, networkProvider);
    QFETCH (bool, timeoutBeforeLoss);
    ScriptedRx script;
    script.dropped = dropped;
    if (dropped == std::numeric_limits<quint32>::max ()) script.extraDropped = 19;
    script.flags = flags;
    if (timeoutBeforeLoss) script.timeoutIndex = 5;
    script.immediateDelayMs = 5;
    ScriptedRx::active = &script;
    rig_set_debug (RIG_DEBUG_NONE);
    rig_caps caps {};
    rig_stream_caps streamCaps[2] {};
    streamCaps[0].type = RIG_STREAM_TYPE_AUDIO_RX;
    streamCaps[0].formats = RIG_STREAM_FORMAT_PCM_S16;
    streamCaps[0].sample_rates[0] = 48000;
    streamCaps[0].channels[0] = 1;
    streamCaps[0].max_streams = 1;
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QVERIFY (rig);
    caps = *rig->caps;
    caps.stream_caps = streamCaps;
    caps.stream_open = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    caps.stream_close = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    caps.stream_read = &ScriptedRx::read;
    rig->caps = &caps;
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    if (networkProvider) caps.rig_model = RIG_MODEL_NETRIGCTL;
    HamlibStreamSession session;
    session.attach (rig.get ());
    QSignalSpy pcm {&session, &HamlibStreamSession::audioRxPcm};
    QSignalSpy status {&session, &HamlibStreamSession::audioRxStatus};
    script.permitted = 6;
    auto generation = session.requestAudioRx (48000, 1, 100);
    QTRY_COMPARE (script.waiting.load (), 6);
    QTRY_COMPARE (pcm.size (), 5);
    auto const firstTiming = pcm.first ().at (4).value<AudioInputBlockTiming> ();
    QVERIFY (firstTiming.sourcePositionValid);
    QCOMPARE (firstTiming.firstFrame, quint64 {0});
    QCOMPARE (firstTiming.omittedFrames, quint64 {0});
    QVERIFY (firstTiming.arrivalUtcMs > 0);
    QVERIFY (firstTiming.arrivalMonotonicNs > 0);
    QVERIFY (!firstTiming.locallyDrained);
    QVERIFY (!firstTiming.timeValid);
    session.acknowledgeAudioRxPcm (generation);
    script.permitted = 7;
    QTRY_COMPARE (pcm.size (), 6);
    QCOMPARE (pcm.last ().at (2).toUInt (), expected);
    auto const reportedFlags = pcm.last ().at (3).value<quint8> ();
    QCOMPARE (bool (reportedFlags & RIG_STREAM_DROP_UNSIZED), unknown);
    QVERIFY (reportedFlags & RIG_STREAM_DROP_OVERRUN);
    QVERIFY ((reportedFlags & flags) == flags);
    auto const timing = pcm.last ().at (4).value<AudioInputBlockTiming> ();
    QVERIFY (timing.sourcePositionValid);
    QCOMPARE (timing.firstFrame, quint64 {6 * 480} + dropped + script.extraDropped);
    QCOMPARE (timing.omittedFrames, quint64 {480} + dropped + script.extraDropped);
    QCOMPARE (timing.unplaceable, boundedNetwork || bool (flags & RIG_STREAM_DROP_UNSIZED));
    QCOMPARE (timing.deliveryInterrupted, timeoutBeforeLoss);
    QVERIFY (!timing.locallyDrained);
    QCOMPARE (script.zeroTimeoutReads.load (), 0);
    QVERIFY (timing.arrivalUtcMs >= firstTiming.arrivalUtcMs);
    QVERIFY (timing.arrivalMonotonicNs > firstTiming.arrivalMonotonicNs);
    bool queueDiagnostic {false};
    for (auto const& event : status)
      queueDiagnostic |= event.at (1).toString ().contains ("WSJT-X RX handoff queue discarded 480");
    QVERIFY (queueDiagnostic);

    // Another discarded block belongs solely to the old delivery generation.
    script.permitted = 8;
    QTRY_COMPARE (script.waiting.load (), 8);
    QCOMPARE (pcm.size (), 6);
    session.suspendAudioRx ();
    generation = session.requestAudioRx (48000, 1, 100);
    QTest::qWait (20);
    script.permitted = 10;
    QTRY_VERIFY (pcm.size () >= 7);
    QCOMPARE (pcm.at (6).at (0).toULongLong (), generation);
    QCOMPARE (pcm.at (6).at (2).toUInt (), quint32 {0});
    QCOMPARE (pcm.at (6).at (3).value<quint8> (), quint8 {0});
    session.detach ();
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
  }

  void rxTimeoutPreservesCountedLoss_data ()
  {
    QTest::addColumn<quint32> ("omitted");
    QTest::newRow ("unreported pause") << quint32 {0};
    QTest::newRow ("coherent counted hole") << quint32 {48000};
  }

  void rxTimeoutPreservesCountedLoss ()
  {
    QFETCH (quint32, omitted);
    ScriptedRx script;
    script.timeoutIndex = 1;
    script.lossIndex = 1;
    script.dropped = omitted;
    script.flags = omitted ? RIG_STREAM_DROP_GAP : 0;
    script.immediateDelayMs = 5;
    script.permitted = 3;
    ScriptedRx::active = &script;
    rig_set_debug (RIG_DEBUG_NONE);
    rig_caps caps {};
    rig_stream_caps streamCaps[2] {};
    streamCaps[0].type = RIG_STREAM_TYPE_AUDIO_RX;
    streamCaps[0].formats = RIG_STREAM_FORMAT_PCM_S16;
    streamCaps[0].sample_rates[0] = 48000;
    streamCaps[0].channels[0] = 1;
    streamCaps[0].max_streams = 1;
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QVERIFY (rig);
    caps = *rig->caps;
    caps.stream_caps = streamCaps;
    caps.stream_open = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    caps.stream_close = [] (RIG *, rig_stream_t *) -> int { return RIG_OK; };
    caps.stream_read = &ScriptedRx::read;
    rig->caps = &caps;
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    HamlibStreamSession session;
    session.attach (rig.get ());
    QSignalSpy pcm {&session, &HamlibStreamSession::audioRxPcm};
    session.requestAudioRx (48000, 1, 100);
    QTRY_COMPARE (pcm.size (), 3);
    auto const first = pcm.at (0).at (4).value<AudioInputBlockTiming> ();
    auto const afterTimeout = pcm.at (1).at (4).value<AudioInputBlockTiming> ();
    auto const backlog = pcm.at (2).at (4).value<AudioInputBlockTiming> ();
    QVERIFY (!first.locallyDrained);
    QVERIFY (!first.unplaceable);
    QVERIFY (!afterTimeout.unplaceable);
    QVERIFY (afterTimeout.deliveryInterrupted);
    QVERIFY (afterTimeout.locallyDrained);
    QCOMPARE (afterTimeout.omittedFrames, quint64 {omitted});
    QCOMPARE (afterTimeout.firstFrame, quint64 {480} + omitted);
    QVERIFY (!backlog.unplaceable);
    QVERIFY (!backlog.locallyDrained);
    QVERIFY (!backlog.deliveryInterrupted);
    QVERIFY (backlog.arrivalMonotonicNs > afterTimeout.arrivalMonotonicNs);
    QCOMPARE (script.zeroTimeoutReads.load (), 0);
    session.detach ();
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
  }

  void genericRxDrainObservationDoesNotCreateUnderruns ()
  {
    rig_set_debug (RIG_DEBUG_NONE);
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QVERIFY (rig);
    QVERIFY (!rig->caps->stream_read);
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    std::atomic_int blocks {0};
    std::atomic_int drained {0};
    std::atomic_bool invalidObservation {false};
    qint64 previousMonotonicNs {0};
    HamlibStreamSession session;
    session.attach (rig.get ());
    connect (&session, &HamlibStreamSession::audioRxPcm, this,
      [&] (quint64 generation, QByteArray const&, quint32, quint8,
           AudioInputBlockTiming timing) {
        if (timing.locallyDrained) ++drained;
        if (timing.arrivalMonotonicNs <= previousMonotonicNs
            || timing.arrivalUtcMs <= 0 || timing.unplaceable)
          invalidObservation = true;
        previousMonotonicNs = timing.arrivalMonotonicNs;
        ++blocks;
        session.acknowledgeAudioRxPcm (generation);
      }, Qt::DirectConnection);
    session.requestAudioRx (48000, 1, 100);
    QTRY_VERIFY (blocks.load () >= 20);
    QVERIFY (drained.load () > 0);
    QVERIFY (!invalidObservation.load ());
    rig_stream_stats stats {};
    QCOMPARE (rig_stream_get_stats (rig.get (), session.audio_rx_stream_, &stats), RIG_OK);
    QCOMPARE (stats.underruns, quint32 {0});
    session.detach ();
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
  }

  void realGenericRxReaderPreservesLosslessStallCatchup_data ()
  {
    QTest::addColumn<int> ("stallMs");
    QTest::newRow ("300 ms") << 300;
    QTest::newRow ("800 ms") << 800;
    QTest::newRow ("2000 ms") << 2000;
  }

  void realGenericRxReaderPreservesLosslessStallCatchup ()
  {
    QFETCH (int, stallMs);
    constexpr int rate = 12000;
    constexpr int blockFrames = rate / 50;
    constexpr int warmupBlocks = 150;
    constexpr int tailBlocks = 75;
    constexpr qint16 sample = 1234;
    auto const stalledBlocks = stallMs / 20;
    auto const warmupFrames = quint64 (warmupBlocks * blockFrames);
    auto const expectedFrames = quint64 ((warmupBlocks + stalledBlocks + tailBlocks) * blockFrames);
    rig_set_debug (RIG_DEBUG_NONE);
    rig_caps caps {};
    rig_stream_caps streamCaps[3] {};
    std::unique_ptr<RIG, decltype (&rig_cleanup)> rig {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
    QVERIFY (rig);
    caps = *rig->caps;
    for (int i = 0; i < 2; ++i)
      {
        streamCaps[i].type = i ? RIG_STREAM_TYPE_AUDIO_TX : RIG_STREAM_TYPE_AUDIO_RX;
        streamCaps[i].formats = RIG_STREAM_FORMAT_PCM_F32;
        streamCaps[i].sample_rates[0] = rate;
        streamCaps[i].channels[0] = 1;
        streamCaps[i].max_streams = 1;
      }
    caps.stream_caps = streamCaps;
    rig->caps = &caps;
    QVERIFY (!rig->caps->stream_read);
    QCOMPARE (rig_set_conf (rig.get (), rig_token_lookup (rig.get (), "stream_mode"), "loopback"), RIG_OK);
    QCOMPARE (rig_open (rig.get ()), RIG_OK);
    bool rigOpen = true;
    rig_stream_t * tx = nullptr;
    Detector detector {rate, 15., 1};
    std::atomic<quint64> receivedFrames {0};
    std::atomic<quint64> publishedFrames {0};
    std::atomic_int drainedBlocks {0};
    std::atomic_int interruptedBlocks {0};
    std::atomic_int errors {0};
    std::atomic_bool validMetadata {true};
    std::atomic_bool heldFirstDelayedBlock {false};
    double correctionBeforeCatchup = 0;
    double correctionAfterCatchup = 0;
    bool observedCatchup = false;
    std::vector<qint16> published;
    qint64 publishedEnd = -1;
    bool ordered = true;
    HamlibStreamSession session;
    auto cleanup = qScopeGuard ([&] {
      session.detach ();
      if (tx) rig_stream_close (rig.get (), tx);
      if (rigOpen) rig_close (rig.get ());
    });
    detector.setBlockSize (blockFrames);
    QVERIFY (detector.initialize (QIODevice::WriteOnly, AudioDevice::Mono));
    using ConfigPointer = std::unique_ptr<rig_stream_config, decltype (&rig_stream_config_free)>;
    ConfigPointer config {rig_stream_config_alloc (), &rig_stream_config_free};
    QVERIFY (config);
    config->type = RIG_STREAM_TYPE_AUDIO_TX;
    config->format = RIG_STREAM_FORMAT_PCM_S16;
    config->sample_rate = rate;
    config->channels = 1;
    config->buffer_duration_ms = 3000;
    // Opening TX first prevents the dummy RX peer from generating idle silence.
    QCOMPARE (rig_stream_open (rig.get (), config.get (), &tx), RIG_OK);
    connect (&session, &HamlibStreamSession::audioRxOpened, &detector,
      [&] (quint64, int sampleRate, int channels, int, QString const&) {
        if (sampleRate != rate || channels != 1) validMetadata = false;
        AudioStreamDescriptor descriptor;
        descriptor.sample_rate_hz = sampleRate;
        descriptor.sample_encoding = AudioStreamDescriptor::SampleEncoding::SignedInteger;
        descriptor.sample_size_bits = 16;
        descriptor.byte_order = QSysInfo::LittleEndian == QSysInfo::ByteOrder
          ? AudioStreamDescriptor::ByteOrder::LittleEndian : AudioStreamDescriptor::ByteOrder::BigEndian;
        descriptor.channel_count = channels;
        descriptor.channel_layout = AudioStreamDescriptor::ChannelLayout::Mono;
        descriptor.clock_domain = AudioStreamDescriptor::ClockDomain::DeviceClock;
        descriptor.timing_evidence = AudioStreamDescriptor::TimingEvidence::PositionCountable;
        descriptor.can_report_discontinuities = true;
        detector.setStreamDescriptor (descriptor);
      }, Qt::DirectConnection);
    connect (&detector, &Detector::audioBlock, &detector,
      [&] (ReceiveAudio audio) {
        auto const start = audio->periodStartUtcMs * (rate / 1000) + audio->start;
        if (publishedEnd >= 0 && start != publishedEnd) ordered = false;
        publishedEnd = start + audio->samples.size ();
        published.insert (published.end (), audio->samples.begin (), audio->samples.end ());
        publishedFrames += audio->samples.size ();
      }, Qt::DirectConnection);
    connect (&session, &HamlibStreamSession::audioRxError, &detector,
      [&] { ++errors; }, Qt::DirectConnection);
    connect (&session, &HamlibStreamSession::audioRxPcm, &detector,
      [&] (quint64 generation, QByteArray const& pcm, quint32 dropped, quint8 flags,
           AudioInputBlockTiming timing) {
        auto const before = receivedFrames.load ();
        if (!timing.sourcePositionValid || timing.firstFrame != before || timing.omittedFrames
            || timing.unplaceable || dropped || flags) validMetadata = false;
        if (timing.locallyDrained) ++drainedBlocks;
        if (timing.deliveryInterrupted) ++interruptedBlocks;
        auto const committedBefore = publishedFrames.load ();
        if (before == warmupFrames)
          correctionBeforeCatchup = detector.timingStatistics ().clockCorrectionPpm;
        if (detector.writeInputBlock (pcm.constData (), pcm.size (), timing) != pcm.size ()) ++errors;
        if (before == warmupFrames)
          heldFirstDelayedBlock = publishedFrames.load () == committedBefore;
        else if (before > warmupFrames && heldFirstDelayedBlock.load () && !observedCatchup
                 && publishedFrames.load () > committedBefore)
          {
            correctionAfterCatchup = detector.timingStatistics ().clockCorrectionPpm;
            observedCatchup = true;
          }
        receivedFrames += pcm.size () / sizeof (qint16);
        session.acknowledgeAudioRxPcm (generation);
      }, Qt::DirectConnection);
    session.attach (rig.get ());
    session.requestAudioRx (rate, 1, 2000);
    std::array<qint16, blockFrames> block;
    block.fill (sample);
    auto write = [&] (qint16 const * data, size_t frames) {
      size_t written = 0;
      auto const result = rig_stream_write (rig.get (), tx, data, frames * sizeof (qint16),
                                             &written, 1000, nullptr);
      return result == RIG_OK && written == frames * sizeof (qint16);
    };
    auto const epoch = std::chrono::steady_clock::now ();
    for (int i = 0; i < warmupBlocks; ++i)
      {
        std::this_thread::sleep_until (epoch + std::chrono::milliseconds {(i + 1) * 20});
        QVERIFY (write (block.data (), block.size ()));
      }
    QTRY_COMPARE_WITH_TIMEOUT (receivedFrames.load (), warmupFrames, 2000);
    auto const committedBeforeStall = publishedFrames.load ();
    // Withhold delivery while retaining every source sample for the TCP-like burst.
    QTest::qSleep (stallMs);
    QCOMPARE (receivedFrames.load (), warmupFrames);
    QCOMPARE (publishedFrames.load (), committedBeforeStall);
    std::vector<qint16> burst (stalledBlocks * blockFrames, sample);
    QVERIFY (write (burst.data (), burst.size ()));
    for (int i = 0; i < tailBlocks; ++i)
      {
        std::this_thread::sleep_until (epoch + std::chrono::milliseconds {
          (warmupBlocks + stalledBlocks + i + 1) * 20});
        QVERIFY (write (block.data (), block.size ()));
      }
    QTRY_COMPARE_WITH_TIMEOUT (receivedFrames.load (), expectedFrames, 2000);
    QCOMPARE (rig_stream_get_samples_written (session.audio_rx_stream_), expectedFrames);
    rig_stream_stats streamStats {};
    QCOMPARE (rig_stream_get_stats (rig.get (), session.audio_rx_stream_, &streamStats), RIG_OK);
    session.detach ();
    auto * closingTx = tx;
    tx = nullptr;
    QCOMPARE (rig_stream_close (rig.get (), closingTx), RIG_OK);
    QCOMPARE (rig_close (rig.get ()), RIG_OK);
    rigOpen = false;
    // The RX worker has joined; all remaining detector access is on this thread.
    detector.finishInput ();
    detector.flushBufferedFrames (15 * rate);
    auto const statistics = detector.timingStatistics ();
    QCOMPARE (errors.load (), 0);
    QVERIFY (validMetadata.load ());
    QVERIFY (ordered);
    QVERIFY (drainedBlocks.load () > 0);
    QVERIFY (heldFirstDelayedBlock.load ());
    QCOMPARE (interruptedBlocks.load () > 0, stallMs >= 500);
    QCOMPARE (streamStats.overruns, quint32 {0});
    QCOMPARE (statistics.discontinuities, quint64 {0});
    QCOMPARE (statistics.discardedFrames, quint64 {0});
    QCOMPARE (statistics.countedOmittedFrames, quint64 {0});
    QCOMPARE (statistics.estimatedRecoveries, quint64 {0});
    QVERIFY (observedCatchup);
    QCOMPARE (correctionAfterCatchup, correctionBeforeCatchup);
    auto const first = std::find_if (published.begin (), published.end (), [] (qint16 value) { return value != 0; });
    auto const last = std::find_if (published.rbegin (), published.rend (), [] (qint16 value) { return value != 0; });
    QVERIFY (first != published.end () && last != published.rend ());
    auto const span = std::distance (first, last.base ());
    QVERIFY2 (std::abs (span - qint64 (expectedFrames)) <= qint64 (expectedFrames / 1000 + 64),
      qPrintable (QStringLiteral ("After %1 ms stall, captured span %2 differs from source count %3")
        .arg (stallMs).arg (span).arg (expectedFrames)));
    QVERIFY (span > 64);
    QVERIFY (std::all_of (first + 32, last.base () - 32,
      [] (qint16 value) { return std::abs (value - sample) <= 2; }));
  }

  void dummyRxTxDuplexRemainsResponsiveDuringCatPolling ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, RIG_MODEL_DUMMY, dummyParameters ()};
    auto session = rig.streamSession ();
    std::atomic_int rxBlocks {0};
    std::atomic_int txOpened {0};
    std::atomic_int txDrained {0};
    std::atomic_int errors {0};
    connect (session.get (), &HamlibStreamSession::audioRxPcm, this,
      [&] (quint64 generation, QByteArray const&, quint32, quint8) {
        ++rxBlocks;
        session->acknowledgeAudioRxPcm (generation);
      }, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioTxOpened, this,
      [&] {++txOpened;}, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioTxDrained, this,
      [&] {++txDrained;}, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioTxError, this,
      [&] {++errors;}, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioRxError, this,
      [&] {++errors;}, Qt::DirectConnection);
    rig.start (1);
    rig_set_debug (RIG_DEBUG_NONE);
    session->requestAudioRx (48000, 1, 100);
    std::atomic_bool finished {false};
    std::atomic_bool accepted {true};
    std::thread controls {[&] {
      auto waitFor = [] (std::atomic_int const& count, int expected) {
        auto const deadline = std::chrono::steady_clock::now () + std::chrono::seconds {2};
        while (count.load () < expected && std::chrono::steady_clock::now () < deadline)
          std::this_thread::sleep_for (std::chrono::milliseconds {2});
      };
      for (int cycle = 1; cycle <= 3; ++cycle)
        {
          auto const generation = session->requestAudioTx (48000, 1);
          waitFor (txOpened, cycle);
          if (session->writeAudioTx (generation, QByteArray (1920, '\0')) != 1920
              || !session->drainAudioTx (generation)) accepted = false;
          waitFor (txDrained, cycle);
          session->closeAudioTx (generation);
        }
      finished = true;
    }};
    bool polled {true};
    while (!finished)
      {
        polled = QMetaObject::invokeMethod (&rig, "handle_timeout", Qt::DirectConnection)
          && polled;
        std::this_thread::sleep_for (std::chrono::milliseconds {10});
      }
    controls.join ();
    QVERIFY (polled);
    QVERIFY (accepted.load ());
    QCOMPARE (txOpened.load (), 3);
    QCOMPARE (txDrained.load (), 3);
    QVERIFY (rxBlocks.load () > 0);
    QCOMPARE (errors.load (), 0);
    rig.stop ();
  }

  void delayedFailureOnlyClosesItsOwnStreamLifetime ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, RIG_MODEL_DUMMY, dummyParameters ()};
    auto session = rig.streamSession ();
    QSignalSpy pcm {session.get (), &HamlibStreamSession::audioRxPcm};
    QSignalSpy closed {session.get (), &HamlibStreamSession::audioRxClosed};
    QSignalSpy errors {session.get (), &HamlibStreamSession::audioRxError};
    QSignalSpy failures {&rig, &Transceiver::failure};

    rig.start (1);
    session->requestAudioRx (48000, 1, 100);
    QTRY_VERIFY_WITH_TIMEOUT (!pcm.isEmpty (), 2000);

    // Deliver the old worker's failure after a replacement has opened,
    // without depending on Hamlib's allocator to reuse the stream address.
    auto const oldLifetime = session->audio_rx_lifetime_.load ();
    QMetaObject::invokeMethod (session.get (), [session, oldLifetime] {
      session->handleAudioRxFailure (oldLifetime, QStringLiteral ("old failure"));
    }, Qt::QueuedConnection);
    session->stopAudioRx ();
    auto const replacementGeneration = session->requestAudioRx (48000, 1, 100);
    QCoreApplication::sendPostedEvents (session.get (), QEvent::MetaCall);

    QCOMPARE (errors.size (), 0);
    QCOMPARE (closed.size (), 1);
    QTRY_COMPARE_WITH_TIMEOUT (pcm.last ().at (0).toULongLong (),
                               replacementGeneration, 2000);

    auto const replacementLifetime = session->audio_rx_lifetime_.load ();
    QMetaObject::invokeMethod (session.get (), [session, replacementLifetime] {
      session->handleAudioRxFailure (replacementLifetime,
                                     QStringLiteral ("current failure"));
    }, Qt::QueuedConnection);
    session->suspendAudioRx ();
    auto const resumedGeneration = session->requestAudioRx (48000, 1, 100);
    QCoreApplication::sendPostedEvents (session.get (), QEvent::MetaCall);

    QCOMPARE (errors.size (), 1);
    QCOMPARE (errors.first ().at (0).toULongLong (), resumedGeneration);
    QCOMPARE (errors.first ().at (1).toString (), QStringLiteral ("current failure"));
    QCOMPARE (closed.size (), 2);
    QCOMPARE (closed.last ().at (0).toULongLong (), resumedGeneration);

    auto const recoveredGeneration = session->requestAudioRx (48000, 1, 100);
    QTRY_COMPARE_WITH_TIMEOUT (pcm.last ().at (0).toULongLong (),
                               recoveredGeneration, 2000);
    rig.stop ();
    QCOMPARE (errors.size (), 1);
    QCOMPARE (failures.size (), 0);
  }

  void netrigctlStreamControlDoesNotCollideWithCat ()
  {
    QString const rigctldPath {QString::fromLocal8Bit (WSJT_TEST_RIGCTLD)};
    if (!QFileInfo {rigctldPath}.isExecutable ())
      {
        QSKIP ("A rigctld executable was not configured for this test.");
      }

    QProcess capabilityProbe;
    capabilityProbe.start (rigctldPath, {QStringLiteral ("--help")});
    QVERIFY (capabilityProbe.waitForFinished (5000));
    auto const help = capabilityProbe.readAllStandardOutput ()
      + capabilityProbe.readAllStandardError ();
    if (!help.contains ("stream-metadata-interval"))
      {
        QSKIP ("The configured rigctld does not support Hamlib streams.");
      }

    QTcpServer portProbe;
    QVERIFY (portProbe.listen (QHostAddress::LocalHost));
    auto const port = portProbe.serverPort ();
    portProbe.close ();

    QProcess rigctld;
    rigctld.setProcessChannelMode (QProcess::MergedChannels);
    rigctld.start (rigctldPath,
                   {QStringLiteral ("-m"), QStringLiteral ("1"),
                    QStringLiteral ("-T"), QStringLiteral ("127.0.0.1"),
                    QStringLiteral ("-t"), QString::number (port)});
    QVERIFY (rigctld.waitForStarted (5000));
    auto const answersGetFrequency = [port] {
      QTcpSocket probe;
      probe.connectToHost (QHostAddress::LocalHost, port);
      if (!probe.waitForConnected (250) || probe.write ("f\n") != 2) return false;
      QDeadlineTimer deadline {250};
      while (!probe.canReadLine ())
        {
          if (deadline.hasExpired () || !probe.waitForReadyRead (int (deadline.remainingTime ())))
            return false;
        }
      bool valid {false};
      auto const frequency = probe.readLine ().trimmed ().toULongLong (&valid);
      return valid && frequency > 0;
    };
    QVERIFY2 (QTest::qWaitFor (answersGetFrequency, 5000),
              "Dummy rigctld did not answer get_freq on its CAT port");

    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {
      &logger, RIG_MODEL_NETRIGCTL,
      netrigctlParameters (QStringLiteral ("127.0.0.1:%1").arg (port))};
    auto session = rig.streamSession ();
    QSignalSpy failures {&rig, &Transceiver::failure};
    std::atomic_int opened {0};
    std::atomic_int closed {0};
    std::atomic_int streamErrors {0};
    std::atomic_llong pcmBytes {0};
    connect (session.get (), &HamlibStreamSession::audioRxOpened,
             this, [&opened] {++opened;}, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioRxClosed,
             this, [&closed] {++closed;}, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioRxError,
             this, [&streamErrors] {++streamErrors;}, Qt::DirectConnection);
    connect (session.get (), &HamlibStreamSession::audioRxPcm,
             this,
             [&pcmBytes] (quint64, QByteArray const& pcm, quint32, quint8) {
               pcmBytes += pcm.size ();
             }, Qt::DirectConnection);

    rig.start (1);
    QCOMPARE (failures.size (), 0);

    constexpr int cycles {10};
    std::atomic_bool controlsFinished {false};
    std::thread controls {[&] {
      for (int cycle = 1; cycle <= cycles; ++cycle)
        {
          auto const startingBytes = pcmBytes.load ();
          session->requestAudioRx (48000, 1, 100);
          auto const deadline = std::chrono::steady_clock::now ()
            + std::chrono::seconds {2};
          while ((opened.load () < cycle || pcmBytes.load () == startingBytes)
                 && std::chrono::steady_clock::now () < deadline)
            {
              std::this_thread::sleep_for (std::chrono::milliseconds {5});
            }
          session->stopAudioRx ();
        }
      controlsFinished = true;
    }};

    bool catPollsInvoked {true};
    while (!controlsFinished)
      {
        catPollsInvoked = QMetaObject::invokeMethod (
          &rig, "handle_timeout", Qt::DirectConnection) && catPollsInvoked;
        std::this_thread::sleep_for (std::chrono::milliseconds {10});
      }
    controls.join ();

    QVERIFY (catPollsInvoked);
    QCOMPARE (opened.load (), cycles);
    QCOMPARE (closed.load (), cycles);
    QVERIFY (pcmBytes.load () > 0);
    QCOMPARE (streamErrors.load (), 0);
    QCOMPARE (failures.size (), 0);

    rig.stop ();
    rigctld.terminate ();
    if (!rigctld.waitForFinished (2000))
      {
        rigctld.kill ();
        QVERIFY (rigctld.waitForFinished (2000));
      }
  }
#else
  void unavailableRxFailsWithoutDisablingCat ()
  {
    Transceiver::logger_type logger {
      boost::log::keywords::channel = "TEST"};
    HamlibTransceiver rig {&logger, RIG_MODEL_DUMMY, dummyParameters ()};
    auto session = rig.streamSession ();
    QSignalSpy errors {session.get (), &HamlibStreamSession::audioRxError};
    QSignalSpy failures {&rig, &Transceiver::failure};
    QSignalSpy opened {session.get (), &HamlibStreamSession::audioRxOpened};
    session->requestAudioRx (48000, 1, 100);
    rig.start (1);
    QTRY_VERIFY (!errors.isEmpty ());
    QVERIFY (opened.isEmpty ());
    QVERIFY (failures.isEmpty ());
    rig.stop ();
  }
#endif
};

QTEST_GUILESS_MAIN (TestHamlibAudioInput)
#include "test_hamlib_audio_input.moc"
