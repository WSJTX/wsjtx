#include <QtTest>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

#include <QByteArray>
#include <QDeadlineTimer>
#include <QHostAddress>
#include <QMutex>
#include <QMutexLocker>
#include <QSemaphore>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>

#include "Transceiver/DXLabSuiteCommanderTransceiver.hpp"
#include "Transceiver/EmulateSplitTransceiver.hpp"
#include "FrequencyAdapter.hpp"
#include "RadioModePolicy.hpp"

namespace
{
  class ScriptedPeerServer final
    : public QThread
  {
  public:
    using Handler = std::function<void (QTcpSocket *, std::atomic<bool> const&)>;

    explicit ScriptedPeerServer (Handler handler)
      : handler_ {std::move (handler)}
    {
    }

    ~ScriptedPeerServer () override
    {
      stop ();
    }

    bool start_server ()
    {
      start ();
      return ready_.tryAcquire (1, 5000) && port_ != 0;
    }

    void stop ()
    {
      stop_.store (true);
      wait (5000);
    }

    quint16 port () const
    {
      return port_;
    }

  protected:
    void run () override
    {
      QTcpServer server;
      if (!server.listen (QHostAddress::LocalHost, 0))
        {
          ready_.release ();
          return;
        }
      port_ = server.serverPort ();
      ready_.release ();

      while (!stop_.load ())
        {
          if (!server.waitForNewConnection (50)) continue;
          std::unique_ptr<QTcpSocket> peer {server.nextPendingConnection ()};
          if (peer && handler_)
            {
              handler_ (peer.get (), stop_);
            }
        }
    }

  private:
    Handler handler_;
    QSemaphore ready_;
    std::atomic<bool> stop_ {false};
    quint16 port_ {0};
  };

