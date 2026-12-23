#include "wsjtx_config.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include <hamlib/rig.h>
#ifndef HAMLIB_STATE
#include <hamlib/rig_state.h>
#endif
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "RadioModePolicy.hpp"
#include "Transceiver/HamlibTransceiver.hpp"
#include "Transceiver/TxInhibitTransceiver.hpp"
#include "widgets/itoneAndicw.h"

#if HAVE_HAMLIB_OLD_CACHING
#define HAMLIB_CACHE_ALL CACHE_ALL
#endif

// The transceiver factory links TCI's references to application-owned DSP data.
int volatile itone[MAX_NUM_SYMBOLS] {};
float gran () { return 0.0f; }

namespace
{
  class RigFixture
  {
  public:
    explicit RigFixture (vfo_t receive_vfo, bool main_sub = false, bool single_vfo_addressing = false,
                         int quantum = 1, bool rounded = false)
      : rx_vfo {receive_vfo}
      , tx_vfo {main_sub ? RIG_VFO_SUB : receive_vfo == RIG_VFO_A ? RIG_VFO_B : RIG_VFO_A}
      , vfos {main_sub ? RIG_VFO_MAIN | RIG_VFO_SUB : RIG_VFO_A | RIG_VFO_B}
      , quantum {quantum}
      , rounded {rounded}
    {
      active = this;
      auto dummy = std::unique_ptr<RIG, decltype (&rig_cleanup)> {rig_init (RIG_MODEL_DUMMY), rig_cleanup};
      if (!dummy) return;
      std::vector<rig_model_t> occupied_buckets;
      rig_list_foreach ([] (rig_caps const * existing, rig_ptr_t context)
                        {
                          static_cast<std::vector<rig_model_t> *> (context)
                            ->push_back (existing->rig_model % 65535);
                          return 1;
                        }, &occupied_buckets);
      // Empty buckets avoid Hamlib 4.7.2's fatal collisions and remain valid with newer registries.
      for (int index = MAX_MODELS_PER_BACKEND - 1; index > 0; --index)
        {
          auto const candidate = RIG_MAKE_MODEL (RIG_DUMMY, index);
          if (std::find (occupied_buckets.begin (), occupied_buckets.end (), candidate % 65535)
              == occupied_buckets.end ())
            {
              model = candidate;
              break;
            }
        }
      if (!model) return;
      original = *dummy->caps;
      caps = original;
      caps.rig_model = model;
      caps.model_name = "WSJT-X split-mode test";
      // The constructor accepts network rigs; Dummy initializes an in-memory port.
      caps.port_type = RIG_PORT_NETWORK;
      caps.rig_init = [] (RIG * rig)
        {
          auto& self = *active;
          auto rc = self.original.rig_init (rig);
          if (RIG_OK != rc) return rc;
          self.rig = rig;
          HAMLIB_STATE (rig)->vfo_list = self.vfos;
          rc = rig_set_conf (rig, rig_token_lookup (rig, "rig_pathname"), "");
          if (RIG_OK != rc) return rc;
          rc = rig_set_conf (rig, rig_token_lookup (rig, "poll_interval"), "0");
          if (RIG_OK != rc) return rc;
          return self.original.set_vfo (rig, self.rx_vfo);
        };
      caps.set_mode = [] (RIG * rig, vfo_t vfo, rmode_t mode, pbwidth_t width)
        {
          active->mode_targets.push_back (vfo);
          if (active->reject_tx_mode && vfo == active->tx_vfo) return -RIG_EIO;
          if (active->split_mode_hits_rx && vfo == active->tx_vfo)
            active->original.set_mode (rig, active->rx_vfo, mode, width);
          return active->original.set_mode (rig, vfo, mode, width);
        };
      // As Hamlib's FT-991 backend does: the split Tx mode lands on the Rx VFO too.
      caps.set_split_mode = [] (RIG * rig, vfo_t vfo, rmode_t mode, pbwidth_t width)
        {
          auto rc = active->original.set_split_mode (rig, vfo, mode, width);
          if (RIG_OK == rc && active->split_mode_hits_rx)
            rc = active->original.set_mode (rig, active->rx_vfo, mode, width);
          return rc;
        };
      caps.get_split_mode = [] (RIG * rig, vfo_t vfo, rmode_t * mode, pbwidth_t * width)
        {
          ++active->split_mode_queries;
          return active->original.get_split_mode (rig, vfo, mode, width);
        };
      if (!original.get_split_mode) caps.get_split_mode = nullptr;
      caps.get_mode = [] (RIG * rig, vfo_t vfo, rmode_t * mode, pbwidth_t * width)
        {
          active->mode_queries.push_back (vfo);
          return active->original.get_mode (rig, vfo, mode, width);
        };
      caps.set_freq = [] (RIG * rig, vfo_t vfo, freq_t frequency)
        {
          active->frequency_targets.push_back (vfo);
          if (active->quantum > 1)
            frequency = std::floor ((frequency + (active->rounded ? active->quantum / 2. : 0.))
                                    / active->quantum) * active->quantum;
          return active->original.set_freq (rig, vfo, frequency);
        };
      caps.get_freq = [] (RIG * rig, vfo_t vfo, freq_t * frequency)
        {
          std::this_thread::sleep_for (active->frequency_query_delay);
          return active->original.get_freq (rig, vfo, frequency);
        };
      caps.get_vfo = [] (RIG * rig, vfo_t * vfo)
        {
          ++active->vfo_queries;
          return active->original.get_vfo (rig, vfo);
        };
      caps.get_split_vfo = [] (RIG * rig, vfo_t vfo, split_t * split, vfo_t * tx_vfo)
        {
          if (active->split_transaction_action) active->split_transaction_action ();
          return active->original.get_split_vfo (rig, vfo, split, tx_vfo);
        };
      caps.set_split_vfo = [] (RIG * rig, vfo_t vfo, split_t split, vfo_t tx_vfo)
        {
          if (active->split_transaction_action) active->split_transaction_action ();
          return active->original.set_split_vfo (rig, vfo, split, tx_vfo);
        };
      if (single_vfo_addressing) caps.get_vfo = nullptr;
      caps.set_ptt = [] (RIG * rig, vfo_t vfo, ptt_t ptt)
        {
          if (RIG_PTT_OFF != ptt)
            {
              pbwidth_t width;
              active->mode_at_ptt_result = active->original.get_mode (rig, active->tx_vfo,
                                                                     &active->mode_at_ptt, &width);
              ++active->ptt_on_count;
            }
          return active->original.set_ptt (rig, vfo, ptt);
        };
      registered = RIG_OK == rig_register (&caps);
    }

