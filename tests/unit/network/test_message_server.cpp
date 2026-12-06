#include <QtTest>

#include <QSignalSpy>
#include <QDateTime>
#include <QTimeZone>
#include <QUdpSocket>

#include "Network/NetworkMessage.hpp"
#include "UDPExamples/MessageServer.hpp"

namespace
{
  QByteArray heartbeat (QString const& id)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::Heartbeat, id, 2};
    out << quint32 {2} << QByteArray {"test"} << QByteArray {};
    return message;
  }

  QByteArray decode (QString const& id, QTime time, qint32 snr, float delta_time
                     , quint32 delta_frequency, QByteArray const& mode
                     , QByteArray const& text)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::Decode, id, 2};
    out << true << time << snr << delta_time << delta_frequency << mode << text
        << false << false;
    return message;
  }

  QByteArray receiveDatagram (QUdpSocket& socket)
  {
    QByteArray message;
    message.resize (socket.pendingDatagramSize ());
    socket.readDatagram (message.data (), message.size ());
    return message;
  }
}

class TestMessageServer final
  : public QObject
{
  Q_OBJECT

private slots:
  void preservesQt5WireBytes_data ()
  {
    QTest::addColumn<quint32> ("schema");
    QTest::addColumn<int> ("type");
    QTest::addColumn<QByteArray> ("expected");

    // Captured with Qt 5.15.19 and NetworkMessage.cpp at 9a8c279a21af.
    QTest::newRow ("heartbeat-schema1-utf8-and-null-revision")
      << quint32 {1} << int (NetworkMessage::Heartbeat) << QByteArray::fromHex (
        "adbccbda00000001000000000000000c57534a542d5820636166c3a9"
        "000000030000000474657374ffffffff");
    QTest::newRow ("heartbeat-schema2-utf8-and-null-revision")
      << quint32 {2} << int (NetworkMessage::Heartbeat) << QByteArray::fromHex (
        "adbccbda00000002000000000000000c57534a542d5820636166c3a9"
        "000000030000000474657374ffffffff");
    QTest::newRow ("heartbeat-schema3-utf8-and-null-revision")
      << quint32 {3} << int (NetworkMessage::Heartbeat) << QByteArray::fromHex (
        "adbccbda00000003000000000000000c57534a542d5820636166c3a9"
        "000000030000000474657374ffffffff");

    QTest::newRow ("decode-schema1-time-offset-and-flags")
      << quint32 {1} << int (NetworkMessage::Decode) << QByteArray::fromHex (
        "adbccbda00000001000000020000000c57534a542d5820636166c3a9"
        "0103e25f15ffffffefbfd8000000000000000004f5000000017e"
        "0000000d4351204e5034545820464b36380100");
    QTest::newRow ("decode-schema2-time-offset-and-flags")
      << quint32 {2} << int (NetworkMessage::Decode) << QByteArray::fromHex (
        "adbccbda00000002000000020000000c57534a542d5820636166c3a9"
        "0103e25f15ffffffefbfd8000000000000000004f5000000017e"
        "0000000d4351204e5034545820464b36380100");
    QTest::newRow ("decode-schema3-time-offset-and-flags")
      << quint32 {3} << int (NetworkMessage::Decode) << QByteArray::fromHex (
        "adbccbda00000003000000020000000c57534a542d5820636166c3a9"
        "0103e25f15ffffffefbfd8000000000000000004f5000000017e"
        "0000000d4351204e5034545820464b36380100");

    QTest::newRow ("logged-qso-schema1-utc-times-and-null-fields")
      << quint32 {1} << int (NetworkMessage::QSOLogged) << QByteArray::fromHex (
        "adbccbda00000001000000050000000c57534a542d5820636166c3a9"
        "0000000000258eaa0038d0c001000000054e5034545800000004464b3638"
        "0000000000d6c09000000003465438000000032d3137000000032d3039"
        "00000001350000000474657374000000084f70657261746f72"
        "0000000000258ea90526589501000000054b31414243000000054b31414243"
        "00000004464e32300000000330303100000003303032000000025452"
        "ffffffffffffffffffffffff");
    QTest::newRow ("logged-qso-schema2-utc-times-and-null-fields")
      << quint32 {2} << int (NetworkMessage::QSOLogged) << QByteArray::fromHex (
        "adbccbda00000002000000050000000c57534a542d5820636166c3a9"
        "0000000000258eaa0038d0c001000000054e5034545800000004464b3638"
        "0000000000d6c09000000003465438000000032d3137000000032d3039"
        "00000001350000000474657374000000084f70657261746f72"
        "0000000000258ea90526589501000000054b31414243000000054b31414243"
        "00000004464e32300000000330303100000003303032000000025452"
        "ffffffffffffffffffffffff");
    QTest::newRow ("logged-qso-schema3-utc-times-and-null-fields")
      << quint32 {3} << int (NetworkMessage::QSOLogged) << QByteArray::fromHex (
        "adbccbda00000003000000050000000c57534a542d5820636166c3a9"
        "0000000000258eaa0038d0c001000000054e5034545800000004464b3638"
        "0000000000d6c09000000003465438000000032d3137000000032d3039"
        "00000001350000000474657374000000084f70657261746f72"
        "0000000000258ea90526589501000000054b31414243000000054b31414243"
        "00000004464e32300000000330303100000003303032000000025452"
        "ffffffffffffffffffffffff");
  }

  void preservesQt5WireBytes ()
  {
    QFETCH (quint32, schema);
    QFETCH (int, type);
    QFETCH (QByteArray, expected);

    auto const id = QString::fromUtf8 ("WSJT-X caf\xc3\xa9");
    QByteArray actual;
    NetworkMessage::Builder out {&actual, static_cast<NetworkMessage::Type> (type), id, schema};
    switch (type)
      {
      case NetworkMessage::Heartbeat:
        out << quint32 {3} << QByteArray {"test"} << QByteArray {};
        break;
      case NetworkMessage::Decode:
        out << true << QTime {18, 6, 7, 125} << qint32 {-17} << float {-0.375f}
            << quint32 {1269} << QByteArray {"~"} << QByteArray {"CQ NP4TX FK68"}
            << true << false;
        break;
      case NetworkMessage::QSOLogged:
        out << QDateTime {QDate {2026, 11, 9}, QTime {1, 2, 3, 456}, QTimeZone {0}}.toUTC ()
            << QByteArray {"NP4TX"} << QByteArray {"FK68"} << quint64 {14074000}
            << QByteArray {"FT8"} << QByteArray {"-17"} << QByteArray {"-09"}
            << QByteArray {"5"} << QByteArray {"test"} << QByteArray {"Operator"}
            << QDateTime {QDate {2026, 11, 8}, QTime {23, 59, 59, 125}, QTimeZone {0}}.toUTC ()
            << QByteArray {"K1ABC"} << QByteArray {"K1ABC"} << QByteArray {"FN20"}
            << QByteArray {"001"} << QByteArray {"002"} << QByteArray {"TR"}
            << QByteArray {} << QByteArray {} << QByteArray {};
        break;
      default:
        QFAIL ("Unexpected wire fixture message type");
      }
    QCOMPARE (out.status (), QDataStream::Ok);
    QCOMPARE (actual, expected);

    NetworkMessage::Reader in {expected};
    QCOMPARE (in.schema (), schema);
    QCOMPARE (int (in.type ()), type);
    QCOMPARE (in.id (), id);
    if (type == NetworkMessage::Decode)
      {
        bool is_new {false};
        QTime time;
        qint32 snr {0};
        float delta_time {0};
        quint32 delta_frequency {0};
        QByteArray mode, text;
        bool low_confidence {false}, off_air {false};
        in >> is_new >> time >> snr >> delta_time >> delta_frequency >> mode >> text
           >> low_confidence >> off_air;
        QVERIFY (is_new);
        QCOMPARE (time, QTime (18, 6, 7, 125));
        QCOMPARE (snr, qint32 {-17});
        QCOMPARE (delta_time, -0.375f);
        QCOMPARE (delta_frequency, quint32 {1269});
        QCOMPARE (mode, QByteArray {"~"});
        QCOMPARE (text, QByteArray {"CQ NP4TX FK68"});
        QVERIFY (low_confidence);
        QVERIFY (!off_air);
      }
    else if (type == NetworkMessage::QSOLogged)
      {
        QDateTime time_off;
        in >> time_off;
        QCOMPARE (time_off, QDateTime (QDate {2026, 11, 9}, QTime {1, 2, 3, 456},
                                     QTimeZone {0}).toUTC ());
      }
    QCOMPARE (in.status (), QDataStream::Ok);
  }

  void refreshesClientEndpointWhenSourcePortChanges ()
  {
    qRegisterMetaType<MessageServer::ClientKey> ("ClientKey");

    QHostAddress const loopback {QHostAddress::LocalHost};
    QUdpSocket port_reservation;
    QVERIFY (port_reservation.bind (loopback, 0));
    auto const server_port = port_reservation.localPort ();
    port_reservation.close ();

    QObject owner;
    auto *server = new MessageServer {&owner};
    QSignalSpy clients {server, &MessageServer::client_opened};
    QSignalSpy decodes {server, &MessageServer::decode};
    server->start (server_port);

    QString const id {"WSJT-X"};
    QUdpSocket original_client;
    QVERIFY (original_client.bind (loopback, 0));
    auto const heartbeat_message = heartbeat (id);
    QCOMPARE (original_client.writeDatagram (heartbeat_message, loopback, server_port)
              , qint64 (heartbeat_message.size ()));
    QTRY_COMPARE (clients.count (), 1);
    auto const client_key = clients.at (0).at (0).value<MessageServer::ClientKey> ();

    QTime const time {18, 6};
    qint32 constexpr snr {-5};
    float constexpr delta_time {-0.5f};
    quint32 constexpr delta_frequency {1269};
    QByteArray const mode {"~"};
    QByteArray const text {"CQ NP4TX FK68"};

    QUdpSocket restarted_client;
    QVERIFY (restarted_client.bind (loopback, 0));
    QVERIFY (restarted_client.localPort () != original_client.localPort ());
    auto const decode_message = decode (id, time, snr, delta_time, delta_frequency, mode, text);
    QCOMPARE (restarted_client.writeDatagram (decode_message, loopback, server_port)
              , qint64 (decode_message.size ()));
    QTRY_COMPARE (decodes.count (), 1);

    server->reply (client_key, time, snr, delta_time, delta_frequency
                   , QString::fromUtf8 (mode), QString::fromUtf8 (text), false, 0);

    QTRY_VERIFY_WITH_TIMEOUT (restarted_client.hasPendingDatagrams (), 1000);
    NetworkMessage::Reader reply {receiveDatagram (restarted_client)};
    QCOMPARE (reply.type (), NetworkMessage::Reply);
  }
};

QTEST_GUILESS_MAIN (TestMessageServer)

#include "test_message_server.moc"
