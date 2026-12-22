#include <QtTest>

#include <QColor>
#include <QCoreApplication>
#include <QHostAddress>
#include <QNetworkDatagram>
#include <QSignalSpy>
#include <QUdpSocket>

#include <limits>
#include <memory>
#include <sstream>

#include <boost/log/core.hpp>
#include <boost/log/expressions.hpp>
#include <boost/log/sinks/sync_frontend.hpp>
#include <boost/log/sinks/text_ostream_backend.hpp>
#include <boost/make_shared.hpp>

#include "Logger.hpp"
#include "Network/MessageClient.hpp"
#include "Network/NetworkMessage.hpp"

namespace
{
  constexpr quint32 quint32_max = std::numeric_limits<quint32>::max ();

  class CapturedLog final
  {
  public:
    CapturedLog ()
      : stream_ {boost::make_shared<std::ostringstream> ()}
      , sink_ {boost::make_shared<Sink> ()}
    {
      sink_->locked_backend ()->add_stream (stream_);
      sink_->set_formatter (boost::log::expressions::stream
                            << boost::log::trivial::severity << ": " << boost::log::expressions::smessage);
      sink_->set_filter (boost::log::trivial::severity >= boost::log::trivial::debug);
      boost::log::core::get ()->add_sink (sink_);
      boost::log::core::get ()->set_logging_enabled (true);
    }

    ~CapturedLog ()
    {
      boost::log::core::get ()->set_logging_enabled (false);
      boost::log::core::get ()->remove_sink (sink_);
    }

    QString text () const {return QString::fromStdString (stream_->str ());}

  private:
    using Sink = boost::log::sinks::synchronous_sink<boost::log::sinks::text_ostream_backend>;
    boost::shared_ptr<std::ostringstream> stream_;
    boost::shared_ptr<Sink> sink_;
  };

  struct TestPeer final
  {
    QUdpSocket socket;
    QHostAddress client_address;
    quint16 client_port {0};
    quint32 probe_seq {0};
    std::unique_ptr<MessageClient> client;

    bool start (bool enabled = true)
    {
      if (!socket.bind (QHostAddress {QHostAddress::LocalHost}, 0)) return false;
      client = std::make_unique<MessageClient> (
        "test-client", "test-version", "test-revision",
        "127.0.0.1", socket.localPort (), QStringList {}, 1);
      client->enable (enabled);
      if (!QTest::qWaitFor ([&] {return socket.hasPendingDatagrams ();}, 5000)) return false;
      auto const initial = socket.receiveDatagram ();
      client_address = initial.senderAddress ();
      client_port = initial.senderPort ();
      drain ();
      return client_port != 0;
    }

    void drain ()
    {
      while (socket.hasPendingDatagrams ()) socket.receiveDatagram ();
    }

    bool send (QByteArray const& datagram)
    {
      return socket.writeDatagram (datagram, client_address, client_port)
        == static_cast<qint64> (datagram.size ());
    }

    quint32 probeOutboundSchema ()
    {
      drain ();
      client->logged_ADIF (QByteArray {"<call:4>W1AW <seq:"} + QByteArray::number (++probe_seq) + ">");
      if (!QTest::qWaitFor ([&] {return socket.hasPendingDatagrams ();}, 5000)) return 0;
      auto const datagram = socket.receiveDatagram ().data ();
      NetworkMessage::Reader reader {datagram};
      return reader.schema ();
    }
  };