    ~RigFixture ()
    {
      // Hamlib workers must finish before their capabilities and callback context die.
      if (transceiver) transceiver->stop ();
      transceiver.reset ();
      if (registered) rig_unregister (model);
      active = nullptr;
    }

    HamlibTransceiver& start (bool read_meters = false, bool wrap_ptt = false)
    {
      TransceiverFactory::ParameterPack parameters {};
      parameters.ptt_type = TransceiverFactory::PTT_method_CAT;
      parameters.split_mode = TransceiverFactory::split_mode_rig;
      if (read_meters) parameters.poll_interval |= do__pwr;
      auto backend = std::make_unique<HamlibTransceiver> (&logger, model, parameters);
      auto& hamlib = *backend;
      if (wrap_ptt)
        transceiver = std::make_unique<TxInhibitTransceiver> (&logger, std::move (backend));
      else
        transceiver = std::move (backend);
      QObject::connect (transceiver.get (), &Transceiver::failure,
                        [&] (QString const& message) { failure = message; });
      QObject::connect (transceiver.get (), &Transceiver::update,
                        [&] (Transceiver::TransceiverState const& value, unsigned) { state = value; });
      QObject::connect (transceiver.get (), &Transceiver::resolution,
                        [&] (int value) { negotiated_resolution = value; });
      transceiver->start (1);
      return hamlib;
    }

    void establish_split ()
    {
      state.online (true);
      state.frequency (14074000);
      state.mode (Transceiver::USB);
      transceiver->set (state, 2);
      state.tx_frequency (14075000);
      state.split (true);
      transceiver->set (state, 3);
      mode_targets.clear ();
      vfo_queries = 0;
    }

    rmode_t mode_of (vfo_t vfo)
    {
      rmode_t mode = RIG_MODE_NONE;
      pbwidth_t width;
      original.get_mode (rig, vfo, &mode, &width);
      return mode;
    }

    void uncache ()
    {
#if HAVE_HAMLIB_CACHING
      rig_set_cache_timeout_ms (rig, HAMLIB_CACHE_ALL, 0);
#elif HAVE_HAMLIB_OLD_CACHING
      rig_set_cache_timeout_ms (rig, CACHE_ALL, 0);
#endif
    }

    bool poll ()
    {
      return QMetaObject::invokeMethod (transceiver.get (), "handle_timeout", Qt::DirectConnection);
    }

    static RigFixture * active;
    rig_model_t model = 0;
    vfo_t rx_vfo;
    vfo_t tx_vfo;
    vfo_t vfos;
    int quantum;
    bool rounded;
    int negotiated_resolution = 0;
    bool reject_tx_mode = false;
    bool split_mode_hits_rx = false;
    bool registered = false;
    RIG * rig = nullptr;
    rig_caps original {};
    rig_caps caps {};
    Transceiver::logger_type logger;
    std::unique_ptr<Transceiver> transceiver;
    Transceiver::TransceiverState state;
    QString failure;
    std::vector<vfo_t> mode_targets;
    std::vector<vfo_t> mode_queries;
    std::vector<vfo_t> frequency_targets;
    std::vector<setting_t> level_queries;
    int wattmeter_result = RIG_OK;
    int vfo_queries = 0;
    int split_mode_queries = 0;
    int ptt_on_count = 0;
    int mode_at_ptt_result = -RIG_EIO;
    rmode_t mode_at_ptt = RIG_MODE_NONE;
    std::function<void ()> split_transaction_action;
    std::chrono::milliseconds frequency_query_delay {0};
  };

