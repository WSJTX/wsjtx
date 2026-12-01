#include <QTest>

#include "Network/FoxVerifier.hpp"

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
};

QTEST_GUILESS_MAIN (TestFoxVerifierUrl)

#include "test_fox_verifier_url.moc"
