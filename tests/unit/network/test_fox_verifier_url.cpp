#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimeZone>

#ifndef QT_NO_SSL
#include <QSslError>
#endif

#include "Network/FoxVerifier.hpp"

namespace
{
  class MockNetworkReply final : public QNetworkReply
  {
    Q_OBJECT

  public:
    MockNetworkReply (QNetworkRequest const& req, QNetworkAccessManager::Operation op, QObject * parent = nullptr)
      : QNetworkReply {parent}
    {
      setRequest (req);
      setUrl (req.url ());
      setOperation (op);
      open (QIODevice::ReadOnly | QIODevice::Unbuffered);
    }

    int ignore_ssl_calls {0};
    bool aborted {false};

    void abort () override { aborted = true; }

    qint64 bytesAvailable () const override
    {
      return payload_.size () - offset_ + QIODevice::bytesAvailable ();
    }

#ifndef QT_NO_SSL
    void ignoreSslErrors () override { ++ignore_ssl_calls; }

    void triggerSslErrors (QList<QSslError> const& errors)
    {
      Q_EMIT sslErrors (errors);
    }
#endif

    void finishWith (int status, QNetworkReply::NetworkError err, QString const& errString,
                     QByteArray body)
    {
      setAttribute (QNetworkRequest::HttpStatusCodeAttribute, status);
      payload_ = std::move (body);
      offset_ = 0;
      if (err != QNetworkReply::NoError)
        {
          setError (err, errString);
        }
      Q_EMIT finished ();
    }

  protected:
    qint64 readData (char * data, qint64 maxSize) override
    {
      auto const remaining = payload_.size () - offset_;
      if (remaining <= 0) return 0;
      auto const count = qMin (maxSize, remaining);
      memcpy (data, payload_.constData () + offset_, static_cast<size_t> (count));
      offset_ += count;
      return count;
    }

#ifndef QT_NO_SSL
    void ignoreSslErrorsImplementation (QList<QSslError> const&) override
    {
      ++ignore_ssl_calls;
    }
#endif

  private:
    QByteArray payload_;
    qint64 offset_ {0};
  };

  class MockNetworkAccessManager final : public QNetworkAccessManager
  {
    Q_OBJECT

  public:
    explicit MockNetworkAccessManager (QObject * parent = nullptr)
      : QNetworkAccessManager {parent}
    {
    }

    MockNetworkReply * last_reply {nullptr};

  protected:
    QNetworkReply * createRequest (Operation op, QNetworkRequest const& req,
                                   QIODevice * /*outgoingData*/) override
    {
      last_reply = new MockNetworkReply {req, op, this};
      return last_reply;
    }
  };
}