  RigFixture * RigFixture::active = nullptr;
}

class TestHamlibTransceiver : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir directory_;
  QString previous_directory_;

  Q_SLOT void initTestCase ()
  {
    QVERIFY (directory_.isValid ());
    previous_directory_ = QDir::currentPath ();
    QVERIFY (QDir::setCurrent (directory_.path ()));
    QStandardPaths::setTestModeEnabled (true);
    QCoreApplication::setOrganizationName ("WSJT-X tests");
    QCoreApplication::setApplicationName (QDir {directory_.path ()}.dirName ());
    rig_set_debug (RIG_DEBUG_NONE);
  }

  Q_SLOT void cleanupTestCase ()
  {
    QVERIFY (QDir::setCurrent (previous_directory_));
  }

  Q_SLOT void catTransactionExcludesAudioControl_data ()
  {
    QTest::addColumn<bool> ("poll");
    QTest::newRow ("poll") << true;
    QTest::newRow ("split-change") << false;
  }

  Q_SLOT void catTransactionExcludesAudioControl ()
  {
    QFETCH (bool, poll);
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.establish_split ();
    rig_set_cache_timeout_ms (fixture.rig, HAMLIB_CACHE_ALL, 0);
    std::promise<void> cat_entered;
    auto started = cat_entered.get_future ();
    std::promise<void> audio_entered;
    auto acquired = audio_entered.get_future ();
    std::promise<void> cat_left;
    auto finished = cat_left.get_future ();
    bool queried = false;
    bool overlap = false;
    fixture.split_transaction_action = [&]
      {
        if (queried) return;
        queried = true;
        cat_entered.set_value ();
        overlap = acquired.wait_for (std::chrono::milliseconds {500}) == std::future_status::ready;
        cat_left.set_value ();
      };
    std::thread audio_control {[&]
      {
        if (started.wait_for (std::chrono::seconds {2}) != std::future_status::ready) return;
        rig_lock (fixture.rig, 1);
        audio_entered.set_value ();
        finished.wait_for (std::chrono::seconds {2});
        rig_lock (fixture.rig, 0);
      }};
    bool polled = true;
    if (poll) polled = fixture.poll ();
    else
      {
        fixture.state.tx_frequency (0);
        fixture.state.split (false);
        fixture.transceiver->set (fixture.state, 4);
      }
    audio_control.join ();
    fixture.split_transaction_action = {};
    QVERIFY (polled);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (queried);
    QVERIFY2 (!overlap, "Audio control acquired the CAT lock before the CAT transaction finished");
  }

  Q_SLOT void pollAllowsStreamControlBetweenTransactions ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.establish_split ();
    rig_set_cache_timeout_ms (fixture.rig, HAMLIB_CACHE_ALL, 0);
    fixture.frequency_query_delay = std::chrono::milliseconds {300};
    std::promise<void> entered;
    auto ready = entered.get_future ();
    std::promise<std::chrono::steady_clock::duration> admitted;
    auto elapsed = admitted.get_future ();
    bool queried = false;
    fixture.split_transaction_action = [&]
      {
        if (queried) return;
        queried = true;
        entered.set_value ();
        std::this_thread::sleep_for (std::chrono::milliseconds {50});
      };
    std::thread stream_control {[&]
      {
        if (ready.wait_for (std::chrono::seconds {2}) != std::future_status::ready)
          {
            admitted.set_value (std::chrono::seconds {2});
            return;
          }
        auto const started = std::chrono::steady_clock::now ();
        rig_lock (fixture.rig, 1);
        admitted.set_value (std::chrono::steady_clock::now () - started);
        rig_lock (fixture.rig, 0);
      }};
    auto const polled = fixture.poll ();
    stream_control.join ();
    fixture.split_transaction_action = {};
    fixture.frequency_query_delay = std::chrono::milliseconds {0};
    QVERIFY (polled);
    QVERIFY (queried);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    auto const blocked = std::chrono::duration_cast<std::chrono::milliseconds> (elapsed.get ()).count ();
    QVERIFY2 (blocked < 500, qPrintable (QString {"Stream control waited %1 ms for the polling cycle"}.arg (blocked)));
  }

  Q_SLOT void transmitMetersOnFirstSettledPoll_data ()
  {
    QTest::addColumn<bool> ("wattmeter");
    QTest::addColumn<bool> ("read_meters");
    QTest::newRow ("power-setting-only") << false << true;
    QTest::newRow ("wattmeter") << true << true;
    QTest::newRow ("meters-disabled") << true << false;
  }

  Q_SLOT void transmitMetersOnFirstSettledPoll ()
  {
    QFETCH (bool, wattmeter);
    QFETCH (bool, read_meters);
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.caps.has_get_level = RIG_LEVEL_RFPOWER | RIG_LEVEL_SWR
      | (wattmeter ? RIG_LEVEL_RFPOWER_METER_WATTS : 0);
    fixture.caps.get_level = [] (RIG * rig, vfo_t vfo, setting_t level, value_t * value) -> int
      {
        auto& self = *RigFixture::active;
        self.level_queries.push_back (level);
        if (level == RIG_LEVEL_RFPOWER)
          {
            value->f = 0.75f;
            return RIG_OK;
          }
        if (level == RIG_LEVEL_RFPOWER_METER_WATTS)
          {
            value->f = 12.5f;
            return self.wattmeter_result;
          }
        if (level == RIG_LEVEL_SWR)
          {
            value->f = 3.25f;
            return RIG_OK;
          }
        return self.original.get_level (rig, vfo, level, value);
      };
    fixture.start (read_meters);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.establish_split ();
    for (int i = 0; i < 3; ++i) QVERIFY (fixture.poll ());
    auto command = fixture.state;
    command.ptt (true);
    fixture.transceiver->set (command, 4);
    QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.state.ptt ());
    QCOMPARE (fixture.state.power (), wattmeter && read_meters ? 12500u : 0u);
    QCOMPARE (fixture.state.swr (), read_meters ? 325u : 0u);
    QVERIFY (std::find (fixture.level_queries.begin (), fixture.level_queries.end (), RIG_LEVEL_RFPOWER)
             == fixture.level_queries.end ());
    QCOMPARE (std::find (fixture.level_queries.begin (), fixture.level_queries.end (), RIG_LEVEL_RFPOWER_METER_WATTS)
              != fixture.level_queries.end (), wattmeter && read_meters);

    fixture.wattmeter_result = -RIG_EIO;
    QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.state.power (), 0u);
    QCOMPARE (fixture.state.swr (), read_meters ? 325u : 0u);
    QVERIFY (std::find (fixture.level_queries.begin (), fixture.level_queries.end (), RIG_LEVEL_RFPOWER)
             == fixture.level_queries.end ());

    command.ptt (false);
    fixture.transceiver->set (command, 5);
    QVERIFY (fixture.poll ());
    QCOMPARE (fixture.state.power (), 0u);
    QCOMPARE (fixture.state.swr (), 0u);
  }

  Q_SLOT void waitForUnsettledSplitFrequency ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& backend = fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.establish_split ();
    for (int i = 0; i < 3; ++i) QVERIFY (fixture.poll ());
    auto const expected = fixture.state.tx_frequency ();
    QCOMPARE (expected, Radio::Frequency {14075000});

    auto command = fixture.state;
    command.ptt (true);
    fixture.transceiver->set (command, 4);
    auto const observed = expected + 1000;
    QCOMPARE (rig_set_freq (fixture.rig, fixture.tx_vfo, observed), RIG_OK);
    for (int i = 0; i < 2; ++i)
      {
        QVERIFY (fixture.poll ());
        QCOMPARE (backend.state ().tx_frequency (), observed);
        QCOMPARE (fixture.state.tx_frequency (), expected);
      }
    QVERIFY (fixture.poll ());
    QCOMPARE (fixture.state.tx_frequency (), observed);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
  }

  Q_SLOT void quantizedReadbackUsesNegotiatedResolution_data ()
  {
    QTest::addColumn<int> ("quantum");
    QTest::addColumn<bool> ("rounded");
    QTest::addColumn<int> ("code");
    QTest::newRow ("resolution0") << 1 << false << 0;
    for (auto quantum : {10, 20, 100})
      for (auto rounded : {false, true})
        {
          auto const code = (quantum == 10 ? 1 : quantum == 20 ? 2 : 3) * (rounded ? 1 : -1);
          QTest::newRow (qPrintable (QString {"resolution%1"}.arg (code))) << quantum << rounded << code;
        }
  }

  Q_SLOT void quantizedReadbackUsesNegotiatedResolution ()
  {
    QFETCH (int, quantum);
    QFETCH (bool, rounded);
    QFETCH (int, code);
    RigFixture fixture {RIG_VFO_A, false, false, quantum, rounded};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.negotiated_resolution, code);
    fixture.establish_split ();
