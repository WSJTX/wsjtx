#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <sstream>

#include <boost/log/core.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/sinks/sync_frontend.hpp>
#include <boost/log/sinks/text_ostream_backend.hpp>
#include <boost/make_shared.hpp>

#include <boost/log/keywords/channel.hpp>

#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QScopedValueRollback>
#include <QTest>
#include <QSignalSpy>
#include <QThread>
#include <QTimer>
#include <QPointer>
#include <QVector>

#include "commons.h"
#include "TciSimScript.hpp"
#include "TciSimServer.hpp"
#include "Transceiver/EmulateSplitTransceiver.hpp"
#include "Transceiver/TCITransceiver.hpp"
#include "widgets/itoneAndicw.h"

namespace
{
  class CapturedCatLog
  {
  public:
    CapturedCatLog ()
      : stream_ {boost::make_shared<std::ostringstream> ()}
      , sink_ {boost::make_shared<Sink> ()}
    {
      sink_->locked_backend ()->add_stream (stream_);
      sink_->set_formatter (boost::log::expressions::stream << boost::log::expressions::smessage);
      boost::log::core::get ()->add_sink (sink_);
      was_enabled_ = boost::log::core::get ()->set_logging_enabled (true);
    }
    ~CapturedCatLog ()
    {
      boost::log::core::get ()->set_logging_enabled (was_enabled_);
      boost::log::core::get ()->remove_sink (sink_);
    }
    QString text () const {return QString::fromStdString (stream_->str ());}
  private:
    using Sink = boost::log::sinks::synchronous_sink<boost::log::sinks::text_ostream_backend>;
    boost::shared_ptr<std::ostringstream> stream_;
    boost::shared_ptr<Sink> sink_;
    bool was_enabled_;
  };

  dec_data_t test_dec_data {};

  using Direction = TciSimServer::Direction;
  using Message = TciSimServer::Message;
  using State = Transceiver::TransceiverState;
  using Frequency = Transceiver::Frequency;
  using CommandHandler = std::function<bool (QString const&, QStringList const&, int)>;

  Frequency constexpr initial_frequency {14074000};

  using RigFactory = std::function<std::unique_ptr<Transceiver> (
    Transceiver::logger_type *, QString const&)>;

  RigFactory legacy_rig_factory (int poll_interval = 0)
  {
    return [poll_interval] (Transceiver::logger_type * logger, QString const& address)
      {
        return std::unique_ptr<Transceiver> {
          new TCITransceiver {logger, {}, QStringLiteral ("0"), address,
                              true, poll_interval}};
      };
  }

  int message_index (
    TciSimServer const& server, int start, Direction direction,
    QString const& verb,
    std::function<bool (Message const&)> const& predicate = {})
  {
    auto const& transcript = server.transcript ();
    for (int i = qMax (0, start); i < transcript.size (); ++i)
      {
        auto const& message = transcript.at (i);
        if (message.direction == direction && message.verb == verb
            && (!predicate || predicate (message)))
          {
            return i;
          }
      }
    return -1;
  }

  bool has_args (Message const& message, QStringList const& args)
  {
    return message.args == args;
  }

  class RigHarness
  {
  public:
    using StatePredicate = std::function<bool (State const&)>;

    explicit RigHarness (RigFactory factory = legacy_rig_factory ())
      : logger_ {boost::log::keywords::channel = "TCI_CHARACTERIZATION"}
      , factory_ {std::move (factory)}
    {
      QObject::connect (&server_, &TciSimServer::client_arrived, &server_,
                        [this] (int)
                        {
                          split_state_ = false;
                          if (startup_handler_) startup_handler_ (server_);
                          else server_.send_text (startup_greeting ());
                        });
      QObject::connect (&server_, &TciSimServer::text_received, &server_,
                        [this] (QString const& text, int generation)
                        {
                          handle_client_text (text, generation);
                        });
    }

    ~RigHarness ()
    {
      command_handler_ = {};
      destroy_rig ();
      server_.close ();
    }

    bool listen ()
    {
      if (!server_.listen ()) return false;
      create_rig ();
      return true;
    }

    bool start (unsigned sequence_number = 1)
    {
      auto const update_cursor = observations_.size ();
      auto const failure_cursor = failures_.size ();
      auto const previous_generation = server_.connection_generation ();
      auto * rig = rig_.get ();
      QTimer::singleShot (0, rig,
                          [rig, sequence_number]
                          {
                            rig->start (sequence_number);
                          });
      auto const completed = server_.wait_for (
        [this, update_cursor, failure_cursor, previous_generation, sequence_number]
        {
          return failures_.size () > failure_cursor
            || (server_.client_connected ()
            && server_.connection_generation () > previous_generation
            && observed_state_since (
              update_cursor, sequence_number,
              [] (State const& state) {return state.online ();}));
        }, 7000);
      return completed && failures_.size () == failure_cursor
        && server_.client_connected ()
        && server_.connection_generation () > previous_generation
        && observed_state_since (
          update_cursor, sequence_number,
          [] (State const& state) {return state.online ();});
    }

    bool restart (unsigned sequence_number)
    {
      return start (sequence_number);
    }

    bool stop ()
    {
      auto const completed = std::make_shared<bool> (false);
      auto * rig = rig_.get ();
      QTimer::singleShot (0, rig,
                          [rig, completed]
                          {
                            rig->stop ();
                            *completed = true;
                          });
      return server_.wait_for (
        [this, completed]
        {
          return *completed && server_.client_disconnected ();
        }, 7000);
    }

    int set (State state, unsigned sequence_number)
    {
      auto const update_cursor = observations_.size ();
      auto * rig = rig_.get ();
      QTimer::singleShot (0, rig,
                          [rig, state, sequence_number]
                          {
                            rig->set (state, sequence_number);
                          });
      return update_cursor;
    }

    void set_now (State const& state, unsigned sequence_number)
    {
      rig_->set (state, sequence_number);
    }

    // Delivers a set () from the event loop, as the application does; it is
    // dropped if the rig is gone by then.
    void schedule_set (State state, unsigned sequence_number)
    {
      QPointer<Transceiver> rig {rig_.get ()};
      QTimer::singleShot (0, &server_, [rig, state, sequence_number] {
        if (rig) rig->set (state, sequence_number);
      });
    }

    void set_command_handler (CommandHandler handler)
    {
      command_handler_ = std::move (handler);
    }

    void set_startup_handler (std::function<void (TciSimServer&)> handler)
    {
      startup_handler_ = std::move (handler);
    }

    void release_rig () {rig_.release ();}
    Transceiver::logger_type * logger_for_test () {return &logger_;}
    TciSimServer& server () {return server_;}
    Transceiver& rig () {return *rig_;}
    State const& state () const {return state_;}
    int observation_count () const {return observations_.size ();}
    int failure_count () const {return failures_.size ();}

    bool observed_state_since (
      int cursor, StatePredicate const& predicate) const
    {
      for (int i = qMax (0, cursor); i < observations_.size (); ++i)
        {
          if (predicate (observations_.at (i).state)) return true;
        }
      return false;
    }

    bool observed_state_since (
      int cursor, unsigned sequence_number,
      StatePredicate const& predicate) const
    {
      for (int i = qMax (0, cursor); i < observations_.size (); ++i)
        {
          auto const& observation = observations_.at (i);
          if (observation.sequence_number == sequence_number
              && predicate (observation.state))
            {
              return true;
            }
        }
      return false;
    }

    bool wait_for_state (
      int cursor, unsigned sequence_number,
      StatePredicate predicate, int timeout_ms = 6000)
    {
      auto const failure_cursor = failures_.size ();
      auto const completed = server_.wait_for (
        [this, cursor, sequence_number, &predicate, failure_cursor]
        {
          return failures_.size () > failure_cursor
            || observed_state_since (cursor, sequence_number, predicate);
        }, timeout_ms);
      return completed && failures_.size () == failure_cursor
        && observed_state_since (cursor, sequence_number, predicate);
    }

    bool wait_for_current_state (StatePredicate predicate, int timeout_ms = 1000)
    {
      return server_.wait_for ([this, &predicate] {return predicate (state_);},
                               timeout_ms);
    }

    bool wait_for_failure (int cursor, int timeout_ms = 6000)
    {
      return server_.wait_for ([this, cursor] {return failures_.size () > cursor;},
                               timeout_ms);
    }

    QString diagnostics () const
    {
      auto const sequence = observations_.isEmpty ()
        ? 0u : observations_.last ().sequence_number;
      auto const failure = failures_.isEmpty ()
        ? QStringLiteral ("none") : failures_.last ();
      return QStringLiteral (
        "connected=%1 generation=%2 updates=%3 sequence=%4 online=%5 "
        "rx=%6 tx=%7 split=%8 ptt=%9 failure=%10\n%11")
        .arg (server_.client_connected ())
        .arg (server_.connection_generation ())
        .arg (observations_.size ())
        .arg (sequence)
        .arg (state_.online ())
        .arg (state_.frequency ())
        .arg (state_.tx_frequency ())
        .arg (state_.split ())
        .arg (state_.ptt ())
        .arg (failure, server_.transcript_text ());
    }

  private:
    struct StateObservation
    {
      State state;
      unsigned sequence_number;
    };

    static QString startup_greeting ()
    {
      return TciSimScript::greeting_messages (TciSimGreeting::Thetis).join (';')
        + ';';
    }

    void create_rig ()
    {
      auto const address = QStringLiteral ("127.0.0.1:%1").arg (server_.port ());
      rig_ = factory_ (&logger_, address);
      QObject::connect (
        rig_.get (), &Transceiver::update, &server_,
        [this] (State const& state, unsigned sequence_number)
        {
          state_ = state;
          observations_.append ({state, sequence_number});
        });
      QObject::connect (
        rig_.get (), &Transceiver::failure, &server_,
        [this] (QString const& reason) {failures_.append (reason);});
    }

    void destroy_rig ()
    {
      if (!rig_) return;

      bool client_gone = !server_.client_connected ();
      auto const connection = QObject::connect (
        &server_, &TciSimServer::client_gone, &server_,
        [&client_gone] (int) {client_gone = true;});
      rig_->stop ();
      if (!client_gone)
        {
          server_.wait_for ([&client_gone] {return client_gone;}, 1000);
        }
      QObject::disconnect (connection);
      rig_.reset ();
      QCoreApplication::processEvents (QEventLoop::AllEvents, 20);
    }

    void handle_client_text (QString const& text, int generation)
    {
      auto const commands = text.split (';', Qt::SkipEmptyParts);
      for (auto const& command : commands)
        {
          auto const separator = command.indexOf (':');
          auto const verb = separator < 0
            ? command.trimmed () : command.left (separator).trimmed ();
          auto const args = separator < 0
            ? QStringList {} : command.mid (separator + 1).split (',', Qt::KeepEmptyParts);
          if (verb == QStringLiteral ("split_enable"))
            {
              auto const value = args.size () == 2 ? args.at (1) : args.value (0);
              if (value == "true" || value == "false") split_state_ = value == "true";
            }
          // A handler may cancel its scenario while processing this command.
          auto const handler = command_handler_;
          if (handler && handler (verb, args, generation)) continue;
          acknowledge (verb, args);
        }
    }

    void acknowledge (QString const& verb, QStringList const& args)
    {
      if (verb == QStringLiteral ("vfo") && args.size () >= 3)
        {
          server_.send_text (QStringLiteral ("vfo:%1,%2,%3")
                             .arg (args.at (0), args.at (1), args.at (2)));
        }
      else if (verb == QStringLiteral ("modulation") && args.size () >= 2)
        {
          server_.send_text (QStringLiteral ("modulation:%1,%2")
                             .arg (args.at (0), args.at (1)));
        }
      else if (verb == QStringLiteral ("split_enable"))
        {
          server_.send_text (QStringLiteral ("split_enable:0,%1").arg (split_state_ ? "true" : "false"));
        }
      else if (verb == QStringLiteral ("trx") && args.size () >= 2)
        {
          server_.send_text (QStringLiteral ("trx:%1,%2")
                             .arg (args.at (0), args.at (1)));
        }
      else if (verb == QStringLiteral ("rx_enable") && args.size () >= 2)
        {
          server_.send_text (QStringLiteral ("rx_enable:%1,%2")
                             .arg (args.at (0), args.at (1)));
        }
      else if (verb == QStringLiteral ("audio_start") || verb == QStringLiteral ("audio_stop"))
        {
          server_.send_text (QStringLiteral ("%1:%2").arg (verb, args.value (0)));
        }
      else if (verb == QStringLiteral ("start") || verb == QStringLiteral ("stop"))
        {
          server_.send_text (verb);
        }
    }

    TciSimServer server_;
    Transceiver::logger_type logger_;
    RigFactory factory_;
    std::unique_ptr<Transceiver> rig_;
    CommandHandler command_handler_;
    std::function<void (TciSimServer&)> startup_handler_;
    QVector<StateObservation> observations_;
    QStringList failures_;
    State state_;
    bool split_state_ {false};
  };

  class ScopedRigScenario
  {
  public:
    explicit ScopedRigScenario (RigHarness& harness)
      : harness_ {harness}, rig_ {&harness.rig ()}, context_ {new QObject}
    {}
    ~ScopedRigScenario () {cancel ();}
    ScopedRigScenario (ScopedRigScenario const&) = delete;
    ScopedRigScenario& operator= (ScopedRigScenario const&) = delete;

    void set_command_handler (CommandHandler handler)
    {
      if (!context_) return;
      harness_.set_command_handler (
        [rig = rig_, handler = std::move (handler)] (QString const& verb, QStringList const& args, int generation) {
          return rig && handler (verb, args, generation);
        });
    }

    void later (int milliseconds, std::function<void ()> callback)
    {
      if (!context_) return;
      auto * timer = new QTimer {context_.get ()};
      timer->setSingleShot (true);
      QObject::connect (timer, &QTimer::timeout, context_.get (),
        [rig = rig_, timer, callback = std::move (callback)] {
          timer->deleteLater ();
          if (rig) callback ();
        });
      timer->start (milliseconds);
    }

    void cancel ()
    {
      if (!context_) return;
      harness_.set_command_handler ({});
      context_.reset ();
    }

  private:
    RigHarness& harness_;
    QPointer<Transceiver> rig_;
    std::unique_ptr<QObject> context_;
  };

  State state_from (RigHarness const& harness)
  {
    auto state = harness.state ();
    state.online (true);
    return state;
  }

  RigFactory clocked_rig_factory (qint64& now)
  {
    return [&now] (Transceiver::logger_type * logger, QString const& address)
      {
        return std::unique_ptr<Transceiver> {
          new TCITransceiver {logger, {}, QStringLiteral ("0"), address,
                              true, 0, nullptr, [&now] {return now;}}};
      };
  }

  TxEvidence::TxRequest tune_request ()
  {
    TxEvidence::TxRequest request;
    request.mode = "JTTY";
    request.frames_per_symbol = 384;
    request.tone_spacing = 0;
    request.synchronize = false;
    request.tuning = true;
    return request;
  }

  class AudioProbe : public QObject
  {
  public:
    explicit AudioProbe (RigHarness& harness)
      : harness_ {harness}, requested {state_from (harness)}
    {
      connect (&harness.rig (), &Transceiver::tci_mod_active, this,
               [this] (bool value) {active = value;});
      connect (&harness.rig (), &Transceiver::txSourceCommitted, this,
               [this] (TxEvidence::TxStartSnapshot const& value) {commitment = value;});
      connect (&harness.rig (), &Transceiver::rawTxPlayoutSnapshot, this,
               [this] (TxEvidence::TxRawPlayoutSnapshot const& value) {playout = value;});
      connect (qobject_cast<TCITransceiver *> (&harness.rig ()),
               &TCITransceiver::txChronoDiagnostic, this,
               [this] (QString const& stage, qint64 bytes, qint64 expected)
               {
                 record_trace (stage, bytes, expected);
               });
      connect (&harness.server (), &TciSimServer::binary_received, this,
               [this] (QByteArray const& data, int generation)
               {
                 if (tracing_)
                   record_trace (QStringLiteral ("simulator received reply on generation %1")
                                 .arg (generation), data.size ());
                 if (generation != harness_.server ().connection_generation ()) return;
                 packet = data;
                 ++packets;
               });
      harness.server ().send_text (QStringLiteral ("protocol:Thetis,1.9"));
    }

    void apply () {harness_.set_now (requested, ++sequence_);}

    void start (TxEvidence::TxRequest const& request, double period = 120)
    {
      requested.period (period);
      requested.audio (true);
      requested.tx_request (request);
      apply ();
      requested.ptt (true);
      apply ();
      requested.tune (request.tuning);
      apply ();
      requested.tx_audio (true);
      apply ();
    }

    void stop ()
    {
      requested.tune (false);
      apply ();
      requested.tx_audio (false);
      apply ();
    }

    bool pull (quint32 frames = 4096, quint32 channels = 2)
    {
      ++pulls_;
      diagnostics_.clear ();
      trace_.clear ();
      QScopedValueRollback<bool> const tracing {tracing_, true};
      elapsed_.start ();
      auto const previous = packets;
      auto const failure_cursor = harness_.failure_count ();
      auto const scalar_count = quint64 (frames) * channels;
      bool accepted {false};
      auto const fail = [&] (QString const& stage) {
        auto const response = packets > previous ? TciStream::read_header (packet) : std::nullopt;
        auto const framing = response
          ? QString {"type=%1 receiver=%2 rate=%3 format=%4 codec=%5 channels=%6 length=%7 bytes=%8"}
              .arg (response->type).arg (response->receiver).arg (response->sampleRate).arg (response->format)
              .arg (response->codec).arg (response->channels).arg (response->length).arg (packet.size ())
          : QString {"no response header; bytes=%1"}.arg (packets > previous ? packet.size () : 0);
        diagnostics_ = QString {"%1: pull=%2 frames=%3 channels=%4 sendAccepted=%5 elapsedMs=%6 "
                                "responses=%7 active=%8 writtenFrames=%9 servedFrames=%10 "
                                "totalFrames=%11 playoutState=%12 playoutElapsedUs=%13\n%14\n"
                                "Audio pull trace: %15\n%16"}
          .arg (stage).arg (pulls_).arg (frames).arg (channels).arg (accepted).arg (elapsed_.elapsed ())
          .arg (packets - previous).arg (active).arg (playout.successfully_written_frames)
          .arg (playout.source_served_frames).arg (playout.source_total_frames)
          .arg (int (playout.state)).arg (playout.elapsed_usecs)
          .arg (framing, trace_.isEmpty () ? QStringLiteral ("none") : trace_.join (QStringLiteral ("; ")),
                harness_.diagnostics ());
        return false;
      };
      if ((channels != 1u && channels != 2u) || scalar_count > TciStream::MaxFloatSamples)
        return fail (QStringLiteral ("invalid audio request"));
      QByteArray chrono (int (TciStream::HeaderSize), '\0');
      auto * header = TciStream::header (&chrono);
      header->sampleRate = 48000;
      header->format = TciStream::Float32Format;
      header->type = TciStream::TxChrono;
      header->length = frames * channels;
      header->channels = channels;
      auto const generation = harness_.server ().connection_generation ();
      qint64 sent;
      accepted = harness_.server ().send_binary (chrono, &sent);
      record_trace (QStringLiteral ("simulator request send on generation %1").arg (generation),
                    sent, chrono.size ());
      if (!accepted) return fail (QStringLiteral ("request send rejected"));
      if (!harness_.server ().wait_for ([&] {
            return packets > previous || harness_.failure_count () > failure_cursor
              || !harness_.server ().client_connected ();
          }, 10000)) return fail (QStringLiteral ("response watchdog expired"));
      if (harness_.failure_count () != failure_cursor)
        return fail (QStringLiteral ("transceiver failed while awaiting response"));
      if (!harness_.server ().client_connected ())
        return fail (QStringLiteral ("connection lost while awaiting response"));
      if (packets != previous + 1) return fail (QStringLiteral ("unexpected response count"));
      auto const response = TciStream::read_header (packet);
      if (!response) return fail (QStringLiteral ("short response header"));
      if (response->type != TciStream::TxAudioStream || response->receiver != header->receiver
          || response->sampleRate != header->sampleRate || response->format != TciStream::Float32Format
          || response->codec != TciStream::UncompressedCodec
          || response->channels != channels || response->length != scalar_count
          || packet.size () != int (TciStream::HeaderSize + scalar_count * sizeof (float)))
        return fail (QStringLiteral ("invalid response framing"));
      return true;
    }

    QString diagnostics () const {return diagnostics_;}

    float sample (int frame, int channel = 0) const
    {
      auto const header = TciStream::read_header (packet);
      if (!header || header->channels < 1 || header->channels > 2
          || !TciStream::has_complete_float_payload (packet, header->length)
          || header->length % header->channels || frame < 0 || channel < 0
          || quint32 (channel) >= header->channels
          || quint32 (frame) >= header->length / header->channels)
        {
          QTest::qFail ("Invalid TCI audio sample range", __FILE__, __LINE__);
          return std::numeric_limits<float>::quiet_NaN ();
        }
      auto const offset = TciStream::HeaderSize
        + (quint64 (frame) * header->channels + quint32 (channel)) * sizeof (float);
      return TciStream::read_float (packet.constData () + offset);
    }

    double rms (int first = 0, int count = -1) const
    {
      auto const header = TciStream::read_header (packet);
      if (!header || header->channels < 1 || header->channels > 2
          || !TciStream::has_complete_float_payload (packet, header->length)
          || header->length % header->channels || first < 0
          || quint32 (first) > header->length / header->channels)
        {
          QTest::qFail ("Invalid TCI audio RMS range", __FILE__, __LINE__);
          return std::numeric_limits<double>::quiet_NaN ();
        }
      auto const remaining = int (header->length / header->channels) - first;
      if (count < 0) count = remaining;
      if (count <= 0 || count > remaining)
        {
          QTest::qFail ("Invalid TCI audio RMS sample count", __FILE__, __LINE__);
          return std::numeric_limits<double>::quiet_NaN ();
        }
      double energy {0};
      for (int i = first; i < first + count; ++i) energy += sample (i) * sample (i);
      return std::sqrt (energy / count);
    }

