#include "wsjtx_config.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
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
#include <QScopeGuard>
#include <QThread>
#include <QtTest>

#include "RadioModePolicy.hpp"
#include "Transceiver/EmulateSplitTransceiver.hpp"
#include "Audio/IqStreamRate.hpp"
#include "Transceiver/HamlibIqReceiver.hpp"
#include "Transceiver/HamlibTransceiver.hpp"
#include "Transceiver/TxInhibitTransceiver.hpp"
#include "widgets/itoneAndicw.h"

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
          if (active->frequency_result != RIG_OK && frequency > active->refused_above)
            return active->frequency_result;
          return active->original.set_freq (rig, vfo, frequency);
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
          if (active->ptt_error_evicted)
            {
              // The way the backend reports it: the radio's text is logged, and
              // more logging then pushes it out of rigerror ()'s short history.
              rig_debug (RIG_DEBUG_ERR, "%s\n", active->ptt_error_evicted);
              for (int i = 0; i < 30; ++i) add2debugmsgsave ("unrelated log line\n");
              return -RIG_EPROTO;
            }
          if (active->ptt_error)
            {
              // Put the text in Hamlib's message history directly: rig_debug called
              // from C++ records nothing in some Hamlib versions.
              rig_debug_clear ();
              add2debugmsgsave ((QByteArray {active->ptt_error} + "\n").constData ());
              if (active->log_unrelated_line)
                rig_debug (RIG_DEBUG_ERR, "%s\n", "slice set failed");
              return active->ptt_error_code;
            }
          if (RIG_PTT_OFF != ptt)
            {
              pbwidth_t width;
              active->mode_at_ptt_result = active->original.get_mode (rig, active->tx_vfo,
                                                                     &active->mode_at_ptt, &width);
              ++active->ptt_on_count;
            }
          else
            {
              ++active->ptt_off_count;
            }
          return active->original.set_ptt (rig, vfo, ptt);
        };
      caps.vfo_ops = vfo_op_t (caps.vfo_ops | RIG_OP_TUNE);
      caps.vfo_op = [] (RIG * rig, vfo_t vfo, vfo_op_t op)
        {
          if (RIG_OP_TUNE != op) return active->original.vfo_op (rig, vfo, op);
          ++active->tune_count;
          return active->tune_result;
        };
#if HAVE_HAMLIB_IQ_API
      if (stream_read) caps.stream_read = stream_read;
#endif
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

    // refusal_at_open: the radio IQ rig's refusal handling is on before the rig is opened;
    // managed_recovery: the rig is opened as it is with Hamlib audio, which turns PTT off after the open
    HamlibTransceiver& start (bool read_meters = false, bool wrap_ptt = false, bool emulate_split = false,
                              bool refusal_at_open = false, bool managed_recovery = false, bool radio_iq = false)
    {
      TransceiverFactory::ParameterPack parameters {};
      if (radio_iq) parameters.poll_interval |= iq__audio;
      parameters.ptt_type = TransceiverFactory::PTT_method_CAT;
      parameters.split_mode = TransceiverFactory::split_mode_rig;
      parameters.hamlib_audio_tx = managed_recovery;
      if (read_meters) parameters.poll_interval |= do__pwr;
      auto hamlib_backend = std::make_unique<HamlibTransceiver> (&logger, model, parameters);
      auto& hamlib = *hamlib_backend;
      if (refusal_at_open) hamlib.treat_interlock_as_refusal (true);
      std::unique_ptr<Transceiver> backend = std::move (hamlib_backend);
      if (emulate_split)
        backend = std::make_unique<EmulateSplitTransceiver> (&logger, std::move (backend));
      if (wrap_ptt)
        transceiver = std::make_unique<TxInhibitTransceiver> (&logger, std::move (backend));
      else
        transceiver = std::move (backend);
      QObject::connect (transceiver.get (), &Transceiver::failure,
                        [&] (QString const& message) { failure = message; });
      QObject::connect (transceiver.get (), &Transceiver::receiveStatus,
                        [&] (QString const& text) { notices_from_start << text; });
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
#if HAVE_HAMLIB_IQ_API
    static int (* stream_read) (RIG *, rig_stream_t *, void *, size_t, size_t *, int, rig_stream_read_info *);
#endif
    rig_model_t model = 0;
    vfo_t rx_vfo;
    vfo_t tx_vfo;
    vfo_t vfos;
    int quantum;
    int frequency_result {RIG_OK};   // for frequencies above refused_above
    freq_t refused_above {0.};
    bool rounded;
    int negotiated_resolution = 0;
    bool reject_tx_mode = false;
    bool split_mode_hits_rx = false;
    char const * ptt_error = nullptr;
    int ptt_error_code = -RIG_EPROTO;   // what the radio's refusal is reported as
    QStringList notices_from_start;
    char const * ptt_error_evicted = nullptr;
    bool log_unrelated_line = false;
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
    int ptt_off_count = 0;
    int tune_count = 0;
    int tune_result = RIG_OK;
    int mode_at_ptt_result = -RIG_EIO;
    rmode_t mode_at_ptt = RIG_MODE_NONE;
    std::function<void ()> split_transaction_action;
  };

  RigFixture * RigFixture::active = nullptr;