#if HAVE_HAMLIB_CACHING
    QCOMPARE (rig_set_cache_timeout_ms (fixture.rig, HAMLIB_CACHE_ALL, 0), RIG_OK);
#elif HAVE_HAMLIB_OLD_CACHING
    QCOMPARE (rig_set_cache_timeout_ms (fixture.rig, CACHE_ALL, 0), RIG_OK);
#endif
    auto const target = Radio::Frequency {144200003};
    fixture.state.frequency (target);
    fixture.state.frequency_request ({1, 101, RigFrequency::Path::Rx, target});
    QSignalSpy results {fixture.transceiver.get (), &Transceiver::frequency_result};
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY (!results.isEmpty ());
    QCOMPARE (qvariant_cast<RigFrequency::Result> (results.last ().at (0)).outcome,
              RigFrequency::Outcome::Pending);
    auto const applied = quantum == 1 ? target : Radio::Frequency {144200000};
    for (int i = 0; i < 3; ++i)
      QVERIFY (QMetaObject::invokeMethod (fixture.transceiver.get (), "handle_timeout", Qt::DirectConnection));
    bool established = false;
    for (auto const& arguments : results)
      {
        auto const result = qvariant_cast<RigFrequency::Result> (arguments.at (0));
        if (result.request.id != 101) continue;
        QVERIFY (result.outcome != RigFrequency::Outcome::Failed);
        QCOMPARE (result.request.target, target);
        if (result.outcome == RigFrequency::Outcome::Established)
          {
            QCOMPARE (result.basis, RigFrequency::Basis::Readback);
            QCOMPARE (result.applied, applied);
            established = true;
          }
      }
    QVERIFY (established);
    QCOMPARE (fixture.state.frequency (), applied);
  }

  Q_SLOT void splitModeIsEstablishedBeforePtt_data ()
  {
    QTest::addColumn<int> ("receive_vfo");
    QTest::addColumn<bool> ("main_sub");
    QTest::newRow ("A-receives-B-transmits") << int {RIG_VFO_A} << false;
    QTest::newRow ("B-receives-A-transmits") << int {RIG_VFO_B} << false;
    QTest::newRow ("MAIN-receives-SUB-transmits") << int {RIG_VFO_MAIN} << true;
  }

  Q_SLOT void firstSplitRequestTargetsOtherVfo_data ()
  {
    splitModeIsEstablishedBeforePtt_data ();
  }

  Q_SLOT void firstSplitRequestTargetsOtherVfo ()
  {
    QFETCH (int, receive_vfo);
    QFETCH (bool, main_sub);
    RigFixture fixture {vfo_t (receive_vfo), main_sub};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (!fixture.state.split ());

    freq_t rx_before;
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &rx_before), RIG_OK);
    rmode_t rx_mode;
    pbwidth_t width;
    QCOMPARE (fixture.original.get_mode (fixture.rig, fixture.rx_vfo, &rx_mode, &width), RIG_OK);
    auto const target = Radio::Frequency {14075500};
    fixture.state.tx_frequency (target);
    fixture.state.frequency_request ({1, 1, RigFrequency::Path::Tx, target});
    fixture.state.tx_mode (Transceiver::DIG_U);
    fixture.state.split (true);
    fixture.transceiver->set (fixture.state, 2);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    split_t split;
    vfo_t transmitter;
    QCOMPARE (fixture.original.get_split_vfo (fixture.rig, fixture.rx_vfo, &split, &transmitter), RIG_OK);
    QCOMPARE (split, RIG_SPLIT_ON);
    QCOMPARE (transmitter, fixture.tx_vfo);
    freq_t actual;
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.tx_vfo, &actual), RIG_OK);
    QCOMPARE (actual, freq_t (target));
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &actual), RIG_OK);
    QCOMPARE (actual, rx_before);
    rmode_t mode;
    QCOMPARE (fixture.original.get_mode (fixture.rig, fixture.tx_vfo, &mode, &width), RIG_OK);
    QCOMPARE (mode, rmode_t {RIG_MODE_PKTUSB});
    QCOMPARE (fixture.original.get_mode (fixture.rig, fixture.rx_vfo, &mode, &width), RIG_OK);
    QCOMPARE (mode, rx_mode);
  }

  Q_SLOT void splitModeIsEstablishedBeforePtt ()
  {
    QFETCH (int, receive_vfo);
    QFETCH (bool, main_sub);
    RigFixture fixture {vfo_t (receive_vfo), main_sub};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.state.split ());

    fixture.state.mode (Transceiver::DIG_U);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);
    QCOMPARE (fixture.mode_at_ptt_result, RIG_OK);
    QCOMPARE (fixture.mode_at_ptt, rmode_t {RIG_MODE_PKTUSB});
    QVERIFY (std::find (fixture.mode_targets.begin (), fixture.mode_targets.end (), fixture.tx_vfo)
             != fixture.mode_targets.end ());
  }

  Q_SLOT void receiveVfoChangeRefreshesRolesBeforePtt ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (rig_set_vfo (fixture.rig, RIG_VFO_B), RIG_OK);
    QCOMPARE (rig_set_split_vfo (fixture.rig, RIG_VFO_B, RIG_SPLIT_ON, RIG_VFO_A), RIG_OK);
    fixture.tx_vfo = RIG_VFO_A;

    fixture.state.mode (Transceiver::DIG_U);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);
    QCOMPARE (fixture.mode_at_ptt_result, RIG_OK);
    QCOMPARE (fixture.mode_at_ptt, rmode_t {RIG_MODE_PKTUSB});
  }

  Q_SLOT void splitTransmitKeepsEstablishedRoles ()
  {
    RigFixture fixture {RIG_VFO_B};
    QVERIFY (fixture.registered);
    fixture.start ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    // Radios may report the active transmit VFO while keyed.
    QCOMPARE (rig_set_vfo (fixture.rig, RIG_VFO_A), RIG_OK);
#if HAVE_HAMLIB_CACHING
    QCOMPARE (rig_set_cache_timeout_ms (fixture.rig, HAMLIB_CACHE_ALL, 0), RIG_OK);
#elif HAVE_HAMLIB_OLD_CACHING
    QCOMPARE (rig_set_cache_timeout_ms (fixture.rig, CACHE_ALL, 0), RIG_OK);
#endif
    fixture.vfo_queries = 0;
    fixture.mode_queries.clear ();

    fixture.state.frequency (fixture.state.frequency () + 10);
    fixture.state.mode (Transceiver::DIG_U);
    fixture.transceiver->set (fixture.state, 5);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.vfo_queries, 0);
    QVERIFY (!fixture.mode_queries.empty ());
    QVERIFY (std::find (fixture.mode_queries.begin (), fixture.mode_queries.end (), RIG_VFO_B)
             == fixture.mode_queries.end ());
  }

  Q_SLOT void singleVfoRigIgnoresReceiveChangesDuringSplitTransmit ()
  {
    RigFixture fixture {RIG_VFO_A, false, true};
    QVERIFY (fixture.registered);
    fixture.start ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);
    fixture.vfo_queries = 0;
    fixture.mode_queries.clear ();
    fixture.mode_targets.clear ();
    fixture.frequency_targets.clear ();

    fixture.state.frequency (fixture.state.frequency () + 10);
    fixture.state.mode (Transceiver::DIG_U);
    fixture.transceiver->set (fixture.state, 5);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.vfo_queries, 0);
    QVERIFY (fixture.mode_queries.empty ());
    QVERIFY (fixture.mode_targets.empty ());
    QVERIFY (fixture.frequency_targets.empty ());
  }

  Q_SLOT void transmitModeCorrectionRemainsBestEffort ()
  {
    RigFixture fixture {RIG_VFO_B};
    QVERIFY (fixture.registered);
    fixture.start ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.reject_tx_mode = true;

    fixture.state.mode (Transceiver::DIG_U);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (std::find (fixture.mode_targets.begin (), fixture.mode_targets.end (), fixture.tx_vfo)
             != fixture.mode_targets.end ());
    QCOMPARE (fixture.ptt_on_count, 1);
    QCOMPARE (fixture.mode_at_ptt_result, RIG_OK);
    QCOMPARE (fixture.mode_at_ptt, rmode_t {RIG_MODE_USB});
  }

  Q_SLOT void optionalAndCompatibleModesArePreserved_data ()
  {
    QTest::addColumn<rmode_t> ("backend_mode");
    QTest::addColumn<Transceiver::MODE> ("requested_mode");
    QTest::newRow ("mode-None") << rmode_t {RIG_MODE_USB} << Transceiver::UNK;
    QTest::newRow ("DATA1") << rmode_t {RIG_MODE_USBD1} << Transceiver::DIG_U;
    QTest::newRow ("DATA2") << rmode_t {RIG_MODE_USBD2} << Transceiver::DIG_U;
    QTest::newRow ("DATA3") << rmode_t {RIG_MODE_USBD3} << Transceiver::DIG_U;
  }

  Q_SLOT void receiveModeObservationAddsNoQueriesOrCorrectiveWrites ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