  class ScriptedCommanderServer final
    : public QThread
  {
  public:
    enum class Mode
    {
      Normal,
      MultiChunk,
      DelayKeyConfirmation,
      MalformedReplyOnNextFreq,
      OversizedStreamOnNextFreq,
      OversizedFloodOnConnect
    };

    ~ScriptedCommanderServer () override
    {
      stop ();
    }

    bool start_server ()
    {
      start ();
      return ready_.tryAcquire (1, 5000) && port_ != 0;
    }

    void stop ()
    {
      stop_.store (true);
      wait (5000);
    }

    quint16 port () const
    {
      return port_;
    }

    void set_mode (Mode mode)
    {
      QMutexLocker lock {&mutex_};
      mode_ = mode;
    }

    void set_state (QByteArray rx_freq, QByteArray tx_freq, QByteArray split, QByteArray rig_mode)
    {
      QMutexLocker lock {&mutex_};
      rx_freq_ = std::move (rx_freq);
      tx_freq_ = std::move (tx_freq);
      split_ = std::move (split);
      rig_mode_ = std::move (rig_mode);
    }

    void set_frequency_replies (QList<QByteArray> replies)
    {
      QMutexLocker lock {&mutex_};
      frequency_replies_ = std::move (replies);
    }

    void set_tx_state (QByteArray tx_state)
    {
      QMutexLocker lock {&mutex_};
      tx_state_ = std::move (tx_state);
    }

    bool peer_disconnected () const
    {
      return peer_disconnected_.load ();
    }

    QStringList commands () const
    {
      QMutexLocker lock {&mutex_};
      return commands_;
    }

    void clear_commands ()
    {
      QMutexLocker lock {&mutex_};
      commands_.clear ();
    }

    void set_band_recall (QByteArray target_rx_freq, QByteArray recalled_mode, int stale_mode_polls = 0)
    {
      QMutexLocker lock {&mutex_};
      band_recall_active_ = true;
      band_recall_target_rx_ = std::move (target_rx_freq);
      band_recall_mode_ = std::move (recalled_mode);
      band_recall_stale_polls_ = stale_mode_polls;
      pending_mode_after_stale_.clear ();
      stale_polls_remaining_ = 0;
    }

    void clear_band_recall ()
    {
      QMutexLocker lock {&mutex_};
      band_recall_active_ = false;
      band_recall_target_rx_.clear ();
      band_recall_mode_.clear ();
      band_recall_stale_polls_ = 0;
      pending_mode_after_stale_.clear ();
      stale_polls_remaining_ = 0;
    }

  protected:
    void run () override
    {
      QTcpServer server;
      if (!server.listen (QHostAddress::LocalHost, 0))
        {
          ready_.release ();
          return;
        }
      port_ = server.serverPort ();
      ready_.release ();

      while (!stop_.load ())
        {
          if (!server.waitForNewConnection (50)) continue;
          std::unique_ptr<QTcpSocket> peer {server.nextPendingConnection ()};
          if (!peer) continue;
          serve (peer.get ());
          peer_disconnected_.store (true);
        }
    }

  private:
    static QByteArray frame (QByteArray const& tag, QByteArray const& value)
    {
      return '<' + tag + ':' + QByteArray::number (value.size ()) + '>' + value;
    }

    static bool write_all (QTcpSocket * peer, QByteArray const& data, std::atomic<bool> const& stop)
    {
      qint64 sent {0};
      while (sent < data.size () && !stop.load ())
        {
          auto const written = peer->write (data.constData () + sent, data.size () - sent);
          if (written < 0)
            {
              return false;
            }
          sent += written;
          peer->flush ();
          if (peer->bytesToWrite () > 0 && !peer->waitForBytesWritten (100))
            {
              if (QAbstractSocket::ConnectedState != peer->state ())
                {
                  return false;
                }
            }
        }
      return sent == data.size ();
    }

    static bool write_chunked (QTcpSocket * peer, QByteArray const& data, std::atomic<bool> const& stop)
    {
      auto const split1 = qMin<qsizetype> (4, data.size ());
      auto const split2 = qMin<qsizetype> (12, data.size ());
      std::vector<QByteArray> chunks;
      chunks.push_back (data.left (split1));
      if (split2 > split1) chunks.push_back (data.mid (split1, split2 - split1));
      if (data.size () > split2) chunks.push_back (data.mid (split2));

      for (auto const& chunk : chunks)
        {
          if (!write_all (peer, chunk, stop))
            {
              return false;
            }
          QThread::msleep (10);
        }
      return true;
    }

    static void stream_oversized (QTcpSocket * peer, std::atomic<bool> const& stop)
    {
      // Keep every short TCP read incomplete until the accumulated reply exceeds the limit.
      QByteArray const prefix {"<CmdFreq:"};
      if (!write_all (peer, prefix, stop))
        {
          return;
        }
      QByteArray const chunk (4096, 'A');
      qint64 total_written {prefix.size ()};
      constexpr qint64 max_stream_bytes {512 * 1024};
      while (!stop.load ()
             && total_written < max_stream_bytes
             && QAbstractSocket::ConnectedState == peer->state ())
        {
          auto const written = peer->write (chunk);
          if (written <= 0)
            {
              break;
            }
          total_written += written;
          peer->flush ();
          peer->waitForBytesWritten (50);
          if (peer->waitForReadyRead (1))
            {
              peer->readAll ();
            }
        }
      // Keep reading/waiting briefly until the client aborts the connection.
      while (!stop.load () && QAbstractSocket::ConnectedState == peer->state ())
        {
          if (peer->waitForReadyRead (50))
            {
              peer->readAll ();
            }
        }
    }

    void serve (QTcpSocket * peer)
    {
      Mode initial_mode;
      {
        QMutexLocker lock {&mutex_};
        initial_mode = mode_;
      }

      if (Mode::OversizedFloodOnConnect == initial_mode)
        {
          stream_oversized (peer, stop_);
          return;
        }

      QByteArray incoming;
      while (!stop_.load ())
        {
          if (peer->bytesAvailable () || peer->waitForReadyRead (50))
            {
              incoming += peer->readAll ();
            }
          else if (QAbstractSocket::ConnectedState != peer->state ())
            {
              return;
            }

          while (!incoming.isEmpty ())
            {
              auto const param_marker = incoming.indexOf ("<parameters:");
              if (param_marker < 0) break;
              auto const param_close = incoming.indexOf ('>', param_marker);
              if (param_close < 0) break;
              bool ok {false};
              auto const param_len = incoming.mid (param_marker + 12, param_close - (param_marker + 12)).toInt (&ok);
              if (!ok) return;
              auto const total_len = param_close + 1 + param_len;
              if (incoming.size () < total_len) break;

              auto const command = QString::fromUtf8 (incoming.left (total_len));
              incoming.remove (0, total_len);

              Mode current_mode;
              QByteArray rx_freq;
              QByteArray tx_freq;
              QByteArray split;
              QByteArray rig_mode;
              QByteArray tx_state;
              {
                QMutexLocker lock {&mutex_};
                commands_.append (command);
                current_mode = mode_;
                if (command.contains ("<command:5>CmdTX<"))
                  tx_state_ = "ON";
                else if (command.contains ("<command:5>CmdRX<"))
                  tx_state_ = "OFF";
                else if (band_recall_active_ && command.startsWith ("<command:14>CmdSetFreqMode<"))
                  {
                    rx_freq_ = band_recall_target_rx_;
                    if (!command.contains ("<preservesplitanddual:1>Y"))
                      split_ = "OFF";
                    auto const mode_tag = command.indexOf ("<xcvrmode:");
                    QByteArray commanded_mode = band_recall_mode_;
                    if (mode_tag >= 0)
                      {
                        auto const mode_close = command.indexOf ('>', mode_tag);
                        if (mode_close > mode_tag)
                          {
                            bool mode_ok {false};
                            auto const mode_len = command.mid (mode_tag + 10, mode_close - (mode_tag + 10)).toInt (&mode_ok);
                            if (mode_ok && mode_len >= 0 && mode_close + 1 + mode_len <= command.size ())
                              commanded_mode = command.mid (mode_close + 1, mode_len).toUtf8 ();
                          }
                      }
                    if (band_recall_stale_polls_ > 0)
                      {
                        rig_mode_ = band_recall_mode_;
                        pending_mode_after_stale_ = commanded_mode;
                        stale_polls_remaining_ = band_recall_stale_polls_;
                      }
                    else
                      {
                        rig_mode_ = commanded_mode;
                        pending_mode_after_stale_.clear ();
                        stale_polls_remaining_ = 0;
                      }
                  }
                else if (band_recall_active_ && command.startsWith ("<command:10>CmdSetFreq<"))
                  {
                    rx_freq_ = band_recall_target_rx_;
                    rig_mode_ = band_recall_mode_;
                    pending_mode_after_stale_.clear ();
                    stale_polls_remaining_ = 0;
                  }
                rx_freq = command.contains ("CmdGetFreq") && !frequency_replies_.isEmpty ()
                  ? frequency_replies_.takeFirst () : rx_freq_;
                tx_freq = tx_freq_;
                split = split_;
                rig_mode = rig_mode_;
                tx_state = tx_state_;
                if (command.contains ("CmdSendMode") && stale_polls_remaining_ > 0)
                  {
                    --stale_polls_remaining_;
                    if (0 == stale_polls_remaining_ && !pending_mode_after_stale_.isEmpty ())
                      {
                        rig_mode_ = pending_mode_after_stale_;
                        pending_mode_after_stale_.clear ();
                      }
                  }
              }

              QByteArray reply;
              if (command.contains ("CmdGetFreq"))
                {
                  if (Mode::OversizedStreamOnNextFreq == current_mode)
                    {
                      stream_oversized (peer, stop_);
                      return;
                    }
                  if (Mode::MalformedReplyOnNextFreq == current_mode)
                    reply = "<CmdFreq:invalid>" + rx_freq;
                  else
                    reply = frame ("CmdFreq", rx_freq);
                }
              else if (command.contains ("CmdGetTXFreq"))
                {
                  reply = frame ("CmdTXFreq", tx_freq);
                }
              else if (command.contains ("CmdSendSplit"))
                {
                  reply = frame ("CmdSplit", split);
                }
              else if (command.contains ("CmdSendMode"))
                {
                  reply = frame ("CmdMode", rig_mode);
                }
              else if (command.contains ("CmdSendTx"))
                {
                  if (current_mode == Mode::DelayKeyConfirmation && tx_state == "ON")
                    {
                      // A timely unkey interrupts the wait. Otherwise offer a late, valid ON reply.
                      QDeadlineTimer watchdog {4000};
                      while (!stop_.load () && !watchdog.hasExpired () && !peer->bytesAvailable ()
                             && peer->state () == QAbstractSocket::ConnectedState)
                        peer->waitForReadyRead (50);
                      if (peer->bytesAvailable ()) continue;
                    }
                  reply = frame ("CmdTX", tx_state);
                }
              else
                {
                  continue; // simple_command expects no reply
                }

              bool const sent = (Mode::MultiChunk == current_mode)
                ? write_chunked (peer, reply, stop_)
                : write_all (peer, reply, stop_);
              if (!sent)
                {
                  return;
                }
            }
        }
    }

    mutable QMutex mutex_;
    QSemaphore ready_;
    std::atomic<bool> stop_ {false};
    std::atomic<bool> peer_disconnected_ {false};
    quint16 port_ {0};
    Mode mode_ {Mode::Normal};
    QByteArray rx_freq_ {"14,074.001"};
    QList<QByteArray> frequency_replies_;
    QByteArray tx_freq_ {"14,075.001"};
    QByteArray split_ {"OFF"};
    QByteArray rig_mode_ {"DATA-U"};
    QByteArray tx_state_ {"OFF"};
    bool band_recall_active_ {false};
    QByteArray band_recall_target_rx_;
    QByteArray band_recall_mode_;
    int band_recall_stale_polls_ {0};
    QByteArray pending_mode_after_stale_;
    int stale_polls_remaining_ {0};
    QStringList commands_;
  };

  struct CommanderFixture
  {
    ~CommanderFixture ()
    {
      if (transceiver) transceiver->stop ();
      transceiver.reset ();
      server.stop ();
    }

    bool start ()
    {
      if (!server.start_server ()) return false;
      auto const address = QStringLiteral ("127.0.0.1:%1").arg (server.port ());
      transceiver.reset (new DXLabSuiteCommanderTransceiver {
          &logger, {}, address, true, 0});
      QObject::connect (transceiver.get (), &Transceiver::failure,
                        [&] (QString const& message) { failure = message; });
      QObject::connect (transceiver.get (), &Transceiver::frequency_observation,
                        [&] (RigFrequency::Evidence const& report)
                        {
                          if (report.path == RigFrequency::Path::Rx) rx_observations.append (report.value);
                        });
      QObject::connect (transceiver.get (), &Transceiver::update,
                        [&] (Transceiver::TransceiverState const& value, unsigned)
                        {
                          state = value;
                        });
      transceiver->start (1);
      return true;
    }

