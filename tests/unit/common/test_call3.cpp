#include <QtTest>

#include "Call3.hpp"

namespace
{
  void writeFile (QString const& path, QByteArray const& data)
  {
    QFile file {path};
    QVERIFY (file.open (QIODevice::WriteOnly));
    QCOMPARE (file.write (data), qint64 (data.size ()));
    QVERIFY (file.flush ());
  }

  QByteArray readFile (QString const& path)
  {
    QFile file {path};
    return file.open (QIODevice::ReadOnly) ? file.readAll () : QByteArray {"<unreadable>"};
  }

  bool unexpectedReplacement (QString const&)
  {
    QTest::qFail ("Unexpected replacement prompt", __FILE__, __LINE__);
    return false;
  }
}

class TestCall3 : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void insert_data ()
  {
    QTest::addColumn<QByteArray> ("before");
    QTest::addColumn<QByteArray> ("after");
    QByteArray const first {"A1A,AA00,,,\n"};
    QByteArray const last {"W1AW,FN31,,,\n"};
    QByteArray const entry {"K1ABC,FN42AB,,,\n"};
    QByteArray const marker {"ZZZZZZ\n"};
    QByteArray const header {"// Version: 1\n\n"};
#ifdef Q_OS_WIN
    QByteArray const initial {"K1ABC,FN42AB,,,\r\nZZZZZZ\r\n"};
#else
    auto const initial = entry + marker;
#endif
    QTest::newRow ("missing") << QByteArray {} << initial;
    QTest::newRow ("empty") << QByteArray {""} << initial;
    QTest::newRow ("start") << header + last << header + entry + last;
    QTest::newRow ("middle") << first + last + marker << first + entry + last + marker;
    QTest::newRow ("end") << first << first + entry;
    QTest::newRow ("before marker") << first + marker << first + entry + marker;
    QTest::newRow ("comments only") << header << header + entry;
    QTest::newRow ("unsorted") << last + first + marker << entry + last + first + marker;
    QTest::newRow ("unterminated") << header + first.trimmed () << header + first + entry;
    QTest::newRow ("CRLF") << QByteArray {"// header\r\nA1A,AA00,,,\r\nZZZZZZ"}
      << QByteArray {"// header\r\nA1A,AA00,,,\r\nK1ABC,FN42AB,,,\r\nZZZZZZ"};
  }

  void insert ()
  {
    QFETCH (QByteArray, before);
    QFETCH (QByteArray, after);
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const path = dir.filePath ("CALL3.TXT");
    auto const backup = dir.filePath ("CALL3.OLD");
    if (!before.isNull ()) writeFile (path, before);
    writeFile (backup, "previous backup");
    auto const error = Call3::update (dir, "k1abc", "fn42ab", unexpectedReplacement);
    QVERIFY2 (error.isEmpty (), qPrintable (error));
    QCOMPARE (readFile (path), after);
    QCOMPARE (readFile (backup), before.isNull () ? QByteArray {"previous backup"} : before);
    QCOMPARE (Call3::lookup (dir, "K1ABC"), QString {"FN42AB"});
  }

  void replace ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const path = dir.filePath ("CALL3.TXT");
    auto const backup = dir.filePath ("CALL3.OLD");
    QByteArray const before {"Z1Z,AA00,,,\n// notes\nk1abc,fn42,EME,,\nA1A,AA00,,,\nK1ABC,DM12"};
    writeFile (path, before);
    QCOMPARE (Call3::lookup (dir, "K1ABC"), QString {"FN42"});
    QStringList prompts;
    auto replace = [&] (bool accept) {
      return Call3::update (dir, "K1ABC", "FN43", [&] (QString const& entry) {
        prompts.append (entry);
        return accept;
      });
    };
    QVERIFY (replace (false).isEmpty ());
    QCOMPARE (prompts, QStringList {"k1abc,fn42,EME,,"});
    QCOMPARE (readFile (path), before);
    QVERIFY (!QFile::exists (backup));
    prompts.clear ();
    QVERIFY (replace (true).isEmpty ());
    QCOMPARE (prompts, QStringList {"k1abc,fn42,EME,,"});
    QCOMPARE (readFile (path), QByteArray {"Z1Z,AA00,,,\n// notes\nk1abc,FN43,EME,,\nA1A,AA00,,,\nK1ABC,FN43"});
    QCOMPARE (readFile (backup), before);
    QCOMPARE (Call3::lookup (dir, "k1abc"), QString {"FN43"});
  }

  void lookup ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    writeFile (dir.filePath ("CALL3.TXT"), QByteArray {"\xef\xbb\xbfK1ABC/P,fn42ab12,,,\r\n"}
               + "//" + QByteArray (129, 'X') + "K1ABC,DM12,,,\nK1ABC,,,\nK1ABC,fn31");
    QCOMPARE (Call3::lookup (dir, "k1abc/p"), QString {"FN42AB"});
    QCOMPARE (Call3::lookup (dir, "K1ABC"), QString {"FN31"});
    QVERIFY (Call3::lookup (dir, "K1AB").isEmpty ());
  }

  void invalidInput ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    QVERIFY (!Call3::update (dir, "", "FN42", unexpectedReplacement).isEmpty ());
    QVERIFY (!Call3::update (dir, "K1ABC", "FN4", unexpectedReplacement).isEmpty ());
    QVERIFY (!QFile::exists (dir.filePath ("CALL3.TXT")));

    auto const path = dir.filePath ("CALL3.TXT");
    auto const backup = dir.filePath ("CALL3.OLD");
    QByteArray const before {"K1ABC,FN42,,,\nZZZZZZ\n"};
    writeFile (path, before);
    writeFile (backup, "older");
    for (auto const call : {"//TEST", "zzzz", "ZZZZ1", "ZZZZZZ/P"})
      {
        QVERIFY (!Call3::update (dir, call, "FN42", unexpectedReplacement).isEmpty ());
        QCOMPARE (readFile (path), before);
        QCOMPARE (readFile (backup), QByteArray {"older"});
      }
  }

  void failedBackup ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const path = dir.filePath ("CALL3.TXT");
    writeFile (path, "A1A,AA00,,,\n");
    QVERIFY (dir.mkdir ("CALL3.OLD"));
    auto const error = Call3::update (dir, "K1ABC", "FN42", unexpectedReplacement);
    QVERIFY2 (error.contains ("CALL3.OLD"), qPrintable (error));
    QCOMPARE (readFile (path), QByteArray {"A1A,AA00,,,\n"});
  }

  void failedOpen ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    QVERIFY (dir.mkdir ("CALL3.TXT"));
    QVERIFY (!Call3::update (dir, "K1ABC", "FN42", unexpectedReplacement).isEmpty ());
    QVERIFY (!QFile::exists (dir.filePath ("CALL3.OLD")));
  }

  void failedWrite ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const path = dir.filePath ("CALL3.TXT");
    writeFile (path, "W1AW,FN31,,,\n");
    writeFile (dir.filePath ("CALL3.OLD"), "older");
    auto const permissions = QFile::permissions (path);
    QVERIFY (QFile::setPermissions (path, QFile::ReadOwner));
    auto const writable = QFileInfo {path}.isWritable ();
    auto const error = Call3::update (dir, "K1ABC", "FN42", unexpectedReplacement);
    QVERIFY (QFile::setPermissions (path, permissions));
    if (writable) QSKIP ("The test user can write read-only files.");
    QVERIFY2 (error.contains ("CALL3.TXT"), qPrintable (error));
    QCOMPARE (readFile (path), QByteArray {"W1AW,FN31,,,\n"});
    QCOMPARE (readFile (dir.filePath ("CALL3.OLD")), QByteArray {"older"});
  }

  void changedDuringPrompt ()
  {
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const path = dir.filePath ("CALL3.TXT");
    writeFile (path, "K1ABC,FN42,,,\n");
    auto const error = Call3::update (dir, "K1ABC", "FN31", [&] (QString const&) {
      writeFile (path, "K1ABC,DM12,,,\n");
      return true;
    });
    QVERIFY (!error.isEmpty ());
    QCOMPARE (readFile (path), QByteArray {"K1ABC,DM12,,,\n"});
    QVERIFY (!QFile::exists (dir.filePath ("CALL3.OLD")));
  }

  void preserveSymlink ()
  {
#ifdef Q_OS_WIN
    QSKIP ("QFile::link creates a shortcut on Windows.");
#else
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const target = dir.filePath ("shared.txt");
    auto const path = dir.filePath ("CALL3.TXT");
    writeFile (target, "W1AW,FN31,,,\n");
    QVERIFY (QFile::link (target, path));
    QVERIFY (Call3::update (dir, "K1ABC", "FN42", unexpectedReplacement).isEmpty ());
    QVERIFY (QFileInfo {path}.isSymLink ());
    QCOMPARE (readFile (target), QByteArray {"K1ABC,FN42,,,\nW1AW,FN31,,,\n"});
    QCOMPARE (readFile (dir.filePath ("CALL3.OLD")), QByteArray {"W1AW,FN31,,,\n"});
#endif
  }

  void backupSymlink ()
  {
#ifdef Q_OS_WIN
    QSKIP ("QFile::link creates a shortcut on Windows.");
#else
    QTemporaryDir temp;
    QVERIFY (temp.isValid ());
    QDir const dir {temp.path ()};
    auto const target = dir.filePath ("unrelated.txt");
    auto const path = dir.filePath ("CALL3.TXT");
    writeFile (target, "untouched");
    writeFile (path, "A1A,AA00,,,\n");
    QVERIFY (QFile::link (target, dir.filePath ("CALL3.OLD")));
    QVERIFY (!Call3::update (dir, "K1ABC", "FN42", unexpectedReplacement).isEmpty ());
    QCOMPARE (readFile (target), QByteArray {"untouched"});
    QCOMPARE (readFile (path), QByteArray {"A1A,AA00,,,\n"});
#endif
  }
};

QTEST_GUILESS_MAIN (TestCall3)
#include "test_call3.moc"
