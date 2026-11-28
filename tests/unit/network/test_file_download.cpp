#include <QtTest>
#include <QFile>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "Network/FileDownload.hpp"

class DownloadNetwork final : public QNetworkAccessManager
{
  Q_OBJECT

Q_SIGNALS:
  void bodyFinished ();

protected:
  QNetworkReply * createRequest (Operation op, QNetworkRequest const& request, QIODevice * body) override
  {
    auto * reply = QNetworkAccessManager::createRequest (op, request, body);
    if (op == GetOperation)
      connect (reply, &QNetworkReply::finished, this, &DownloadNetwork::bodyFinished);
    return reply;
  }
};

class TestFileDownload final : public QObject
{
  Q_OBJECT

private slots:
  void completionRequiresSavedFile_data ()
  {
    QTest::addColumn<bool> ("failOpen");
    QTest::newRow ("open failure") << true;
    QTest::newRow ("commit failure") << false;
  }

  void completionRequiresSavedFile ()
  {
    QFETCH (bool, failOpen);
    QTemporaryDir dir;
    QVERIFY (dir.isValid ());

    QTcpServer server;
    QVERIFY (server.listen (QHostAddress::LocalHost, 0));
    connect (&server, &QTcpServer::newConnection, &server, [&server] {
      while (auto * socket = server.nextPendingConnection ())
        {
          connect (socket, &QTcpSocket::readyRead, socket, [socket, request = QByteArray {}] () mutable {
            request += socket->readAll ();
            if (!request.contains ("\r\n\r\n")) return;
            disconnect (socket, &QTcpSocket::readyRead, socket, nullptr);
            bool const head = request.startsWith ("HEAD ");
            QByteArray response {"HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: close\r\n\r\n"};
            if (!head) response += "new";
            socket->write (response);
            socket->disconnectFromHost ();
          });
        }
    });

    auto const dest = dir.filePath ("destination");
    QFile previous {dest};
    QVERIFY (previous.open (QIODevice::WriteOnly));
    QCOMPARE (previous.write ("old"), qint64 {3});
    previous.close ();

    DownloadNetwork manager;
    FileDownload download;
    QSignalSpy completed {&download, &FileDownload::complete};
    QSignalSpy error {&download, &FileDownload::error};
    QSignalSpy downloadError {&download, &FileDownload::download_error};
    QSignalSpy finished {&download, &FileDownload::load_finished};
    auto const url = QString {"http://127.0.0.1:%1/source"}.arg (server.serverPort ());
    auto const target = failOpen ? dest + "/child" : dest;
    download.configure (&manager, url, target, "test");
    if (!failOpen)
      connect (&manager, &DownloadNetwork::bodyFinished, this, [&] {
        // An existing directory cannot be replaced by the pending QSaveFile commit.
        QVERIFY (QFile::rename (dest, dir.filePath ("original")));
        QVERIFY (QDir {}.mkdir (dest));
      });
    download.start_download ();
    QTRY_VERIFY (finished.size () || completed.size ());
    QCOMPARE (completed.size (), 0);
    QCOMPARE (finished.size (), 1);
    QCOMPARE (error.size (), 1);
    QCOMPARE (downloadError.size (), 1);
    QVERIFY (error.first ().first ().toString ().contains (target));
    if (!failOpen)
      {
        disconnect (&manager, &DownloadNetwork::bodyFinished, this, nullptr);
        QVERIFY (QDir {}.rmdir (dest));
        QVERIFY (QFile::rename (dir.filePath ("original"), dest));
      }
    QVERIFY (previous.open (QIODevice::ReadOnly));
    QCOMPARE (previous.readAll (), QByteArray {"old"});
    previous.close ();

    download.configure (&manager, url, dest, "test");
    download.start_download ();
    QTRY_COMPARE (completed.size (), 1);
    QCOMPARE (error.size (), 1);
    QVERIFY (previous.open (QIODevice::ReadOnly));
    QCOMPARE (previous.readAll (), QByteArray {"new"});
  }

  void rejectsUnsupportedSchemes_data ()
  {
    QTest::addColumn<QString> ("url");

    QTest::newRow ("file") << "file:///etc/passwd";
    QTest::newRow ("ftp") << "ftp://example.com/cty.dat";
  }

  void rejectsUnsupportedSchemes ()
  {
    QFETCH (QString, url);

    QNetworkAccessManager manager;
    QTemporaryDir directory;
    QVERIFY (directory.isValid ());

    auto const destination = directory.filePath ("cty.dat");
    FileDownload download;
    download.configure (&manager, url, destination, "WSJT-X test");

    QSignalSpy errors (&download, &FileDownload::download_error);
    QSignalSpy finished (&download, &FileDownload::load_finished);

    download.start_download ();

    QCOMPARE (errors.count (), 1);
    QCOMPARE (finished.count (), 1);
    QVERIFY (!QFile::exists (destination));
  }
};

QTEST_GUILESS_MAIN (TestFileDownload)

#include "test_file_download.moc"
