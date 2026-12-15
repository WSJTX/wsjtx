#include <QtTest>
#include <QTemporaryDir>

#include "Audio/WavFile.hpp"
#include "WSPR/WsprRecording.hpp"

extern "C" void wspr_downsample_silence_ (int *);

class TestWsprRecording : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase ()
  {
    int frames = 120 * 12000;
    wspr_downsample_silence_ (&frames);
  }

  void failedWaveWritePreservesExistingFile ()
  {
    QTemporaryDir root;
    QVERIFY (root.isValid ());
    WsprRecording recording {QDir {}, QDir {root.path ()}, "261105_1846", false, true};
    QFile existing {recording.baseName () + ".wav"};
    QVERIFY (existing.open (QIODevice::WriteOnly));
    existing.close ();
    QVERIFY (recording.saveC2 (14.0956));
    QVERIFY (QFile::exists (recording.baseName () + ".c2"));
    recording.finish (WsprRecording::Result::WriteFailed);
    QVERIFY (existing.exists ());
    QVERIFY (!QFile::exists (recording.baseName () + ".c2"));
  }

  void liveFiles_data ()
  {
    QTest::addColumn<bool> ("saveAll");
    QTest::addColumn<bool> ("saveDecoded");
    QTest::addColumn<bool> ("decoded");
    QTest::addColumn<bool> ("scratch");
    QTest::addColumn<bool> ("keep");

    QTest::newRow ("none")          << false << false << true  << true  << false;
    QTest::newRow ("all-no-spots")  << true  << false << false << false << true;
    QTest::newRow ("decoded")       << false << true  << true  << false << true;
    QTest::newRow ("undecoded")     << false << true  << false << false << false;
  }

  void liveFiles ()
  {
    QFETCH (bool, saveAll);
    QFETCH (bool, saveDecoded);
    QFETCH (bool, decoded);
    QFETCH (bool, scratch);
    QFETCH (bool, keep);

    QTemporaryDir root;
    QVERIFY (root.isValid ());
    QDir const temp {root.filePath ("temporary")};
    QDir const save {root.filePath ("missing/save")};
    QVERIFY (temp.mkpath ("."));
    WsprRecording recording {temp, save, "261105_1846", saveAll, saveDecoded};
    auto const name = (scratch ? temp : save).absoluteFilePath ("261105_1846");
    QCOMPARE (recording.baseName (), name);
    QVERIFY (recording.saveC2 (14.0956));
    short const samples[] {1, -2, 3};
    QCOMPARE (Radio::WavFile::save (recording.baseName (), samples, 3, "K1ABC", "FN42",
                                    "WSPR", 0, 14095600, {}, {}, {}), QString {});
    auto const wav = name + ".wav";
    auto const c2 = name + ".c2";
    QCOMPARE (Radio::WavFile::load (wav, 3).frames, 3);
    QCOMPARE (save.exists (), !scratch);
    QCOMPARE (QFile::exists (c2), !scratch);
    if (!scratch) {
      QFile file {c2};
      QVERIFY (file.open (QIODevice::ReadOnly));
      QCOMPARE (file.read (14), QByteArray {"261105_1846.c2"});
    }

    recording.finish (decoded ? WsprRecording::Result::Decoded : WsprRecording::Result::NoDecodes);
    QCOMPARE (QFile::exists (wav), keep);
    QCOMPARE (QFile::exists (c2), keep);
    QVERIFY (temp.entryList (QDir::Files).isEmpty ());
    QCOMPARE (save.exists (), !scratch);
  }
};

QTEST_GUILESS_MAIN (TestWsprRecording)
#include "test_wspr_recording.moc"
