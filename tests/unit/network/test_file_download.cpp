#include <QtTest>
#include <QFile>
#include <QNetworkAccessManager>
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

private Q_SLOTS:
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
    QFile source {dir.filePath ("source")};
    QVERIFY (source.open (QIODevice::WriteOnly));
    QCOMPARE (source.write ("new"), qint64 {3});
    source.close ();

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
    auto const url = QUrl::fromLocalFile (source.fileName ()).toString ();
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
};

QTEST_GUILESS_MAIN (TestFileDownload)
#include "test_file_download.moc"