  QByteArray headerOnly (NetworkMessage::Type type, quint32 schema = 2, QString const& id = "test-server")
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, type, id, schema};
    return message;
  }

  QByteArray rawHeader (quint32 raw_type, quint32 schema = 2, QString const& id = "test-server")
  {
    QByteArray message;
    QDataStream out {&message, QIODevice::WriteOnly};
    out.setVersion (schema <= 2 ? QDataStream::Qt_5_2 : QDataStream::Qt_5_4);
    out << NetworkMessage::Builder::magic << schema << raw_type << id.toUtf8 ();
    return message;
  }

  bool waitForDisabledClient (TestPeer& peer)
  {
    // Unlike Replay, an unsupported schema produces an observable response
    // even with requests disabled, without changing the negotiated schema.
    QSignalSpy errors {peer.client.get (), &MessageClient::error};
    return peer.send (rawHeader (NetworkMessage::Heartbeat, NetworkMessage::Builder::schema_number + 1))
      && QTest::qWaitFor ([&] {return !errors.isEmpty ();}, 5000)
      && errors.first ().first ().toString () == QStringLiteral ("MessageClient exception: Unrecognized message schema");
  }

  QByteArray heartbeatMessage (quint32 schema, bool with_max_schema = true,
                               bool with_version = true, bool with_revision = true)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::Heartbeat, "test-server", schema};
    if (with_max_schema) out << quint32 {schema};
    if (with_version) out << QByteArray {"1.0"};
    if (with_revision) out << QByteArray {"abc"};
    return message;
  }

  QByteArray freeTextMessage (QByteArray const& text, bool send_flag, quint32 schema = 2)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::FreeText, "test-server", schema};
    out << text << send_flag;
    return message;
  }

  QByteArray highlightMessage (QByteArray const& call, QColor const& bg, QColor const& fg,
                               bool last_only, quint32 schema = 2)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::HighlightCallsign, "test-server", schema};
    out << call << bg << fg << last_only;
    return message;
  }

  QByteArray configureMessage (QByteArray const& mode, quint32 frequency_tolerance,
                               QByteArray const& submode, bool fast_mode,
                               quint32 tr_period, quint32 rx_df,
                               QByteArray const& dx_call, QByteArray const& dx_grid,
                               bool generate_messages, quint32 schema = 2)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::Configure, "test-server", schema};
    out << mode << frequency_tolerance << submode << fast_mode << tr_period << rx_df
        << dx_call << dx_grid << generate_messages;
    return message;
  }

  QByteArray annotationMessage (QByteArray const& dx_call, bool provided, quint32 sort_order,
                                quint32 schema = 2)
  {
    QByteArray message;
    NetworkMessage::Builder out {&message, NetworkMessage::AnnotationInfo, "test-server", schema};
    out << dx_call << provided << sort_order;
    return message;
  }
}