  private:
    void record_trace (QString const& stage, qint64 bytes, qint64 expected = -1)
    {
      if (!tracing_ || trace_.size () >= 8) return;
      auto entry = QStringLiteral ("%1 ms %2 bytes=%3").arg (elapsed_.elapsed ()).arg (stage).arg (bytes);
      if (expected >= 0) entry += QStringLiteral ("/%1").arg (expected);
      trace_.append (entry);
    }

    RigHarness& harness_;
    unsigned sequence_ {100};
    int pulls_ {0};
    QString diagnostics_;
    QStringList trace_;
    QElapsedTimer elapsed_;
    bool tracing_ {false};

  public:
    State requested;
    bool active {false};
    TxEvidence::TxStartSnapshot commitment;
    TxEvidence::TxRawPlayoutSnapshot playout;
    QByteArray packet;
    int packets {0};
  };
}

// The TCI object references application-owned DSP globals through wsjt_qt.
dec_data_t& dec_data = test_dec_data;
int volatile itone[MAX_NUM_SYMBOLS] {};
int volatile icw[NUM_CW_SYMBOLS] {};

float gran ()
{
  return 0.0f;
}

// VFO commands the client sent with these arguments since a transcript position.
template <typename Harness, typename Position>
static int vfo_sends (Harness& harness, Position start, QStringList const& args)
{
  int sends {0};
  for (auto const& attempt : harness.server ().messages (Direction::ClientToServer,
                                                         QStringLiteral ("vfo")))
    if (attempt.ordinal >= static_cast<quint64> (start) && has_args (attempt, args)) ++sends;
  return sends;
}

