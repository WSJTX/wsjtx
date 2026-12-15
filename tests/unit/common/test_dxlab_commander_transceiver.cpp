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
          if (peer->waitForReadyRead (50))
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
                rx_freq = rx_freq_;
                tx_freq = tx_freq_;
                split = split_;
                rig_mode = rig_mode_;
                tx_state = tx_state_;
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
    QByteArray tx_freq_ {"14,075.001"};
    QByteArray split_ {"OFF"};
    QByteArray rig_mode_ {"DATA-U"};
    QByteArray tx_state_ {"OFF"};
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
    Transceiver::TransceiverState state;
  };
}

class TestDXLabCommanderTransceiver final
  : public QObject
{
  Q_OBJECT

private slots:
  void readsSingleChunkFramedReply ()
  {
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

    auto const result = DXLabSuiteCommanderTransceiver::read_bounded_reply (&socket, DXLabSuiteCommanderTransceiver::max_reply_bytes, 500, 2);
    QCOMPARE (result.status, DXLabSuiteCommanderTransceiver::ReplyReadStatus::Ok);
    QCOMPARE (result.payload, QByteArray {"<CmdFreq:10>14,074.001"});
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
    QCOMPARE (policy.state (), RadioModePolicy::State::Preparing);
    fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "DATA-U");
    QVERIFY (fixture.poll ());
    QVERIFY (policy.ready ());

    fixture.server.set_state ("14,075.001", "14,075.001", "OFF", "CW");
    QVERIFY (fixture.poll ());
    QVERIFY (policy.yielded ());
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