#if HAVE_HAMLIB_IQ_API
  int (* RigFixture::stream_read) (RIG *, rig_stream_t *, void *, size_t, size_t *, int, rig_stream_read_info *)
    = nullptr;

  // What the IQ stream gives next: a block of zeros, nothing, or an error.
  std::atomic<int> stream_result {RIG_OK};

  int scripted_stream_read (RIG *, rig_stream_t *, void * buffer, size_t size, size_t * got, int,
                            rig_stream_read_info *)
  {
    QThread::msleep (10);
    int const rc = stream_result;
    *got = RIG_OK == rc ? std::min (size, size_t {8000}) : 0;
    std::memset (buffer, 0, *got);
    return rc;
  }
#endif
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
#if HAVE_HAMLIB_CACHING
    rig_set_cache_timeout_ms (fixture.rig, HAMLIB_CACHE_ALL, 0);
#elif HAVE_HAMLIB_OLD_CACHING
    rig_set_cache_timeout_ms (fixture.rig, CACHE_ALL, 0);
#endif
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

#if HAVE_HAMLIB_STREAM_API
  Q_SLOT void k4NetworkReopenedOnBLeavesFrequenciesAloneUntilTuningA ()
  {
    RigFixture fixture {RIG_VFO_B};
    QVERIFY (fixture.registered);
    fixture.caps.macro_name = "RIG_MODEL_K4NET";
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.frequency_targets.empty ());
    fixture.state.online (true);
    fixture.state.frequency (14074000);
    fixture.transceiver->set (fixture.state, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (!fixture.frequency_targets.empty ());
    for (auto target : fixture.frequency_targets) QCOMPARE (target, RIG_VFO_A);
  }