class TestFoxVerifierUrl final
  : public QObject
{
  Q_OBJECT

private slots:
  void acceptsUsableHttpUrls_data ()
  {
    QTest::addColumn<QString> ("input");
    QTest::addColumn<QString> ("expected");

    QTest::newRow ("https") << "https://example.com/x" << "https://example.com/x";
    QTest::newRow ("http-ip") << "http://192.168.1.5:8080/verify" << "http://192.168.1.5:8080/verify";
    QTest::newRow ("bare-ip") << "192.168.1.5:8080" << "http://192.168.1.5:8080";
    QTest::newRow ("bare-host") << "example.com/verify" << "http://example.com/verify";
    QTest::newRow ("localhost") << "localhost:8080" << "http://localhost:8080";
    QTest::newRow ("ipv6") << "[::1]:8080" << "http://[::1]:8080";
    QTest::newRow ("ipv6-path") << "[::1]:8080/verify?y=1#z" << "http://[::1]:8080/verify";
    QTest::newRow ("ipv6-https") << "https://[::1]:8080/verify" << "https://[::1]:8080/verify";
    QTest::newRow ("strip-query") << "https://example.com/x?y=1#z" << "https://example.com/x";
  }

  void acceptsUsableHttpUrls ()
  {
    QFETCH (QString, input);
    QFETCH (QString, expected);
    QCOMPARE (FoxVerifier::normalize_url (input), expected);
  }

  void rejectsUnusableUrls_data ()
  {
    QTest::addColumn<QString> ("input");

    QTest::newRow ("file") << "file:///etc/passwd";
    QTest::newRow ("javascript") << "javascript:alert(1)";
    QTest::newRow ("ftp") << "ftp://example.com/x";
    QTest::newRow ("not-a-url") << "not a url";
    QTest::newRow ("empty-host") << "http:///path";
    QTest::newRow ("invalid-ipv6") << "[::gg]:8080";
    QTest::newRow ("invalid-ipv6-port") << "[::1]:65536";
  }

  void rejectsUnusableUrls ()
  {
    QFETCH (QString, input);
    QVERIFY (FoxVerifier::normalize_url (input).isEmpty ());
  }

  void emptyUsesDefault ()
  {
    QCOMPARE (FoxVerifier::normalize_url (QString {}), FoxVerifier::default_url ());
  }

  void httpErrorDoesNotFallThroughToVerifyComplete ()
  {
    MockNetworkAccessManager nam;
    QDateTime const ts {QDate {2026, 12, 9}, QTime {22, 0, 0}, QTimeZone::utc ()};
    FoxVerifier verifier {"test-agent", &nam, "https://example.com", "K8R", ts, "123456", 750};
    QVERIFY (nam.last_reply != nullptr);

    QSignalSpy completed {&verifier, &FoxVerifier::verifyComplete};
    QSignalSpy errored {&verifier, &FoxVerifier::verifyError};
    bool finished_during_error = false;
    connect (&verifier, &FoxVerifier::verifyError, this, [&] {
      finished_during_error = verifier.finished ();
    });

    // Even if HTTP 200 and a VERIFIED body were buffered before a transport/TLS error,
    // httpFinished() must emit only verifyError and never verifyComplete.
    nam.last_reply->finishWith (200, QNetworkReply::RemoteHostClosedError,
                                "connection reset",
                                "2026-12-09T22:00:00Z K8R 123456 VERIFIED");

    QCOMPARE (errored.size (), 1);
    QCOMPARE (completed.size (), 0);
    QVERIFY (finished_during_error);
    QVERIFY (verifier.finished ());
    QVERIFY (verifier.return_value.isEmpty ());
  }

  void http200SuccessEmitsVerifyComplete ()
  {
    MockNetworkAccessManager nam;
    QDateTime const ts {QDate {2026, 12, 9}, QTime {22, 0, 0}, QTimeZone::utc ()};
    FoxVerifier verifier {"test-agent", &nam, "https://example.com", "K8R", ts, "123456", 750};
    QVERIFY (nam.last_reply != nullptr);

    QSignalSpy completed {&verifier, &FoxVerifier::verifyComplete};
    QSignalSpy errored {&verifier, &FoxVerifier::verifyError};

    nam.last_reply->finishWith (200, QNetworkReply::NoError, QString {},
                                "2026-12-09T22:00:00Z K8R 123456 VERIFIED");

    QCOMPARE (completed.size (), 1);
    QCOMPARE (errored.size (), 0);
    QVERIFY (verifier.finished ());
    QCOMPARE (completed.first ().at (0).toInt (), 200);
    QCOMPARE (completed.first ().at (5).toString (),
              QStringLiteral ("2026-12-09T22:00:00Z K8R 123456 VERIFIED"));
  }

#ifndef QT_NO_SSL
  void sslErrorsAreNotBlanketIgnored ()
  {
    MockNetworkAccessManager nam;
    QDateTime const ts {QDate {2026, 12, 9}, QTime {22, 0, 0}, QTimeZone::utc ()};
    FoxVerifier verifier {"test-agent", &nam, "https://example.com", "K8R", ts, "123456", 750};
    QVERIFY (nam.last_reply != nullptr);

    nam.last_reply->triggerSslErrors ({
      QSslError {QSslError::SelfSignedCertificate},
      QSslError {QSslError::HostNameMismatch}
    });
    QCOMPARE (nam.last_reply->ignore_ssl_calls, 0);
  }
#endif

  void nullManagerCompletesRequestWithoutPrematureDeletion ()
  {
    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));
    QByteArray const body = "2026-12-09T22:00:00Z K8R 123456 VERIFIED";
    connect (&server, &QTcpServer::newConnection, this, [&] {
      while (auto * socket = server.nextPendingConnection ())
        {
          connect (socket, &QTcpSocket::readyRead, socket, [socket, body] {
            socket->readAll ();
            QByteArray const response =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/plain\r\n"
              "Content-Length: " + QByteArray::number (body.size ()) + "\r\n"
              "Connection: close\r\n\r\n" + body;
            socket->write (response);
            socket->disconnectFromHost ();
          });
          connect (socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });

    QDateTime const ts {QDate {2026, 12, 9}, QTime {22, 0, 0}, QTimeZone::utc ()};
    FoxVerifier verifier {"test-agent", nullptr,
                          QStringLiteral ("http://127.0.0.1:%1").arg (server.serverPort ()),
                          "K8R", ts, "123456", 750};
    QSignalSpy completed {&verifier, &FoxVerifier::verifyComplete};
    QSignalSpy errored {&verifier, &FoxVerifier::verifyError};

    QTRY_COMPARE_WITH_TIMEOUT (completed.size (), 1, 5000);
    QCOMPARE (errored.size (), 0);
    QVERIFY (verifier.finished ());
    QCOMPARE (completed.first ().at (5).toString (), QString::fromUtf8 (body));
  }
};

QTEST_GUILESS_MAIN (TestFoxVerifierUrl)

#include "test_fox_verifier_url.moc"