    bool poll ()
    {
      return QMetaObject::invokeMethod (transceiver.get (), "handle_timeout", Qt::DirectConnection);
    }

    ScriptedCommanderServer server;
    Transceiver::logger_type logger;
    std::unique_ptr<DXLabSuiteCommanderTransceiver> transceiver;
    QString failure;
    QList<Transceiver::Frequency> rx_observations;
    Transceiver::TransceiverState state;
  };

  QString commander_frequency_string (Transceiver::Frequency f)
  {
    return QString {"%L1"}.arg (f / 1e3 + 1e-4, 10, 'f', 3);
  }

  QString expected_set_freq_command (Transceiver::Frequency f)
  {
    auto const f_string = commander_frequency_string (f);
    auto const params = QString {"<xcvrfreq:%1>%2"}.arg (f_string.size ()).arg (f_string);
    return QString {"<command:10>CmdSetFreq<parameters:%1>%2"}.arg (params.size ()).arg (params);
  }

  QString expected_set_freq_mode_command (Transceiver::Frequency f, QString const& mode)
  {
    auto const f_string = commander_frequency_string (f);
    auto const params = QString {"<xcvrfreq:%1>%2<xcvrmode:%3>%4<preservesplitanddual:1>Y"}
      .arg (f_string.size ()).arg (f_string).arg (mode.size ()).arg (mode);
    return QString {"<command:14>CmdSetFreqMode<parameters:%1>%2"}.arg (params.size ()).arg (params);
  }

  QString expected_qsx_split_command (Transceiver::Frequency f, bool suppress_mode_change)
  {
    auto const f_string = commander_frequency_string (f);
    auto params = QString {"<xcvrfreq:%1>%2<SuppressDual:1>Y"}.arg (f_string.size ()).arg (f_string);
    if (suppress_mode_change) params += QStringLiteral ("<SuppressModeChange:1>Y");
    return QString {"<command:11>CmdQSXSplit<parameters:%1>%2"}.arg (params.size ()).arg (params);
  }

  QStringList commands_before_first_poll (QStringList const& commands)
  {
    QStringList before_poll;
    for (auto const& cmd : commands)
      {
        if (cmd.startsWith (QStringLiteral ("<command:10>CmdGetFreq<"))) break;
        before_poll.append (cmd);
      }
    return before_poll;
  }
}