#endif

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

  Q_SLOT void aRefusedFrequencyIsNotARigFailure_data ()
  {
    QTest::addColumn<int> ("result");
    QTest::addColumn<bool> ("radio_iq");
    QTest::addColumn<bool> ("emulate_split");
    QTest::addColumn<bool> ("refused");
    QTest::newRow ("protocol error") << int {-RIG_EPROTO} << true << false << true;
    QTest::newRow ("rejected") << int {-RIG_ERJCTED} << true << false << true;
    QTest::newRow ("rejected, Fake It") << int {-RIG_ERJCTED} << true << true << true;
    QTest::newRow ("no answer") << int {-RIG_ETIMEOUT} << true << false << false;
    QTest::newRow ("connection lost") << int {-RIG_EIO} << true << false << false;
    QTest::newRow ("another rig, rejected") << int {-RIG_ERJCTED} << false << false << true;
    QTest::newRow ("another rig, invalid frequency") << int {-RIG_EINVAL} << false << false << true;
    QTest::newRow ("another rig, protocol error") << int {-RIG_EPROTO} << false << false << false;
    QTest::newRow ("another rig, no answer") << int {-RIG_ETIMEOUT} << false << false << false;
  }

  Q_SLOT void aRefusedFrequencyIsNotARigFailure ()
  {
    QFETCH (int, result);
    QFETCH (bool, radio_iq);
    QFETCH (bool, emulate_split);
    QFETCH (bool, refused);
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start (false, true, emulate_split, radio_iq);
    QSignalSpy results {fixture.transceiver.get (), &Transceiver::frequency_result};
    fixture.state.online (true);
    fixture.state.mode (Transceiver::USB);
    fixture.state.frequency (7074000);
    fixture.state.frequency_request ({1, 1, RigFrequency::Path::Rx, 7074000});
    fixture.transceiver->set (fixture.state, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    fixture.frequency_result = result;
    fixture.refused_above = 54e6;
    results.clear ();
    auto command = fixture.state;
    command.frequency (70154000);
    command.frequency_request ({1, 2, RigFrequency::Path::Rx, 70154000});
    fixture.transceiver->set (command, 3);

    QCOMPARE (fixture.failure.isEmpty (), refused);
    QVERIFY (!results.isEmpty ());
    auto const answer = qvariant_cast<RigFrequency::Result> (results.last ().at (0));
    QCOMPARE (answer.refused, refused);
    if (!refused) return;
    QCOMPARE (answer.outcome, RigFrequency::Outcome::Deferred);
    QCOMPARE (answer.applied, Transceiver::Frequency {7074000});

    // the request that replaces it is applied over the same connection
    command.frequency (14074000);
    command.frequency_request ({1, 3, RigFrequency::Path::Rx, 14074000});
    fixture.transceiver->set (command, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    freq_t frequency {0};
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &frequency), int {RIG_OK});
    QCOMPARE (frequency, 14074000.);
  }

  // Split = Rig: the transmit frequency comes with the dial, or in a command of its own after it.
  Q_SLOT void theTxFrequencyOfARefusedDialIsNotSent_data ()
  {
    QTest::addColumn<bool> ("together");
    QTest::addColumn<bool> ("dial_set_between");
    QTest::newRow ("one command") << true << false;
    QTest::newRow ("two commands") << false << false;
    // as the poll does, without a request
    QTest::newRow ("the current dial is set in between") << false << true;
  }

  Q_SLOT void theTxFrequencyOfARefusedDialIsNotSent ()
  {
    QFETCH (bool, together);
    QFETCH (bool, dial_set_between);
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start (false, true, false, true);
    fixture.establish_split ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QSignalSpy results {fixture.transceiver.get (), &Transceiver::frequency_result};
    fixture.frequency_result = -RIG_EPROTO;
    fixture.refused_above = 54e6;

    auto command = fixture.state;
    command.frequency (70154000);
    command.frequency_request ({1, 1, RigFrequency::Path::Rx, 70154000});
    if (!together) fixture.transceiver->set (command, 4);
    if (dial_set_between)
      {
        auto current = fixture.state;
        current.mode (Transceiver::CW);      // a mode change sets the dial again
        current.rx_mode (Transceiver::CW);
        auto const writes = fixture.frequency_targets.size ();
        fixture.transceiver->set (current, 5);
        QVERIFY (fixture.frequency_targets.size () > writes);
      }
    command.tx_frequency (70155000);
    command.split (true);
    command.frequency_request ({1, 2, RigFrequency::Path::Tx, 70155000});
    if (!together) command.frequency_request (RigFrequency::Path::Rx, {});
    fixture.transceiver->set (command, 6);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    auto const answer = qvariant_cast<RigFrequency::Result> (results.last ().at (0));
    QCOMPARE (answer.request.path, RigFrequency::Path::Tx);
    QCOMPARE (answer.outcome, RigFrequency::Outcome::Deferred);
    QVERIFY (answer.refused);

    command.frequency (7074000);
    command.frequency_request ({1, 3, RigFrequency::Path::Rx, 7074000});
    command.tx_frequency (7075000);
    command.frequency_request ({1, 4, RigFrequency::Path::Tx, 7075000});
    fixture.transceiver->set (command, 7);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    freq_t frequency {0};
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &frequency), int {RIG_OK});
    QCOMPARE (frequency, 7074000.);
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.tx_vfo, &frequency), int {RIG_OK});
    QCOMPARE (frequency, 7075000.);
  }

  // Going back to the dial the radio is still on sends nothing, but ends the refusal all the same.
  Q_SLOT void theTxFrequencyCanBeChangedAfterARefusedDial ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start (false, false, false, true);
    fixture.uncache ();
    fixture.establish_split ();
    for (int i = 0; i < 3; ++i) QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QSignalSpy results {fixture.transceiver.get (), &Transceiver::frequency_result};
    fixture.frequency_result = -RIG_EPROTO;
    fixture.refused_above = 54e6;

    auto const last_result = [&] {return qvariant_cast<RigFrequency::Result> (results.last ().at (0));};
    auto command = fixture.state;
    command.frequency (70154000);
    command.frequency_request ({1, 1, RigFrequency::Path::Rx, 70154000});
    fixture.transceiver->set (command, 4);
    QVERIFY (last_result ().refused);
    auto const writes = fixture.frequency_targets.size ();
    command.frequency (14074000);
    command.frequency_request ({1, 2, RigFrequency::Path::Rx, 14074000});
    fixture.transceiver->set (command, 5);
    QCOMPARE (last_result ().outcome, RigFrequency::Outcome::Established);
    QCOMPARE (fixture.frequency_targets.size (), writes);

    command.frequency_request (RigFrequency::Path::Rx, {});
    command.tx_frequency (14076000);
    command.frequency_request ({1, 3, RigFrequency::Path::Tx, 14076000});
    fixture.transceiver->set (command, 6);
    QVERIFY (!last_result ().refused);
    freq_t frequency {0};
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.tx_vfo, &frequency), int {RIG_OK});
    QCOMPARE (frequency, 14076000.);
  }

  // Split = Fake It: the transmit dial goes to the receive VFO at key-down.
  Q_SLOT void aRefusedTransmitDialIsNotKeyed ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start (false, true, true, true);
    fixture.state.online (true);
    fixture.state.mode (Transceiver::USB);
    fixture.state.frequency (53999000);
    fixture.transceiver->set (fixture.state, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.frequency_result = -RIG_EPROTO;
    fixture.refused_above = 54e6;

    auto command = fixture.state;
    command.ptt (true);
    command.split (true);
    command.tx_frequency (54000500);
    command.frequency_request ({1, 1, RigFrequency::Path::Tx, 54000500});
    fixture.transceiver->set (command, 3);
    QCOMPARE (fixture.ptt_on_count, 0);
    QVERIFY (!fixture.failure.isEmpty ());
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

  Q_SLOT void rigTuneNeedsATunerCommand_data ()
  {
    QTest::addColumn<bool> ("has_command");
    QTest::addColumn<bool> ("listed_only");
    QTest::addColumn<int> ("result");
    QTest::addColumn<bool> ("emulate_split");
    QTest::addColumn<bool> ("refused");
    QTest::newRow ("no command") << false << false << int {RIG_OK} << false << false;
    QTest::newRow ("no command, Fake It") << false << false << int {RIG_OK} << true << false;
    QTest::newRow ("command without a function") << false << true << int {RIG_OK} << false << false;
    QTest::newRow ("command accepted") << true << false << int {RIG_OK} << false << false;
    QTest::newRow ("radio rejects it") << true << false << int {-RIG_ERJCTED} << false << true;
    QTest::newRow ("radio rejects it, Fake It") << true << false << int {-RIG_ERJCTED} << true << true;
    QTest::newRow ("not available") << true << false << int {-RIG_ENAVAIL} << false << true;
    QTest::newRow ("not implemented") << true << false << int {-RIG_ENIMPL} << false << true;
    QTest::newRow ("no answer") << true << false << int {-RIG_ETIMEOUT} << false << false;
    QTest::newRow ("connection lost") << true << false << int {-RIG_EIO} << false << false;
  }

  Q_SLOT void rigTuneNeedsATunerCommand ()
  {
    QFETCH (bool, has_command);
    QFETCH (bool, listed_only);
    QFETCH (int, result);
    QFETCH (bool, emulate_split);
    QFETCH (bool, refused);
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    if (listed_only) fixture.caps.vfo_op = nullptr;
    else if (!has_command) fixture.caps.vfo_ops = vfo_op_t (fixture.caps.vfo_ops & ~RIG_OP_TUNE);
    fixture.tune_result = result;
    fixture.start (false, true, emulate_split);
    QSignalSpy unavailable {fixture.transceiver.get (), &Transceiver::tunerUnavailable};
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::tunerRefused};
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    fixture.state.tune (true);
    fixture.transceiver->set (fixture.state, 3);

    QCOMPARE (fixture.tune_count, has_command ? 1 : 0);
    QCOMPARE (unavailable.count (), has_command ? 0 : 1);
    QCOMPARE (refusals.count (), refused ? 1 : 0);
    QCOMPARE (fixture.failure.isEmpty (), RIG_OK == result || refused);
    if (fixture.failure.isEmpty ()) QVERIFY (!fixture.state.ptt ());
  }

  Q_SLOT void radioInterlockRefusalIsNotARigFailure ()
  {
    QStringList notices;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    // as the application has it: wrapped in TxInhibitTransceiver, which must pass the notice on
    auto& hamlib = fixture.start (false, true);
    hamlib.treat_interlock_as_refusal (true);
    QObject::connect (fixture.transceiver.get (), &Transceiver::receiveStatus,
                      [&] (QString const& text) { notices << text; });
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    fixture.ptt_error = "Interlock is preventing transmission";
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (!fixture.state.ptt ());
    QCOMPARE (notices.size (), 1);
    QVERIFY (notices.first ().contains ("interlock"));
    QCOMPARE (refusals.count (), 1);

    // the application stops the transmission that never started: no failure, no second notice
    fixture.state.ptt (false);
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (notices.size (), 1);
    QCOMPARE (refusals.count (), 1);
  }

  Q_SLOT void aPttOffRefusedAfterOurOwnKeyDownFailsTheRigEvenWithTheInterlockText ()
  {
    QStringList notices;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, true);
    hamlib.treat_interlock_as_refusal (true);
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);

    // the interlock text in the shared history does not show that the radio stopped transmitting
    fixture.ptt_error = "Interlock is preventing transmission";
    QObject::connect (fixture.transceiver.get (), &Transceiver::receiveStatus,
                      [&] (QString const& text) { notices << text; });
    fixture.state.ptt (false);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY2 (fixture.failure.contains ("PTT off"), qPrintable (fixture.failure));
    // the PTT off retried while closing is refused too, and is not reported as harmless
    QVERIFY2 (notices.isEmpty (), qPrintable (notices.join ('\n')));
  }

  Q_SLOT void aPttOffRefusedAtOpenBecauseTxIsInhibitedIsNotARigFailure ()
  {
    if (!HAVE_HAMLIB_STREAM_API)
      QSKIP ("a rig is opened with Hamlib audio only with the Hamlib streaming API");
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    // the radio refuses the PTT off that follows the open because Tx is inhibited
    fixture.ptt_error = "Interlock is preventing transmission";
    fixture.start (false, false, false, true, true);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.notices_from_start.size (), 1);
    QVERIFY (fixture.notices_from_start.first ().contains ("inhibited"));
  }

  Q_SLOT void otherPttOffErrorsStillFailTheRig ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, true);
    hamlib.treat_interlock_as_refusal (true);
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    fixture.ptt_error = "Rig is on fire";
    fixture.state.ptt (false);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY (!fixture.failure.isEmpty ());
  }

  Q_SLOT void interlockRefusalReachesTheApplicationThroughFakeItSplit ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, true, true);
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    fixture.ptt_error = "Interlock is preventing transmission";
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (refusals.count (), 1);
  }

  Q_SLOT void interlockRefusalIsRecognisedWhenTheHistoryNoLongerHasItsText ()
  {
    QStringList notices;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    // the log callback the application installs at start-up
    HamlibTransceiver::install_log_callback (&fixture.logger);
    auto const restore = qScopeGuard ([] {
      rig_set_debug (RIG_DEBUG_NONE);
      rig_set_debug_callback (nullptr, nullptr);
    });
    auto& hamlib = fixture.start (false, true);
    hamlib.treat_interlock_as_refusal (true);
    QObject::connect (fixture.transceiver.get (), &Transceiver::receiveStatus,
                      [&] (QString const& text) { notices << text; });
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    fixture.ptt_error_evicted = "Interlock is preventing transmission";
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (notices.size (), 1);
    QVERIFY (notices.first ().contains ("interlock"));
  }

  Q_SLOT void interlockRefusalFailsTheRigWithoutTheIqStream ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    fixture.ptt_error = "Interlock is preventing transmission";
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY (!fixture.failure.isEmpty ());
  }

  Q_SLOT void otherPttErrorsStillFailTheRig ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start ();
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    // the radio did not answer: that is a failure of the connection, not a refusal
    fixture.ptt_error = "Rig is on fire";
    fixture.ptt_error_code = -RIG_ETIMEOUT;
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY (!fixture.failure.isEmpty ());
    QCOMPARE (refusals.count (), 0);
  }

  Q_SLOT void otherPttErrorsStillFailTheRigWithTheLogCallback ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    HamlibTransceiver::install_log_callback (&fixture.logger);
    auto const restore = qScopeGuard ([] {
      rig_set_debug (RIG_DEBUG_NONE);
      rig_set_debug_callback (nullptr, nullptr);
    });
    auto& hamlib = fixture.start ();
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    // A timeout is not a refusal, whatever the history holds.
    fixture.ptt_error = "Rig is on fire";
    fixture.ptt_error_code = -RIG_ETIMEOUT;
    fixture.log_unrelated_line = true;
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY (!fixture.failure.isEmpty ());
    QCOMPARE (refusals.count (), 0);
  }

  Q_SLOT void aRefusalWithoutTheInterlockTextIsNotARigFailure ()
  {
    QStringList notices;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start ();
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    QObject::connect (fixture.transceiver.get (), &Transceiver::receiveStatus,
                      [&] (QString const& text) { notices << text; });
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    // another client is keyed: the radio answers with an error status and says nothing of its interlock
    fixture.ptt_error = "SmartSDR err=0xe2000000";
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (!fixture.state.ptt ());
    QCOMPARE (refusals.count (), 1);
    QCOMPARE (notices.size (), 1);
    QVERIFY (notices.first ().contains ("another client"));

    // the application stops the transmission that never started: no failure, no second notice
    fixture.state.ptt (false);
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (notices.size (), 1);
  }

  Q_SLOT void aPttOffRefusedAtOpenWhileAnotherClientIsKeyedIsNotARigFailure ()
  {
    if (!HAVE_HAMLIB_STREAM_API)
      QSKIP ("a rig is opened with Hamlib audio only with the Hamlib streaming API");
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    // the radio refuses the PTT off that follows the open because another client is keyed
    fixture.ptt_error = "SmartSDR err=0xe2000000";
    fixture.start (false, false, false, true, true);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.notices_from_start.size (), 1);
    QVERIFY (fixture.notices_from_start.first ().contains ("PTT off"));
  }

  Q_SLOT void aRefusalReportedAsRejectedIsARefusalToo ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start ();
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);

    // a Hamlib backend that reports the radio's error status as a rejected command
    fixture.ptt_error = "SmartSDR err=0xe2000000";
    fixture.ptt_error_code = -RIG_ERJCTED;
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (refusals.count (), 1);
  }

  Q_SLOT void aKeyDownUnavailableRefusalIsNotARigFailure ()
  {
    QStringList notices;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, true);
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};
    QObject::connect (fixture.transceiver.get (), &Transceiver::receiveStatus,
                      [&] (QString const& text) { notices << text; });
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    fixture.ptt_error = "refusing PTT on slice A owned by another station";
    fixture.ptt_error_code = -RIG_ENAVAIL;
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (!fixture.state.ptt ());
    QCOMPARE (refusals.count (), 1);
    QCOMPARE (notices.size (), 1);
    QVERIFY (notices.first ().contains ("another station"));

    // Stopping the transmission that never started keeps CAT online with no second notice.
    fixture.ptt_error = nullptr;
    fixture.state.ptt (false);
    fixture.transceiver->set (fixture.state, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (notices.size (), 1);
  }

  Q_SLOT void logicalReleaseAfterRefusalRestoresFakeItAndAllowsRetry ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, true, true);
    hamlib.treat_interlock_as_refusal (true);
    QSignalSpy refusals {fixture.transceiver.get (), &Transceiver::keyDownRefused};

    fixture.state.online (true);
    fixture.state.frequency (14074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    fixture.state.tx_frequency (14075000);
    fixture.state.split (true);
    fixture.transceiver->set (fixture.state, 3);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    freq_t physical_freq = 0;
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &physical_freq), RIG_OK);
    QCOMPARE (physical_freq, freq_t {14074000});

    fixture.ptt_error = "refusing PTT on slice A owned by another station";
    fixture.ptt_error_code = -RIG_ENAVAIL;
    fixture.ptt_on_count = 0;
    fixture.ptt_off_count = 0;
    auto command = fixture.state;
    command.ptt (true);
    fixture.transceiver->set (command, 4);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (refusals.count (), 1);
    QVERIFY (!fixture.state.ptt ());
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &physical_freq), RIG_OK);
    QCOMPARE (physical_freq, freq_t {14075000});

    // Logical PTT-off restores Fake It RX dial and clears refusal/inhibit state
    // without sending a physical PTT-off to the radio.
    fixture.ptt_error = nullptr;
    command.ptt (false);
    fixture.transceiver->set (command, 5);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_off_count, 0);
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &physical_freq), RIG_OK);
    QCOMPARE (physical_freq, freq_t {14074000});

    // A later TX inhibit hold and release must not replay the refused key-down.
    auto * inhibit = static_cast<TxInhibitTransceiver *> (fixture.transceiver.get ());
    inhibit->tx_inhibit_command ("ctrl", 5000, "station");
    inhibit->tx_inhibit_command ("ctrl", 0, "station");
    QCOMPARE (fixture.ptt_on_count, 0);
    QVERIFY (!fixture.state.ptt ());

    // A subsequent key-down retry must not remain suppressed by ptt_refused_.
    command.ptt (true);
    fixture.transceiver->set (command, 6);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.ptt_on_count, 1);
    QVERIFY (fixture.state.ptt ());
    QCOMPARE (fixture.original.get_freq (fixture.rig, fixture.rx_vfo, &physical_freq), RIG_OK);
    QCOMPARE (physical_freq, freq_t {14075000});
  }

  Q_SLOT void aPttOffUnavailableStillFailsTheRig ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, true);
    hamlib.treat_interlock_as_refusal (true);
    fixture.state.online (true);
    fixture.state.frequency (7074000);
    fixture.state.mode (Transceiver::USB);
    fixture.transceiver->set (fixture.state, 2);
    fixture.state.ptt (true);
    fixture.transceiver->set (fixture.state, 3);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    fixture.ptt_error = "slice unavailable";
    fixture.ptt_error_code = -RIG_ENAVAIL;
    fixture.state.ptt (false);
    fixture.transceiver->set (fixture.state, 4);

    QVERIFY2 (fixture.failure.contains ("PTT off"), qPrintable (fixture.failure));
  }

  Q_SLOT void aPttOffRefusedAtOpenAsRejectedIsNotARigFailure ()
  {
    if (!HAVE_HAMLIB_STREAM_API)
      QSKIP ("a rig is opened with Hamlib audio only with the Hamlib streaming API");
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.ptt_error = "SmartSDR err=0xe2000000";
    fixture.ptt_error_code = -RIG_ERJCTED;
    fixture.start (false, false, false, true, true);

    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.notices_from_start.size (), 1);
  }

  Q_SLOT void aPttOffThatTimesOutAtOpenStillFailsTheRig ()
  {
    if (!HAVE_HAMLIB_STREAM_API)
      QSKIP ("a rig is opened with Hamlib audio only with the Hamlib streaming API");
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.ptt_error = "no answer";
    fixture.ptt_error_code = -RIG_ETIMEOUT;
    fixture.start (false, false, false, true, true);

    QVERIFY (!fixture.failure.isEmpty ());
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

#if HAVE_HAMLIB_IQ_API
  Q_SLOT void iqAudioFollowsTheSliceMovedAtTheRadio ()
  {
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    auto& hamlib = fixture.start (false, false, false, false, false, true);   // Dummy has an IQ stream
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.uncache ();
    fixture.state.online (true);
    fixture.state.frequency (14074000);
    fixture.transceiver->set (fixture.state, 2);
    QCOMPARE (hamlib.iq_dial_hz (), 14074000.0);
    for (int i = 0; i < 3; ++i) QVERIFY (fixture.poll ());

    // moved at the radio, not by the application: read back by the poll
    QCOMPARE (fixture.original.set_freq (fixture.rig, fixture.rx_vfo, 14080000), RIG_OK);
    QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.state.frequency (), Transceiver::Frequency {14080000});
    QCOMPARE (hamlib.iq_dial_hz (), 14080000.0);

    // while keyed without split the reading is the transmit frequency
    auto command = fixture.state;
    command.ptt (true);
    fixture.transceiver->set (command, 3);
    QCOMPARE (fixture.original.set_freq (fixture.rig, fixture.rx_vfo, 14081000), RIG_OK);
    QVERIFY (fixture.poll ());
    QCOMPARE (hamlib.iq_dial_hz (), 14080000.0);
    command.ptt (false);
    fixture.transceiver->set (command, 4);
    QCOMPARE (fixture.original.set_freq (fixture.rig, fixture.rx_vfo, 14082000), RIG_OK);
    QVERIFY (fixture.poll ());
    QCOMPARE (hamlib.iq_dial_hz (), 14082000.0);
  }