#if HAVE_HAMLIB_CACHING
    QCOMPARE (rig_set_cache_timeout_ms (fixture.rig, HAMLIB_CACHE_ALL, 0), RIG_OK);
#elif HAVE_HAMLIB_OLD_CACHING
    QCOMPARE (rig_set_cache_timeout_ms (fixture.rig, CACHE_ALL, 0), RIG_OK);
#endif
    QCOMPARE (fixture.original.set_mode (fixture.rig, fixture.rx_vfo,
                                         RIG_MODE_CW, RIG_PASSBAND_NORMAL), RIG_OK);
    fixture.mode_queries.clear ();
    fixture.mode_targets.clear ();
    fixture.vfo_queries = 0;
    QSignalSpy statuses {fixture.transceiver.get (), &Transceiver::mode_status};
    for (int poll = 0; poll != 3; ++poll)
      QVERIFY (QMetaObject::invokeMethod (fixture.transceiver.get (), "handle_timeout",
                                          Qt::DirectConnection));
    QCOMPARE (fixture.mode_queries.size (), std::size_t {3});
    QCOMPARE (fixture.vfo_queries, 3);
    QVERIFY (fixture.mode_targets.empty ());
    QCOMPARE (statuses.size (), 1);
    auto const observed = qvariant_cast<Transceiver::ModeStatus> (statuses.first ().at (0));
    QCOMPARE (observed.kind, Transceiver::ModeStatusKind::Observed);
    QCOMPARE (observed.mode, Transceiver::CW);

    auto correction = fixture.state;
    correction.frequency (correction.frequency () + 1);
    correction.mode (Transceiver::UNK);
    fixture.transceiver->set (correction, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.mode_targets.empty ());
    QCOMPARE (fixture.mode_queries.size (), std::size_t {3});
    rmode_t mode;
    pbwidth_t width;
    QCOMPARE (fixture.original.get_mode (fixture.rig, fixture.rx_vfo, &mode, &width), RIG_OK);
    QCOMPARE (mode, rmode_t {RIG_MODE_CW});
  }

  Q_SLOT void pttPreparesTransmitModeAfterModePreservingCorrection_data ()
  {
    QTest::addColumn<bool> ("wrap_ptt");
    QTest::newRow ("direct") << false;
    QTest::newRow ("RTS-DTR-wrapper") << true;
  }

  Q_SLOT void pttPreparesTransmitModeAfterModePreservingCorrection ()
  {
    QFETCH (bool, wrap_ptt);
    RadioModePolicy policy;
    policy.configure (Transceiver::DIG_U);
    std::optional<bool> ready_at_first_ptt_update;
    RigFixture fixture {RIG_VFO_B};
    QVERIFY (fixture.registered);
    auto& backend = fixture.start (false, wrap_ptt);
    connect (fixture.transceiver.get (), &Transceiver::mode_status,
             [&] (Transceiver::ModeStatus status, unsigned sequence) {policy.observe (status, sequence);});
    connect (fixture.transceiver.get (), &Transceiver::update,
             [&] (Transceiver::TransceiverState const& state, unsigned) {
               if (state.ptt () && !ready_at_first_ptt_update.has_value ())
                 ready_at_first_ptt_update = policy.ready ();
             });
    fixture.state.frequency (14074000);
    fixture.state.mode (Transceiver::DIG_U);
    fixture.transceiver->set (fixture.state, 2);
    QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
    for (int poll = 0; poll != 3 && !policy.ready (); ++poll)
      QVERIFY (QMetaObject::invokeMethod (&backend, "handle_timeout", Qt::DirectConnection));
    QVERIFY (policy.ready ());
    fixture.state.tx_frequency (14075000);
    fixture.state.mode (Transceiver::UNK);
    fixture.transceiver->set (fixture.state, 3);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (rig_set_mode (fixture.rig, fixture.rx_vfo, RIG_MODE_USBD2, 1800), RIG_OK);
    QCOMPARE (rig_set_mode (fixture.rig, fixture.tx_vfo, RIG_MODE_CW, 500), RIG_OK);
    fixture.mode_targets.clear ();
    QSignalSpy statuses {fixture.transceiver.get (), &Transceiver::mode_status};
    fixture.state.mode (Transceiver::DIG_U);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);
    QVERIFY (fixture.state.ptt ());
    QVERIFY (ready_at_first_ptt_update.has_value ());
    QVERIFY (*ready_at_first_ptt_update);
    QCOMPARE (fixture.mode_at_ptt_result, RIG_OK);
    QCOMPARE (fixture.mode_at_ptt, rmode_t {RIG_MODE_PKTUSB});
    rmode_t receive_mode;
    pbwidth_t width;
    QCOMPARE (fixture.original.get_mode (fixture.rig, fixture.rx_vfo, &receive_mode, &width), RIG_OK);
    QCOMPARE (receive_mode, rmode_t {RIG_MODE_USBD2});
    QCOMPARE (width, pbwidth_t {1800});
    for (auto const& arguments : statuses)
      QVERIFY (qvariant_cast<Transceiver::ModeStatus> (arguments.at (0)).kind
               != Transceiver::ModeStatusKind::Preparing);
  }

  // CW receives in the rig's CW mode on the Rx VFO and transmits in a data
  // mode on the Tx VFO. The readback comes from the Rx VFO, so readiness is
  // judged against CW; once both VFOs are right a repeated command writes
  // nothing; a command after a hand change puts CW back; and leaving CW puts
  // the data mode back on both.
  Q_SLOT void cwReceiveWithDataTransmit ()
  {
    RadioModePolicy policy;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.uncache ();
    connect (fixture.transceiver.get (), &Transceiver::mode_status,
             [&] (Transceiver::ModeStatus status, unsigned sequence) {policy.observe (status, sequence);});
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    // As Configuration does with every mode command.
    auto send = [&] (Transceiver::TransceiverState const& command, unsigned sequence)
      {
        policy.configure (command.rx_mode ());
        policy.prepare (sequence);
        fixture.transceiver->set (command, sequence);
      };

    auto command = fixture.state;
    command.frequency (command.frequency () + 10);
    command.mode (Transceiver::DIG_U);
    command.rx_mode (Transceiver::CW);
    send (command, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QTRY_VERIFY_WITH_TIMEOUT (policy.ready (), 10000);
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_CW});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});

    fixture.mode_targets.clear ();
    QVERIFY (fixture.poll ());
    send (command, 5);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.mode_targets.empty ());
    QTRY_VERIFY_WITH_TIMEOUT (policy.ready (), 10000);

    QCOMPARE (fixture.original.set_mode (fixture.rig, fixture.rx_vfo,
                                         RIG_MODE_PKTUSB, RIG_PASSBAND_NOCHANGE), RIG_OK);
    QVERIFY (fixture.poll ());
    // Reported once the earlier command has settled.
    QTRY_VERIFY_WITH_TIMEOUT (policy.yielded (), 10000);
    send (command, 6);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_CW});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});
    QTRY_VERIFY_WITH_TIMEOUT (policy.ready (), 10000);

    command.rx_mode (Transceiver::UNK);
    policy.configure (Transceiver::DIG_U);
    policy.prepare (7);
    fixture.transceiver->set (command, 7);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_PKTUSB});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});
    QTRY_VERIFY_WITH_TIMEOUT (policy.ready (), 10000);
  }

  // A frequency request that carries CW receive runs do_mode (); the Tx
  // VFO's mode it sent must count as requested, or every later frequency
  // request runs it again (seen here as a split-mode read).
  Q_SLOT void frequencyRequestWithCwReceiveSendsTheModeOnce ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    QVERIFY (fixture.original.get_split_mode);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.uncache ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    auto command = fixture.state;
    command.mode (Transceiver::DIG_U);
    command.rx_mode (Transceiver::CW);
    auto request = [&] (unsigned id, unsigned sequence)
      {
        command.frequency (command.frequency () + 10);
        command.frequency_request ({id, id, RigFrequency::Path::Rx, command.frequency ()});
        fixture.transceiver->set (command, sequence);
        QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
        for (int poll = 0; poll != 3; ++poll) QVERIFY (fixture.poll ());
      };
    request (1, 4);
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_CW});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});

    fixture.split_mode_queries = 0;
    request (2, 5);
    request (3, 6);
    QCOMPARE (fixture.split_mode_queries, 0);
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_CW});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});
  }

  // A command identical to one still settling, with no poll before the
  // settle timer fires, must be answered by the readback already taken
  // rather than reported as unavailable.
  Q_SLOT void identicalCommandWhileSettlingKeepsTheReadback ()
  {
    RadioModePolicy policy;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.uncache ();
    connect (fixture.transceiver.get (), &Transceiver::mode_status,
             [&] (Transceiver::ModeStatus status, unsigned sequence) {policy.observe (status, sequence);});
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    // Polls run only when the test calls them; the settle timer still runs.
    for (auto * timer : fixture.transceiver->findChildren<QTimer *> ())
      if (!timer->isSingleShot ()) timer->stop ();
    auto send = [&] (Transceiver::TransceiverState const& command, unsigned sequence)
      {
        policy.configure (command.rx_mode ());
        policy.prepare (sequence);
        fixture.transceiver->set (command, sequence);
      };

    auto command = fixture.state;
    command.frequency (command.frequency () + 10);
    command.mode (Transceiver::DIG_U);
    command.rx_mode (Transceiver::CW);
    send (command, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    for (int poll = 0; poll != 5 && !policy.ready (); ++poll) QVERIFY (fixture.poll ());
    QVERIFY (policy.ready ());

    send (command, 5);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QTest::qWait (2000);
    QVERIFY (!policy.yielded ());
    QVERIFY (policy.ready ());
  }

  // Some backends write the split Tx mode through the Rx VFO (Hamlib's
  // FT-991, rigctld without --vfo). With CW on the Rx VFO that write must
  // not leave it in the data mode, at a mode change or a Tx dial move.
  Q_SLOT void splitModeWriteDoesNotTakeTheRxVfo ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.uncache ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.split_mode_hits_rx = true;

    auto command = fixture.state;
    command.frequency (command.frequency () + 10);
    command.mode (Transceiver::DIG_U);
    command.rx_mode (Transceiver::CW);
    fixture.transceiver->set (command, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_CW});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});

    command.tx_frequency (command.tx_frequency () + 10);
    fixture.transceiver->set (command, 5);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.mode_of (fixture.rx_vfo), rmode_t {RIG_MODE_CW});
    QCOMPARE (fixture.mode_of (fixture.tx_vfo), rmode_t {RIG_MODE_PKTUSB});
  }

  Q_SLOT void optionalAndCompatibleModesArePreserved ()
  {
    QFETCH (rmode_t, backend_mode);
    QFETCH (Transceiver::MODE, requested_mode);
    RigFixture fixture {RIG_VFO_B};
    QVERIFY (fixture.registered);
    fixture.start ();
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (rig_set_mode (fixture.rig, fixture.rx_vfo, backend_mode, 1800), RIG_OK);
    QCOMPARE (rig_set_mode (fixture.rig, fixture.tx_vfo, backend_mode, 1800), RIG_OK);
    fixture.mode_targets.clear ();

    fixture.state.frequency (fixture.state.frequency () + 10);
    fixture.state.mode (requested_mode);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);
    QCOMPARE (fixture.mode_at_ptt_result, RIG_OK);
    QCOMPARE (fixture.mode_at_ptt, backend_mode);
    QVERIFY (fixture.mode_targets.empty ());
    rmode_t mode;
    pbwidth_t width;
    QCOMPARE (fixture.original.get_mode (fixture.rig, fixture.tx_vfo, &mode, &width), RIG_OK);
    QCOMPARE (width, pbwidth_t {1800});
  }
};

QTEST_GUILESS_MAIN (TestHamlibTransceiver)
#include "test_hamlib_transceiver.moc"