class TestMessageClientParsing final
  : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase ()
  {
    Logger::disable ();
  }

  void heartbeatNegotiatesSchemaWhenRequestsDisabled ()
  {
    TestPeer peer;
    QVERIFY (peer.start (false));
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});

    // Truncated Heartbeat payload must not negotiate schema.
    auto const full_hb = heartbeatMessage (3);
    QVERIFY (peer.send (full_hb.left (full_hb.size () - 2)));
    QVERIFY (waitForDisabledClient (peer));
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});

    // Valid Heartbeat negotiates schema 3 even when incoming requests are disabled.
    QVERIFY (peer.send (full_hb));
    QTRY_COMPARE (peer.probeOutboundSchema (), quint32 {3});
  }

  void legacyAndExtendedHeartbeatsNegotiateSchema ()
  {
    // Header-only Heartbeat with schema 3.
    {
      TestPeer peer;
      QVERIFY (peer.start (false));
      QCOMPARE (peer.probeOutboundSchema (), quint32 {2});
      QVERIFY (peer.send (heartbeatMessage (3, false, false, false)));
      QTRY_COMPARE (peer.probeOutboundSchema (), quint32 {3});
    }
    // Heartbeat with max_schema only (no version/revision).
    {
      TestPeer peer;
      QVERIFY (peer.start (false));
      QVERIFY (peer.send (heartbeatMessage (3, true, false, false)));
      QTRY_COMPARE (peer.probeOutboundSchema (), quint32 {3});
    }
    // Heartbeat with extra future trailing fields.
    {
      TestPeer peer;
      QVERIFY (peer.start (false));
      QVERIFY (peer.send (heartbeatMessage (3) + QByteArray {"extra-field"}));
      QTRY_COMPARE (peer.probeOutboundSchema (), quint32 {3});
    }
  }

  void disabledClientIgnoresNonHeartbeatSchemaUpdates ()
  {
    TestPeer peer;
    QVERIFY (peer.start (false));
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});

    QSignalSpy clears {peer.client.get (), &MessageClient::clear_decodes};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy closes {peer.client.get (), &MessageClient::close};
    QSignalSpy free_texts {peer.client.get (), &MessageClient::free_text};
    QSignalSpy configures {peer.client.get (), &MessageClient::configure};
    QSignalSpy annotations {peer.client.get (), &MessageClient::annotation_info};

    QByteArray clear_msg;
    {
      NetworkMessage::Builder out {&clear_msg, NetworkMessage::Clear, "test-server", 3};
      out << quint8 {0};
    }
    QVERIFY (peer.send (clear_msg));
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay, 3)));
    QVERIFY (peer.send (headerOnly (NetworkMessage::Close, 3)));
    QVERIFY (peer.send (freeTextMessage ("HELLO", false, 3)));
    QVERIFY (peer.send (configureMessage ("FT8", 50, "", false, 15, 1500, "K1ABC", "FN42", false, 3)));
    QVERIFY (peer.send (annotationMessage ("K1ABC", true, 42, 3)));
    QVERIFY (peer.send (rawHeader (999, 3)));

    QVERIFY (waitForDisabledClient (peer));
    QCOMPARE (clears.size (), 0);
    QCOMPARE (replays.size (), 0);
    QCOMPARE (closes.size (), 0);
    QCOMPARE (free_texts.size (), 0);
    QCOMPARE (configures.size (), 0);
    QCOMPARE (annotations.size (), 0);
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});

    // Replay should be accepted once requests are enabled.
    peer.client->enable (true);
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay, 2)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});
  }

  void enabledClientNegotiatesSchemaOnlyOnValidMessages ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});

    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy free_texts {peer.client.get (), &MessageClient::free_text};
    QSignalSpy clears {peer.client.get (), &MessageClient::clear_decodes};

    // Unrecognized message type and truncated control message with schema 3 must not upgrade schema_.
    QVERIFY (peer.send (rawHeader (999, 3)));
    QVERIFY (peer.send (headerOnly (NetworkMessage::FreeText, 3)));
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay, 2)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (free_texts.size (), 0);
    QCOMPARE (peer.probeOutboundSchema (), quint32 {2});

    // Valid accepted schema-3 control message still negotiates schema 3 when enabled.
    QVERIFY (peer.send (headerOnly (NetworkMessage::Clear, 3)));
    QTRY_COMPARE (clears.size (), 1);
    QCOMPARE (peer.probeOutboundSchema (), quint32 {3});
  }

  void rejectsTruncatedFreeTextAndNeverDefaultsSendTrue ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy free_texts {peer.client.get (), &MessageClient::free_text};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy errors {peer.client.get (), &MessageClient::error};

    auto const valid_nosend = freeTextMessage ("CQ TEST", false);
    auto const header_len = headerOnly (NetworkMessage::FreeText).size ();
    // Every truncated prefix from header-only up to missing the final send bool must be rejected.
    for (int len = header_len; len < valid_nosend.size (); ++len)
      {
        QVERIFY (peer.send (valid_nosend.left (len)));
      }
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (free_texts.size (), 0);
    QCOMPARE (errors.size (), 0);

    // Valid FreeText messages (including empty text and extra trailing bytes) succeed.
    QVERIFY (peer.send (valid_nosend));
    QVERIFY (peer.send (freeTextMessage ("", false)));
    QVERIFY (peer.send (freeTextMessage ("73 DE W1AW", true) + QByteArray {"trailing"}));
    QTRY_COMPARE (free_texts.size (), 3);
    QCOMPARE (free_texts[0][0].toString (), QStringLiteral ("CQ TEST"));
    QCOMPARE (free_texts[0][1].toBool (), false);
    QCOMPARE (free_texts[1][0].toString (), QString {});
    QCOMPARE (free_texts[1][1].toBool (), false);
    QCOMPARE (free_texts[2][0].toString (), QStringLiteral ("73 DE W1AW"));
    QCOMPARE (free_texts[2][1].toBool (), true);
  }

  void replyRejectsTruncatedMandatoryFieldsAndPreservesOptionalTrailing ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy replies {peer.client.get (), &MessageClient::reply};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy errors {peer.client.get (), &MessageClient::error};

    QTime const time {12, 34, 45};
    peer.client->decode (true, time, -12, 0.2f, 1425, "~", "CQ W1AW FN31", false, false);
    QTRY_VERIFY (peer.socket.hasPendingDatagrams ());
    peer.drain ();

    QByteArray mandatory_only;
    {
      NetworkMessage::Builder out {&mandatory_only, NetworkMessage::Reply, "test-server", 2};
      out << time << qint32 {-12} << float {0.2f} << quint32 {1425}
          << QByteArray {"~"} << QByteArray {"CQ W1AW FN31"};
    }
    auto const header_len = headerOnly (NetworkMessage::Reply).size ();

    CapturedLog log;
    for (int len = header_len; len < mandatory_only.size (); ++len)
      {
        QVERIFY (peer.send (mandatory_only.left (len)));
      }
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (replies.size (), 0);
    QCOMPARE (errors.size (), 0);
    QVERIFY2 (!log.text ().contains ("UDP Reply refused:"), qPrintable (log.text ()));

    // Legacy Reply omitting low_confidence and modifiers is accepted.
    QVERIFY (peer.send (mandatory_only));
    // Legacy Reply with low_confidence but omitting modifiers is accepted.
    QByteArray with_low_conf = mandatory_only;
    {
      QDataStream out {&with_low_conf, QIODevice::Append};
      out.setVersion (QDataStream::Qt_5_2);
      out << false;
    }
    QVERIFY (peer.send (with_low_conf));
    // Full Reply with extra trailing bytes is accepted.
    QByteArray with_modifiers = with_low_conf;
    {
      QDataStream out {&with_modifiers, QIODevice::Append};
      out.setVersion (QDataStream::Qt_5_2);
      out << quint8 {0x08};
    }
    QVERIFY (peer.send (with_modifiers + QByteArray {"future"}));

    QTRY_COMPARE (replies.size (), 3);
    QCOMPARE (replies[0][7].value<quint8> (), quint8 {0});
    QCOMPARE (replies[1][7].value<quint8> (), quint8 {0});
    QCOMPARE (replies[2][7].value<quint8> (), quint8 {0x08});
  }

  void clearAndHaltTxPreserveOptionalTrailingFields ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy clears {peer.client.get (), &MessageClient::clear_decodes};
    QSignalSpy halts {peer.client.get (), &MessageClient::halt_tx};

    // Header-only Clear defaults window to 0.
    QVERIFY (peer.send (headerOnly (NetworkMessage::Clear)));
    // Header-only HaltTx defaults auto_only to false.
    QVERIFY (peer.send (headerOnly (NetworkMessage::HaltTx)));

    QByteArray clear_rx;
    {
      NetworkMessage::Builder out {&clear_rx, NetworkMessage::Clear, "test-server", 2};
      out << quint8 {1};
    }
    QVERIFY (peer.send (clear_rx + QByteArray {"extra"}));

    QByteArray halt_auto;
    {
      NetworkMessage::Builder out {&halt_auto, NetworkMessage::HaltTx, "test-server", 2};
      out << true;
    }
    QVERIFY (peer.send (halt_auto + QByteArray {"extra"}));

    QTRY_COMPARE (clears.size (), 2);
    QTRY_COMPARE (halts.size (), 2);
    QCOMPARE (clears[0][0].value<quint8> (), quint8 {0});
    QCOMPARE (clears[1][0].value<quint8> (), quint8 {1});
    QCOMPARE (halts[0][0].toBool (), false);
    QCOMPARE (halts[1][0].toBool (), true);
  }

  void rejectsTruncatedLocationAndSwitchConfiguration ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy locations {peer.client.get (), &MessageClient::location};
    QSignalSpy switches {peer.client.get (), &MessageClient::switch_configuration};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy errors {peer.client.get (), &MessageClient::error};

    QByteArray valid_location;
    {
      NetworkMessage::Builder out {&valid_location, NetworkMessage::Location, "test-server", 2};
      out << QByteArray {"FN42"};
    }
    for (int len = headerOnly (NetworkMessage::Location).size (); len < valid_location.size (); ++len)
      {
        QVERIFY (peer.send (valid_location.left (len)));
      }

    QByteArray valid_switch;
    {
      NetworkMessage::Builder out {&valid_switch, NetworkMessage::SwitchConfiguration, "test-server", 2};
      out << QByteArray {"Contest"};
    }
    for (int len = headerOnly (NetworkMessage::SwitchConfiguration).size (); len < valid_switch.size (); ++len)
      {
        QVERIFY (peer.send (valid_switch.left (len)));
      }

    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (locations.size (), 0);
    QCOMPARE (switches.size (), 0);
    QCOMPARE (errors.size (), 0);

    QVERIFY (peer.send (valid_location + QByteArray {"extra"}));
    QVERIFY (peer.send (valid_switch + QByteArray {"extra"}));
    QTRY_COMPARE (locations.size (), 1);
    QTRY_COMPARE (switches.size (), 1);
    QCOMPARE (locations[0][0].toString (), QStringLiteral ("FN42"));
    QCOMPARE (switches[0][0].toString (), QStringLiteral ("Contest"));
  }

  void forwardsHighlightPhrases ()
  {
    TestPeer peer;
    QVERIFY (peer.start ());
    QSignalSpy highlights {peer.client.get (), &MessageClient::highlight_callsign};
    QColor const bg {Qt::gray};
    QColor const fg {Qt::black};
    for (quint32 schema : {2u, 3u})
      for (QByteArray const target : {"CQ TA2ABC KN40", "W9XYZ TA2ABC RR73", "W9XYZ TA2ABC 73"})
        {
          bool const last_only = schema == 3;
          QVERIFY (peer.send (highlightMessage (target, bg, fg, last_only, schema)));
          QTRY_COMPARE (highlights.size (), 1);
          auto const args = highlights.takeFirst ();
          QCOMPARE (args[0].toString (), QString::fromUtf8 (target));
          QCOMPARE (args[1].value<QColor> (), bg);
          QCOMPARE (args[2].value<QColor> (), fg);
          QCOMPARE (args[3].toBool (), last_only);
        }
  }

  void rejectsTruncatedHighlightCallsign ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy highlights {peer.client.get (), &MessageClient::highlight_callsign};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy errors {peer.client.get (), &MessageClient::error};

    auto const valid = highlightMessage ("K1ABC", QColor {Qt::yellow}, QColor {Qt::black}, true);
    auto const header_len = headerOnly (NetworkMessage::HighlightCallsign).size ();
    for (int len = header_len; len < valid.size (); ++len)
      {
        QVERIFY (peer.send (valid.left (len)));
      }
    // Empty callsign with all fields present remains rejected.
    QVERIFY (peer.send (highlightMessage ("", QColor {Qt::yellow}, QColor {Qt::black}, false)));
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (highlights.size (), 0);
    QCOMPARE (errors.size (), 0);

    // Valid highlight and valid clear-highlight (invalid QColor) succeed.
    QVERIFY (peer.send (valid + QByteArray {"extra"}));
    QVERIFY (peer.send (highlightMessage ("K1ABC", QColor {}, QColor {}, false)));
    QTRY_COMPARE (highlights.size (), 2);
    QCOMPARE (highlights[0][0].toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (highlights[0][1].value<QColor> (), QColor {Qt::yellow});
    QCOMPARE (highlights[0][2].value<QColor> (), QColor {Qt::black});
    QCOMPARE (highlights[0][3].toBool (), true);
    QCOMPARE (highlights[1][0].toString (), QStringLiteral ("K1ABC"));
    QVERIFY (!highlights[1][1].value<QColor> ().isValid ());
    QVERIFY (!highlights[1][2].value<QColor> ().isValid ());
    QCOMPARE (highlights[1][3].toBool (), false);
  }

  void rejectsTruncatedConfigure ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy configures {peer.client.get (), &MessageClient::configure};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy errors {peer.client.get (), &MessageClient::error};

    auto const valid = configureMessage ("FT8", 100, "A", true, 15, 1500, "K1ABC", "FN42", true);
    auto const header_len = headerOnly (NetworkMessage::Configure).size ();
    for (int len = header_len; len < valid.size (); ++len)
      {
        QVERIFY (peer.send (valid.left (len)));
      }
    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (configures.size (), 0);
    QCOMPARE (errors.size (), 0);

    QVERIFY (peer.send (valid + QByteArray {"extra"}));
    QTRY_COMPARE (configures.size (), 1);
    QCOMPARE (configures[0][0].toString (), QStringLiteral ("FT8"));
    QCOMPARE (configures[0][1].toUInt (), 100u);
    QCOMPARE (configures[0][2].toString (), QStringLiteral ("A"));
    QCOMPARE (configures[0][3].toBool (), true);
    QCOMPARE (configures[0][4].toUInt (), 15u);
    QCOMPARE (configures[0][5].toUInt (), 1500u);
    QCOMPARE (configures[0][6].toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (configures[0][7].toString (), QStringLiteral ("FN42"));
    QCOMPARE (configures[0][8].toBool (), true);
  }

  void validatesAnnotationInfoFields ()
  {
    TestPeer peer;
    QVERIFY (peer.start (true));

    QSignalSpy annotations {peer.client.get (), &MessageClient::annotation_info};
    QSignalSpy replays {peer.client.get (), &MessageClient::replay};
    QSignalSpy errors {peer.client.get (), &MessageClient::error};

    auto const valid_with_score = annotationMessage ("K1ABC", true, 60000);
    auto const header_len = headerOnly (NetworkMessage::AnnotationInfo).size ();
    // Truncated anywhere inside dx_call, sort_order_provided, or sort_order when provided=true.
    for (int len = header_len; len < valid_with_score.size (); ++len)
      {
        QVERIFY (peer.send (valid_with_score.left (len)));
      }
    // Partial sort_order when provided=false is also rejected.
    auto const valid_unprovided = annotationMessage ("CLEARALL!", false, 0);
    QVERIFY (peer.send (valid_unprovided.left (valid_unprovided.size () - 2)));

    QVERIFY (peer.send (headerOnly (NetworkMessage::Replay)));
    QTRY_COMPARE (replays.size (), 1);
    QCOMPARE (annotations.size (), 0);
    QCOMPARE (errors.size (), 0);

    // Valid: provided=true with score > 50000 caps at 50000.
    QVERIFY (peer.send (valid_with_score + QByteArray {"extra"}));
    // Valid: provided=true with 0xFFFFFFFF preserves sentinel removal value.
    QVERIFY (peer.send (annotationMessage ("K1ABC", true, quint32_max)));
    // Valid: provided=false with omitted sort_order (clean EOF) is accepted.
    QVERIFY (peer.send (valid_unprovided.left (valid_unprovided.size () - 4)));

    QTRY_COMPARE (annotations.size (), 3);
    QCOMPARE (annotations[0][0].toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (annotations[0][1].toBool (), true);
    QCOMPARE (annotations[0][2].toUInt (), 50000u);
    QCOMPARE (annotations[1][0].toString (), QStringLiteral ("K1ABC"));
    QCOMPARE (annotations[1][1].toBool (), true);
    QCOMPARE (annotations[1][2].toUInt (), quint32_max);
    QCOMPARE (annotations[2][0].toString (), QStringLiteral ("CLEARALL!"));
    QCOMPARE (annotations[2][1].toBool (), false);
    QCOMPARE (annotations[2][2].toUInt (), quint32_max);
  }
};

QTEST_GUILESS_MAIN (TestMessageClientParsing)
#include "test_message_client_parsing.moc"