#endif

#if HAVE_HAMLIB_IQ_API
  Q_SLOT void aSilentIqStreamIsReportedAndItsReturnToo ()
  {
    RigFixture::stream_read = scripted_stream_read;
    auto const restore = qScopeGuard ([] {RigFixture::stream_read = nullptr; stream_result = RIG_OK;});
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start ();
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    std::atomic<int> silent {0}, resumed {0}, stopped {0};
    HamlibIqReceiver receiver {{}, [&] (HamlibIqReceiver::Event event, std::string const&) {
        if (event == HamlibIqReceiver::Event::NoData) ++silent;
        if (event == HamlibIqReceiver::Event::DataResumed) ++resumed;
        if (event == HamlibIqReceiver::Event::StreamStopped) ++stopped;
      }};
    receiver.setNoDataLimit (0.4);
    // nothing arrives from the start, but the radio is transmitting
    stream_result = -RIG_ETIMEOUT;
    receiver.setKeyed (true);
    std::string error;
    QVERIFY2 (receiver.start (fixture.rig, 96000, &error), error.c_str ());
    QTest::qWait (700);
    QCOMPARE (silent.load (), 0);
    // reported once, although the first block never came
    receiver.setKeyed (false);
    QTRY_COMPARE_WITH_TIMEOUT (silent.load (), 1, 3000);
    QCOMPARE (resumed.load (), 0);
    stream_result = RIG_OK;
    QTRY_COMPARE_WITH_TIMEOUT (resumed.load (), 1, 3000);
    // a short gap is not reported
    stream_result = -RIG_ETIMEOUT;
    QTest::qWait (100);
    stream_result = RIG_OK;
    QTest::qWait (100);
    QCOMPARE (silent.load (), 1);
    QCOMPARE (resumed.load (), 1);
    QCOMPARE (stopped.load (), 0);
    QVERIFY (receiver.running ());
  }

  Q_SLOT void anotherRateReopensAnIqStreamThatEndedWithAnError ()
  {
    RigFixture::stream_read = scripted_stream_read;
    int const rate = IqStreamRate::requested ().load ();
    auto const restore = qScopeGuard ([rate] {
        RigFixture::stream_read = nullptr;
        stream_result = RIG_OK;
        IqStreamRate::requested () = rate;
      });
    IqStreamRate::requested () = 96000;
    RigFixture fixture {RIG_VFO_A};
    QVERIFY (fixture.registered);
    fixture.start (false, false, false, false, false, true);
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    stream_result = -RIG_EIO;
    QTRY_VERIFY_WITH_TIMEOUT (!fixture.notices_from_start.filter ("stream stopped").isEmpty (), 3000);
    QVERIFY (!fixture.notices_from_start.filter ("stream stopped").first ().contains ('\n'));   // one line
    stream_result = RIG_OK;
    QVERIFY (fixture.poll ());                    // the same rate leaves it closed
    QVERIFY (fixture.notices_from_start.filter ("restarted").isEmpty ());
    IqStreamRate::requested () = 48000;
    QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.notices_from_start.filter ("restarted at 48 kHz").size (), 1);
  }
#endif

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