class TestDXLabCommanderTransceiver final
  : public QObject
{
  Q_OBJECT

private slots:
  void readsSingleChunkFramedReply_data ()
  {
    QTest::addColumn<bool> ("expired");
    QTest::newRow ("normal") << false;
    QTest::newRow ("buffered-after-deadline") << true;
  }

  void readsSingleChunkFramedReply ()
  {
    QFETCH (bool, expired);
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const&) {
      peer->write ("<CmdFreq:10>14,074.001");
      peer->flush ();
      peer->waitForBytesWritten (1000);
      peer->waitForDisconnected (1000);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (DXLabSuiteCommanderTransceiver::max_reply_bytes + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    using Commander = DXLabSuiteCommanderTransceiver;
    QByteArray const frame {"<CmdFreq:10>14,074.001"};
    QDeadlineTimer deadline {QDeadlineTimer::Forever};
    if (expired)
      {
        QTRY_COMPARE_WITH_TIMEOUT (socket.bytesAvailable (), frame.size (), 5000);
        deadline.setRemainingTime (0);
      }
    auto const result = Commander::read_bounded_reply (&socket, Commander::max_reply_bytes, 500, 2, deadline);
    QCOMPARE (result.status, expired ? Commander::ReplyReadStatus::Timeout : Commander::ReplyReadStatus::Ok);
    QCOMPARE (result.payload, expired ? QByteArray {} : frame);
  }

  void readsMultiChunkFramedReplyAcrossFiveChunks ()
  {
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const&) {
      QList<QByteArray> const chunks {"<Cmd", "Freq:", "10>", "14,074", ".001"};
      for (auto const& chunk : chunks)
        {
          peer->write (chunk);
          peer->flush ();
          peer->waitForBytesWritten (1000);
          QThread::msleep (15);
        }
      peer->waitForDisconnected (1000);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (DXLabSuiteCommanderTransceiver::max_reply_bytes + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, DXLabSuiteCommanderTransceiver::max_reply_bytes, 500, 4);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Ok);
    QCOMPARE (result.payload, QByteArray {"<CmdFreq:10>14,074.001"});
  }

  void readsExactMaximumSizeFramedReply ()
  {
    constexpr qint64 limit {DXLabSuiteCommanderTransceiver::max_reply_bytes};
    QByteArray const header {"<CmdFreq:65521>"};
    QByteArray const body (static_cast<int> (limit - header.size ()), '9');
    QByteArray const expected = header + body;
    QCOMPARE (static_cast<qint64> (expected.size ()), limit);

    ScriptedPeerServer server {[expected] (QTcpSocket * peer, std::atomic<bool> const& stop) {
      qint64 offset {0};
      while (offset < expected.size () && !stop.load ())
        {
          auto const chunk_size = qMin<qint64> (4096, expected.size () - offset);
          auto const written = peer->write (expected.constData () + offset, chunk_size);
          if (written <= 0) break;
          offset += written;
          peer->flush ();
          peer->waitForBytesWritten (1000);
        }
      peer->waitForDisconnected (1000);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (limit + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, limit, 1000, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Ok);
    QCOMPARE (result.payload, expected);
  }

  void rejectsFramedReplyExceedingMaximumByOneByte ()
  {
    constexpr qint64 limit {DXLabSuiteCommanderTransceiver::max_reply_bytes};
    QByteArray const header {"<CmdFreq:65522>"};
    QByteArray const body (static_cast<int> (limit + 1 - header.size ()), '9');
    QByteArray const oversized = header + body;
    QCOMPARE (static_cast<qint64> (oversized.size ()), limit + 1);

    ScriptedPeerServer server {[oversized] (QTcpSocket * peer, std::atomic<bool> const&) {
      peer->write (oversized);
      peer->flush ();
      peer->waitForBytesWritten (1000);
      peer->waitForDisconnected (1000);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (limit + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, limit, 500, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::TooLarge);
    QVERIFY (result.payload.isEmpty ());
    QCOMPARE (socket.state (), QAbstractSocket::UnconnectedState);
  }

  void rejectsDeclaredLengthOverflowWithoutReadingPayload ()
  {
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const&) {
      peer->write ("<CmdFreq:9999999999999999999999>");
      peer->flush ();
      peer->waitForBytesWritten (1000);
      peer->waitForDisconnected (1000);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (DXLabSuiteCommanderTransceiver::max_reply_bytes + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, DXLabSuiteCommanderTransceiver::max_reply_bytes, 500, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::TooLarge);
    QVERIFY (result.payload.isEmpty ());
    QCOMPARE (socket.state (), QAbstractSocket::UnconnectedState);
  }

  void rejectsUnterminatedTagStreamExceedingLimit ()
  {
    constexpr qint64 limit {DXLabSuiteCommanderTransceiver::max_reply_bytes};
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const& stop) {
      peer->write ("<CmdFreq:");
      peer->flush ();
      QByteArray const chunk (4096, 'A');
      for (int i = 0; i < 64 && !stop.load () && QAbstractSocket::ConnectedState == peer->state (); ++i)
        {
          if (peer->write (chunk) <= 0) break;
          peer->flush ();
          peer->waitForBytesWritten (100);
        }
      peer->waitForDisconnected (1000);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (limit + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, limit, 500, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::TooLarge);
    QVERIFY (result.payload.isEmpty ());
    QCOMPARE (socket.state (), QAbstractSocket::UnconnectedState);
  }

  void rejectsPreBufferedUnframedData_data ()
  {
    QTest::addColumn<bool> ("exceeds_limit");
    QTest::newRow ("at-limit") << false;
    QTest::newRow ("above-limit") << true;
  }

  void rejectsPreBufferedUnframedData ()
  {
    QFETCH (bool, exceeds_limit);
    constexpr qint64 limit {DXLabSuiteCommanderTransceiver::max_reply_bytes};
    auto const buffered_size = exceeds_limit ? limit + 1 : limit;
    QByteArray const wire (static_cast<int> (exceeds_limit ? limit * 2 : limit), 'X');
    ScriptedPeerServer server {[wire] (QTcpSocket * peer, std::atomic<bool> const& stop) {
      qint64 offset {0};
      while (offset < wire.size () && !stop.load () && QAbstractSocket::ConnectedState == peer->state ())
        {
          auto const written = peer->write (wire.constData () + offset, wire.size () - offset);
          if (written <= 0) break;
          offset += written;
          peer->flush ();
          peer->waitForBytesWritten (100);
        }
      while (!stop.load () && QAbstractSocket::ConnectedState == peer->state ())
        peer->waitForReadyRead (50);
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (limit + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    QTRY_COMPARE_WITH_TIMEOUT (socket.bytesAvailable (), buffered_size, 5000);

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, limit, 500, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Malformed);
    QVERIFY (result.payload.isEmpty ());
    QCOMPARE (socket.state (), QAbstractSocket::UnconnectedState);
  }

  void rejectsShortUnframedAndMalformedReplies ()
  {
    for (QByteArray const& wire : {QByteArray {"UNEXPECTED"}, QByteArray {"<CmdFreq:abc>foo"}})
      {
      ScriptedPeerServer server {[wire] (QTcpSocket * peer, std::atomic<bool> const& stop) {
          peer->write (wire);
          peer->flush ();
          while (!stop.load () && QAbstractSocket::ConnectedState == peer->state ())
            peer->waitForReadyRead (50);
        }};
        QVERIFY (server.start_server ());

        QTcpSocket socket;
        socket.setReadBufferSize (DXLabSuiteCommanderTransceiver::max_reply_bytes + 1);
        socket.connectToHost (QHostAddress::LocalHost, server.port ());
        QVERIFY (socket.waitForConnected (1000));

        auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, DXLabSuiteCommanderTransceiver::max_reply_bytes, 500, 2);
        QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Malformed);
        QVERIFY (result.payload.isEmpty ());
        QCOMPARE (socket.state (), QAbstractSocket::UnconnectedState);
      }
  }

  void returnsReadErrorWhenPeerClosesMidFrame ()
  {
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const&) {
      peer->write ("<CmdFreq:10>14,07");
      peer->flush ();
      peer->waitForBytesWritten (1000);
      peer->disconnectFromHost ();
      if (QAbstractSocket::UnconnectedState != peer->state ())
        {
          peer->waitForDisconnected (1000);
        }
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (DXLabSuiteCommanderTransceiver::max_reply_bytes + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, DXLabSuiteCommanderTransceiver::max_reply_bytes, 500, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::ReadError);
    QVERIFY (result.payload.isEmpty ());
  }

  void incompleteReplyHasAShorterDeadline ()
  {
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const& stop) {
      peer->write ("<CmdFreq:10>14,07");
      peer->flush ();
      QDeadlineTimer watchdog {10000};
      while (!stop.load () && !watchdog.hasExpired () && peer->state () == QAbstractSocket::ConnectedState)
        peer->waitForReadyRead (50);
    }};
    QVERIFY (server.start_server ());
    QTcpSocket socket;
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (5000));
    QTRY_VERIFY_WITH_TIMEOUT (socket.bytesAvailable () > 0, 5000);

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Timeout);
    QVERIFY (result.payload.isEmpty ());
  }

  void returnsTimeoutWhenPeerStalls ()
  {
    ScriptedPeerServer server {[] (QTcpSocket * peer, std::atomic<bool> const& stop) {
      while (!stop.load () && QAbstractSocket::ConnectedState == peer->state ())
        {
          peer->waitForReadyRead (50);
        }
    }};
    QVERIFY (server.start_server ());

    QTcpSocket socket;
    socket.setReadBufferSize (DXLabSuiteCommanderTransceiver::max_reply_bytes + 1);
    socket.connectToHost (QHostAddress::LocalHost, server.port ());
    QVERIFY (socket.waitForConnected (1000));

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, DXLabSuiteCommanderTransceiver::max_reply_bytes, 25, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Timeout);
    QVERIFY (result.payload.isEmpty ());
  }

  void startsAndPollsNormalAndMultiChunkReplies ()
  {
    CommanderFixture fixture;
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.transceiver->state ().online ());
    QCOMPARE (fixture.transceiver->state ().frequency (), quint64 (14074001));
    QCOMPARE (fixture.transceiver->state ().mode (), Transceiver::DIG_U);
    QCOMPARE (fixture.transceiver->state ().split (), false);

    fixture.server.set_mode (ScriptedCommanderServer::Mode::MultiChunk);
    fixture.server.set_state ("14,074.501", "14,075.001", "ON", "USB");
    QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.transceiver->state ().frequency (), quint64 (14074501));
    QCOMPARE (fixture.transceiver->state ().mode (), Transceiver::USB);
    QCOMPARE (fixture.transceiver->state ().split (), true);
    QCOMPARE (fixture.transceiver->state ().tx_frequency (), quint64 (14075001));
  }

  void startupWaitsForProbeRestoration ()
  {
    CommanderFixture fixture;
    fixture.server.set_state ("14,074.000", "14,075.000", "OFF", "DATA-U");
    // The rounded 55 Hz probe triggers a second probe at 51 Hz to distinguish 10 and 20 Hz steps.
    fixture.server.set_frequency_replies ({"14,074.000", "14,074.060", "14,074.050", "14,074.050", ".000"});
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.rx_observations, (QList<Transceiver::Frequency> {14074000}));
    QCOMPARE (fixture.transceiver->state ().frequency (), quint64 (14074000));
    QCOMPARE (fixture.server.commands ().filter ("CmdSetFreq"),
              (QStringList {expected_set_freq_command (14074055), expected_set_freq_command (14074051),
                            expected_set_freq_command (14074000)}));

    fixture.server.set_state ("14,074.050", "14,075.000", "OFF", "DATA-U");
    QVERIFY (fixture.poll ());
    QCOMPARE (fixture.rx_observations.last (), quint64 (14074050));
  }

  void startupDoesNotMistakeCachedOriginalForRestoration ()
  {
    CommanderFixture fixture;
    fixture.server.set_state ("14,074.000", "14,075.000", "OFF", "DATA-U");
    fixture.server.set_frequency_replies ({"14,074.000", "14,074.000", "14,074.000", "14,074.055"});
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.poll ());
    QCOMPARE (fixture.rx_observations, (QList<Transceiver::Frequency> {14074000, 14074000}));
  }

  void startupRespectsManualTuningDuringProbe ()
  {
    CommanderFixture fixture;
    fixture.server.set_frequency_replies ({"14,074.000"});
    fixture.server.set_state ("18,100.000", "18,101.000", "OFF", "DATA-U");
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QCOMPARE (fixture.rx_observations, (QList<Transceiver::Frequency> {18100000}));
    QCOMPARE (fixture.server.commands ().filter ("CmdSetFreq"),
              QStringList {expected_set_freq_command (14074055)});
  }

  void failedProbeStillRequestsRestoration ()
  {
    CommanderFixture fixture;
    fixture.server.set_frequency_replies ({"14,074.000", "invalid"});
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.contains ("unrecognized frequency"), qPrintable (fixture.failure));
    QTRY_VERIFY_WITH_TIMEOUT (fixture.server.peer_disconnected (), 5000);
    QCOMPARE (fixture.server.commands ().filter ("CmdSetFreq"),
              (QStringList {expected_set_freq_command (14074055), expected_set_freq_command (14074000)}));
    QVERIFY (fixture.rx_observations.isEmpty ());
  }

  void startupRejectsUnrestoredProbe ()
  {
    CommanderFixture fixture;
    fixture.server.set_frequency_replies ({"14,074.000"});
    fixture.server.set_state ("14,074.055", "14,075.000", "OFF", "DATA-U");
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.contains ("restore"), qPrintable (fixture.failure));
    QVERIFY (!fixture.transceiver->state ().online ());
    QVERIFY (fixture.rx_observations.isEmpty ());
  }

  void unavailableFrequenciesCannotConfirmThePreviousDials ()
  {
    using namespace RigFrequency;
    QVector<Result> results;
    CommanderFixture fixture;
    fixture.server.set_state ("14,074.001", "14,075.001", "ON", "DATA-U");
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    auto& rig = *fixture.transceiver;
    QObject::connect (&rig, &Transceiver::frequency_result,
                      [&] (Result const& result) { results.append (result); });
    auto command = rig.state ();
    command.mode (Transceiver::UNK);
    Request const rx {1, 1, Path::Rx, 14074001};
    Request const tx {1, 2, Path::Tx, 14075001};
    command.frequency_request (rx);
    // Replay a confirmed RX request alongside a new TX request after both dials disappear.
    command.tx_frequency_command (false);
    rig.set (command, 2);
    QCOMPARE (results.size (), 1);
    QCOMPARE (results.first ().outcome, Outcome::Established);
    results.clear ();
    command.tx_frequency_command (true);
    command.frequency_request (tx);

    fixture.server.set_state (".000", ".000", "ON", "DATA-U");
    QVERIFY (fixture.poll ());
    QCOMPARE (rig.state ().frequency (), rx.target);
    QCOMPARE (rig.state ().tx_frequency (), tx.target);
    fixture.server.clear_commands ();
    rig.set (command, 3);
    QVERIFY (fixture.poll ());
    QVERIFY (!results.isEmpty ());
    for (auto const& result : results) QCOMPARE (result.outcome, Outcome::Pending);
    auto const writes = commands_before_first_poll (fixture.server.commands ());
    QCOMPARE (writes, (QStringList {expected_set_freq_command (rx.target),
                                    expected_qsx_split_command (tx.target, true)}));

    results.clear ();
    fixture.server.set_state ("14,074.001", ".000", "ON", "DATA-U");
    QVERIFY (fixture.poll ());
    QCOMPARE (results.size (), 1);
    QVERIFY (same_operation (results.first ().request, rx));
    QCOMPARE (results.first ().outcome, Outcome::Established);
    QCOMPARE (results.first ().basis, Basis::Readback);
    for (unsigned i = 2; i < DXLabSuiteCommanderTransceiver::commander_stabilize_polls; ++i)
      QVERIFY (fixture.poll ());
    QCOMPARE (results.size (), 2);
    QVERIFY (same_operation (results.last ().request, tx));
    QCOMPARE (results.last ().outcome, Outcome::Failed);
    QCOMPARE (results.last ().basis, Basis::Retained);
    QCOMPARE (results.last ().observed_split, std::optional<bool> {true});
  }

  void toleratesSlowCommanderCacheOnRxAndFailsAfterBudget ()
  {
    using namespace RigFrequency;
    CommanderFixture fixture;
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    QVector<Result> results;
    QObject::connect (fixture.transceiver.get (), &Transceiver::frequency_result,
                      [&] (Result const& r) { results.append (r); });

    // Issue RX QSY and keep Commander's cache stale for 5 polls (> default 3).
    Transceiver::TransceiverState state = fixture.transceiver->state ();
    Request const rx1 {1, 1, Path::Rx, 14075001};
    state.frequency (rx1.target);
    state.frequency_request (rx1);
    state.tx_frequency_command (false);
    fixture.transceiver->set (state, 2);
    QCOMPARE (results.last ().outcome, Outcome::Pending);

    for (int poll = 0; poll < 5; ++poll)
      {
        QVERIFY (fixture.poll ());
        QCOMPARE (results.last ().outcome, Outcome::Pending);
      }

    fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "DATA-U");
    QVERIFY (fixture.poll ());
    QCOMPARE (results.last ().outcome, Outcome::Established);
    QCOMPARE (results.last ().basis, Basis::Readback);
    QCOMPARE (results.last ().applied, rx1.target);

    // A stuck rig still fails cleanly once Commander's full poll budget expires.
    Request const rx2 {1, 2, Path::Rx, 14076001};
    state.frequency (rx2.target);
    state.frequency_request (rx2);
    fixture.transceiver->set (state, 3);
    for (unsigned poll = 0; poll < DXLabSuiteCommanderTransceiver::commander_stabilize_polls; ++poll)
      {
        QVERIFY (fixture.poll ());
      }
    QCOMPARE (results.last ().outcome, Outcome::Failed);
    QVERIFY (same_operation (results.last ().request, rx2));
  }

  void splitPollReadsTxFrequencyOnSamePollSplitTurnsOn ()
  {
    using namespace RigFrequency;
    CommanderFixture fixture;
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    QVector<Result> results;
    QObject::connect (fixture.transceiver.get (), &Transceiver::frequency_result,
                      [&] (Result const& r) { results.append (r); });

    // Request split TX frequency from simplex (CmdQSXSplit).
    Transceiver::TransceiverState state = fixture.transceiver->state ();
    Request const tx {1, 1, Path::Tx, 14074501};
    state.rx_frequency_command (false);
    state.tx_frequency (tx.target);
    state.split (true);
    state.frequency_request (tx);
    fixture.transceiver->set (state, 2);
    QCOMPARE (results.last ().outcome, Outcome::Pending);

    // Poll 1: Commander still reports split OFF and stale frequency.
    QVERIFY (fixture.poll ());
    QCOMPARE (fixture.transceiver->state ().split (), false);
    QCOMPARE (results.last ().outcome, Outcome::Pending);

    // Poll 2: Commander reports split ON and the new TX frequency; do_poll()
    // must check CmdSendSplit first and read CmdGetTXFreq on this same poll.
    fixture.server.set_state ("14,074.001", "14,074.501", "ON", "DATA-U");
    QVERIFY (fixture.poll ());
    QCOMPARE (fixture.transceiver->state ().split (), true);
    QCOMPARE (fixture.transceiver->state ().tx_frequency (), tx.target);
    QCOMPARE (results.last ().outcome, Outcome::Established);
    QCOMPARE (results.last ().basis, Basis::Readback);
    QVERIFY (same_operation (results.last ().request, tx));
  }

  void missingKeyConfirmationTriggersRelease ()
  {
    CommanderFixture fixture;
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.server.clear_commands ();
    fixture.server.set_mode (ScriptedCommanderServer::Mode::DelayKeyConfirmation);
    auto command = fixture.transceiver->state ();
    command.ptt (true);
    fixture.transceiver->set (command, 2);
    QVERIFY2 (fixture.failure.contains ("Timed out"), qPrintable (fixture.failure));
    QVERIFY (!fixture.transceiver->state ().ptt ());
    QTRY_VERIFY_WITH_TIMEOUT (fixture.server.peer_disconnected (), 5000);
    auto const commands = fixture.server.commands ();
    auto const key = commands.indexOf ("<command:5>CmdTX<parameters:0>");
    QVERIFY (key >= 0);
    auto const query = commands.indexOf ("<command:9>CmdSendTx<parameters:0>", key + 1);
    QVERIFY (query > key);
    QVERIFY (commands.indexOf ("<command:5>CmdRX<parameters:0>", query + 1) > query);
  }

  void fakeItKeyCycleWithoutRxRequestDoesNotFailCommander ()
  {
    using namespace RigFrequency;
    ScriptedCommanderServer server;
    QVERIFY (server.start_server ());
    auto const address = QStringLiteral ("127.0.0.1:%1").arg (server.port ());
    Transceiver::logger_type logger;
    auto * raw_commander = new DXLabSuiteCommanderTransceiver {&logger, {}, address, true, 0};
    EmulateSplitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {raw_commander}};

    FrequencyAdapter adapter;
    adapter.new_connection ();
    QVector<Result> results;
    QVector<Evidence> observations;
    QString failure;
    QObject::connect (&transceiver, &Transceiver::failure,
                      [&] (QString const& msg) { failure = msg; });
    QObject::connect (&transceiver, &Transceiver::frequency_result,
                      [&] (Result const& r) {
                        results.append (r);
                        adapter.complete (r);
                      });
    QObject::connect (&transceiver, &Transceiver::frequency_observation,
                      [&] (Evidence const& e) {
                        observations.append (e);
                        adapter.observe (e);
                      });

    transceiver.start (1);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QCOMPARE (raw_commander->state ().frequency (), quint64 (14074001));

    // Submit TX split request without any prior RX frequency request (startup dial).
    Request const tx_req {adapter.generation (), 1, Path::Tx, 14074501};
    QVERIFY (adapter.submit (tx_req, {}));
    auto const tx_cmd = adapter.take_dispatch (Path::Tx);
    QVERIFY (tx_cmd.has_value ());

    Transceiver::TransceiverState state = raw_commander->state ();
    state.rx_frequency_command (false);
    state.tx_frequency (tx_cmd->target);
    state.split (true);
    state.frequency_request (*tx_cmd);
    transceiver.set (state, 2);
    QCOMPARE (results.last ().outcome, Outcome::Established);
    QCOMPARE (results.last ().basis, Basis::Emulated);

    // Key down: Commander moves to TX dial and asserts PTT; polls during TX skip frequency.
    state.frequency_request (Path::Tx, {});
    state.ptt (true);
    transceiver.set (state, 3);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QVERIFY (raw_commander->state ().ptt ());
    server.set_state ("14,074.501", "14,074.501", "OFF", "DATA-U");
    QVERIFY (QMetaObject::invokeMethod (raw_commander, "handle_timeout", Qt::DirectConnection));

    // Key up: Commander returns to RX; first poll still returns stale TX dial.
    state.tx_frequency_command (false);
    state.ptt (false);
    transceiver.set (state, 4);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QVERIFY (!raw_commander->state ().ptt ());

    QVERIFY (QMetaObject::invokeMethod (raw_commander, "handle_timeout", Qt::DirectConnection));
    QCOMPARE (observations.last ().path, Path::Tx);

    server.set_state ("14,074.001", "14,074.001", "OFF", "DATA-U");
    for (int poll = 0; poll < 4; ++poll)
      {
        QVERIFY (QMetaObject::invokeMethod (raw_commander, "handle_timeout", Qt::DirectConnection));
      }
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QCOMPARE (observations.last ().path, Path::Rx);
    QCOMPARE (observations.last ().value, quint64 (14074001));
    for (auto const& r : results)
      QVERIFY (r.outcome != Outcome::Failed);
    // Adapter must remain healthy and accept new requests.
    QVERIFY (adapter.submit ({adapter.generation (), 2, Path::Rx, 14076001}, {}));

    transceiver.stop ();
    server.stop ();
  }

  void frequencyModeConfirmation_data ()
  {
    QTest::addColumn<QByteArray> ("initialMode");
    QTest::addColumn<bool> ("expireWithoutPoll");
    QTest::newRow ("no-readback") << QByteArray {"CW"} << true;
    QTest::newRow ("unreported-mode") << QByteArray {} << false;
    QTest::newRow ("changed-mode") << QByteArray {"CW"} << false;
    QTest::newRow ("same-mode") << QByteArray {"DATA-U"} << false;
  }

  void frequencyModeConfirmation ()
  {
    QFETCH (QByteArray, initialMode);
    QFETCH (bool, expireWithoutPoll);
    using namespace RigFrequency;
    CommanderFixture fixture;
    fixture.server.set_state ("14,074.001", "14,074.001", "OFF", initialMode);
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    RadioModePolicy policy;
    policy.configure (Transceiver::DIG_U);
    QVector<Transceiver::ModeStatus> statuses;
    QObject::connect (fixture.transceiver.get (), &Transceiver::mode_status,
                      [&] (Transceiver::ModeStatus const& status, unsigned seq) {
                        statuses.append (status);
                        policy.observe (status, seq);
                      });

    fixture.server.clear_commands ();

    Transceiver::TransceiverState state = fixture.transceiver->state ();
    Request const rx {1, 1, Path::Rx, 14075001};
    state.frequency (rx.target);
    state.mode (Transceiver::DIG_U);
    state.frequency_request (rx);
    state.tx_frequency_command (false);
    policy.prepare (2);
    fixture.transceiver->set (state, 2);

    QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
    QTimer * timer = nullptr;
    for (auto * child : fixture.transceiver->findChildren<QTimer *> ())
      if (child->isSingleShot () && child->isActive ())
        {
          QVERIFY (!timer);
          timer = child;
        }
    QVERIFY (timer);
    QCOMPARE (timer->interval (), 5000);
    if (initialMode.isEmpty ())
      {
        QVERIFY (fixture.poll ());
        QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
        QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
        QVERIFY (timer->isActive ());
      }
    if (expireWithoutPoll)
      {
        timer->stop ();
        QVERIFY (QMetaObject::invokeMethod (timer, "timeout", Qt::DirectConnection));
        QVERIFY (!statuses.isEmpty ());
        QCOMPARE (statuses.last ().kind, Transceiver::ModeStatusKind::Unavailable);
        QVERIFY (policy.preparation_failed ());
        return;
      }

    fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "CW");
    QVERIFY (fixture.poll ());
    QCOMPARE (commands_before_first_poll (fixture.server.commands ()),
              QStringList {expected_set_freq_mode_command (rx.target, QStringLiteral ("DATA-U"))});
    QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
    fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "DATA-U");
    QVERIFY (fixture.poll ());
    QVERIFY (policy.ready ());

    if (initialMode.isEmpty ())
      {
        fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "");
        QVERIFY (fixture.poll ());
        QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
        QCOMPARE (fixture.transceiver->state ().mode (), Transceiver::UNK);
      }
    fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "CW");
    QVERIFY (fixture.poll ());
    QVERIFY (policy.yielded ());
    if (initialMode.isEmpty ())
      {
        fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "INVALID");
        QVERIFY (fixture.poll ());
        QVERIFY (fixture.failure.contains ("unrecognised mode"));
      }
  }

  void bandChangeAssertsModeOverDestinationBandRecall ()
  {
    struct Case
    {
      char const * name;
      QByteArray initial_mode;
      QByteArray initial_split;
      QByteArray recalled_mode;
      Transceiver::MODE requested_mode;
      QString expected_wire_mode;
    };

    std::vector<Case> const cases {
      {"same-mode-data-u", "DATA-U", "OFF", "CW", Transceiver::DIG_U, QStringLiteral ("DATA-U")},
      {"different-mode-data-u", "CW", "OFF", "LSB", Transceiver::DIG_U, QStringLiteral ("DATA-U")},
      {"same-mode-usb", "USB", "OFF", "CW", Transceiver::USB, QStringLiteral ("USB")},
      {"same-mode-split-preserved", "DATA-U", "ON", "CW", Transceiver::DIG_U, QStringLiteral ("DATA-U")},
    };

    using namespace RigFrequency;
    CommanderFixture fixture;
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));

    RadioModePolicy policy;
    QVector<Result> results;
    QObject::connect (fixture.transceiver.get (), &Transceiver::mode_status,
                      [&] (Transceiver::ModeStatus const& status, unsigned seq) {
                        policy.observe (status, seq);
                      });
    QObject::connect (fixture.transceiver.get (), &Transceiver::frequency_result,
                      [&] (Result const& r) { results.append (r); });

    quint64 request_id {0};
    unsigned sequence {1};
    for (auto const& c : cases)
      {
        fixture.server.clear_band_recall ();
        fixture.server.set_state ("14,074.001", "14,075.001", c.initial_split, c.initial_mode);
        QVERIFY2 (fixture.poll (), c.name);
        QCOMPARE (fixture.transceiver->state ().frequency (), quint64 (14074001));
        QCOMPARE (fixture.transceiver->state ().split (), c.initial_split == "ON");

        fixture.server.clear_commands ();
        fixture.server.set_band_recall ("18,100.001", c.recalled_mode, 1);
        policy = RadioModePolicy {};
        policy.configure (c.requested_mode);
        results.clear ();

        ++request_id;
        ++sequence;
        Transceiver::TransceiverState state = fixture.transceiver->state ();
        Request const rx {1, request_id, Path::Rx, 18100001};
        state.frequency (rx.target);
        state.mode (c.requested_mode);
        state.frequency_request (rx);
        state.tx_frequency_command (false);
        policy.prepare (sequence);
        fixture.transceiver->set (state, sequence);

        // Sending CmdSetFreqMode does not confirm mode readiness before readback.
        QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);

        // Poll 1 reaches the server checkpoint and returns transient recalled mode.
        QVERIFY2 (fixture.poll (), c.name);
        auto const pre_poll_commands = commands_before_first_poll (fixture.server.commands ());
        QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);

        // Poll 2 reads back the destination band after Commander applies CmdSetFreqMode.
        QVERIFY2 (fixture.poll (), c.name);
        QCOMPARE (fixture.transceiver->state ().frequency (), rx.target);
        QCOMPARE (fixture.transceiver->state ().mode (), c.requested_mode);
        QVERIFY2 (policy.ready (), c.name);
        QCOMPARE (fixture.transceiver->state ().split (), c.initial_split == "ON");
        QCOMPARE (results.last ().outcome, Outcome::Established);
        QCOMPARE (results.last ().basis, Basis::Readback);
        QCOMPARE (pre_poll_commands,
                  QStringList {expected_set_freq_mode_command (rx.target, c.expected_wire_mode)});

        // A later operator mode change reaches the mode policy immediately.
        fixture.server.clear_band_recall ();
        fixture.server.set_state ("18,100.001", "14,075.001", c.initial_split, "CW");
        QVERIFY2 (fixture.poll (), c.name);
        QVERIFY2 (policy.yielded (), c.name);
      }
  }

  void frequencyOnlyModeNoneAndSplitTxSuppression ()
  {
    using namespace RigFrequency;
    CommanderFixture fixture;
    fixture.server.set_state ("14,074.001", "14,075.001", "OFF", "CW");
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    fixture.server.clear_commands ();
    fixture.server.set_band_recall ("18,100.001", "LSB", 0);

    // Mode = None (UNK) must send CmdSetFreq only and leave destination recall intact.
    Transceiver::TransceiverState state = fixture.transceiver->state ();
    Request const rx {1, 1, Path::Rx, 18100001};
    state.frequency (rx.target);
    state.mode (Transceiver::UNK);
    state.frequency_request (rx);
    state.tx_frequency_command (false);
    fixture.transceiver->set (state, 2);

    QVERIFY (fixture.poll ());
    QCOMPARE (commands_before_first_poll (fixture.server.commands ()),
              QStringList {expected_set_freq_command (rx.target)});
    QCOMPARE (fixture.transceiver->state ().frequency (), rx.target);
    QCOMPARE (fixture.transceiver->state ().mode (), Transceiver::LSB);

    // Split TX with Mode = None suppresses Commander TX-mode changes.
    fixture.server.clear_band_recall ();
    fixture.server.clear_commands ();
    state = fixture.transceiver->state ();
    Request const tx_unk {1, 2, Path::Tx, 18101001};
    state.rx_frequency_command (false);
    state.tx_frequency (tx_unk.target);
    state.split (true);
    state.mode (Transceiver::UNK);
    state.tx_mode (Transceiver::UNK);
    state.frequency_request (tx_unk);
    fixture.transceiver->set (state, 3);
    fixture.server.set_state ("18,100.001", "18,101.001", "ON", "LSB");
    QVERIFY (fixture.poll ());
    QCOMPARE (commands_before_first_poll (fixture.server.commands ()),
              QStringList {expected_qsx_split_command (tx_unk.target, true)});

    // Split TX with concrete mode omits SuppressModeChange so QSXMode applies.
    fixture.server.clear_commands ();
    state = fixture.transceiver->state ();
    Request const tx_dig {1, 3, Path::Tx, 18101501};
    state.rx_frequency_command (false);
    state.tx_frequency (tx_dig.target);
    state.split (true);
    state.mode (Transceiver::DIG_U);
    state.tx_mode (Transceiver::UNK);
    state.frequency_request (tx_dig);
    fixture.transceiver->set (state, 4);
    fixture.server.set_state ("18,100.001", "18,101.501", "ON", "DATA-U");
    QVERIFY (fixture.poll ());
    auto const tx_dig_commands = commands_before_first_poll (fixture.server.commands ());
    QCOMPARE (tx_dig_commands,
              (QStringList {expected_qsx_split_command (tx_dig.target, false),
                            QStringLiteral ("<command:10>CmdSetMode<parameters:11><1:6>DATA-U")}));

    // Turning split off emits CmdSplit off.
    fixture.server.clear_commands ();
    state = fixture.transceiver->state ();
    Request const tx_off {1, 4, Path::Tx, 0};
    state.rx_frequency_command (false);
    state.tx_frequency (0);
    state.split (false);
    state.mode (Transceiver::UNK);
    state.tx_mode (Transceiver::UNK);
    state.frequency_request (tx_off);
    fixture.transceiver->set (state, 5);
    fixture.server.set_state ("18,100.001", "18,100.001", "OFF", "DATA-U");
    QVERIFY (fixture.poll ());
    QCOMPARE (commands_before_first_poll (fixture.server.commands ()),
              QStringList {QStringLiteral ("<command:8>CmdSplit<parameters:8><1:3>off")});
  }

  void fakeItKeyCycleAvoidsRedundantModeWriteBeforePtt ()
  {
    using namespace RigFrequency;
    ScriptedCommanderServer server;
    QVERIFY (server.start_server ());
    auto const address = QStringLiteral ("127.0.0.1:%1").arg (server.port ());
    Transceiver::logger_type logger;
    auto * raw_commander = new DXLabSuiteCommanderTransceiver {&logger, {}, address, true, 0};
    EmulateSplitTransceiver transceiver {&logger, std::unique_ptr<Transceiver> {raw_commander}};

    QString failure;
    QObject::connect (&transceiver, &Transceiver::failure,
                      [&] (QString const& msg) { failure = msg; });
    transceiver.start (1);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));

    Transceiver::TransceiverState state = raw_commander->state ();
    Request const tx_req {1, 1, Path::Tx, 14074501};
    state.rx_frequency_command (false);
    state.tx_frequency (tx_req.target);
    state.split (true);
    state.mode (Transceiver::UNK);
    state.frequency_request (tx_req);
    transceiver.set (state, 2);

    // Key-down when already in DIG_U sends CmdSetFreq only (no pre-PTT mode write or CmdSendMode).
    server.clear_commands ();
    state.frequency_request (Path::Tx, {});
    state.mode (Transceiver::DIG_U);
    state.ptt (true);
    transceiver.set (state, 3);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QVERIFY (raw_commander->state ().ptt ());

    // CmdSendTx round-trip inside do_ptt(true) is a server-side checkpoint for the TX dial write.
    auto const key_down_commands = server.commands ();
    QVERIFY (key_down_commands.contains (QStringLiteral ("<command:5>CmdTX<parameters:0>")));
    QStringList before_tx;
    for (auto const& cmd : key_down_commands)
      {
        if (cmd == QStringLiteral ("<command:5>CmdTX<parameters:0>")) break;
        before_tx.append (cmd);
      }
    QCOMPARE (before_tx, QStringList {expected_set_freq_command (tx_req.target)});

    // Key-up mirrors Configuration::impl::transceiver_ptt(false) with UNK mode.
    server.clear_commands ();
    state.tx_frequency_command (false);
    state.mode (Transceiver::UNK);
    state.ptt (false);
    transceiver.set (state, 4);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QVERIFY (!raw_commander->state ().ptt ());

    // Poll reaches server-side checkpoint after key-up's RX restore command.
    QVERIFY (QMetaObject::invokeMethod (raw_commander, "handle_timeout", Qt::DirectConnection));
    auto const key_up_commands = commands_before_first_poll (server.commands ());
    QVERIFY (key_up_commands.contains (expected_set_freq_command (14074001)));
    for (auto const& cmd : key_up_commands)
      {
        QVERIFY (!cmd.startsWith (QStringLiteral ("<command:14>CmdSetFreqMode<")));
        QVERIFY (!cmd.startsWith (QStringLiteral ("<command:10>CmdSetMode<")));
      }

    // Key-down when the rig's observed mode differs still asserts the requested mode.
    server.set_state ("14,074.001", "14,074.001", "OFF", "CW");
    QVERIFY (QMetaObject::invokeMethod (raw_commander, "handle_timeout", Qt::DirectConnection));
    QCOMPARE (raw_commander->state ().mode (), Transceiver::CW);

    server.clear_commands ();
    state.tx_frequency_command (true);
    state.tx_frequency (tx_req.target);
    state.split (true);
    state.mode (Transceiver::DIG_U);
    state.ptt (true);
    transceiver.set (state, 5);
    QVERIFY2 (failure.isEmpty (), qPrintable (failure));
    QVERIFY (raw_commander->state ().ptt ());

    auto const mismatched_commands = server.commands ();
    QVERIFY (mismatched_commands.contains (QStringLiteral ("<command:5>CmdTX<parameters:0>")));
    QStringList before_mismatched_tx;
    for (auto const& cmd : mismatched_commands)
      {
        if (cmd == QStringLiteral ("<command:5>CmdTX<parameters:0>")) break;
        before_mismatched_tx.append (cmd);
      }
    QCOMPARE (before_mismatched_tx,
              QStringList {expected_set_freq_mode_command (tx_req.target, QStringLiteral ("DATA-U"))});

    transceiver.stop ();
    server.stop ();
  }

  void failsCleanlyWhenPeerStreamsOversizedReplyDuringPoll ()
  {
    CommanderFixture fixture;
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.isEmpty (), qPrintable (fixture.failure));
    QVERIFY (fixture.transceiver->state ().online ());

    fixture.server.set_mode (ScriptedCommanderServer::Mode::OversizedStreamOnNextFreq);
    QVERIFY (fixture.poll ());
    QVERIFY2 (fixture.failure.contains (QString::number (DXLabSuiteCommanderTransceiver::max_reply_bytes)),
              qPrintable (fixture.failure));
    QVERIFY (!fixture.transceiver->state ().online ());
    QTRY_VERIFY_WITH_TIMEOUT (fixture.server.peer_disconnected (), 2000);
  }

  void failsCleanlyWhenPeerFloodsBeforeFirstCommand ()
  {
    CommanderFixture fixture;
    fixture.server.set_mode (ScriptedCommanderServer::Mode::OversizedFloodOnConnect);
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.contains (QString::number (DXLabSuiteCommanderTransceiver::max_reply_bytes)),
              qPrintable (fixture.failure));
    QVERIFY (!fixture.transceiver->state ().online ());
    QTRY_VERIFY_WITH_TIMEOUT (fixture.server.peer_disconnected (), 2000);
  }

  void reportsMalformedCommanderReplyOnStartup ()
  {
    CommanderFixture fixture;
    fixture.server.set_mode (ScriptedCommanderServer::Mode::MalformedReplyOnNextFreq);
    QVERIFY (fixture.start ());
    QVERIFY2 (fixture.failure.contains ("malformed reply") && fixture.failure.contains ("CmdGetFreq"),
              qPrintable (fixture.failure));
    QVERIFY (!fixture.transceiver->state ().online ());
    QTRY_VERIFY_WITH_TIMEOUT (fixture.server.peer_disconnected (), 5000);
  }
};

QTEST_GUILESS_MAIN (TestDXLabCommanderTransceiver)

#include "test_dxlab_commander_transceiver.moc"