class TestTciTransceiverCharacterization final
  : public QObject
{
  Q_OBJECT

private:
  static bool start_with_split_reply (RigHarness& harness)
  {
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    auto const first_report = rig.split_report_serial_;
    auto& server = harness.server ();
    auto const first_message = server.transcript ().size ();
    if (!harness.start ()) return false;

    // Online can be published before the startup split reply reaches the parser.
    return server.wait_for ([&] {
      auto const command = message_index (
        server, first_message, Direction::ClientToServer, QStringLiteral ("split_enable"),
        [] (Message const& message) {return has_args (message, {"false"});});
      if (command < 0) return false;
      auto const reply = message_index (
        server, command + 1, Direction::ServerToClient, QStringLiteral ("split_enable"),
        [] (Message const& message) {return has_args (message, {"0", "false"});});
      if (reply < 0) return false;

      auto serial = first_report;
      for (auto i = first_message; i <= reply; ++i)
        {
          auto const& message = server.transcript ().at (i);
          if (message.direction == Direction::ServerToClient && message.verb == "split_enable")
            ++serial;
        }
      return rig.split_report_serial_ >= serial;
    }, 5000);
  }

private slots:
  void initTestCase ()
  {
    Logger::disable ();
    qRegisterMetaType<Transceiver::TransceiverState> ();
  }

  void init ()
  {
    std::fill_n (itone, MAX_NUM_SYMBOLS, 0);
  }

  void delivers_offset_iq_payload_to_direct_receiver ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    TciStream::Header header {};
    header.type = TciStream::IqStream;
    header.receiver = 1;
    header.length = 2;
    float const expected[] {0.25f, -0.75f};
    alignas (TciStream::Header) char storage[2 + sizeof (header) + sizeof (expected)];
    auto * bytes = storage + 2;
    std::memcpy (bytes, &header, sizeof (header));
    std::memcpy (bytes + sizeof (header), expected, sizeof (expected));
    auto const frame = QByteArray::fromRawData (bytes, sizeof (header) + sizeof (expected));

    rig.onBinaryReceived (frame);
    int calls = 0;
    connect (&rig, &TCITransceiver::sendIqData, this,
             [&] (int receiver, quint32 count, float * samples, bool first) {
               ++calls;
               QCOMPARE (receiver, 1);
               QCOMPARE (count, 2u);
               QVERIFY (!first);
               QVERIFY (quintptr (samples) % alignof (float) == 0);
               QCOMPARE (samples[0], expected[0]);
               QCOMPARE (samples[1], expected[1]);
             }, Qt::DirectConnection);
    rig.onBinaryReceived (frame);
    QCOMPARE (calls, 1);
  }

  void tune_starts_independently_of_period_data ()
  {
    QTest::addColumn<qint64> ("now");
    QTest::addColumn<double> ("period");
    QTest::newRow ("cold-jtty-late") << qint64 (90000) << 120.0;
    QTest::newRow ("cold-jtty-early") << qint64 (100) << 120.0;
    QTest::newRow ("inherited-ft8-period") << qint64 (90000) << 15.0;
  }

  void tune_starts_independently_of_period ()
  {
    QFETCH (qint64, now);
    QFETCH (double, period);
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    AudioProbe audio {harness};
    audio.start (tune_request (), period);
    QVERIFY2 (harness.state ().ptt (), qPrintable (harness.diagnostics ()));
    QVERIFY (audio.active);
    QCOMPARE (audio.commitment.committed_end_sample, qint64 (-1));
    QVERIFY (!audio.commitment.target_known);
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QVERIFY2 (audio.rms (256) > 0.6, "Tune must produce audio even late in a 120-second cycle");
    QVERIFY (audio.rms (0, 32) < 0.03);
    QVERIFY (audio.active);
    QVERIFY (harness.stop ());
    QVERIFY (!audio.active);
  }

  void tune_continues_beyond_message_limit ()
  {
    qint64 now {100};
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    audio.start (tune_request ());
    qint64 frames {0};
    while (frames < 9999 * 384 + 48000)
      {
        now += 1000;
        QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
        frames += 4096;
        QVERIFY (audio.rms (256) > 0.69);
        QVERIFY (audio.rms (256) < 0.72);
        QVERIFY (audio.active);
        QCOMPARE (audio.playout.successfully_written_frames, frames);
        QCOMPARE (audio.playout.elapsed_usecs, (now - 100) * 1000);
        QCOMPARE (audio.playout.source_total_frames, qint64 (-1));
      }
    QCOMPARE (audio.commitment.committed_end_sample, qint64 (-1));
  }

  void tune_metadata_and_channels_data ()
  {
    QTest::addColumn<int> ("channels");
    QTest::addColumn<bool> ("synchronize");
    QTest::addColumn<bool> ("fast");
    QTest::addColumn<double> ("spacing");
    QTest::newRow ("mono-unsynchronized") << 1 << false << false << 0.0;
    QTest::newRow ("stereo-synchronized") << 2 << true << false << 0.0;
    QTest::newRow ("mono-fast-negative-spacing") << 1 << true << true << -3.0;
    QTest::newRow ("stereo-fast-negative-spacing") << 2 << false << true << -3.0;
  }

  void tune_metadata_and_channels ()
  {
    QFETCH (int, channels);
    QFETCH (bool, synchronize);
    QFETCH (bool, fast);
    QFETCH (double, spacing);
    qint64 now {90000};
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    auto request = tune_request ();
    request.symbols_length = 0;
    request.cw_id = {1, 0, 1};
    request.fast_mode = fast;
    request.synchronize = synchronize;
    request.tone_spacing = spacing;
    itone[0] = 2;
    std::fill_n (foxcom_.wave, 4096, 0.0f);
    audio.start (request);
    QVERIFY2 (audio.pull (1024, channels), qPrintable (audio.diagnostics ()));
    QVERIFY (audio.rms (0, 32) < 0.03);
    double constexpr two_pi = 6.2831853071795864769;
    double const frequency = request.frequency_hz
      + 2 * (spacing == 0 ? 12000.0 / request.frames_per_symbol : spacing);
    for (int i = 256; i < 1024; ++i)
      {
        auto const expected = 0.999 * std::sin (two_pi * frequency * (i + 1) / 48000);
        QVERIFY (std::abs (audio.sample (i) - expected) < 0.0001);
        if (channels == 2) QCOMPARE (audio.sample (i, 1), audio.sample (i));
      }
    audio.requested.trfrequency (1800);
    audio.requested.txvolume (9);
    audio.apply ();
    QVERIFY2 (audio.pull (1024, channels), qPrintable (audio.diagnostics ()));
    for (int i = 0; i < 1024; ++i)
      {
        auto const phase = two_pi * (frequency * 1024 + (frequency + 300) * (i + 1)) / 48000;
        QVERIFY (std::abs (audio.sample (i) - 0.999 * 0.64 * std::sin (phase)) < 0.0001);
      }
    QVERIFY (audio.active);
    QCOMPARE (audio.commitment.committed_end_sample, qint64 (-1));
  }

  void tune_stop_restart_preserves_jtty_queue ()
  {
    qint64 now {90000};
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    int progress_count {0};
    int drain_count {0};
    TxAudioQueueProgress progress;
    connect (&harness.rig (), &Transceiver::jtty_progress, &audio,
             [&] (TxAudioQueueProgress const& value) {progress = value; ++progress_count;});
    connect (&harness.rig (), &Transceiver::jtty_drained, &audio,
             [&] (TxAudioQueueDrainState const&) {++drain_count;});
    QVector<qint16> pcm {12000, -12000, 6000, -6000};
    TxAudioQueueEpoch const epoch {1};
    harness.rig ().clear_jtty_pcm (epoch);
    harness.rig ().enqueue_jtty_pcm (
      QByteArray (reinterpret_cast<char const *> (pcm.constData ()), pcm.size () * sizeof (qint16)), epoch, 1);
    audio.start (tune_request ());
    for (int i = 0; i < 8; ++i)
      {
        now += 1000;
        QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
        QVERIFY (audio.rms (256) > 0.6);
        QVERIFY (QMetaObject::invokeMethod (&harness.rig (), "poll_jtty_drain", Qt::DirectConnection));
        QCOMPARE (audio.playout.source_total_frames, qint64 (-1));
      }
    QCOMPARE (progress_count, 0);
    QCOMPARE (drain_count, 0);
    audio.requested.tune (false);
    audio.apply ();
    QVERIFY (!audio.active);
    QCOMPARE (audio.playout.state, TxEvidence::TxBackendState::Idle);
    QCOMPARE (audio.playout.source_total_frames, qint64 (-1));
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QCOMPARE (audio.rms (), 0.0);
    audio.requested.tx_audio (false);
    audio.apply ();
    audio.start (tune_request ());
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QVERIFY (audio.rms (256) > 0.6);
    audio.requested.tx_audio (false);
    audio.apply ();
    QVERIFY (!audio.active);
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QCOMPARE (audio.rms (), 0.0);
    audio.stop ();

    auto request = tune_request ();
    request.tuning = false;
    audio.start (request);
    now += 1000;
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    for (int i = 0; i < pcm.size (); ++i)
      QVERIFY (std::abs (audio.sample (i) - 0.999 * pcm[i] / 32767) < 0.00004);
    QCOMPARE (audio.rms (pcm.size ()), 0.0);
    QCOMPARE (audio.playout.source_served_frames, qint64 (pcm.size ()));
    QCOMPARE (audio.playout.source_total_frames, qint64 (pcm.size ()));
    for (int i = 0; i < 6; ++i) QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QVERIFY (QMetaObject::invokeMethod (&harness.rig (), "poll_jtty_drain", Qt::DirectConnection));
    QCOMPARE (drain_count, 1);
    QVERIFY (progress_count > 0);
    QCOMPARE (progress.served_samples, qint64 (pcm.size ()));
    audio.stop ();
    audio.start (tune_request ());
    QVERIFY (audio.active);
    harness.server ().send_text (QStringLiteral ("stop"));
    QVERIFY (harness.server ().wait_for ([&] {return !audio.active;}, 1000));
    QVERIFY (!audio.active);
  }

  void tune_preserves_pending_jtty_drain ()
  {
    qint64 now {100};
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    int drain_count {0};
    TxAudioQueueDrainState drain;
    connect (&harness.rig (), &Transceiver::jtty_drained, &audio,
             [&] (TxAudioQueueDrainState const& value) {drain = value; ++drain_count;});
    TxAudioQueueEpoch const epoch {7};
    qint16 const pcm {12000};
    harness.rig ().clear_jtty_pcm (epoch);
    harness.rig ().enqueue_jtty_pcm (
      QByteArray (reinterpret_cast<char const *> (&pcm), sizeof (pcm)), epoch, 1);
    auto request = tune_request ();
    request.tuning = false;
    audio.start (request);

    QByteArray chrono (int (TciStream::HeaderSize), '\0');
    auto * header = TciStream::header (&chrono);
    header->sampleRate = 48000;
    header->format = TciStream::Float32Format;
    header->type = TciStream::TxChrono;
    header->length = 8192;
    header->channels = 2;
    // Keep the drain ready without dispatching the timer that delivers it.
    for (int i = 0; i < 6; ++i)
      QVERIFY (QMetaObject::invokeMethod (&harness.rig (), "onBinaryReceived",
                                          Qt::DirectConnection, Q_ARG (QByteArray, chrono)));
    audio.stop ();
    audio.start (tune_request ());
    QVERIFY (QMetaObject::invokeMethod (&harness.rig (), "poll_jtty_drain", Qt::DirectConnection));
    QCOMPARE (drain_count, 0);
    audio.stop ();
    audio.start (request);
    QVERIFY (QMetaObject::invokeMethod (&harness.rig (), "poll_jtty_drain", Qt::DirectConnection));
    QCOMPARE (drain_count, 1);
    QCOMPARE (drain.epoch.value (), epoch.value ());
    QCOMPARE (drain.total_at_drain, qint64 (1));
    QVERIFY (QMetaObject::invokeMethod (&harness.rig (), "poll_jtty_drain", Qt::DirectConnection));
    QCOMPARE (drain_count, 1);
  }

  void timed_messages_use_the_transmit_period_data ()
  {
    QTest::addColumn<QString> ("mode");
    QTest::addColumn<double> ("receivePeriod");
    QTest::addColumn<qint64> ("now");
    QTest::addColumn<bool> ("synchronize");
    QTest::addColumn<int> ("silent");
    QTest::addColumn<int> ("offset");
    QTest::newRow ("early-synchronized") << QString {"FT8"} << 15.0 << qint64 (100) << true << 19200 << 0;
    QTest::newRow ("late-synchronized") << QString {"FT8"} << 15.0 << qint64 (1000) << true << 0 << 24000;
    QTest::newRow ("late-unsynchronized") << QString {"FT8"} << 15.0 << qint64 (1000) << false << 0 << 24000;
    QTest::newRow ("early-unsynchronized") << QString {"FT8"} << 15.0 << qint64 (100) << false << 0 << 0;
    QTest::newRow ("ft4-stale-receive-period") << QString {"FT4"} << 120.0 << qint64 (7900) << true << 0 << 4800;
    QTest::newRow ("ft8-stale-receive-period") << QString {"FT8"} << 120.0 << qint64 (15600) << true << 0 << 4800;
  }

  void timed_messages_use_the_transmit_period ()
  {
    QFETCH (QString, mode);
    QFETCH (double, receivePeriod);
    QFETCH (qint64, now);
    QFETCH (bool, synchronize);
    QFETCH (int, silent);
    QFETCH (int, offset);
    TxEvidence::TxRequest request;
    request.mode = mode;
    request.synchronize = synchronize;
    if (mode == "FT4")
      {
        request.symbols_length = 105;
        request.frames_per_symbol = 576;
        request.tone_spacing = -2.0;
      }
    request.tr_period_s = mode == "FT4" ? 7.5 : 15.0;
    auto const endpoint = qint64 (request.symbols_length * 4 * request.frames_per_symbol);
    for (int i = 0; i <= endpoint; ++i) foxcom_.wave[i] = 0.2f + 0.1f * (i % 17) / 16;
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    audio.start (request, receivePeriod);
    QCOMPARE (audio.commitment.committed_end_sample, silent + endpoint - offset);
    QVERIFY (audio.commitment.target_known);
    qint64 position {0};
    while (position < silent + endpoint - offset + 8192)
      {
        QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
        for (int i = 0; i < 4096; ++i)
          {
            qint64 const source = position + i - silent + offset;
            double const expected = position + i < silent || source > endpoint
              ? 0 : 0.999 * foxcom_.wave[source];
            QVERIFY (std::abs (audio.sample (i) - expected) < 0.00004);
          }
        position += 4096;
      }
    QCOMPARE (audio.rms (), 0.0);
    audio.stop ();
    QVERIFY (!audio.active);
  }

  void fast_message_retains_fade_and_finite_ending ()
  {
    qint64 now {0};
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    TxEvidence::TxRequest request;
    request.mode = "MSK144";
    request.frames_per_symbol = 6;
    request.symbols_length = 144;
    request.tone_spacing = 0;
    request.fast_mode = true;
    request.tr_period_s = 3;
    request.synchronize = false;
    audio.start (request, 15);
    QCOMPARE (audio.commitment.committed_end_sample, qint64 (120000));
    for (int i = 0; i < 29; ++i) QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QVERIFY (audio.rms () > 0.69);
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QVERIFY (audio.rms (0, 256) > 0.69);
    QVERIFY (audio.rms (960, 256) < 0.01);
    QCOMPARE (audio.rms (1217), 0.0);
    QVERIFY2 (audio.pull (), qPrintable (audio.diagnostics ()));
    QCOMPARE (audio.rms (), 0.0);
  }

  void message_cw_continuation_finishes ()
  {
    qint64 now {999};
    RigHarness harness {clocked_rig_factory (now)};
    QVERIFY (harness.listen ());
    QVERIFY (harness.start ());
    AudioProbe audio {harness};
    TxEvidence::TxRequest request;
    request.mode = "JT9";
    request.frames_per_symbol = 384;
    request.symbols_length = 1;
    request.tone_spacing = 0;
    request.cw_id = {1, 1};
    audio.start (request);
    QCOMPARE (audio.commitment.committed_end_sample, qint64 (-1));
    QVERIFY2 (audio.pull (48), qPrintable (audio.diagnostics ()));
    QCOMPARE (audio.rms (), 0.0);
    QVERIFY2 (audio.pull (1537), qPrintable (audio.diagnostics ()));
    QVERIFY (audio.rms (256) > 0.6);
    QVERIFY2 (audio.pull (4096), qPrintable (audio.diagnostics ()));
    QVERIFY (audio.rms (2048) > 0.6);
    QVERIFY (audio.active);
    QVERIFY2 (audio.pull (2048), qPrintable (audio.diagnostics ()));
    QVERIFY (!audio.active);
    QCOMPARE (audio.playout.state, TxEvidence::TxBackendState::Idle);
    QCOMPARE (audio.rms (1023), 0.0);
  }

  void startup_waits_for_power_after_ready_data ()
  {
    QTest::addColumn<QString> ("greeting_end");
    QTest::addColumn<int> ("start_delay_ms");
    QTest::addColumn<QString> ("interim_message");
    QTest::newRow ("start-before-ready") << QStringLiteral ("start;ready;") << -1 << QString {};
    QTest::newRow ("ready-before-start-same-frame") << QStringLiteral ("ready;start;") << -1 << QString {};
    QTest::newRow ("ready-before-start-separate-frames") << QStringLiteral ("ready;") << 50 << QString {};
    QTest::newRow ("repeated-ready-before-start") << QStringLiteral ("ready;") << 50 << QStringLiteral ("ready;");
    QTest::newRow ("stop-before-start") << QStringLiteral ("ready;") << 50 << QStringLiteral ("stop;");
    QTest::newRow ("start-without-ready") << QStringLiteral ("start;") << -1 << QString {};
  }

  void startup_waits_for_power_after_ready ()
  {
    QFETCH (QString, greeting_end);
    QFETCH (int, start_delay_ms);
    QFETCH (QString, interim_message);
    auto greeting = TciSimScript::greeting_messages (TciSimGreeting::Thetis);
    greeting.removeAll (QStringLiteral ("start"));
    greeting.removeAll (QStringLiteral ("ready"));
    auto const initial_frame = greeting.join (';') + ';' + greeting_end;
    RigHarness harness;
    harness.set_startup_handler (
      [initial_frame, start_delay_ms, interim_message] (TciSimServer& server)
      {
        server.send_text (initial_frame);
        if (!interim_message.isEmpty ())
          server.send_text_later (interim_message, 10);
        if (start_delay_ms >= 0)
          server.send_text_later (QStringLiteral ("start;"), start_delay_ms);
      });
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QVERIFY (harness.state ().online ());
    QCOMPARE (harness.failure_count (), 0);
  }

  void startup_without_power_remains_offline ()
  {
    RigHarness harness;
    harness.set_startup_handler ([] (TciSimServer& server)
      {
        server.send_text (QStringLiteral ("protocol:Thetis,1.6;ready;"));
        server.send_text_later (QStringLiteral ("ready;"), 20);
      });
    QVERIFY (harness.listen ());
    QElapsedTimer elapsed;
    elapsed.start ();
    QVERIFY (!harness.start ());
    QVERIFY2 (harness.diagnostics ().contains ("failure=TCI SDR is not switched on"),
              qPrintable (harness.diagnostics ()));
    QVERIFY (!harness.state ().online ());
    QCOMPARE (harness.server ().count (Direction::ClientToServer, "start"), 0);
    QVERIFY (elapsed.elapsed () < 4000);
  }

  void startup_can_request_power_after_ready ()
  {
    RigHarness harness {legacy_rig_factory (rig__power)};
    harness.set_startup_handler ([] (TciSimServer& server)
      {
        auto greeting = TciSimScript::greeting_messages (TciSimGreeting::Thetis);
        greeting.removeAll (QStringLiteral ("start"));
        server.send_text (greeting.join (';') + ';');
      });
    harness.set_command_handler ([&harness] (QString const& verb, QStringList const&, int)
      {
        if (verb != "start") return false;
        harness.server ().send_text (QStringLiteral ("ready;"));
        harness.server ().send_text_later (QStringLiteral ("start;"), 50);
        return true;
      });
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QVERIFY (harness.state ().online ());
    QCOMPARE (harness.failure_count (), 0);
    QCOMPARE (harness.server ().count (Direction::ClientToServer, "start"), 1);
  }

  void startup_disconnect_before_power_remains_offline ()
  {
    RigHarness harness;
    harness.set_startup_handler ([] (TciSimServer& server)
      {
        server.send_text (QStringLiteral ("protocol:Thetis,1.6;ready;"));
        QTimer::singleShot (20, &server, [&server] {server.close_client ();});
      });
    QVERIFY (harness.listen ());
    QVERIFY (!harness.start ());
    QVERIFY (!harness.state ().online ());
    QCOMPARE (harness.failure_count (), 1);
    auto const diagnostics = harness.diagnostics ();
    QVERIFY2 (diagnostics.contains ("failure=TCI connection closed during startup")
              || diagnostics.contains ("failure=TCI websocket error: RemoteHostClosed"),
              qPrintable (diagnostics));
  }

  void startup_adopts_greeting_and_preserves_framing ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));

    auto const& server = harness.server ();
    QCOMPARE (server.connection_count (), 1);
    QCOMPARE (harness.state ().frequency (), initial_frequency);
    QCOMPARE (harness.state ().tx_frequency (), Frequency {0});
    QCOMPARE (harness.state ().mode (), Transceiver::DIG_U);
    QVERIFY (!harness.state ().split ());

    auto const& frames = server.frames ();
    QVERIFY (!frames.isEmpty ());
    QCOMPARE (frames.first ().raw,
              TciSimScript::greeting_messages (TciSimGreeting::Thetis).join (';')
                + ';');

    auto const device = message_index (server, 0, Direction::ServerToClient,
                                       QStringLiteral ("device"));
    auto const rx_vfo = message_index (server, device + 1, Direction::ServerToClient,
                                       QStringLiteral ("vfo"));
    auto const mode = message_index (server, rx_vfo + 1, Direction::ServerToClient,
                                     QStringLiteral ("modulation"));
    auto const ready = message_index (server, mode + 1, Direction::ServerToClient,
                                      QStringLiteral ("ready"));
    QVERIFY2 (device >= 0 && rx_vfo > device && mode > rx_vfo
              && ready > mode,
              qPrintable (harness.diagnostics ()));
  }

  void queued_playout_snapshots_preserve_source_identity_across_restarts ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));

    QVector<TxEvidence::TxStartSnapshot> commitments;
    QVector<TxEvidence::TxRawPlayoutSnapshot> snapshots;
    QObject receiver;
    qRegisterMetaType<TxEvidence::TxRawPlayoutSnapshot> ();
    connect (&harness.rig (), &Transceiver::txSourceCommitted, &receiver,
             [&] (TxEvidence::TxStartSnapshot const& snapshot) {
               commitments.append (snapshot);
             });
    connect (&harness.rig (), &Transceiver::rawTxPlayoutSnapshot, &receiver,
             [&] (TxEvidence::TxRawPlayoutSnapshot const& snapshot) {
               snapshots.append (snapshot);
             }, Qt::QueuedConnection);

    auto requested = state_from (harness);
    requested.period (15.0);
    requested.synchronize (false);
    requested.tx_session_id (TxEvidence::TxSessionId {101});
    requested.tx_generation (TxEvidence::TxGeneration {201});
    requested.tx_audio (true);
    harness.set_now (requested, 80);
    requested.tx_audio (false);
    requested.quick (true);
    harness.set_now (requested, 81);
    requested.tx_session_id (TxEvidence::TxSessionId {102});
    requested.tx_generation (TxEvidence::TxGeneration {202});
    requested.tx_audio (true);
    harness.set_now (requested, 82);
    requested.tx_audio (false);
    harness.set_now (requested, 83);

    QCOMPARE (commitments.size (), 2);
    QVERIFY (harness.server ().wait_for ([&] {return snapshots.size () >= 4;}, 1000));
    QCOMPARE (snapshots.size (), 4);
    for (int index = 0; index != 4; ++index)
      {
        auto const& snapshot = snapshots.at (index);
        auto const& commitment = commitments.at (index / 2);
        QCOMPARE (snapshot.context.session_id, commitment.session_id);
        QCOMPARE (snapshot.context.generation, commitment.generation);
        QVERIFY (snapshot.context.isValid ());
        QCOMPARE (snapshot.start_event, index % 2 == 0);
        QCOMPARE (snapshot.state, index % 2 == 0
                  ? TxEvidence::TxBackendState::Active : TxEvidence::TxBackendState::Idle);
        QCOMPARE (snapshot.tier, TxEvidence::TxPlayoutTier::DeadReckoning);
      }
    QCOMPARE (snapshots.at (0).context.session_id, TxEvidence::TxSessionId {101});
    QCOMPARE (snapshots.at (2).context.session_id, TxEvidence::TxSessionId {102});
    QCOMPARE (snapshots.at (0).backend_start_sequence, snapshots.at (1).backend_start_sequence);
    QCOMPARE (snapshots.at (2).backend_start_sequence, snapshots.at (3).backend_start_sequence);
    QVERIFY (snapshots.at (2).backend_start_sequence > snapshots.at (0).backend_start_sequence);
    QCOMPARE (harness.failure_count (), 0);
  }

  void rx_vfo_acknowledgement_precedes_dependent_mode ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));

    Frequency constexpr target {14074100};
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb == QStringLiteral ("vfo") && args == QStringList {"0", "0", "14074100"})
          {
            harness.server ().send_text_later (
              QStringLiteral ("unexpected:payload;vfo:1,0,14074100"), 5);
            harness.server ().send_text_later (QStringLiteral ("vfo:0,0,14074100"), 30);
            return true;
          }
        return false;
      });

    auto requested = state_from (harness);
    requested.frequency (target);
    requested.mode (Transceiver::USB);
    auto const update_cursor = harness.set (requested, 10);
    QVERIFY2 (harness.wait_for_state (
      update_cursor, 10,
      [] (State const& state)
      {
        return state.frequency () == target && state.mode () == Transceiver::USB;
      }), qPrintable (harness.diagnostics ()));

    auto const& server = harness.server ();
    auto const vfo_command = message_index (
      server, operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14074100"});});
    auto const vfo_ack = message_index (
      server, vfo_command + 1, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14074100"});});
    auto const mode_command = message_index (
      server, operation_start, Direction::ClientToServer, QStringLiteral ("modulation"),
      [] (Message const& message) {return has_args (message, {"0", "usb"});});
    QVERIFY2 (vfo_command >= 0 && vfo_ack > vfo_command && mode_command > vfo_ack,
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.state ().frequency (), target);
    QCOMPARE (harness.state ().mode (), Transceiver::USB);

    auto const vfo_count = server.count (Direction::ClientToServer,
                                         QStringLiteral ("vfo"));
    auto const mode_count = server.count (Direction::ClientToServer,
                                          QStringLiteral ("modulation"));
    QTest::qWait (75);
    QCOMPARE (server.count (Direction::ClientToServer, QStringLiteral ("vfo")),
              vfo_count);
    QCOMPARE (server.count (Direction::ClientToServer,
                            QStringLiteral ("modulation")), mode_count);
  }

  void unsolicited_mode_survives_frequency_maintenance_until_explicit_restore ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto digital = state_from (harness);
    digital.mode (Transceiver::DIG_U);
    auto cursor = harness.set (digital, 10);
    QVERIFY2 (harness.wait_for_state (cursor, 10, [] (State const& state) {
      return state.mode () == Transceiver::DIG_U;
    }), qPrintable (harness.diagnostics ()));
    QTest::qWait (1600);
    auto& server = harness.server ();
    auto const mode_commands = server.count (Direction::ClientToServer, "modulation");
    QSignalSpy statuses {&harness.rig (), &Transceiver::mode_status};
    server.send_text ("modulation:0,cw");
    QVERIFY2 (harness.wait_for_current_state ([] (State const& state) {
      return state.mode () == Transceiver::CW;
    }, 2000), qPrintable (harness.diagnostics ()));
    QCOMPARE (server.count (Direction::ClientToServer, "modulation"), mode_commands);
    QVERIFY (!statuses.isEmpty ());
    auto const observed = qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0));
    QCOMPARE (observed.kind, Transceiver::ModeStatusKind::Observed);
    QCOMPARE (observed.mode, Transceiver::CW);

    auto correction = state_from (harness);
    correction.frequency (correction.frequency () + 1);
    correction.mode (Transceiver::UNK);
    cursor = harness.set (correction, 11);
    QVERIFY2 (harness.wait_for_state (cursor, 11, [&] (State const& state) {
      return state.frequency () == correction.frequency () && state.mode () == Transceiver::CW;
    }), qPrintable (harness.diagnostics ()));
    QCOMPARE (server.count (Direction::ClientToServer, "modulation"), mode_commands);

    digital = state_from (harness);
    digital.mode (Transceiver::DIG_U);
    cursor = harness.set (digital, 12);
    QVERIFY2 (harness.wait_for_state (cursor, 12, [] (State const& state) {
      return state.mode () == Transceiver::DIG_U;
    }), qPrintable (harness.diagnostics ()));
    QCOMPARE (server.count (Direction::ClientToServer, "modulation"), mode_commands + 1);
    QCOMPARE (harness.failure_count (), 0);
  }

  void mode_preparation_conflict_keeps_connection_available_for_recovery ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& server = harness.server ();
    server.send_text ("modulation:0,cw");
    QVERIFY2 (harness.wait_for_current_state ([] (State const& state) {
      return state.mode () == Transceiver::CW;
    }, 2000), qPrintable (harness.diagnostics ()));
    QSignalSpy statuses {&harness.rig (), &Transceiver::mode_status};
    harness.set_command_handler ([&server] (QString const& verb, QStringList const&, int) {
      if (verb != "modulation") return false;
      server.send_text_later ("modulation:0,cw", 10);
      return true;
    });
    auto digital = state_from (harness);
    digital.mode (Transceiver::DIG_U);
    auto const command_start = server.count (Direction::ClientToServer, "modulation");
    harness.set (digital, 10);
    QVERIFY2 (server.wait_for ([&statuses] {
      if (statuses.isEmpty ()) return false;
      auto const status = qvariant_cast<Transceiver::ModeStatus> (statuses.last ().at (0));
      return status.kind == Transceiver::ModeStatusKind::Observed && status.mode == Transceiver::CW;
    }, 3000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), 0);
    QVERIFY (harness.state ().online ());
    QCOMPARE (server.count (Direction::ClientToServer, "modulation"), command_start + 1);
    QTest::qWait (600);
    QCOMPARE (server.count (Direction::ClientToServer, "modulation"), command_start + 1);
    QCOMPARE (harness.failure_count (), 0);

    harness.set_command_handler ({});
    digital = state_from (harness);
    digital.mode (Transceiver::DIG_U);
    auto const cursor = harness.set (digital, 11);
    QVERIFY2 (harness.wait_for_state (cursor, 11, [] (State const& state) {
      return state.mode () == Transceiver::DIG_U;
    }), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), 0);
    QVERIFY (harness.state ().online ());
  }

  void unacknowledged_rx_vfo_fails_boundedly_without_dependent_commands ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto const failure_cursor = harness.failure_count ();

    Frequency constexpr target {7074125};
    // Four misses for this frequency are already counted, so this one is the
    // fifth and fails the rig.
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.rx_miss_target_ = QStringLiteral ("7074125");
    rig.rx_unconfirmed_ = 4;
    rig.rx_miss_time_ = TCITransceiver::monotonic_ms ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo")
          && args == QStringList {"0", "0", "7074125"};
      });
    auto requested = state_from (harness);
    requested.frequency (target);
    requested.mode (Transceiver::USB);

    QElapsedTimer deadline;
    deadline.start ();
    harness.set (requested, 20);
    QVERIFY2 (harness.wait_for_failure (failure_cursor),
              qPrintable (harness.diagnostics ()));

    auto const& server = harness.server ();
    auto const attempts = server.messages (Direction::ClientToServer,
                                           QStringLiteral ("vfo"));
    int matching_attempts {0};
    for (auto const& attempt : attempts)
      {
        if (attempt.ordinal < static_cast<quint64> (operation_start)) continue;
        QVERIFY2 (has_args (attempt, {"0", "0", "7074125"}),
                  qPrintable (harness.diagnostics ()));
        ++matching_attempts;
      }
    QVERIFY2 (matching_attempts >= 1, qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (server, operation_start, Direction::ClientToServer,
                             QStringLiteral ("modulation")), -1);
    QVERIFY (deadline.elapsed () < 6000);
    QVERIFY (harness.failure_count () - failure_cursor <= 1);
    QVERIFY (harness.wait_for_current_state (
      [] (State const& state) {return !state.online ();}));

    auto const attempts_after_failure = matching_attempts;
    QTest::qWait (50);
    int attempts_after_wait {0};
    for (auto const& attempt : server.messages (Direction::ClientToServer,
                                                QStringLiteral ("vfo")))
      {
        if (attempt.ordinal >= static_cast<quint64> (operation_start)
            && has_args (attempt, {"0", "0", "7074125"}))
          {
            ++attempts_after_wait;
          }
      }
    QCOMPARE (attempts_after_wait, attempts_after_failure);
  }

  void scoped_scenario_cancels_script_before_shutdown_data ()
  {
    QTest::addColumn<bool> ("explicit_cancel");
    QTest::addColumn<int> ("delay");
    QTest::newRow ("cancel-queued") << true << 0;
    QTest::newRow ("scope-exit-queued") << false << 0;
    QTest::newRow ("cancel-delayed") << true << 60000;
    QTest::newRow ("scope-exit-delayed") << false << 60000;
  }

  void scoped_scenario_cancels_script_before_shutdown ()
  {
    QFETCH (bool, explicit_cancel);
    QFETCH (int, delay);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto calls = std::make_shared<int> (0);
    std::weak_ptr<int> script_lifetime;
    {
      ScopedRigScenario scenario {harness};
      auto script = std::make_shared<int> (0);
      script_lifetime = script;
      scenario.set_command_handler ([script, calls] (QString const&, QStringList const&, int) {
        ++*calls;
        return true;
      });
      scenario.later (delay, [script, calls] {++*calls;});
      script.reset ();
      QVERIFY (!script_lifetime.expired ());
      if (explicit_cancel) {
        scenario.cancel ();
        QVERIFY (script_lifetime.expired ());
        auto late_script = std::make_shared<int> (0);
        script_lifetime = late_script;
        scenario.later (delay, [late_script, calls] {++*calls;});
        scenario.set_command_handler ([late_script, calls] (QString const&, QStringList const&, int) {
          ++*calls;
          return true;
        });
        late_script.reset ();
        QVERIFY (script_lifetime.expired ());
      }
    }
    QVERIFY (script_lifetime.expired ());
    QVERIFY2 (harness.stop (), qPrintable (harness.diagnostics ()));
    QCOMPARE (*calls, 0);
  }

  void stale_split_report_does_not_complete_preparation_data ()
  {
    QTest::addColumn<bool> ("matching_reply");
    QTest::newRow ("matching-reply-follows") << true;
    QTest::newRow ("matching-reply-missing") << false;
  }

  void stale_split_report_does_not_complete_preparation ()
  {
    QFETCH (bool, matching_reply);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    struct Reports
    {
      bool stale_delivered {false};
      bool matching_delivered {false};
      bool ptt_seen {false};
      bool premature_ptt {false};
    };
    auto reports = std::make_shared<Reports> ();
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler (
      [&harness, &scenario, reports, matching_reply] (QString const& verb, QStringList const& args, int)
      {
        if (verb == "split_enable" && args == QStringList {"0"}) return true;
        if (verb == "split_enable" && args == QStringList {"0", "true"})
          {
            reports->stale_delivered = QMetaObject::invokeMethod (
              &harness.rig (), "onMessageReceived", Qt::DirectConnection,
              Q_ARG (QString, QStringLiteral ("split_enable:0,false;")));
            if (matching_reply)
              scenario.later (0, [rig = &harness.rig (), reports] {
                reports->matching_delivered = QMetaObject::invokeMethod (
                  rig, "onMessageReceived", Qt::DirectConnection,
                  Q_ARG (QString, QStringLiteral ("split_enable:0,true;")));
              });
            return true;
          }
        if (verb == "trx" && args == QStringList {"0", "true"})
          {
            reports->ptt_seen = true;
            reports->premature_ptt |= !reports->matching_delivered;
          }
        return false;
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.ptt (true);
    harness.set_now (requested, 30);
    QVERIFY (reports->stale_delivered);
    QVERIFY (!reports->premature_ptt);
    if (matching_reply)
      {
        QVERIFY2 (harness.failure_count () == 0, qPrintable (harness.diagnostics ()));
        QVERIFY (reports->matching_delivered);
        QVERIFY (reports->ptt_seen);
        QVERIFY (harness.state ().split ());
        QVERIFY (harness.state ().ptt ());
        QCOMPARE (harness.state ().tx_frequency (), Frequency {14076000});
      }
    else
      {
        QVERIFY (harness.failure_count () > 0);
        QVERIFY (!reports->ptt_seen);
      }
  }

  void opposite_split_command_requires_preparation_data ()
  {
    QTest::addColumn<bool> ("desired");
    QTest::addColumn<bool> ("expired");
    QTest::newRow ("enable-active") << true << false;
    QTest::newRow ("enable-expired") << true << true;
    QTest::newRow ("disable-active") << false << false;
    QTest::newRow ("disable-expired") << false << true;
  }

  void opposite_split_command_requires_preparation ()
  {
    QFETCH (bool, desired);
    QFETCH (bool, expired);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    struct Reports {int setters {0}; int queries {0}; bool last_value {false};};
    auto reports = std::make_shared<Reports> ();
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler ([reports] (QString const& verb, QStringList const& args, int) {
      if (verb != "split_enable") return false;
      if (args.size () == 2) {
        ++reports->setters;
        reports->last_value = args.at (1) == "true";
        return true;
      }
      if (args == QStringList {"0"}) ++reports->queries;
      return false;
    });
    rig.requested_split_ = !desired;
    QVERIFY (QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("split_enable:0,%1;").arg (desired ? "true" : "false"))));
    QTRY_COMPARE_WITH_TIMEOUT (reports->setters, 1, 5000);
    QCOMPARE (reports->last_value, !desired);
    QCOMPARE (rig.split_, desired);
    if (expired) {
      rig.split_correction_throttle_->start (10000);
      QVERIFY (QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
        Q_ARG (QString, QStringLiteral ("split_enable:0,%1;split_enable:0,%2;")
          .arg (desired ? "false" : "true", desired ? "true" : "false"))));
      QCOMPARE (rig.split_, desired);
      rig.split_correction_throttle_->stop ();
      QVERIFY (QMetaObject::invokeMethod (rig.split_correction_throttle_, "timeout", Qt::DirectConnection));
    } else rig.split_correction_throttle_->start (210);
    QCOMPARE (rig.split_correction_throttle_->isActive (), !expired);
    rig.do_tx_frequency (desired ? 14076000 : 0, Transceiver::UNK, false);
    QCOMPARE (reports->setters, 2);
    QCOMPARE (reports->queries, 1);
    QCOMPARE (reports->last_value, desired);
    QCOMPARE (rig.state ().split (), desired);
  }

  void split_disconnect_fails_frequency_request_data ()
  {
    QTest::addColumn<bool> ("desired");
    QTest::newRow ("enable") << true;
    QTest::newRow ("disable") << false;
  }

  void split_disconnect_fails_frequency_request ()
  {
    using namespace RigFrequency;
    QFETCH (bool, desired);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.split_ = !desired;
    rig.update_split (!desired);
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    bool query_seen {false};
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler ([&harness, &query_seen] (QString const& verb, QStringList const& args, int) {
      if (verb != "split_enable") return false;
      if (args == QStringList {"0"}) {
        query_seen = true;
        harness.server ().close_client ();
      }
      return true;
    });
    auto requested = state_from (harness);
    auto const target = desired ? Frequency {14076000} : Frequency {0};
    requested.tx_frequency (target);
    requested.split (desired);
    requested.frequency_request ({10, 503, Path::Tx, target});
    harness.set_now (requested, 32);
    QVERIFY (query_seen);
    QVERIFY (!rig.inConnected);
    QVERIFY (!results.isEmpty ());
    auto const result = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (result.request.id, quint64 {503});
    QCOMPARE (result.outcome, Outcome::Failed);
    QCOMPARE (harness.failure_count (), 1);
  }

  void split_power_off_defers_frequency_request_data ()
  {
    QTest::addColumn<bool> ("desired");
    QTest::newRow ("enable") << true;
    QTest::newRow ("disable") << false;
  }

  void split_power_off_defers_frequency_request ()
  {
    using namespace RigFrequency;
    QFETCH (bool, desired);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    QSignalSpy results {&rig, &Transceiver::frequency_result};
    Frequency constexpr split_frequency {14076000};
    if (!desired) {
      auto initial = state_from (harness);
      initial.tx_frequency (split_frequency);
      initial.split (true);
      initial.frequency_request ({10, 1, Path::Tx, split_frequency});
      harness.set_now (initial, 2);
      QVERIFY (!results.isEmpty ());
      QCOMPARE (qvariant_cast<Result> (results.last ().at (0)).outcome, Outcome::Established);
    }
    auto const retained = rig.state ().tx_frequency ();
    QCOMPARE (retained, desired ? Frequency {0} : split_frequency);
    QCOMPARE (rig.state ().split (), !desired);
    results.clear ();

    // A poll can tear down the rig and wake loop 5 independently of the stop message.
    rig.do_post_stop ();
    rig.split_confirm_timeout_ms_ = 30000;
    QSignalSpy expiries {rig.tci_timer5_, &QTimer::timeout};
    QTimer watchdog;
    watchdog.setSingleShot (true);
    connect (&watchdog, &QTimer::timeout, &rig, [&rig] {rig.abort_split_wait ();});
    bool setter_seen {false};
    bool stop_sent_during_wait {false};
    ScopedRigScenario scenario {harness};
    auto& server = harness.server ();
    scenario.set_command_handler ([&] (QString const& verb, QStringList const& args, int) {
      if (verb != "split_enable") return false;
      if (args == QStringList {"0", desired ? "true" : "false"}) setter_seen = true;
      if (args == QStringList {"0"} && setter_seen && !stop_sent_during_wait
          && rig.busy_split_ && rig.tci_loop5_->isRunning () && rig.tci_timer5_->isActive ()) {
        stop_sent_during_wait = true;
        server.send_text (QStringLiteral ("stop;"));
      }
      return true;
    });
    auto requested = state_from (harness);
    auto const target = desired ? split_frequency : Frequency {0};
    requested.tx_frequency (target);
    requested.split (desired);
    requested.frequency_request ({10, 2, Path::Tx, target});
    watchdog.start (5000);
    harness.set_now (requested, 3);
    QVERIFY (stop_sent_during_wait);
    QVERIFY (!rig._power_);
    QVERIFY2 (watchdog.isActive (), "The watchdog had to wake the split wait");
    watchdog.stop ();
    QCOMPARE (expiries.count (), 0);
    QVERIFY (rig.inConnected && server.client_connected ());
    QCOMPARE (harness.failure_count (), 0);
    QCOMPARE (results.count (), 2);
    QCOMPARE (qvariant_cast<Result> (results.first ().at (0)).outcome, Outcome::Pending);
    auto const result = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (result.request.generation, quint64 {10});
    QCOMPARE (result.request.id, quint64 {2});
    QCOMPARE (result.request.path, Path::Tx);
    QCOMPARE (result.request.target, target);
    QCOMPARE (result.outcome, Outcome::Deferred);
    QCOMPARE (result.basis, Basis::Retained);
    QCOMPARE (result.applied, retained);

    QVERIFY (QMetaObject::invokeMethod (&rig, "handle_timeout", Qt::DirectConnection));
    QCOMPARE (harness.failure_count (), 1);
    QVERIFY2 (server.wait_for ([&] {return server.client_disconnected ();}, 5000),
              qPrintable (harness.diagnostics ()));
  }

  void silent_split_confirmation_prevents_ptt ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.split_ = true;
    rig.last_sent_split_ = false;
    struct Reports {bool query {false}; bool ptt {false};};
    auto reports = std::make_shared<Reports> ();
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler ([&rig, &scenario, reports] (QString const& verb, QStringList const& args, int) {
      if (verb == "trx" && args == QStringList {"0", "true"}) reports->ptt = true;
      if (verb != "split_enable") return false;
      if (args == QStringList {"0"}) {
        reports->query = true;
        scenario.later (0, [&rig] {
          rig.tci_timer5_->stop ();
          QMetaObject::invokeMethod (rig.tci_timer5_, "timeout", Qt::DirectConnection);
        });
      }
      return true;
    });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.ptt (true);
    harness.set_now (requested, 31);
    QVERIFY (reports->query);
    QVERIFY (harness.failure_count () > 0);
    QVERIFY (!reports->ptt);
    scenario.cancel ();
  }

  void split_wait_requires_fresh_valid_converged_report_data ()
  {
    QTest::addColumn<int> ("reply");
    QTest::newRow ("cached-match-silent-server") << 0;
    QTest::newRow ("query-only-echo") << 1;
    QTest::newRow ("invalid-boolean") << 2;
    QTest::newRow ("contradictory-frame-then-match") << 3;
    QTest::newRow ("contradictory-frame-timeout") << 4;
    QTest::newRow ("expiry-then-match") << 5;
    QTest::newRow ("match-then-expiry") << 6;
  }

  void split_wait_requires_fresh_valid_converged_report ()
  {
    QFETCH (int, reply);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    struct Reports {bool query {false}; bool same_timer {false}; bool busy {false};};
    auto reports = std::make_shared<Reports> ();
    auto const serial = rig.split_report_serial_;
    rig.requested_split_ = true;
    rig.split_ = true;
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler ([&rig, &scenario, reports, reply] (QString const& verb, QStringList const& args, int) {
      if (verb != "split_enable") return false;
      if (args != QStringList {"0"}) return true;
      reports->query = true;
      reports->busy = rig.busy_split_ && rig.tci_timer5_->isActive ();
      auto const timer = rig.tci_timer5_->timerId ();
      auto deliver = [&rig] (QString const& report) {
        QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection, Q_ARG (QString, report));
      };
      if (reply == 1) deliver (QStringLiteral ("split_enable:0,true;"));
      if (reply == 2) deliver (QStringLiteral ("split_enable:0,invalid;"));
      if (reply == 3 || reply == 4) deliver (QStringLiteral ("split_enable:0,true;split_enable:0,false;"));
      if (reply != 1)
        scenario.later (0, [&rig, reports, reply, timer] {
          reports->same_timer = rig.tci_timer5_->isActive () && rig.tci_timer5_->timerId () == timer;
          if (reply >= 5) {
            auto match = [&rig] {
              QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
                Q_ARG (QString, QStringLiteral ("split_enable:0,true;")));
            };
            auto expire = [&rig] {
              rig.tci_timer5_->stop ();
              QMetaObject::invokeMethod (rig.tci_timer5_, "timeout", Qt::DirectConnection);
            };
            // Both callbacks complete before the waiting stack resumes.
            if (reply == 5) {expire (); match ();}
            else {match (); expire ();}
          } else if (reply == 3)
            QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
              Q_ARG (QString, QStringLiteral ("split_enable:0,true;")));
          else {
            rig.tci_timer5_->stop ();
            QMetaObject::invokeMethod (rig.tci_timer5_, "timeout", Qt::DirectConnection);
          }
        });
      return true;
    });
    auto const result = rig.rig_split ();
    QVERIFY (reports->query);
    QVERIFY (reports->busy);
    QCOMPARE (result, reply == 1 || reply == 3 || reply >= 5 ? TCITransceiver::SplitWait::Observed : TCITransceiver::SplitWait::Timeout);
    if (reply != 1) QVERIFY (reports->same_timer);
    if (reply <= 0 || reply == 2) QCOMPARE (rig.split_report_serial_, serial);
    QVERIFY (!rig.busy_split_);
    QVERIFY (!rig.tci_timer5_->isActive ());
    scenario.cancel ();
  }

  void thread_quit_during_split_confirmation_data ()
  {
    QTest::addColumn<bool> ("keying");
    QTest::newRow ("shutdown") << false;
    QTest::newRow ("before-ptt") << true;
  }

  void thread_quit_during_split_confirmation ()
  {
    QFETCH (bool, keying);
    bool interrupted = false;
    bool closed = false;
    int failures = 0;
    CapturedCatLog commands;
    std::unique_ptr<QThread> worker {QThread::create ([&] {
      RigHarness harness;
      if (!harness.listen () || !start_with_split_reply (harness)) return;
      auto& rig = static_cast<TCITransceiver&> (harness.rig ());
      rig.split_confirm_timeout_ms_ = 60000;
      harness.set_command_handler ([&] (QString const& verb, QStringList const& args, int) {
        if (verb != "split_enable") return false;
        if (args == QStringList {"0"} && rig.tci_loop5_->isRunning () && rig.tci_timer5_->isActive ()) {
          interrupted = true;
          QThread::currentThread ()->quit ();
        }
        return true;
      });
      if (keying) {
        // The last report matches the target but predates an outstanding split-off.
        rig.split_ = true;
        rig.last_sent_split_ = false;
        auto requested = state_from (harness);
        requested.tx_frequency (14075000);
        requested.split (true);
        requested.ptt (true);
        harness.set_now (requested, 31);
      } else rig.stop ();
      closed = !rig.commander_ && !rig.split_wait_active_ && !rig.busy_split_ && !rig.tci_timer5_->isActive ();
      failures = harness.failure_count ();
    })};
    worker->start ();
    if (!worker->wait (30000)) qFatal ("TCI thread did not finish after quit during split confirmation");
    QVERIFY (interrupted);
    QVERIFY (closed);
    QCOMPARE (failures, keying ? 1 : 0);
    QVERIFY (!commands.text ().contains ("TCI Command Sent: trx:0,true"));
    QVERIFY (commands.text ().contains ("TCI Command Sent: split_enable:0,false;"));
  }

  void split_wait_reentry_and_lifecycle_data ()
  {
    QTest::addColumn<int> ("action");
    QTest::newRow ("reentered") << 0;
    QTest::newRow ("reset-preserves-new-owner") << 1;
    QTest::newRow ("stop-and-restart") << 2;
    QTest::newRow ("power-off-then-poll-before-unwind") << 3;
  }

  void split_wait_reentry_and_lifecycle ()
  {
    QFETCH (int, action);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    auto entered = std::make_shared<bool> (false);
    auto nested = std::make_shared<TCITransceiver::SplitWait> (TCITransceiver::SplitWait::Timeout);
    rig.requested_split_ = true;
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler ([&rig, &scenario, entered, nested, action] (QString const& verb, QStringList const& args, int) {
      if (verb != "split_enable") return false;
      if (args == QStringList {"0"} && !*entered) {
        *entered = true;
        scenario.later (0, [&rig, nested, action] {
          if (action == 0) {
            *nested = rig.rig_split ();
            QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
              Q_ARG (QString, QStringLiteral ("split_enable:0,true;")));
          } else if (action == 1) {
            rig.abort_split_wait ();
            rig.busy_split_ = true;
            rig.last_sent_split_ = false;
          } else if (action == 2) rig.do_stop ();
          else {
            rig.onMessageReceived (QStringLiteral ("stop;"));
            QVERIFY (QMetaObject::invokeMethod (&rig, "handle_timeout", Qt::DirectConnection));
          }
        });
      }
      return true;
    });
    CapturedCatLog commands;
    auto const result = rig.rig_split ();
    QVERIFY (*entered);
    if (action == 3) {
      QCOMPARE (harness.failure_count (), 1);
      QVERIFY (!rig.inConnected);
      QCOMPARE (result, TCITransceiver::SplitWait::PoweredOff);
    } else QCOMPARE (result, action == 0 ? TCITransceiver::SplitWait::Observed : TCITransceiver::SplitWait::Aborted);
    if (action == 0) QCOMPARE (*nested, TCITransceiver::SplitWait::Reentered);
    if (action == 1) {
      QVERIFY (rig.busy_split_);
      QVERIFY (rig.last_sent_split_ && !*rig.last_sent_split_);
      rig.busy_split_ = false;
    }
    scenario.cancel ();
    if (action == 2) {
      QVERIFY (commands.text ().contains ("TCI Command Sent: split_enable:false;"));
      QVERIFY (commands.text ().contains ("TCI Command Sent: split_enable:0,false;"));
      QVERIFY2 (harness.restart (40), qPrintable (harness.diagnostics ()));
      rig.requested_split_ = true;
      QCOMPARE (rig.rig_split (), TCITransceiver::SplitWait::Observed);
    }
  }

  void unsolicited_split_correction_keeps_processing_the_ptt_reply ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    struct Reports
    {
      bool ptt_wait_seen {false};
      bool parsing {false};
      bool checkpoint_ran {false};
      bool nested_parser_wait {false};
      bool ptt_reply_processed {false};
      int corrections {0};
    };
    auto reports = std::make_shared<Reports> ();
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler (
      [&rig, &scenario, reports] (QString const& verb, QStringList const& args, int) {
        if (verb == "trx" && args == QStringList {"0", "true"})
          {
            reports->ptt_wait_seen = rig.busy_PTT_ && rig.tci_loop3_->isRunning ();
            scenario.later (0, [reports] {
              reports->checkpoint_ran = true;
              reports->nested_parser_wait = reports->parsing;
            });
            reports->parsing = true;
            QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
              Q_ARG (QString, QStringLiteral ("split_enable:0,true;trx:0,true;")));
            reports->ptt_reply_processed = rig.PTT_;
            reports->parsing = false;
            return true;
          }
        if (verb == "split_enable" && args == QStringList {"0", "false"}) ++reports->corrections;
        return false;
      });
    auto on = state_from (harness);
    on.ptt (true);
    harness.set_now (on, 30);
    QTRY_VERIFY_WITH_TIMEOUT (reports->checkpoint_ran && reports->corrections == 1, 5000);
    QVERIFY (reports->ptt_wait_seen);
    QVERIFY (reports->ptt_reply_processed);
    QVERIFY (!reports->nested_parser_wait);
    QCOMPARE (harness.failure_count (), 0);
    QVERIFY (harness.state ().ptt ());
  }

  void unsolicited_split_correction_can_retry_after_its_throttle ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    struct Reports {int corrections {0}; int barriers {0};};
    auto reports = std::make_shared<Reports> ();
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler (
      [reports] (QString const& verb, QStringList const& args, int) {
        if (verb == "split_enable" && args == QStringList {"0", "false"})
          {
            ++reports->corrections;
            return true;
          }
        if (verb == "trx" && args == QStringList {"0", "false"}) ++reports->barriers;
        return false;
      });
    QVERIFY (!rig.requested_split_);
    auto mismatch = [&] {
      return QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
        Q_ARG (QString, QStringLiteral ("split_enable:0,true;")));
    };
    QVERIFY (mismatch ());
    QVERIFY (rig.split_correction_throttle_->isActive ());
    QVERIFY (!rig.busy_split_);
    QVERIFY (mismatch ());
    rig.sendTextMessage (QStringLiteral ("trx:0,false;"));
    QTRY_COMPARE_WITH_TIMEOUT (reports->barriers, 1, 5000);
    QCOMPARE (reports->corrections, 1);
    rig.split_correction_throttle_->stop ();
    QVERIFY (QMetaObject::invokeMethod (rig.split_correction_throttle_, "timeout", Qt::DirectConnection));
    QVERIFY (mismatch ());
    rig.sendTextMessage (QStringLiteral ("trx:0,false;"));
    QTRY_COMPARE_WITH_TIMEOUT (reports->barriers, 2, 5000);
    QCOMPARE (reports->corrections, 2);
    QVERIFY (rig.split_);
  }

  void split_and_tx_vfo_settle_before_ptt ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.split_confirm_timeout_ms_ = 5000;
    rig.tx_confirm_timeout_ms_ = 5000;
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));

    Frequency constexpr tx_frequency {14076000};
    auto const operation_start = harness.server ().transcript ().size ();
    CapturedCatLog commands;
    auto const key_on = QStringLiteral ("TCI Command Sent: trx:0,true");
    bool split_wait_seen {false};
    bool tx_vfo_wait_seen {false};
    bool premature_ptt {false};
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler (
      [&] (QString const& verb, QStringList const& args, int)
      {
        if (verb == "split_enable" && args == QStringList {"0"}) return true;
        if (verb == "split_enable" && args == QStringList {"0", "true"})
          split_wait_seen = rig.busy_split_ && rig.tci_loop5_->isRunning ();
        else if (verb == "vfo" && args == QStringList {"0", "1", "14076000"})
          tx_vfo_wait_seen = rig.busy_other_frequency_ && rig.tci_loop2_->isRunning ();
        else return false;

        // A key-on already sent by the rig may still be buffered at the simulator.
        premature_ptt |= commands.text ().contains (key_on);
        return false;
      });
    auto requested = state_from (harness);
    requested.tx_frequency (tx_frequency);
    requested.split (true);
    requested.ptt (true);
    auto const update_cursor = harness.set (requested, 30);
    QVERIFY2 (harness.wait_for_state (
      update_cursor, 30,
      [] (State const& state)
      {
        return state.split () && state.tx_frequency () == tx_frequency
          && state.ptt ();
      }), qPrintable (harness.diagnostics ()));

    auto const& server = harness.server ();
    auto const split_command = message_index (
      server, operation_start, Direction::ClientToServer,
      QStringLiteral ("split_enable"),
      [] (Message const& message) {return has_args (message, {"0", "true"});});
    auto const split_ack = message_index (
      server, operation_start, Direction::ServerToClient, QStringLiteral ("split_enable"),
      [] (Message const& message) {return has_args (message, {"0", "true"});});
    auto const tx_vfo_command = message_index (
      server, operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message)
      {
        return has_args (message, {"0", "1", "14076000"});
      });
    auto const tx_vfo_ack = message_index (
      server, operation_start, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "1", "14076000"});});
    auto const ptt_command = message_index (
      server, operation_start, Direction::ClientToServer, QStringLiteral ("trx"),
      [] (Message const& message) {return message.args.size () >= 2
                                         && message.args.at (0) == "0"
                                         && message.args.at (1) == "true";});
    QVERIFY2 (split_wait_seen && tx_vfo_wait_seen, qPrintable (harness.diagnostics ()));
    QVERIFY2 (!premature_ptt && commands.text ().contains (key_on), qPrintable (commands.text ()));
    QVERIFY2 (split_command >= 0
              && split_ack > split_command && tx_vfo_command >= 0
              && tx_vfo_ack > tx_vfo_command && ptt_command > split_ack
              && ptt_command > tx_vfo_ack,
              qPrintable (harness.diagnostics ()));
    QVERIFY (harness.state ().split ());
    QCOMPARE (harness.state ().tx_frequency (), tx_frequency);
    QVERIFY (harness.state ().ptt ());
  }

  void unsolicited_split_divergence_converges_without_ptt ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.split_confirm_timeout_ms_ = 5000;
    rig.tx_confirm_timeout_ms_ = 5000;
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));

    auto requested = state_from (harness);
    requested.tx_frequency (14076050);
    requested.split (true);
    auto const setup_cursor = harness.set (requested, 35);
    QVERIFY2 (harness.wait_for_state (
      setup_cursor, 35,
      [] (State const& state) {return state.split () && state.tx_frequency () == 14076050;}),
      qPrintable (harness.diagnostics ()));
    QVERIFY (harness.state ().split ());

    auto const split_serial = rig.split_report_serial_;
    auto const operation_start = harness.server ().transcript ().size ();
    auto const observation_cursor = harness.observation_count ();
    harness.server ().send_text (QStringLiteral ("split_enable:0,false"));

    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start, observation_cursor]
      {
        return message_index (
          harness.server (), operation_start, Direction::ClientToServer,
          QStringLiteral ("split_enable"),
          [] (Message const& message) {return has_args (message, {"0", "true"});})
            >= 0
          || harness.observed_state_since (
            observation_cursor,
            [] (State const& state) {return !state.split ();});
      }, 5000), qPrintable (harness.diagnostics ()));

    auto const correction = message_index (
      harness.server (), operation_start, Direction::ClientToServer,
      QStringLiteral ("split_enable"),
      [] (Message const& message) {return has_args (message, {"0", "true"});});
    if (correction >= 0)
      {
        // Both the unsolicited report and the corrective readback must reach the parser.
        QVERIFY2 (harness.server ().wait_for ([&rig, split_serial] {
          return rig.split_report_serial_ >= split_serial + 2 && rig.split_;
        }, 5000), qPrintable (harness.diagnostics ()));
      }
    else
      {
        QVERIFY2 (!harness.state ().split (),
                  qPrintable (harness.diagnostics ()));
      }
    QCOMPARE (message_index (harness.server (), operation_start,
                             Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void explicit_stop_can_restart_on_a_new_connection_generation ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto const first_generation = harness.server ().connection_generation ();

    QVERIFY2 (harness.stop (), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.restart (41), qPrintable (harness.diagnostics ()));

    QVERIFY (harness.server ().connection_generation () > first_generation);
    auto const second_generation = harness.server ().connection_generation ();
    QVERIFY (harness.state ().online ());
    QCOMPARE (harness.state ().frequency (), initial_frequency);

    auto requested = state_from (harness);
    requested.frequency (14074125);
    auto const update_cursor = harness.set (requested, 42);
    QVERIFY2 (harness.wait_for_state (
      update_cursor, 42,
      [] (State const& state) {return state.frequency () == 14074125;}),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.state ().frequency (), Frequency {14074125});
    auto const fresh_command = message_index (
      harness.server (), 0, Direction::ClientToServer, QStringLiteral ("vfo"),
      [second_generation] (Message const& message)
      {
        return message.connection_generation == second_generation
          && has_args (message, {"0", "0", "14074125"});
      });
    QVERIFY2 (fresh_command >= 0, qPrintable (harness.diagnostics ()));
  }

  void in_flight_disconnect_is_bounded ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto const failure_cursor = harness.failure_count ();

    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    bool disconnected_during_wait {false};
    int skipped_wait_ms {0};
    QObject close_observer;
    connect (rig.commander_, &QWebSocket::disconnected, &close_observer, [&rig, &skipped_wait_ms] {
      // Charge the remaining RX wait to the bound, then expire it after the rig receives the close.
      if (!rig.inConnected && rig.tci_loop7_->isRunning () && rig.tci_timer7_->isActive ())
        {
          skipped_wait_ms = rig.tci_timer7_->remainingTime ();
          rig.tci_timer7_->start (0);
        }
    });
    harness.set_command_handler (
      [&harness, &rig, &disconnected_during_wait] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "0", "14074150"}) return false;
        disconnected_during_wait = rig.busy_rx_frequency_ && rig.tci_loop7_->isRunning ()
          && rig.tci_timer7_->isActive () && rig.tci_timer7_->interval () > 0
          && rig.tci_timer7_->interval () <= rig.rx_confirm_timeout_ms_;
        harness.server ().close_client ();
        return true;
      });
    auto requested = state_from (harness);
    requested.frequency (14074150);

    QElapsedTimer deadline;
    deadline.start ();
    harness.set_now (requested, 42);
    QVERIFY (disconnected_during_wait);
    QCOMPARE (harness.failure_count () - failure_cursor, 1);
    QVERIFY (!rig.state ().online ());
    QVERIFY (deadline.elapsed () + skipped_wait_ms < 8000);
    QVERIFY (harness.server ().wait_for (
      [&harness] {return harness.server ().client_disconnected ();}, 5000));
  }

  void unexpected_stale_and_duplicate_messages_leave_coherent_state ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto const failure_cursor = harness.failure_count ();

    Frequency constexpr target {14074200};
    auto const operation_start = harness.server ().transcript ().size ();
    bool injected {false};
    harness.set_command_handler (
      [&harness, &injected] (QString const& verb, QStringList const& args, int)
      {
        if (injected || verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "0", "14074200"}) return false;
        injected = true;
        harness.server ().send_text (QStringLiteral (
          "unexpected:payload;vfo:1,0,not-a-frequency;vfo:0,0,14074199;"
          "vfo:0,0,14074200;vfo:0,0,14074200"));
        return true;
      });
    auto requested = state_from (harness);
    requested.frequency (target);
    // The parser consumes the entire frame before the waiting set() resumes.
    harness.set_now (requested, 50);
    QVERIFY (injected);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (harness.state ().frequency (), target);

    int requested_attempts {0};
    for (auto const& message : harness.server ().messages (
           Direction::ClientToServer, QStringLiteral ("vfo")))
      {
        if (message.ordinal >= static_cast<quint64> (operation_start)
            && has_args (message, {"0", "0", "14074200"}))
          {
            ++requested_attempts;
          }
      }
    QVERIFY (requested_attempts >= 1);
  }

  void reentrant_duplicate_request_is_bounded_and_coherent ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto const failure_cursor = harness.failure_count ();

    Frequency constexpr target {14074250};
    auto requested = state_from (harness);
    requested.frequency (target);
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    bool nested_scheduled {false};
    bool reentered {false};
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler (
      [&] (QString const& verb, QStringList const& args, int)
      {
        if (verb != "vfo" || args != QStringList {"0", "0", "14074250"}) return false;
        if (!nested_scheduled)
          {
            nested_scheduled = true;
            scenario.later (0, [&] {
              reentered = rig.busy_rx_frequency_ && rig.tci_loop7_->isRunning ();
              harness.set_now (requested, 61);
              harness.server ().send_text (QStringLiteral ("vfo:0,0,14074250"));
            });
          }
        return true;
      });

    auto const reentrant_cursor = harness.observation_count ();
    harness.set_now (requested, 60);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (harness.state ().frequency (), target);
    QVERIFY (reentered);
    QVERIFY2 (harness.observed_state_since (
      reentrant_cursor, 61,
      [] (State const& state) {return state.frequency () == target;}),
      qPrintable (harness.diagnostics ()));
  }

  void reentrant_superseding_request_remains_recoverable ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto const failure_cursor = harness.failure_count ();

    Frequency constexpr first_target {14074300};
    Frequency constexpr latest_target {14074350};
    auto first = state_from (harness);
    first.frequency (first_target);
    auto latest = first;
    latest.frequency (latest_target);
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    bool nested_scheduled {false};
    bool reentered {false};
    ScopedRigScenario scenario {harness};
    scenario.set_command_handler (
      [&] (QString const& verb, QStringList const& args, int)
      {
        if (verb != "vfo" || args != QStringList {"0", "0", "14074300"}) return false;
        if (!nested_scheduled)
          {
            nested_scheduled = true;
            scenario.later (0, [&] {
              reentered = rig.busy_rx_frequency_ && rig.tci_loop7_->isRunning ();
              harness.set_now (latest, 71);
              harness.server ().send_text (QStringLiteral ("vfo:0,0,14074300"));
            });
          }
        return true;
      });

    auto const reentrant_cursor = harness.observation_count ();
    harness.set_now (first, 70);
    auto const settled = harness.state ().frequency ();
    QVERIFY (settled == first_target || settled == latest_target);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY2 (harness.observed_state_since (
      reentrant_cursor, 71,
      [] (State const&) {return true;}),
      qPrintable (harness.diagnostics ()));

    harness.set_now (latest, 72);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (harness.state ().frequency (), latest_target);
    QVERIFY (reentered);
  }

  void frequency_contract_requires_matching_vfo_evidence ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QSignalSpy results {&harness.rig (), &Transceiver::frequency_result};
    QSignalSpy evidence {&harness.rig (), &Transceiver::frequency_observation};
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "0", "14074400"}) return false;
        harness.server ().send_text (QStringLiteral ("vfo:0,0,14074399"));
        harness.server ().send_text_later (QStringLiteral ("vfo:0,0,14074400"), 10);
        return true;
      });
    auto state = state_from (harness);
    state.frequency (14074400);
    state.frequency_request ({7, 500, Path::Rx, 14074400});
    harness.set_now (state, 25);
    QVERIFY (results.size () >= 2);
    auto result = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (result.request.generation, quint64 {7});
    QCOMPARE (result.request.id, quint64 {500});
    QCOMPARE (result.outcome, Outcome::Established);
    QCOMPARE (result.basis, Basis::Readback);
    QCOMPARE (result.applied, Frequency {14074400});
    QVERIFY (evidence.size () >= 2);
    for (auto const& arguments : results)
      {
        result = qvariant_cast<Result> (arguments.at (0));
        if (result.outcome == Outcome::Established)
          QCOMPARE (result.applied, Frequency {14074400});
      }
  }

  void nearby_unacknowledged_frequency_is_a_deferred_operation ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QSignalSpy results {&harness.rig (), &Transceiver::frequency_result};
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "0", "14074450"}) return false;
        harness.server ().send_text (QStringLiteral ("vfo:0,0,14074449"));
        return true;
      });
    auto state = state_from (harness);
    state.frequency (14074450);
    state.frequency_request ({8, 501, Path::Rx, 14074450});
    harness.set_now (state, 26);
    QVERIFY (results.size () >= 2);
    auto const result = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (result.request.id, quint64 {501});
    QCOMPARE (result.outcome, Outcome::Deferred);
    for (auto const& arguments : results)
      QVERIFY (qvariant_cast<Result> (arguments.at (0)).outcome != Outcome::Established);
  }

  void repeated_mismatched_tx_reports_cannot_extend_the_deadline ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QSignalSpy results {&harness.rig (), &Transceiver::frequency_result};
    struct WaitObservation
    {
      bool first_timeout {false};
      bool completed {false};
      bool observed {false};
      bool within_remaining_budget {false};
    };
    auto const wait = std::make_shared<WaitObservation> ();
    connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
      [wait] (Result const& result)
      {
        if (result.request.id == 502 && result.outcome != Outcome::Pending)
          wait->completed = true;
      });
    int mismatches_processed = 0;
    bool initial_wait_within_budget = false;
    harness.set_command_handler (
      [&harness, &mismatches_processed, &initial_wait_within_budget, wait] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "1", "14074500"}) return false;
        auto& rig = static_cast<TCITransceiver&> (harness.rig ());
        auto * timer = rig.tci_timer2_;
        initial_wait_within_budget = timer->isActive ()
          && timer->interval () > 0 && timer->interval () <= 1000;
        if (!initial_wait_within_budget) return true;
        // An early wakeup must retain the operation's absolute deadline.
        timer->setInterval (250);
        auto * context = &harness.server ();
        connect (timer, &QTimer::timeout, context,
          [wait, context, timer = QPointer<QTimer> {timer}]
          {
            if (wait->first_timeout) return;
            wait->first_timeout = true;
            QTimer::singleShot (0, context, [wait, timer]
              {
                // Observe after the nested wait has either rearmed or completed.
                wait->within_remaining_budget = wait->completed
                  || (timer && timer->isActive () && timer->interval () > 0
                      && timer->interval () <= 900);
                wait->observed = true;
              });
          });
        auto const timer_id = timer->timerId ();
        auto const interval = timer->interval ();
        for (int i = 0; i < 30; ++i)
          {
            if (!QMetaObject::invokeMethod (&rig, "onMessageReceived", Qt::DirectConnection,
                  Q_ARG (QString, QStringLiteral ("vfo:0,1,14074499")))) return true;
            if (!timer->isActive () || timer->timerId () != timer_id
                || timer->interval () != interval) return true;
            ++mismatches_processed;
          }
        return true;
      });
    auto state = state_from (harness);
    state.tx_frequency (14074500);
    state.split (true);
    state.frequency_request ({9, 502, Path::Tx, 14074500});
    harness.set_now (state, 27);
    QVERIFY (initial_wait_within_budget);
    QCOMPARE (mismatches_processed, 30);
    QTRY_VERIFY_WITH_TIMEOUT (wait->observed, 10000);
    QVERIFY (wait->within_remaining_budget);
    QVERIFY (results.size () >= 2);
    auto const result = qvariant_cast<Result> (results.last ().at (0));
    QCOMPARE (result.request.id, quint64 {502});
    QCOMPARE (result.outcome, Outcome::Deferred);
    QCOMPARE (harness.failure_count (), 0);
  }

  void queued_stop_does_not_destroy_the_rig_inside_a_nested_wait ()
  {
    // ExpertSDR3 on a SunSDR2 PRO: with split on and a band change pending,
    // its shutdown waits twice (2 s, then 200 ms) because the HPSDR flag is not
    // set. The simulator's own greeting is the only full one, so its protocol
    // and device lines are replaced.
    auto const base_greeting = TciSimScript::greeting_messages (TciSimGreeting::Thetis)
      .join (';');
    auto const expert_sdr3 = QString {base_greeting}
      .replace (QStringLiteral ("protocol:Thetis,1.6"), QStringLiteral ("protocol:ExpertSDR3,2.0"))
      .replace (QStringLiteral ("device:HermesLite"), QStringLiteral ("device:SunSDR2PRO"));
    QVERIFY (expert_sdr3.contains (QStringLiteral ("protocol:ExpertSDR3,2.0")));
    QVERIFY (expert_sdr3.contains (QStringLiteral ("device:SunSDR2PRO")));

    RigHarness harness;
    harness.set_startup_handler ([expert_sdr3] (TciSimServer& server)
    {
      server.send_text (expert_sdr3 + ';');
    });
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));

    auto requested = state_from (harness);
    requested.tx_frequency (14076050);
    requested.split (true);
    auto const setup_cursor = harness.set (requested, 50);
    QVERIFY2 (harness.wait_for_state (
      setup_cursor, 50, [] (State const& state) {return state.split () && state.tx_frequency () == 14076050;}),
      qPrintable (harness.diagnostics ()));

    // The rig is owned the way Configuration owns it: stop() ends in a queued
    // deleteLater().
    auto * rig = &harness.rig ();
    harness.release_rig ();
    auto in_set = std::make_shared<bool> (true);
    auto destroyed = std::make_shared<bool> (false);
    auto stop_ran = std::make_shared<bool> (false);
    auto finished = std::make_shared<bool> (false);
    auto failures = std::make_shared<QStringList> ();
    auto const release = qScopeGuard ([rig, destroyed]
                                      {
                                        if (!*destroyed) delete rig;
                                      });
    QObject::connect (rig, &Transceiver::finished, rig, &QObject::deleteLater,
                      Qt::QueuedConnection);
    QObject::connect (rig, &Transceiver::finished, rig,
                      [finished] {*finished = true;});
    QObject::connect (rig, &QObject::destroyed, &harness.server (),
                      [in_set, destroyed]
                      {
                        // The waits above this frame would run on freed
                        // memory; fail now instead of hanging.
                        if (*in_set) qFatal ("rig destroyed inside a nested wait");
                        *destroyed = true;
                      });

    // The radio never confirms the new frequencies. The outer set() sits in
    // its Rx wait; a second set() delivered inside it fails and shuts the rig
    // down; the owner's stop() arrives, queued, during that shutdown wait.
    auto band = requested;
    band.frequency (7074000);
    auto nested = band;
    nested.tx_frequency (7077000);
    nested.ptt (true);
    auto nested_posted = std::make_shared<bool> (false);
    harness.set_command_handler (
      [rig, nested, nested_posted] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args.size () < 3) return false;
        if (args.at (2) == QStringLiteral ("7074000") && !*nested_posted)
          {
            *nested_posted = true;
            QMetaObject::invokeMethod (
              rig, [rig, nested] {rig->set (nested, 52);}, Qt::QueuedConnection);
          }
        return args.at (2) == QStringLiteral ("7074000")
          || args.at (2) == QStringLiteral ("7077000");
      });
    QObject::connect (rig, &Transceiver::failure, rig,
                      [rig, stop_ran, failures] (QString const& reason)
                      {
                        failures->append (reason);
                        if (failures->size () > 1) return;
                        QMetaObject::invokeMethod (
                          rig, [rig, stop_ran]
                          {
                            *stop_ran = true;
                            rig->stop ();
                          }, Qt::QueuedConnection);
                      });

    rig->set (band, 51);
    *in_set = false;
    QVERIFY (harness.server ().wait_for ([destroyed] {return *destroyed;}, 5000));

    // The nested request reached the Tx VFO wait before the outer Rx wait finished.
    QVERIFY2 (!failures->isEmpty ()
              && failures->first ().contains (QStringLiteral ("txfreq")),
              qPrintable (failures->join ('|')));
    QVERIFY (*stop_ran);
    QVERIFY (*finished);
  }

  void deferred_delete_hold_covers_wrapped_transceivers ()
  {
    // Configuration deletes the outermost wrapper; it destroys the wrapped
    // TCITransceiver directly, so the hold must work on the wrapper too.
    RigHarness harness;
    auto const logger = harness.logger_for_test ();
    std::unique_ptr<Transceiver> inner {
      new TCITransceiver {logger, {}, QStringLiteral ("0"),
                          QStringLiteral ("127.0.0.1:1"), true, 0}};
    QPointer<Transceiver> wrapper {
      new EmulateSplitTransceiver {logger, std::move (inner)}};
    auto const cleanup = qScopeGuard ([&wrapper] {delete wrapper.data ();});
    // Use a separate rig so a missing hold can delete the wrapper without
    // invalidating the active wait.
    TCITransceiver waiting_rig {logger, {}, QStringLiteral ("0"),
                                QStringLiteral ("127.0.0.1:1"), true, 0};
    QEventLoop nested;
    auto const held_before = Transceiver::DeferredDeleteHold::held_count ();
    QTimer::singleShot (0, &nested, [&] {
      wrapper->deleteLater ();
      QCoreApplication::sendPostedEvents (wrapper.data (), QEvent::DeferredDelete);
      nested.quit ();
    });
    waiting_rig.wait_exec (&nested);
    QVERIFY (wrapper);
    QCOMPARE (Transceiver::DeferredDeleteHold::held_count (), held_before + 1);
    QVERIFY (harness.server ().wait_for ([&wrapper] {return !wrapper;}, 5000));
  }

  void unconfirmed_tx_vfo_is_deferred_not_fatal ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    QVector<Outcome> outcomes;
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&outcomes] (Result const& result) {outcomes.append (result.outcome);});

    Frequency constexpr tx_frequency {14076000};
    auto const failure_cursor = harness.failure_count ();
    int dropped {0};
    harness.set_command_handler (
      [&dropped] (QString const& verb, QStringList const& args, int)
      {
        if (verb == QStringLiteral ("vfo") && args == QStringList {"0", "1", "14076000"}
            && !dropped)
          {
            ++dropped;
            return true;
          }
        return false;
      });
    auto requested = state_from (harness);
    requested.tx_frequency (tx_frequency);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, tx_frequency});
    harness.set (requested, 40);
    QVERIFY2 (harness.server ().wait_for (
      [&outcomes] {return outcomes.contains (Outcome::Deferred);}, 3000),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (dropped, 1);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());

    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 1000;
    requested.frequency_request ({1, 2, Path::Tx, tx_frequency});
    harness.set (requested, 41);
    QVERIFY2 (harness.server ().wait_for (
      [&outcomes] {return outcomes.contains (Outcome::Established);}, 3000),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (harness.state ().tx_frequency (), tx_frequency);
  }

  void unaccepted_split_enable_is_deferred_not_fatal ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QVector<Outcome> outcomes;
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&outcomes] (Result const& result) {outcomes.append (result.outcome);});

    // The radio ignores split_enable:true and its status query, as it does for
    // a while after it clears split itself on a band change.
    Frequency constexpr tx_frequency {14076000};
    auto const failure_cursor = harness.failure_count ();
    auto ignoring = std::make_shared<bool> (true);
    int ignored {0};
    harness.set_command_handler (
      [ignoring, &ignored] (QString const& verb, QStringList const& args, int)
      {
        if (*ignoring && verb == QStringLiteral ("split_enable")
            && (args == QStringList {"0", "true"} || args == QStringList {"0"}))
          {
            ++ignored;
            return true;
          }
        return false;
      });
    auto requested = state_from (harness);
    requested.tx_frequency (tx_frequency);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, tx_frequency});
    harness.set (requested, 40);
    QVERIFY2 (harness.server ().wait_for (
      [&outcomes] {return outcomes.contains (Outcome::Deferred);}, 3000),
      qPrintable (harness.diagnostics ()));
    QVERIFY (ignored >= 2);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());

    *ignoring = false;
    requested.frequency_request ({1, 2, Path::Tx, tx_frequency});
    harness.set (requested, 41);
    QVERIFY2 (harness.server ().wait_for (
      [&outcomes] {return outcomes.contains (Outcome::Established);}, 3000),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().split ());
    QCOMPARE (harness.state ().tx_frequency (), tx_frequency);
  }

  void unconfirmed_tx_vfo_before_transmitting_is_fatal_and_does_not_key ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (RigFrequency::Result const& result)
                      {deferred += result.outcome == RigFrequency::Outcome::Deferred;});
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, RigFrequency::Path::Tx, 14076000});
    requested.ptt (true);
    harness.set (requested, 60);
    QVERIFY2 (harness.wait_for_failure (failure_cursor), qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set txfreq")),
              qPrintable (harness.diagnostics ()));
    // Fatal at the first miss, not deferred and retried by the pre-key check.
    QCOMPARE (deferred, 0);
    QCOMPARE (vfo_sends (harness, operation_start, {"0", "1", "14076000"}), 1);
  }

  void deferred_tx_vfo_miss_does_not_allow_keying_with_a_rx_change ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 75);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The follow-up has no request, and the Rx frequency differs, so only the Rx
    // branch of set() runs before PTT.
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    harness.set (keyed, 76);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set txfreq")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void deferred_split_enable_does_not_allow_keying_with_a_rx_change ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("split_enable")
          && (args == QStringList {"0", "true"} || args == QStringList {"0"});
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 77);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The follow-up has no request, and the Rx frequency differs, so only the Rx
    // branch of set() runs before PTT.
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    harness.set (keyed, 78);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed to enable split")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void old_misses_are_forgotten ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("split_enable")
          && (args == QStringList {"0", "true"} || args == QStringList {"0"});
      });
    // Four misses for this Tx frequency, but long ago.
    rig.tx_miss_target_ = QStringLiteral ("14076000");
    rig.tx_unconfirmed_ = 4;
    rig.tx_miss_time_ = TCITransceiver::monotonic_ms () - 60000;
    auto const failure_cursor = harness.failure_count ();
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 95);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void unconfirmed_rx_vfo_is_deferred_not_fatal ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.rx_confirm_timeout_ms_ = 100;
    int deferred {0};
    int established {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&] (Result const& result)
                      {
                        deferred += result.outcome == Outcome::Deferred;
                        established += result.outcome == Outcome::Established;
                      });
    // The radio's VFO A is being tuned from its own window: it answers the
    // command with another frequency, then follows.
    auto scrolling = std::make_shared<bool> (true);
    harness.set_command_handler (
      [&harness, scrolling] (QString const& verb, QStringList const& args, int)
      {
        if (!*scrolling || verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "0", "14100000"})
          return false;
        harness.server ().send_text (QStringLiteral ("vfo:0,0,14100141;"));
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto requested = state_from (harness);
    requested.frequency (14100000);
    requested.frequency_request ({1, 1, Path::Rx, 14100000});
    harness.set (requested, 110);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());

    *scrolling = false;
    rig.rx_confirm_timeout_ms_ = 1000;
    requested.frequency_request ({1, 2, Path::Rx, 14100000});
    harness.set (requested, 111);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (harness.state ().frequency (), Frequency {14100000});
  }

  void repeatedly_unconfirmed_rx_vfo_is_still_fatal ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 50;
    auto const failure_cursor = harness.failure_count ();
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    // The radio never follows VFO A.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto requested = state_from (harness);
    requested.frequency (14100000);
    // Each of the first four misses is deferred; the fifth is fatal.
    for (unsigned i = 1; i <= 4; ++i)
      {
        requested.frequency_request ({1, i, Path::Rx, 14100000});
        harness.set (requested, 120 + i);
        QVERIFY2 (harness.server ().wait_for (
          [&deferred, i] {return deferred == static_cast<int> (i);}, 3000),
          qPrintable (harness.diagnostics ()));
        QCOMPARE (harness.failure_count (), failure_cursor);
      }
    requested.frequency_request ({1, 5, Path::Rx, 14100000});
    harness.set (requested, 125);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set rxfreq")),
              qPrintable (harness.diagnostics ()));
  }

  void confirmed_rx_vfo_resets_the_miss_count ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.rx_confirm_timeout_ms_ = 50;
    auto const failure_cursor = harness.failure_count ();
    int deferred {0};
    int established {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&] (Result const& result)
                      {
                        deferred += result.outcome == Outcome::Deferred;
                        established += result.outcome == Outcome::Established;
                      });
    auto drop = std::make_shared<bool> (true);
    harness.set_command_handler (
      [drop] (QString const& verb, QStringList const& args, int)
      {
        return *drop && verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto requested = state_from (harness);
    requested.frequency (14100000);
    unsigned id {0};
    auto const request = [&]
      {
        requested.frequency_request ({1, ++id, Path::Rx, 14100000});
        harness.set (requested, 130 + id);
      };
    // Four misses, a confirmation, and one more miss after the radio has moved
    // VFO A away: the count restarts.
    for (int i = 1; i <= 4; ++i)
      {
        request ();
        QVERIFY2 (harness.server ().wait_for ([&] {return deferred == i;}, 3000),
                  qPrintable (harness.diagnostics ()));
      }
    *drop = false;
    rig.rx_confirm_timeout_ms_ = 1000;
    request ();
    QVERIFY2 (harness.server ().wait_for ([&] {return established == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    harness.server ().send_text (QStringLiteral ("vfo:0,0,14100141;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().frequency () == 14100141;}, 3000),
      qPrintable (harness.diagnostics ()));
    *drop = true;
    rig.rx_confirm_timeout_ms_ = 50;
    request ();
    QVERIFY2 (harness.server ().wait_for ([&] {return deferred == 5;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void unconfirmed_rx_vfo_before_transmitting_is_fatal_and_does_not_key ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 100;
    // Split is off, so VFO A carries the transmission, and the radio does not
    // follow it.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14100000);
    keyed.ptt (true);
    keyed.frequency_request ({1, 1, Path::Rx, 14100000});
    harness.set (keyed, 140);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set rxfreq")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    // Fatal at the first miss, not deferred and retried by the pre-key check.
    QCOMPARE (vfo_sends (harness, operation_start, {"0", "0", "14100000"}), 1);
  }

  void unaccepted_split_enable_fails_after_the_miss_bound ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("split_enable")
          && (args == QStringList {"0", "true"} || args == QStringList {"0"});
      });
    // Four misses already counted; the next split timeout is the fifth.
    rig.tx_miss_target_ = QStringLiteral ("14076000");
    rig.tx_miss_time_ = TCITransceiver::monotonic_ms ();
    rig.tx_unconfirmed_ = 4;
    auto const failure_cursor = harness.failure_count ();
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 79);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed to enable split")),
              qPrintable (harness.diagnostics ()));
  }

  void reverted_tx_vfo_report_is_rechecked_before_keying ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 80);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    rig.tx_confirm_timeout_ms_ = 100;

    // The radio then reports a different VFO B, and no longer follows commands.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    harness.server ().send_text (QStringLiteral ("vfo:0,1,14075000;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().tx_frequency () == 14075000;}, 3000),
      qPrintable (harness.diagnostics ()));

    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    harness.set (keyed, 81);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set txfreq")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void keying_follows_the_latest_tx_frequency_not_the_deferred_one ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    // The radio does not follow VFO B to 14076000; it stays at 14075000.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo")
          && args == QStringList {"0", "1", "14076000"};
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 82);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The newer Tx frequency is the one VFO B already has.
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14075000);
    keyed.split (true);
    keyed.ptt (true);
    harness.set (keyed, 83);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx")) >= 0;
      }, 3000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // VFO B already has the latest Tx frequency, so it is not re-sent.
    QCOMPARE (message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return message.args.value (1) == QStringLiteral ("1");}), -1);
  }

  void ptt_off_during_the_pre_key_wait_cancels_keying ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 300;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    auto armed = std::make_shared<bool> (false);
    auto cancelled = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unkeyed, armed, cancelled] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14076000"})
          return false;
        if (*armed && !*cancelled)
          {
            // The PTT-off arrives first; the radio confirms VFO B late.
            *cancelled = true;
            harness.schedule_set (unkeyed, 85);
            harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14076000;"), 100);
          }
        return true;
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 84);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The pre-key check re-sends VFO B and waits; the PTT-off arrives inside
    // that wait and the radio then confirms, so the keying is cancelled and
    // the rig is not failed.
    *armed = true;
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 86);
    QVERIFY2 (harness.server ().wait_for ([cancelled] {return *cancelled;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    QVERIFY (!harness.state ().ptt ());
  }

  void ptt_off_during_the_tx_frequency_wait_of_set_cancels_keying ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    auto cancelled = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unkeyed, cancelled] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14076000"})
          return false;
        // set () itself is waiting for VFO B; the PTT-off arrives inside that
        // wait and the radio then confirms.
        *cancelled = true;
        harness.schedule_set (unkeyed, 88);
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14076000;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 89);
    QVERIFY2 (harness.server ().wait_for ([cancelled] {return *cancelled;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    QVERIFY (!harness.state ().ptt ());
  }

  void ptt_off_cancels_keying_when_the_pre_key_wait_times_out ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    auto armed = std::make_shared<bool> (false);
    auto cancelled = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unkeyed, armed, cancelled] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14076000"})
          return false;
        if (*armed && !*cancelled)
          {
            *cancelled = true;
            harness.schedule_set (unkeyed, 91);
          }
        return true;
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 90);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The radio never confirms. After the PTT-off the miss is deferred, not
    // fatal, so the rig stays up and nothing is keyed.
    *armed = true;
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 92);
    QVERIFY2 (harness.server ().wait_for ([cancelled] {return *cancelled;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    QVERIFY (!harness.state ().ptt ());
  }

  void split_cleared_by_the_radio_is_rechecked_before_keying ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 93);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The radio clears split on its own and then ignores split commands; VFO B
    // stays where it was.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const&, int)
      {
        return verb == QStringLiteral ("split_enable");
      });
    harness.server ().send_text (QStringLiteral ("split_enable:0,false;"));
    QVERIFY2 (harness.server ().wait_for ([&rig] {return !rig.split_;}, 3000),
              qPrintable (harness.diagnostics ()));

    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    harness.set (keyed, 94);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed to enable split")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void ptt_on_queued_behind_a_tx_frequency_request_keys_after_it ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    // Split and VFO B are established first.
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 95);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    established = false;
    // The radio confirms the next VFO B only 150 ms after the command; the
    // PTT-on queued behind the request runs when the request has finished.
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14077000"})
          return false;
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14077000;"), 150);
        return true;
      });
    // As the application does at the start of a transmission: the Tx request,
    // then the PTT-on, both still carrying the request.
    requested.tx_frequency (14077000);
    requested.frequency_request ({1, 2, Path::Tx, 14077000});
    auto keyed = requested;
    keyed.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (requested, 96);
    harness.set (keyed, 97);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, &established, operation_start]
      {
        return established && harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx")) >= 0;
      }, 3000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // The key-down follows VFO B's confirmation.
    auto const confirmed = message_index (
      harness.server (), operation_start, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "1", "14077000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY (confirmed >= 0 && confirmed < trx);
  }

  void ptt_off_during_the_tx_frequency_wait_of_set_then_timeout_keeps_the_rig_up ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 200;
    auto keyed = state_from (harness);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    auto cancelled = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unkeyed, cancelled] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14076000"})
          return false;
        // The PTT-off arrives inside set ()'s own wait, and the radio never
        // confirms.
        *cancelled = true;
        harness.schedule_set (unkeyed, 98);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 99);
    QVERIFY2 (harness.server ().wait_for ([cancelled] {return *cancelled;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    QVERIFY (!harness.state ().ptt ());
  }

  void new_tx_frequency_starts_a_new_miss_count ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("split_enable")
          && (args == QStringList {"0", "true"} || args == QStringList {"0"});
      });
    // Four recent misses for another Tx frequency.
    rig.tx_miss_target_ = QStringLiteral ("14076000");
    rig.tx_unconfirmed_ = 4;
    rig.tx_miss_time_ = TCITransceiver::monotonic_ms ();
    auto const failure_cursor = harness.failure_count ();
    auto requested = state_from (harness);
    requested.tx_frequency (14077000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14077000});
    harness.set (requested, 100);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void ptt_on_queued_behind_a_tx_request_in_its_settle_wait_keys_after_it ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 107);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    established = false;
    // The radio reports another VFO B, which arms the settle timer of the next
    // Tx request; the PTT-on queued behind that request runs in the settle wait.
    harness.server ().send_text (QStringLiteral ("vfo:0,1,14075000;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().tx_frequency () == 14075000;}, 3000),
      qPrintable (harness.diagnostics ()));
    requested.tx_frequency (14077000);
    requested.frequency_request ({1, 2, Path::Tx, 14077000});
    auto keyed = requested;
    keyed.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (requested, 108);
    harness.set (keyed, 109);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx")) >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (harness.state ().tx_frequency (), Frequency {14077000});
    // Keying waited for VFO B.
    auto const confirmed = message_index (
      harness.server (), operation_start, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "1", "14077000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY (confirmed >= 0 && confirmed < trx);
  }

  void ptt_off_queued_behind_a_postponed_ptt_on_drops_it ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    quint64 established {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {if (result.outcome == Outcome::Established) established = result.request.id;});
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 101);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    requested.tx_frequency (14077000);
    requested.frequency_request ({1, 2, Path::Tx, 14077000});
    auto keyed = requested;
    keyed.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set_command_handler (
      [&harness, keyed, requested] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14077000"})
          return false;
        QMetaObject::invokeMethod (&harness.rig (), [&harness, keyed, requested] {
          harness.set_now (keyed, 103);
          harness.set_now (requested, 104);
          harness.server ().send_text (QStringLiteral ("vfo:0,1,14077000;"));
        }, Qt::QueuedConnection);
        return true;
      });
    harness.set (requested, 102);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established == 2;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // The postponed PTT-on would run within 20 ms of the request finishing.
    QVERIFY (!harness.server ().wait_for (
      [&harness, operation_start]
      {
        return message_index (harness.server (), operation_start, Direction::ClientToServer,
                              QStringLiteral ("trx")) >= 0;
      }, 300));
    QVERIFY (!harness.state ().ptt ());
  }

  void ptt_selects_the_configured_audio_source_data ()
  {
    QTest::addColumn<QString> ("protocol");
    QTest::addColumn<bool> ("tci_audio");
    QTest::newRow ("590Ctrl-network-audio") << QStringLiteral ("590Ctrl,1.9") << true;
    QTest::newRow ("590Ctrl-local-audio") << QStringLiteral ("590Ctrl,1.9") << false;
    QTest::newRow ("ExpertSDR3-network-audio") << QStringLiteral ("ExpertSDR3,2.0") << true;
    QTest::newRow ("ExpertSDR3-local-audio") << QStringLiteral ("ExpertSDR3,2.0") << false;
  }

  void ptt_selects_the_configured_audio_source ()
  {
    QFETCH (QString, protocol);
    QFETCH (bool, tci_audio);
    RigHarness harness {legacy_rig_factory (tci_audio ? tci__audio : 0)};
    harness.set_startup_handler ([protocol] (TciSimServer& server) {
      auto greeting = TciSimScript::greeting_messages (TciSimGreeting::Thetis);
      greeting.front () = QStringLiteral ("protocol:") + protocol;
      server.send_text (greeting.join (';') + ';');
    });
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& server = harness.server ();
    QCOMPARE (server.messages (Direction::ClientToServer, QStringLiteral ("audio_start")).size (),
              tci_audio ? 1 : 0);

    auto state = state_from (harness);
    state.ptt (true);
    auto cursor = harness.set (state, 2);
    QVERIFY2 (harness.wait_for_state (cursor, 2, [] (State const& state) {return state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    auto commands = server.messages (Direction::ClientToServer, QStringLiteral ("trx"));
    QCOMPARE (commands.size (), 1);
    QStringList expected {"0", "true"};
    if (tci_audio) expected.append (QStringLiteral ("tci"));
    QCOMPARE (commands.at (0).args, expected);

    state.ptt (false);
    cursor = harness.set (state, 3);
    QVERIFY2 (harness.wait_for_state (cursor, 3, [] (State const& state) {return !state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    commands = server.messages (Direction::ClientToServer, QStringLiteral ("trx"));
    QCOMPARE (commands.size (), 2);
    QCOMPARE (commands.at (1).args, (QStringList {"0", "false"}));
  }

  void stopped_tci_audio_blocks_rekey_but_allows_unkey ()
  {
    RigHarness harness {legacy_rig_factory (tci__audio)};
    QVERIFY (harness.listen ());
    QVERIFY2 (start_with_split_reply (harness), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    auto& server = harness.server ();

    auto state = state_from (harness);
    state.ptt (true);
    auto cursor = harness.set (state, 2);
    QVERIFY2 (harness.wait_for_state (cursor, 2, [] (State const& state) {return state.ptt ();}),
              qPrintable (harness.diagnostics ()));

    QSignalSpy stream_changed {&rig, &TCITransceiver::tci_done7};
    server.send_text (QStringLiteral ("audio_stop:0;"));
    QTRY_COMPARE_WITH_TIMEOUT (stream_changed.size (), 1, 3000);
    QVERIFY (!rig.stream_audio_);
    QVERIFY (harness.state ().ptt ());

    state.ptt (false);
    cursor = harness.set (state, 3);
    QVERIFY2 (harness.wait_for_state (cursor, 3, [] (State const& state) {return !state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    auto const commands = server.messages (Direction::ClientToServer, QStringLiteral ("trx"));
    QCOMPARE (commands.size (), 2);
    QCOMPARE (commands.at (1).args, (QStringList {"0", "false"}));

    auto const failure_cursor = harness.failure_count ();
    state.ptt (true);
    auto const rekey_start = server.transcript ().size ();
    cursor = harness.set (state, 4);
    QVERIFY2 (server.wait_for ([&] {
      return (harness.failure_count () > failure_cursor && server.client_disconnected ())
        || harness.observed_state_since (cursor, 4, [] (State const& state) {return state.ptt ();});
    }, 5000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (message_index (server, rekey_start, Direction::ClientToServer,
                             QStringLiteral ("trx")) < 0, qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor + 1);
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI audio stream is not active")),
              qPrintable (harness.diagnostics ()));
  }

  void an_unconfirmed_key_down_is_followed_by_ptt_off ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    // The radio keys, but its confirmation does not come within the time allowed.
    auto keyed = std::make_shared<bool> (false);
    harness.set_command_handler (
      [keyed] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("trx")) return false;
        *keyed = args.value (1) == QStringLiteral ("true");
        return true;
      });
    auto state = state_from (harness);
    state.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    harness.set (state, 2);
    QVERIFY2 (harness.wait_for_failure (failure_cursor), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.server ().wait_for ([&] {return harness.server ().client_disconnected ();}, 5000),
              qPrintable (harness.diagnostics ()));
    auto const commands = harness.server ().messages (Direction::ClientToServer, QStringLiteral ("trx"));
    QVERIFY2 (!commands.isEmpty (), qPrintable (harness.diagnostics ()));
    QCOMPARE (commands.first ().args.mid (0, 2), (QStringList {"0", "true"}));
    QVERIFY2 (!*keyed, qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed to set ptt")),
              qPrintable (harness.diagnostics ()));
  }

  void a_frequency_failure_while_keyed_unkeys ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 50;
    auto keyed = std::make_shared<bool> (false);
    harness.set_command_handler (
      [keyed] (QString const& verb, QStringList const& args, int)
      {
        if (verb == QStringLiteral ("trx")) *keyed = args.value (1) == QStringLiteral ("true");
        // The radio does not follow VFO A.
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto state = state_from (harness);
    state.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    harness.set (state, 2);
    QVERIFY2 (harness.server ().wait_for ([&harness] {return harness.state ().ptt ();}, 3000),
              qPrintable (harness.diagnostics ()));
    QVERIFY (*keyed);
    state.frequency (14100000);
    for (unsigned i = 1; i <= 5 && harness.failure_count () == failure_cursor; ++i)
      {
        state.frequency_request ({1, i, Path::Rx, 14100000});
        harness.set (state, 2 + i);
        harness.server ().wait_for ([&] {return harness.failure_count () > failure_cursor;}, 300);
      }
    QVERIFY2 (harness.server ().wait_for ([&] {return harness.server ().client_disconnected ();}, 5000),
              qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set rxfreq")),
              qPrintable (harness.diagnostics ()));
    QVERIFY2 (!*keyed, qPrintable (harness.diagnostics ()));
  }

  void closing_during_the_key_down_acknowledgement_unkeys ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = std::make_shared<bool> (false);
    auto * rig = &harness.rig ();
    harness.set_command_handler (
      [keyed, rig] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("trx")) return false;
        *keyed = args.value (1) == QStringLiteral ("true");
        if (*keyed) QTimer::singleShot (0, rig, [rig] {rig->stop ();});
        return true;
      });
    auto state = state_from (harness);
    state.ptt (true);
    harness.set (state, 2);
    QVERIFY2 (harness.server ().wait_for ([&] {return harness.server ().client_disconnected ();}, 5000),
              qPrintable (harness.diagnostics ()));
    auto const commands = harness.server ().messages (Direction::ClientToServer, QStringLiteral ("trx"));
    QVERIFY2 (!commands.isEmpty (), qPrintable (harness.diagnostics ()));
    QCOMPARE (commands.first ().args.mid (0, 2), (QStringList {"0", "true"}));
    QVERIFY2 (!*keyed, qPrintable (harness.diagnostics ()));
  }

  void closing_during_a_split_key_down_unkeys_before_split_goes_off_data ()
  {
    QTest::addColumn<bool> ("confirmed");
    QTest::newRow ("before the confirmation") << false;
    QTest::newRow ("as the confirmation comes in") << true;
  }

  void closing_during_a_split_key_down_unkeys_before_split_goes_off ()
  {
    QFETCH (bool, confirmed);
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto state = state_from (harness);
    state.split (true);
    state.tx_frequency (state.frequency () + 1000);
    harness.set (state, 2);
    QVERIFY2 (harness.server ().wait_for ([&harness] {return harness.state ().split ();}, 3000),
              qPrintable (harness.diagnostics ()));

    auto * rig = &harness.rig ();
    auto keyed = std::make_shared<bool> (false);
    auto keyed_at_split_off = std::make_shared<QList<bool>> ();
    harness.set_command_handler (
      [=] (QString const& verb, QStringList const& args, int)
      {
        if (verb == QStringLiteral ("split_enable") && args.last () == QStringLiteral ("false"))
          keyed_at_split_off->append (*keyed);
        if (verb != QStringLiteral ("trx")) return false;
        *keyed = args.value (1) == QStringLiteral ("true");
        if (*keyed && !confirmed) QTimer::singleShot (0, rig, [rig] {rig->stop ();});
        return !confirmed;
      });
    // Connected after the transceiver's own slot, so it has read the confirmation but not acted on it.
    if (confirmed)
      connect (static_cast<TCITransceiver *> (rig)->commander_, &QWebSocket::textMessageReceived, rig,
               [rig] (QString const& text) {
                 if (text.startsWith (QStringLiteral ("trx:0,true"))) rig->stop ();
               });
    state.ptt (true);
    harness.set (state, 3);
    QVERIFY2 (harness.server ().wait_for ([&] {return harness.server ().client_disconnected ();}, 5000),
              qPrintable (harness.diagnostics ()));
    QVERIFY2 (!keyed_at_split_off->isEmpty (), qPrintable (harness.diagnostics ()));
    QVERIFY2 (!keyed_at_split_off->contains (true), qPrintable (harness.diagnostics ()));
    QVERIFY2 (!*keyed, qPrintable (harness.diagnostics ()));
  }

  void ptt_off_during_the_key_down_acknowledgement_unkeys ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.ptt (true);
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    auto cancelled = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unkeyed, cancelled] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("trx") || args != QStringList {"0", "true"} || *cancelled)
          return false;
        // The PTT-off arrives before the radio acknowledges the key-down.
        *cancelled = true;
        harness.schedule_set (unkeyed, 105);
        harness.server ().send_text_later (QStringLiteral ("trx:0,true;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 106);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return message_index (harness.server (), operation_start, Direction::ClientToServer,
                              QStringLiteral ("trx"),
                              [] (Message const& message) {return has_args (message, {"0", "false"});})
          >= 0;
      }, 3000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void simplex_keying_with_a_vfo_a_that_never_follows_fails_before_trx ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    // Split is on from an earlier Tx request.
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 150);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));

    // A simplex keying command carries only an Rx request, and the radio
    // does not follow VFO A.
    rig.rx_confirm_timeout_ms_ = 100;
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14100000);
    keyed.tx_frequency (0);
    keyed.split (false);
    keyed.ptt (true);
    keyed.frequency_request ({1, 2, Path::Rx, 14100000});
    harness.set (keyed, 151);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set rxfreq")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void an_outstanding_split_off_command_counts_as_unconfirmed_before_split_keying ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    // The radio reports split on by itself; the corrective split-off command
    // is never answered.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const&, int)
      {
        return verb == QStringLiteral ("split_enable");
      });
    auto const split_command_start = harness.server ().transcript ().size ();
    harness.server ().send_text (QStringLiteral ("split_enable:0,true;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness, split_command_start]
      {
        return message_index (harness.server (), split_command_start, Direction::ClientToServer,
                              QStringLiteral ("split_enable"),
                              [] (Message const& message) {return has_args (message, {"0", "false"});})
          >= 0;
      }, 3000), qPrintable (harness.diagnostics ()));

    // An Rx-only keying command whose Tx frequency already matches VFO B. The
    // Rx frequency differs, so set () takes its Rx branch and only the pre-key
    // check can find the outstanding split command.
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14100000);
    keyed.tx_frequency (14075000);
    keyed.split (true);
    keyed.ptt (true);
    harness.set (keyed, 152);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed to enable split")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void halt_during_the_key_down_acknowledgement_unkeys_before_the_retune ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 300;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    auto keyed = state_from (harness);
    keyed.ptt (true);
    // Halt: PTT off with a simplex Rx retune that the radio never follows.
    auto halt = keyed;
    halt.ptt (false);
    halt.frequency (14100000);
    halt.frequency_request ({1, 1, Path::Rx, 14100000});
    auto halted = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, halt, halted] (QString const& verb, QStringList const& args, int)
      {
        if (verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0"))
          return true;
        if (verb != QStringLiteral ("trx") || args != QStringList {"0", "true"} || *halted)
          return false;
        // The Halt arrives before the radio acknowledges the key-down, which
        // it does 100 ms later.
        *halted = true;
        harness.schedule_set (halt, 161);
        harness.server ().send_text_later (QStringLiteral ("trx:0,true;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 160);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, &deferred, operation_start]
      {
        return deferred >= 1
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx"),
                            [] (Message const& message) {return has_args (message, {"0", "false"});})
            >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());
    QVERIFY (!harness.state ().ptt ());
    // The unkey is sent before the Halt's retune.
    auto const unkey = message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("trx"),
      [] (Message const& message) {return has_args (message, {"0", "false"});});
    auto const retune = message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14100000"});});
    QVERIFY (unkey >= 0 && retune >= 0 && unkey < retune);
  }

  void an_unrelated_ptt_state_does_not_replace_the_key_target ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    // While VFO B is being set to the target, another state with PTT on
    // arrives, carrying the radio's current VFO B (an unrelated update).
    auto unrelated = keyed;
    unrelated.tx_frequency (14075000);
    auto sent = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unrelated, sent] (QString const& verb, QStringList const& args, int)
      {
        if (*sent || verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "1", "14076000"})
          return false;
        *sent = true;
        harness.schedule_set (unrelated, 171);
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14076000;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 170);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx")) >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // The target of the keying was never replaced by the unrelated state.
    QCOMPARE (message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "1", "14075000"});}), -1);
  }

  void a_second_ptt_off_state_during_the_key_down_acknowledgement_is_held_too ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 300;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    auto keyed = state_from (harness);
    keyed.ptt (true);
    // As Halt Tx sends them: the PTT-off, then a second state with PTT off that
    // carries a request the radio never follows.
    auto halt = keyed;
    halt.ptt (false);
    auto retune = halt;
    retune.frequency (14100000);
    retune.frequency_request ({1, 1, Path::Rx, 14100000});
    auto halted = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, halt, retune, halted] (QString const& verb, QStringList const& args, int)
      {
        if (verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0"))
          return true;
        if (verb != QStringLiteral ("trx") || args != QStringList {"0", "true"} || *halted)
          return false;
        *halted = true;
        harness.schedule_set (halt, 163);
        harness.schedule_set (retune, 164);
        harness.server ().send_text_later (QStringLiteral ("trx:0,true;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 162);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, &deferred, operation_start]
      {
        return deferred >= 1
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx"),
                            [] (Message const& message) {return has_args (message, {"0", "false"});})
            >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());
    auto const unkey = message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("trx"),
      [] (Message const& message) {return has_args (message, {"0", "false"});});
    auto const vfo_a = message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14100000"});});
    QVERIFY (unkey >= 0 && vfo_a >= 0 && unkey < vfo_a);
  }

  void a_later_ptt_off_drops_a_ptt_on_held_behind_an_earlier_ptt_off ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.ptt (true);
    auto off = keyed;
    off.ptt (false);
    Request const correction {1, 91, Path::Tx, 14077000};
    auto retune = keyed;
    retune.tx_frequency (correction.target);
    retune.frequency_request (correction);
    retune.split (true);
    off.tx_frequency_command (false);
    QSignalSpy results {&harness.rig (), &Transceiver::frequency_result};
    // Off, on with a TX correction, off arrive before the acknowledgement.
    harness.set_command_handler (
      [&harness, retune, off] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("trx") || args != QStringList {"0", "true"})
          return false;
        harness.set_now (off, 211);
        harness.set_now (retune, 212);
        harness.set_now (off, 213);
        harness.server ().send_text (QStringLiteral ("trx:0,true;"));
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto const cursor = harness.set (keyed, 210);
    QVERIFY2 (harness.wait_for_state (cursor, 213, [] (State const& state) {return !state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (results.size (), 1);
    auto const dropped = qvariant_cast<Result> (results.first ().first ());
    QVERIFY (same_operation (dropped.request, correction));
    QCOMPARE (dropped.outcome, Outcome::Deferred);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (!harness.state ().ptt ());
    int key_downs {0};
    for (int i = operation_start; i < harness.server ().transcript ().size (); ++i)
      {
        auto const& message = harness.server ().transcript ()[i];
        key_downs += message.direction == Direction::ClientToServer
          && message.verb == QStringLiteral ("trx") && has_args (message, {"0", "true"});
      }
    QCOMPARE (key_downs, 1);
    retune.ptt (false);
    auto const retry_cursor = harness.set (retune, 214);
    QVERIFY2 (harness.wait_for_state (retry_cursor, 214, [&] (State const& state) {
                return state.split () && state.tx_frequency () == correction.target;
              }), qPrintable (harness.diagnostics ()));
    auto const retried = qvariant_cast<Result> (results.last ().first ());
    QVERIFY (same_operation (retried.request, correction));
    QCOMPARE (retried.outcome, Outcome::Established);
  }

  void a_newer_tx_request_during_the_pre_key_wait_is_followed ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    // The Rx frequency changes, so set () takes its Rx branch and the pre-key
    // check does the Tx work.
    auto keyed = state_from (harness);
    keyed.frequency (14100000);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    // While VFO B is being set to 14076000, a newer Tx request for 14077000
    // is accepted.
    auto newer = keyed;
    newer.tx_frequency (14077000);
    newer.frequency_request ({1, 7, Path::Tx, 14077000});
    auto sent = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, newer, sent] (QString const& verb, QStringList const& args, int)
      {
        if (*sent || verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "1", "14076000"})
          return false;
        *sent = true;
        harness.schedule_set (newer, 181);
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14076000;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 180);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx")) >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // The keying followed the newer target.
    auto const newer_vfo_b = message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "1", "14077000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY (newer_vfo_b >= 0 && newer_vfo_b < trx);
  }

  void simplex_keying_with_split_reported_on_and_vfo_a_right_fails_before_trx ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    // The radio reports split on by itself; the corrective split-off command
    // is never answered.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const&, int)
      {
        return verb == QStringLiteral ("split_enable");
      });
    auto const split_command_start = harness.server ().transcript ().size ();
    harness.server ().send_text (QStringLiteral ("split_enable:0,true;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness, split_command_start]
      {
        return message_index (harness.server (), split_command_start, Direction::ClientToServer,
                              QStringLiteral ("split_enable"),
                              [] (Message const& message) {return has_args (message, {"0", "false"});})
          >= 0;
      }, 3000), qPrintable (harness.diagnostics ()));

    // Simplex keying with VFO A already where it is wanted: only the split
    // state can stop it.
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.tx_frequency (0);
    keyed.split (false);
    keyed.ptt (true);
    harness.set (keyed, 190);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed to disable split")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
  }

  void an_unrelated_ptt_state_does_not_pull_vfo_a_during_simplex_keying ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.frequency (14100000);
    keyed.tx_frequency (0);
    keyed.ptt (true);
    // While VFO A is being set, another state with PTT on arrives, carrying
    // another Rx frequency and no request.
    auto unrelated = keyed;
    unrelated.frequency (14074000);
    auto sent = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, unrelated, sent] (QString const& verb, QStringList const& args, int)
      {
        if (*sent || verb != QStringLiteral ("vfo")
            || args != QStringList {"0", "0", "14100000"})
          return false;
        *sent = true;
        harness.schedule_set (unrelated, 201);
        harness.server ().send_text_later (QStringLiteral ("vfo:0,0,14100000;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 200);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx")) >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // VFO A was never set back to the unrelated state's frequency.
    QCOMPARE (message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14074000"});}), -1);
  }

  void deferred_tx_vfo_miss_is_rechecked_before_keying ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    auto drop = std::make_shared<bool> (true);
    harness.set_command_handler (
      [drop] (QString const& verb, QStringList const& args, int)
      {
        return *drop && verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 77);
    QVERIFY2 (harness.server ().wait_for ([&deferred] {return deferred == 1;}, 3000),
              qPrintable (harness.diagnostics ()));

    // The radio follows VFO B again before the operator keys. The Rx branch of
    // set() runs, then VFO B is re-checked and confirmed before PTT.
    *drop = false;
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 1000;
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    auto keyed = state_from (harness);
    keyed.frequency (14074100);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    auto const cursor = harness.set (keyed, 78);
    QVERIFY2 (harness.wait_for_state (cursor, 78, [] (State const& state) {return state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    auto const vfo = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("vfo"),
                                    [] (Message const& message) {return has_args (message, {"0", "1", "14076000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY2 (vfo >= 0 && trx > vfo, qPrintable (harness.diagnostics ()));
  }

  void unconfirmed_tx_vfo_while_transmitting_is_fatal ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.ptt (true);
    auto const cursor = harness.set (requested, 70);
    QVERIFY2 (harness.wait_for_state (cursor, 70,
      [] (State const& state) {return state.ptt ();}), qPrintable (harness.diagnostics ()));

    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 100;
    auto const failure_cursor = harness.failure_count ();
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    requested.tx_frequency (14077000);
    harness.set (requested, 71);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set txfreq")),
              qPrintable (harness.diagnostics ()));
  }

  void confirmed_tx_vfo_resets_the_miss_count ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.tx_confirm_timeout_ms_ = 50;
    auto const failure_cursor = harness.failure_count ();
    int deferred {0};
    int established {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&] (Result const& result)
                      {
                        deferred += result.outcome == Outcome::Deferred;
                        established += result.outcome == Outcome::Established;
                      });
    auto drop = std::make_shared<bool> (true);
    harness.set_command_handler (
      [drop] (QString const& verb, QStringList const& args, int)
      {
        return *drop && verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    auto requested = state_from (harness);
    requested.split (true);
    requested.tx_frequency (14076000);
    unsigned id {0};
    auto const request = [&]
      {
        requested.frequency_request ({1, ++id, Path::Tx, 14076000});
        harness.set (requested, 80 + id);
      };
    // Four misses for one Tx frequency, a confirmation of it, then a miss for
    // the same frequency after the radio has moved VFO B: the count restarts.
    for (int i = 1; i <= 4; ++i)
      {
        request ();
        QVERIFY2 (harness.server ().wait_for ([&] {return deferred == i;}, 3000),
                  qPrintable (harness.diagnostics ()));
      }
    *drop = false;
    rig.tx_confirm_timeout_ms_ = 1000;
    request ();
    QVERIFY2 (harness.server ().wait_for ([&] {return established == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    harness.server ().send_text (QStringLiteral ("vfo:0,1,14075000;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().tx_frequency () == 14075000;}, 3000),
      qPrintable (harness.diagnostics ()));
    *drop = true;
    rig.tx_confirm_timeout_ms_ = 50;
    request ();
    QVERIFY2 (harness.server ().wait_for ([&] {return deferred == 5;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void replayed_ptt_on_keeps_the_states_held_behind_it ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    bool established {false};
    bool third_seen {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&] (Result const& result)
                      {
                        established = established || result.outcome == Outcome::Established;
                        third_seen = third_seen || (result.request.id == 3
                                                    && result.request.path == Path::Rx
                                                    && result.outcome == Outcome::Established);
                      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 111);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14077000"})
          return false;
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14077000;"), 150);
        return true;
      });
    requested.tx_frequency (14077000);
    requested.frequency_request ({1, 2, Path::Tx, 14077000});
    // Two PTT-ons held behind the Tx request; the second carries a request of
    // its own, which must still be processed after the first is replayed.
    auto keyed = requested;
    keyed.ptt (true);
    auto keyed_again = keyed;
    keyed_again.frequency_request ({1, 3, Path::Rx, keyed.frequency ()});
    auto const failure_cursor = harness.failure_count ();
    harness.set (requested, 112);
    harness.set (keyed, 113);
    harness.set (keyed_again, 114);
    auto const operation_start = harness.server ().transcript ().size ();
    QVERIFY2 (harness.server ().wait_for (
      [&harness, &third_seen] {return harness.state ().ptt () && third_seen;}, 5000),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    // Keying waited for VFO B.
    auto const confirmed = message_index (
      harness.server (), operation_start, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "1", "14077000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY (confirmed >= 0 && confirmed < trx);
  }

  void a_retry_that_finds_vfo_b_at_the_target_resets_the_miss_count ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.tx_confirm_timeout_ms_ = 50;
    auto const failure_cursor = harness.failure_count ();
    int deferred {0};
    int established {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&] (Result const& result)
                      {
                        deferred += result.outcome == Outcome::Deferred;
                        established += result.outcome == Outcome::Established;
                      });
    auto drop = std::make_shared<bool> (true);
    harness.set_command_handler (
      [drop] (QString const& verb, QStringList const& args, int)
      {
        return *drop && verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    auto requested = state_from (harness);
    requested.split (true);
    requested.tx_frequency (14076000);
    unsigned id {0};
    auto const request = [&]
      {
        requested.frequency_request ({1, ++id, Path::Tx, 14076000});
        harness.set (requested, 120 + id);
      };
    for (int i = 1; i <= 4; ++i)
      {
        request ();
        QVERIFY2 (harness.server ().wait_for ([&] {return deferred == i;}, 3000),
                  qPrintable (harness.diagnostics ()));
      }
    // The radio reports the awaited VFO B late; the retry then finds it already
    // at the target and is established without entering the backend's wait.
    harness.server ().send_text (QStringLiteral ("vfo:0,1,14076000;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().tx_frequency () == 14076000;}, 3000),
      qPrintable (harness.diagnostics ()));
    request ();
    QVERIFY2 (harness.server ().wait_for ([&] {return established >= 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    // The radio moves VFO B away again; one miss for the same frequency
    // starts a new count.
    harness.server ().send_text (QStringLiteral ("vfo:0,1,14075000;"));
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().tx_frequency () == 14075000;}, 3000),
      qPrintable (harness.diagnostics ()));
    request ();
    QVERIFY2 (harness.server ().wait_for ([&] {return deferred == 5;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void established_result_on_record_resets_the_miss_count ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    int established {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established += result.outcome == Outcome::Established;});
    auto requested = state_from (harness);
    requested.split (true);
    requested.tx_frequency (14076000);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 161);
    QVERIFY2 (harness.server ().wait_for ([&] {return established == 1;}, 3000),
              qPrintable (harness.diagnostics ()));
    // Misses are on record for the target; the same request is repeated and is
    // answered from the result already on record, without entering the wait.
    rig.tx_unconfirmed_ = 3;
    harness.set (requested, 162);
    QVERIFY2 (harness.server ().wait_for ([&] {return established == 2;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (rig.tx_unconfirmed_, 0);
  }

  void ptt_off_in_the_tx_request_settle_wait_does_not_reenter_it ()
  {
    using namespace RigFrequency;
    // Entering a running event loop again is reported by Qt as a warning.
    static int reentered;
    reentered = 0;
    static QtMessageHandler previous_handler;
    previous_handler = qInstallMessageHandler (
      [] (QtMsgType type, QMessageLogContext const& context, QString const& message)
      {
        if (message.contains (QStringLiteral ("already called exec")))
          ++reentered;
        else if (previous_handler)
          previous_handler (type, context, message);
      });
    auto const restore_handler = qScopeGuard ([] {qInstallMessageHandler (previous_handler);});
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    bool established {false};
    bool halt_deferred {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established, &halt_deferred] (Result const& result)
                      {
                        established = established || result.outcome == Outcome::Established;
                        halt_deferred = halt_deferred || (result.request.id == 4
                                                          && result.outcome == Outcome::Deferred);
                      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    requested.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (requested, 131);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    // A band change makes the next Tx request sleep before it sends VFO B.
    requested.frequency (7074000);
    requested.frequency_request ({1, 2, Path::Rx, 7074000});
    requested.tx_frequency (7076000);
    requested.frequency_request ({1, 3, Path::Tx, 7076000});
    // The PTT-off snapshot still carries the Tx target and arrives inside that
    // sleep.
    auto halt = requested;
    halt.frequency_request ({1, 4, Path::Tx, 7076000});
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    // The Rx request is applied just before the Tx request in the same set (),
    // so its result is followed by the Tx request's settle sleep; the halt is
    // delivered from the event loop that sleep runs.
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&harness, halt] (Result const& result)
                      {
                        if (result.request.id == 2 && result.outcome == Outcome::Established)
                          harness.schedule_set (halt, 133);
                      });
    harness.set (requested, 132);
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().tx_frequency () == 7076000;}, 8000),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx")), -1);
    QVERIFY (!harness.state ().ptt ());
    // The PTT-off did not enter the sleep's event loop again, and did not
    // start a second Tx VFO operation inside the first.
    QVERIFY (halt_deferred);   // it did arrive inside the wait
    QCOMPARE (reentered, 0);
    QCOMPARE (vfo_sends (harness, operation_start, {"0", "1", "7076000"}), 1);
  }

  void simplex_keying_verifies_vfo_a_after_split_is_turned_off ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());
    rig.rx_confirm_timeout_ms_ = 50;
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    // Split is on and VFO B established first.
    auto split = state_from (harness);
    split.tx_frequency (14076000);
    split.split (true);
    split.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (split, 141);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    // The radio never moves VFO A.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    // One PTT-on snapshot: an Rx retune and a split-disable request. VFO A
    // carries the keyed transmission, so its miss is fatal.
    auto keyed = state_from (harness);
    keyed.frequency (14073000);
    keyed.frequency_request ({1, 2, Path::Rx, 14073000});
    keyed.tx_frequency (0);
    keyed.split (false);
    keyed.frequency_request ({1, 3, Path::Tx, 0});
    keyed.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 142);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 5000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set rxfreq")),
              qPrintable (harness.diagnostics ()));
    // Nothing keyed on the old VFO A.
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx"),
                             [] (Message const& message) {return has_args (message, {"0", "true"});}),
              -1);
  }

  void ptt_on_during_a_vfo_a_wait_without_split_keys_after_it_data ()
  {
    QTest::addColumn<bool> ("repeat_request");
    QTest::newRow ("tagged") << true;
    QTest::newRow ("cached-dial") << false;
  }

  void ptt_on_during_a_vfo_a_wait_without_split_keys_after_it ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QFETCH (bool, repeat_request);
    auto requested = state_from (harness);
    QCOMPARE (requested.frequency (), initial_frequency);
    requested.frequency (14073000);
    requested.frequency_request ({1, 1, Path::Rx, 14073000});
    auto keyed = repeat_request ? requested : state_from (harness);
    keyed.rx_frequency_command (repeat_request);
    keyed.ptt (true);
    harness.set_command_handler (
      [&harness, keyed] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "0", "14073000"})
          return false;
        // Deliver key-down inside the VFO A wait before confirming the new dial.
        harness.set_now (keyed, 152);
        harness.server ().send_text (QStringLiteral ("vfo:0,0,14073000;"));
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (requested, 151);
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().ptt ();}, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    auto const confirmed = message_index (
      harness.server (), operation_start, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14073000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY (confirmed >= 0 && confirmed < trx);
    QCOMPARE (harness.state ().frequency (), requested.frequency ());
    QCOMPARE (message_index (harness.server (), confirmed + 1, Direction::ClientToServer,
                             QStringLiteral ("vfo"),
                             [] (Message const& message) {return has_args (message, {"0", "0", "14074000"});}),
              -1);
  }

  void simplex_ptt_on_during_a_vfo_a_wait_while_split_is_reported_on_is_held ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    bool established {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&established] (Result const& result)
                      {established = established || result.outcome == Outcome::Established;});
    // Split is on from an earlier Tx request.
    auto split = state_from (harness);
    split.tx_frequency (14076000);
    split.split (true);
    split.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (split, 220);
    QVERIFY2 (harness.server ().wait_for ([&established] {return established;}, 3000),
              qPrintable (harness.diagnostics ()));
    // The radio confirms the new VFO A only 150 ms after the command.
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "0", "14073000"})
          return false;
        harness.server ().send_text_later (QStringLiteral ("vfo:0,0,14073000;"), 150);
        return true;
      });
    // A simplex Rx retune is waiting for VFO A while the radio still reports
    // split; the simplex PTT-on arrives inside that wait.
    auto requested = state_from (harness);
    requested.frequency (14073000);
    requested.tx_frequency (0);
    requested.split (false);
    requested.frequency_request ({1, 2, Path::Rx, 14073000});
    auto keyed = requested;
    keyed.ptt (true);
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (requested, 221);
    harness.set (keyed, 222);
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().ptt ();}, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    auto const confirmed = message_index (
      harness.server (), operation_start, Direction::ServerToClient, QStringLiteral ("vfo"),
      [] (Message const& message) {return has_args (message, {"0", "0", "14073000"});});
    auto const trx = message_index (harness.server (), operation_start, Direction::ClientToServer,
                                    QStringLiteral ("trx"));
    QVERIFY (confirmed >= 0 && confirmed < trx);
  }

  void a_ptt_off_without_a_request_in_the_tx_wait_still_turns_split_off ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    // Back to receive and simplex, with no frequency request.
    auto off = state_from (harness);
    off.tx_frequency (0);
    off.split (false);
    off.ptt (false);
    auto sent = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, off, sent] (QString const& verb, QStringList const& args, int)
      {
        if (*sent || verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14076000"})
          return false;
        *sent = true;
        harness.schedule_set (off, 231);
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14076000;"), 100);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 230);
    QTest::qWait (1500);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (!harness.state ().ptt ());
    // Split was turned off again.
    QVERIFY (message_index (
      harness.server (), operation_start, Direction::ClientToServer, QStringLiteral ("split_enable"),
      [] (Message const& message) {return has_args (message, {"0", "false"});}) >= 0);
    QVERIFY (!harness.state ().split ());
  }

  void ptt_off_in_the_rx_wait_of_set_cancels_keying_without_failing_the_rig ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 300;
    // The radio never follows VFO A.
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto keyed = state_from (harness);
    keyed.frequency (14073000);
    keyed.frequency_request ({1, 1, Path::Rx, 14073000});
    keyed.ptt (true);
    // The Halt carries its own Rx retune.
    auto halt = keyed;
    halt.ptt (false);
    halt.frequency (14074000);
    halt.frequency_request ({1, 2, Path::Rx, 14074000});
    // The Halt arrives inside the wait.
    QTimer::singleShot (50, &harness.server (), [&harness, halt] {harness.set (halt, 241);});
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 240);
    QTest::qWait (1500);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());
    QVERIFY (!harness.state ().ptt ());
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx"),
                             [] (Message const& message) {return has_args (message, {"0", "true"});}),
              -1);
  }

  void ptt_off_in_the_rx_wait_without_a_request_cancels_keying_without_failing_the_rig ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 300;
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    // Simplex keying with VFO A away from the Rx frequency and no request: set ()
    // waits for VFO A itself, and the PTT-off arrives inside that wait.
    auto keyed = state_from (harness);
    keyed.frequency (14100000);
    keyed.tx_frequency (0);
    keyed.split (false);
    keyed.ptt (true);
    auto off = keyed;
    off.ptt (false);
    QTimer::singleShot (50, &harness.server (), [&harness, off] {harness.set (off, 251);});
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (keyed, 250);
    QTest::qWait (1500);
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (harness.state ().online ());
    QVERIFY (!harness.state ().ptt ());
    QCOMPARE (message_index (harness.server (), operation_start, Direction::ClientToServer,
                             QStringLiteral ("trx"),
                             [] (Message const& message) {return has_args (message, {"0", "true"});}),
              -1);
  }

  void ptt_off_during_a_tx_correction_while_keyed_still_unkeys ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto keyed = state_from (harness);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.ptt (true);
    keyed.frequency_request ({1, 1, Path::Tx, 14076000});
    harness.set (keyed, 260);
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().ptt ();}, 5000), qPrintable (harness.diagnostics ()));
    // A Tx correction while keyed waits for VFO B; the end-of-period PTT-off
    // arrives inside that wait.
    auto corrected = keyed;
    corrected.tx_frequency (14077000);
    corrected.frequency_request ({1, 2, Path::Tx, 14077000});
    auto off = corrected;
    off.ptt (false);
    auto sent = std::make_shared<bool> (false);
    harness.set_command_handler (
      [&harness, off, sent] (QString const& verb, QStringList const& args, int)
      {
        if (*sent || verb != QStringLiteral ("vfo") || args != QStringList {"0", "1", "14077000"})
          return false;
        *sent = true;
        harness.schedule_set (off, 262);
        harness.server ().send_text_later (QStringLiteral ("vfo:0,1,14077000;"), 150);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    harness.set (corrected, 261);
    QVERIFY2 (harness.server ().wait_for (
      [&harness, operation_start]
      {
        return !harness.state ().ptt ()
          && message_index (harness.server (), operation_start, Direction::ClientToServer,
                            QStringLiteral ("trx"),
                            [] (Message const& message) {return has_args (message, {"0", "false"});})
            >= 0;
      }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void rx_miss_while_keyed_with_split_is_deferred ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 50;
    bool rx_deferred {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&rx_deferred] (Result const& result)
                      {
                        rx_deferred = rx_deferred || (result.request.id == 2
                                                      && result.request.path == Path::Rx
                                                      && result.outcome == Outcome::Deferred);
                      });
    // Keyed with split on: VFO B carries the transmission, so a VFO A that
    // lags (a Doppler step) is not fatal.
    auto keyed = state_from (harness);
    keyed.tx_frequency (14076000);
    keyed.split (true);
    keyed.frequency_request ({1, 1, Path::Tx, 14076000});
    keyed.ptt (true);
    auto const cursor = harness.set (keyed, 171);
    QVERIFY2 (harness.wait_for_state (cursor, 171, [] (State const& state) {return state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto const failure_cursor = harness.failure_count ();
    keyed.frequency (14073000);
    keyed.frequency_request ({1, 2, Path::Rx, 14073000});
    harness.set (keyed, 172);
    QVERIFY2 (harness.server ().wait_for ([&rx_deferred] {return rx_deferred;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void rx_miss_while_unkeying_is_deferred_not_fatal ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 50;
    bool rx_deferred {false};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&rx_deferred] (Result const& result)
                      {
                        rx_deferred = rx_deferred || (result.request.id == 1
                                                      && result.request.path == Path::Rx
                                                      && result.outcome == Outcome::Deferred);
                      });
    // Split off: VFO A carried the transmission. Moving it back to the Rx
    // frequency when the key goes up is not part of keying, so a miss there is
    // deferred like any other.
    auto keyed = state_from (harness);
    keyed.ptt (true);
    auto const cursor = harness.set (keyed, 181);
    QVERIFY2 (harness.wait_for_state (cursor, 181, [] (State const& state) {return state.ptt ();}),
              qPrintable (harness.diagnostics ()));
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto const failure_cursor = harness.failure_count ();
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    unkeyed.frequency (14073000);
    unkeyed.frequency_request ({1, 1, Path::Rx, 14073000});
    harness.set (unkeyed, 182);
    QVERIFY2 (harness.server ().wait_for ([&rx_deferred] {return rx_deferred;}, 3000),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    QVERIFY (!harness.state ().ptt ());
  }

  void direct_audio_set_does_not_drop_a_held_ptt_on ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto requested = state_from (harness);
    requested.frequency (14073000);
    requested.frequency_request ({1, 1, Path::Rx, 14073000});
    auto keyed = requested;
    keyed.ptt (true);
    // A set that carries PTT and an audio change, and arrives while the PTT-on
    // is held, waits behind it; it must not drop the held PTT-on.
    // It is delivered from the Rx result, inside the wait, so only the rule that
    // a PTT set waits behind held ones can hold it.
    auto audio = keyed;
    audio.trfrequency (1800);
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&harness, audio] (Result const& result)
                      {
                        if (result.request.id == 1 && result.outcome == Outcome::Established)
                          harness.set_now (audio, 153);
                      });
    harness.set_command_handler (
      [&harness, keyed] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("vfo") || args != QStringList {"0", "0", "14073000"})
          return false;
        QMetaObject::invokeMethod (&harness.rig (), [&harness, keyed] {
          harness.set_now (keyed, 152);
          harness.server ().send_text (QStringLiteral ("vfo:0,0,14073000;"));
        }, Qt::QueuedConnection);
        return true;
      });
    auto const failure_cursor = harness.failure_count ();
    harness.set (requested, 151);
    QVERIFY2 (harness.server ().wait_for (
      [&harness] {return harness.state ().ptt ();}, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
  }

  void ptt_on_off_on_during_the_key_down_ack_ends_keyed ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    // The radio acknowledges the key-down only 300 ms after the command.
    harness.set_command_handler (
      [&harness] (QString const& verb, QStringList const& args, int)
      {
        if (verb != QStringLiteral ("trx") || args.value (1) != QStringLiteral ("true"))
          return false;
        harness.server ().send_text_later (QStringLiteral ("trx:0,true;"), 300);
        return true;
      });
    auto keyed = state_from (harness);
    keyed.ptt (true);
    auto unkeyed = keyed;
    unkeyed.ptt (false);
    auto const failure_cursor = harness.failure_count ();
    // A PTT-off and a new PTT-on arrive inside the key-down wait: the last
    // intent is PTT on, so the radio must end keyed.
    harness.set (keyed, 191);
    harness.set (unkeyed, 192);
    harness.set (keyed, 193);
    auto key_downs = [&harness]
      {
        int n {0};
        for (auto const& message : harness.server ().messages (Direction::ClientToServer,
                                                               QStringLiteral ("trx")))
          if (has_args (message, {"0", "true"})) ++n;
        return n;
      };
    QVERIFY2 (harness.server ().wait_for (
      [&harness, &key_downs] {return harness.state ().ptt () && key_downs () >= 2;}, 5000),
      qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), failure_cursor);
    auto const trx = harness.server ().messages (Direction::ClientToServer, QStringLiteral ("trx"));
    QVERIFY (!trx.isEmpty ());
    QVERIFY (has_args (trx.last (), {"0", "true"}));
  }

  void mode_waits_for_a_deferred_rx_request_and_is_sent_by_its_retry ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& server = harness.server ();
    // The radio is in another mode than the one the QSY asks for.
    server.send_text ("modulation:0,cw");
    QVERIFY2 (harness.wait_for_current_state ([] (State const& state) {
      return state.mode () == Transceiver::CW;
    }, 2000), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).rx_confirm_timeout_ms_ = 50;
    QSignalSpy statuses {&harness.rig (), &Transceiver::mode_status};
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("0");
      });
    auto requested = state_from (harness);
    requested.frequency (14073000);
    requested.mode (Transceiver::DIG_U);
    requested.frequency_request ({1, 1, Path::Rx, 14073000});
    auto const operation_start = server.transcript ().size ();
    harness.set (requested, 201);
    // The application retries after 500 ms; the event loop has to run first.
    QTest::qWait (600);
    // The retry is the same request, and the radio still does not follow.
    harness.set (requested, 202);
    QTest::qWait (2500);
    // No mode was sent, and the radio's own mode is not reported as a result
    // of the preparation: the policy would take it for a refusal.
    QCOMPARE (message_index (server, operation_start, Direction::ClientToServer,
                             QStringLiteral ("modulation")), -1);
    for (auto const& call : statuses)
      QCOMPARE (qvariant_cast<Transceiver::ModeStatus> (call.at (0)).kind,
                Transceiver::ModeStatusKind::Preparing);
    // The radio follows: the retry establishes the frequency and sends the mode.
    harness.set_command_handler ([] (QString const&, QStringList const&, int) {return false;});
    harness.set (requested, 203);
    QVERIFY2 (server.wait_for (
      [&] {return message_index (server, operation_start, Direction::ClientToServer,
                                 QStringLiteral ("modulation")) >= 0;}, 3000),
      qPrintable (harness.diagnostics ()));
    QVERIFY2 (server.wait_for ([&statuses] {
      for (auto const& call : statuses)
        {
          auto const status = qvariant_cast<Transceiver::ModeStatus> (call.at (0));
          if (status.kind != Transceiver::ModeStatusKind::Preparing
              && status.mode == Transceiver::DIG_U) return true;
        }
      return false;
    }, 5000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), 0);
  }

  void repeatedly_unconfirmed_tx_vfo_is_still_fatal ()
  {
    using namespace RigFrequency;
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    static_cast<TCITransceiver&> (harness.rig ()).tx_confirm_timeout_ms_ = 50;
    auto const failure_cursor = harness.failure_count ();
    auto const operation_start = harness.server ().transcript ().size ();
    int deferred {0};
    QObject::connect (&harness.rig (), &Transceiver::frequency_result, &harness.server (),
                      [&deferred] (Result const& result)
                      {deferred += result.outcome == Outcome::Deferred;});
    harness.set_command_handler (
      [] (QString const& verb, QStringList const& args, int)
      {
        return verb == QStringLiteral ("vfo") && args.value (1) == QStringLiteral ("1");
      });
    auto requested = state_from (harness);
    requested.tx_frequency (14076000);
    requested.split (true);
    // Each of the first four misses is deferred; the fifth is fatal.
    for (unsigned i = 1; i <= 4; ++i)
      {
        requested.frequency_request ({1, i, Path::Tx, 14076000});
        harness.set (requested, 50 + i);
        QVERIFY2 (harness.server ().wait_for (
          [&deferred, i] {return deferred == static_cast<int> (i);}, 3000),
          qPrintable (harness.diagnostics ()));
        QCOMPARE (harness.failure_count (), failure_cursor);
      }
    requested.frequency_request ({1, 5, Path::Tx, 14076000});
    harness.set (requested, 55);
    QVERIFY2 (harness.wait_for_failure (failure_cursor, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (harness.diagnostics ().contains (QStringLiteral ("TCI failed set txfreq")),
              qPrintable (harness.diagnostics ()));
    QCOMPARE (vfo_sends (harness, operation_start, {"0", "1", "14076000"}), 5);
  }

  void case_insensitive_generic_server_commands_modes_and_booleans ()
  {
    RigHarness harness;
    harness.set_startup_handler ([] (TciSimServer& server)
    {
      server.send_text (QStringLiteral (
        "PROTOCOL:590Ctrl,1.9;DEVICE:TS590SG;TRX_COUNT:2;CHANNELS_COUNT:2;"
        "VFO:0,0,14074000;VFO:0,1,14074000;MODULATION:0,USB;SPLIT_ENABLE:0,FALSE;"
        "START;READY;"));
    });
    auto split_state = std::make_shared<bool> (false);
    QVERIFY (harness.listen ());
    harness.set_command_handler ([&harness, split_state] (QString const& verb, QStringList const& args, int)
    {
      if (verb == QStringLiteral ("vfo") && args.size () >= 3)
        {
          harness.server ().send_text (QStringLiteral ("VFO:%1,%2,%3")
                                       .arg (args.at (0), args.at (1), args.at (2)));
          return true;
        }
      if (verb == QStringLiteral ("modulation") && args.size () >= 2)
        {
          harness.server ().send_text (QStringLiteral ("MODULATION:%1,%2")
                                       .arg (args.at (0), args.at (1).toUpper ()));
          return true;
        }
      if (verb == QStringLiteral ("split_enable"))
        {
          if (args.size () == 2 || (args.size () == 1 && args.at (0) != QStringLiteral ("0")))
            {
              auto const value = args.size () == 2 ? args.at (1) : args.at (0);
              *split_state = value == QStringLiteral ("true");
            }
          harness.server ().send_text (QStringLiteral ("SPLIT_ENABLE:0,%1")
                                       .arg (*split_state ? "TRUE" : "FALSE"));
          return true;
        }
      if (verb == QStringLiteral ("trx") && args.size () >= 2)
        {
          harness.server ().send_text (QStringLiteral ("TRX:%1,%2")
                                       .arg (args.at (0), args.at (1).toUpper ()));
          return true;
        }
      return false;
    });
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.state ().frequency (), Frequency {14074000});
    QCOMPARE (harness.state ().mode (), Transceiver::USB);

    // Switching frequency and mode with uppercase replies must not stall or fail.
    QElapsedTimer elapsed;
    elapsed.start ();
    auto requested = state_from (harness);
    requested.frequency (7074000);
    requested.mode (Transceiver::DIG_U);
    auto const mode_cursor = harness.set (requested, 210);
    QVERIFY2 (harness.wait_for_state (mode_cursor, 210, [] (State const& state) {
      return state.frequency () == 7074000 && state.mode () == Transceiver::DIG_U;
    }, 3000), qPrintable (harness.diagnostics ()));
    QVERIFY2 (elapsed.elapsed () < 900, "mode confirmation should not hit the 1 s timeout");

    // Split enable, TX VFO, and PTT transitions with uppercase booleans.
    requested = state_from (harness);
    requested.tx_frequency (7076000);
    requested.split (true);
    requested.ptt (true);
    auto const tx_cursor = harness.set (requested, 211);
    QVERIFY2 (harness.wait_for_state (tx_cursor, 211, [] (State const& state) {
      return state.split () && state.tx_frequency () == 7076000 && state.ptt ();
    }, 3000), qPrintable (harness.diagnostics ()));

    requested.ptt (false);
    auto const rx_cursor = harness.set (requested, 212);
    QVERIFY2 (harness.wait_for_state (rx_cursor, 212, [] (State const& state) {
      return !state.ptt ();
    }, 3000), qPrintable (harness.diagnostics ()));
    QCOMPARE (harness.failure_count (), 0);
  }

  void batched_mode_reply_during_mode_wait_still_processes_following_commands ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());

    rig.busy_mode_ = true;
    rig.requested_mode_ = QStringLiteral ("digu");
    QMetaObject::invokeMethod (
      &rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("MODULATION:0,DIGU;VFO:0,0,7074000;SPLIT_ENABLE:0,TRUE;")));
    rig.busy_mode_ = false;

    QCOMPARE (rig.mode_, QStringLiteral ("digu"));
    QCOMPARE (rig.rx_frequency_, QStringLiteral ("7074000"));
    QCOMPARE (rig.split_, true);
  }

  void malformed_booleans_and_bare_commands_do_not_corrupt_state ()
  {
    RigHarness harness;
    QVERIFY (harness.listen ());
    QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
    auto& rig = static_cast<TCITransceiver&> (harness.rig ());

    // Invalid boolean on TRX must not acknowledge a pending PTT wait or alter PTT_.
    QSignalSpy ptt_done {&rig, &TCITransceiver::tci_done3};
    rig.PTT_ = false;
    rig.requested_PTT_ = false;
    QMetaObject::invokeMethod (
      &rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("TRX:0,bogus;")));
    QCOMPARE (ptt_done.count (), 0);
    QCOMPARE (rig.PTT_, false);

    // Valid uppercase boolean on TRX updates state and acknowledges wait.
    rig.requested_PTT_ = true;
    QMetaObject::invokeMethod (
      &rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("TRX:0,TRUE;")));
    QCOMPARE (ptt_done.count (), 1);
    QCOMPARE (rig.PTT_, true);

    // Invalid boolean on RX_ENABLE must not acknowledge a pending RX2 wait.
    QSignalSpy rx2_done {&rig, &TCITransceiver::tci_done4};
    rig.rx2_ = false;
    rig.requested_rx2_ = false;
    rig.busy_rx2_ = true;
    QMetaObject::invokeMethod (
      &rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("RX_ENABLE:1,notabool;")));
    QCOMPARE (rx2_done.count (), 0);
    QCOMPARE (rig.rx2_, false);

    // Valid mixed-case boolean on RX_ENABLE updates state and acknowledges wait.
    rig.requested_rx2_ = true;
    QMetaObject::invokeMethod (
      &rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("RX_ENABLE:1,True;")));
    QCOMPARE (rx2_done.count (), 1);
    QCOMPARE (rig.rx2_, true);
    rig.busy_rx2_ = false;

    // Bare commands without arguments must not treat the verb as arg[0].
    rig.stream_audio_ = false;
    QMetaObject::invokeMethod (
      &rig, "onMessageReceived", Qt::DirectConnection,
      Q_ARG (QString, QStringLiteral ("audio_start;audio_start:;protocol;device;")));
    QCOMPARE (rig.stream_audio_, false);
  }

  void case_insensitive_protocol_and_device_order_preserves_esdr3_tx_headroom ()
  {
    // TCI 2.1 lists DEVICE before PROTOCOL in its initialization sequence.
    {
      RigHarness harness;
      harness.set_startup_handler ([] (TciSimServer& server)
      {
        server.send_text (QStringLiteral (
          "DEVICE:SUNSDR2DX;PROTOCOL:EXPERTSDR3,2.1;VFO:0,0,14074000;"
          "MODULATION:0,DIGU;SPLIT_ENABLE:0,FALSE;START;READY;"));
      });
      QVERIFY (harness.listen ());
      QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
      auto const& rig = static_cast<TCITransceiver const&> (harness.rig ());
      QVERIFY (rig.ESDR3);
      QVERIFY (!rig.HPSDR);
      QVERIFY (rig.stream_channels_supported_);
      QVERIFY (rig.tx_top_);
    }

    // Legacy ExpertSDR2 on SunSDR2PRO still lowers tx_top_ regardless of case.
    {
      RigHarness harness;
      harness.set_startup_handler ([] (TciSimServer& server)
      {
        server.send_text (QStringLiteral (
          "DEVICE:sunsdr2pro;PROTOCOL:ExpertSDR2,1.6;VFO:0,0,14074000;"
          "MODULATION:0,DIGU;SPLIT_ENABLE:0,FALSE;START;READY;"));
      });
      QVERIFY (harness.listen ());
      QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
      auto const& rig = static_cast<TCITransceiver const&> (harness.rig ());
      QVERIFY (!rig.ESDR3);
      QVERIFY (!rig.HPSDR);
      QVERIFY (!rig.stream_channels_supported_);
      QVERIFY (!rig.tx_top_);
    }

    // Mixed-case Thetis protocol identification sets HPSDR and modern channels.
    {
      RigHarness harness;
      harness.set_startup_handler ([] (TciSimServer& server)
      {
        server.send_text (QStringLiteral (
          "PROTOCOL:tHeTiS,1.9;VFO:0,0,14074000;MODULATION:0,DIGU;"
          "SPLIT_ENABLE:0,FALSE;START;READY;"));
      });
      QVERIFY (harness.listen ());
      QVERIFY2 (harness.start (), qPrintable (harness.diagnostics ()));
      auto const& rig = static_cast<TCITransceiver const&> (harness.rig ());
      QVERIFY (!rig.ESDR3);
      QVERIFY (rig.HPSDR);
      QVERIFY (rig.stream_channels_supported_);
    }
  }
};

QTEST_GUILESS_MAIN (TestTciTransceiverCharacterization)

#include "test_tci_transceiver_characterization.moc"
