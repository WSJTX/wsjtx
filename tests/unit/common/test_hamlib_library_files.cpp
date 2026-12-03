#include <memory>

#include <QtTest>
#include <QSet>
#include <QTemporaryDir>

#include "HamlibLibraryFiles.hpp"

namespace
{
  using Outcome = HamlibLibraryFiles::Outcome;

  QByteArray const loaded {"loaded"};
  QByteArray const older {"older"};
  QByteArray const download {"download"};

  // Real file operations, except each "operation:source-file-name" listed fails.
  HamlibLibraryFiles::Operations failing (QSet<QString> const& failures)
  {
    auto const real = HamlibLibraryFiles::file_operations ();
    auto fails = [failures] (char const * operation, QString const& source) {
      return failures.contains (QString {"%1:%2"}.arg (operation, QFileInfo {source}.fileName ()));
    };
    return {
      [=] (QString const& from, QString const& to) { return !fails ("rename", from) && real.rename (from, to); },
      [=] (QString const& from, QString const& to) { return !fails ("copy", from) && real.copy (from, to); },
      [=] (QString const& path) { return !fails ("remove", path) && real.remove (path); },
      [=] (QString const& from, QString const& to) { return !fails ("replace", from) && real.replace (from, to); },
    };
  }
}

class TestHamlibLibraryFiles final
  : public QObject
{
  Q_OBJECT

  std::unique_ptr<QTemporaryDir> directory_;

  QString path (char const * name) const { return directory_->filePath (name); }
  bool exists (char const * name) const { return QFileInfo::exists (path (name)); }

  void write (char const * name, QByteArray const& contents)
  {
    QFile file {path (name)};
    QVERIFY (file.open (QIODevice::WriteOnly));
    QCOMPARE (file.write (contents), contents.size ());
  }

  QByteArray read (char const * name) const
  {
    QFile file {path (name)};
    return file.open (QIODevice::ReadOnly) ? file.readAll () : QByteArray {};
  }

  HamlibLibraryFiles files (HamlibLibraryFiles::Operations operations = HamlibLibraryFiles::file_operations ()) const
  {
    return HamlibLibraryFiles {QDir {directory_->path ()}, std::move (operations)};
  }

  void writeUpdate ()
  {
    write ("libhamlib-4.dll", loaded);
    write ("libhamlib-4_old.dll", older);
    write ("libhamlib-4_new.dll", download);
  }

private Q_SLOTS:
  void init ()
  {
    directory_.reset (new QTemporaryDir);
    QVERIFY (directory_->isValid ());
  }

  void installKeepsReplacedLibraryAsBackup ()
  {
    writeUpdate ();
    auto const result = files ().install_staged ();
    QCOMPARE (result.outcome, Outcome::Changed);
    QCOMPARE (read ("libhamlib-4.dll"), download);
    QCOMPARE (read ("libhamlib-4_old.dll"), loaded);
    QVERIFY (!exists ("libhamlib-4_new.dll"));
  }

  void installWithoutDownloadChangesNothing ()
  {
    write ("libhamlib-4.dll", loaded);
    write ("libhamlib-4_old.dll", older);
    QCOMPARE (files ().install_staged ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
  }

  void identicalDownloadPreservesDistinctBackup ()
  {
    writeUpdate ();
    write ("libhamlib-4_new.dll", loaded);
    QCOMPARE (files ().install_staged ().outcome, Outcome::AlreadyMatches);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
    QVERIFY (!exists ("libhamlib-4_new.dll"));
  }

  void installingAndRevertingRequireTheSameLock ()
  {
    writeUpdate ();
    {
      auto const active_download = files ();
      QVERIFY (active_download.acquire ().isEmpty ());
      QCOMPARE (files ().install_staged ().outcome, Outcome::Failed);
      QCOMPARE (files ().restore_backup ().outcome, Outcome::Failed);
      QCOMPARE (read ("libhamlib-4.dll"), loaded);
      QCOMPARE (read ("libhamlib-4_old.dll"), older);
      QCOMPARE (read ("libhamlib-4_new.dll"), download);
    }
    QCOMPARE (files ().install_staged ().outcome, Outcome::Changed);
    QCOMPARE (files ().restore_backup ().outcome, Outcome::Changed);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
  }

#ifdef Q_OS_WIN
  void replacesBackupBeyondMaxPath ()
  {
    QString const child (237 - directory_->path ().size (), QLatin1Char ('p'));
    QVERIFY (!child.isEmpty ());
    QVERIFY (QDir {directory_->path ()}.mkdir (child));
    HamlibLibraryFiles const files {QDir {directory_->filePath (child)}};
    auto writeFile = [] (QString const& path, QByteArray const& contents) {
      QFile file {path};
      return file.open (QIODevice::WriteOnly) && file.write (contents) == contents.size ();
    };
    QVERIFY (writeFile (files.live_path (), loaded));
    QVERIFY (writeFile (files.backup_path (), older));
    QVERIFY (writeFile (files.staged_path (), download));
    QCOMPARE (files.install_staged ().outcome, Outcome::Changed);
    QFile backup {files.backup_path ()};
    QVERIFY (backup.open (QIODevice::ReadOnly));
    QCOMPARE (backup.readAll (), loaded);
  }
#endif

  void installKeepsEverythingWhenBackupCannotBeReplaced ()
  {
    writeUpdate ();
    QCOMPARE (files (failing ({"replace:libhamlib-4_updating.dll"})).install_staged ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
    QCOMPARE (read ("libhamlib-4_new.dll"), download);
  }

  void installKeepsLibraryWhenItCannotBeMovedAside ()
  {
    writeUpdate ();
    QCOMPARE (files (failing ({"rename:libhamlib-4.dll"})).install_staged ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_new.dll"), download);
  }

  void installPutsLibraryBackWhenDownloadCannotBeMoved ()
  {
    writeUpdate ();
    auto const result = files (failing ({"rename:libhamlib-4_new.dll"})).install_staged ();
    QCOMPARE (result.outcome, Outcome::Failed);
    QVERIFY (result.detail.contains ("kept"));
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_new.dll"), download);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
  }

  void installNamesManualRecoveryWhenLibraryCannotBePutBack ()
  {
    writeUpdate ();
    auto const result = files (failing ({"rename:libhamlib-4_new.dll", "rename:libhamlib-4_updating.dll"})).install_staged ();
    QCOMPARE (result.outcome, Outcome::Failed);
    QVERIFY (!exists ("libhamlib-4.dll"));
    QVERIFY (result.detail.contains (QDir::toNativeSeparators (path ("libhamlib-4_updating.dll"))));
    QVERIFY (result.detail.contains (QDir::toNativeSeparators (path ("libhamlib-4.dll"))));
    QCOMPARE (files ().install_staged ().outcome, Outcome::Failed);
    QCOMPARE (files ().restore_backup ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4_updating.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
  }

  void installKeepsBothLibrariesWhenBackupCommitAndRollbackFail ()
  {
    writeUpdate ();
    auto ops = failing ({"replace:libhamlib-4_updating.dll"});
    auto const rename = ops.rename;
    ops.rename = [=] (QString const& from, QString const& to) {
      return to != path ("libhamlib-4_new.dll") && rename (from, to);
    };
    auto const result = files (ops).install_staged ();
    QCOMPARE (result.outcome, Outcome::Failed);
    QVERIFY (result.detail.contains (QDir::toNativeSeparators (path ("libhamlib-4_updating.dll"))));
    write ("libhamlib-4_new.dll", "retry");
    QCOMPARE (files ().install_staged ().outcome, Outcome::Failed);
    QCOMPARE (files ().restore_backup ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4.dll"), download);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
    QCOMPARE (read ("libhamlib-4_updating.dll"), loaded);
  }

  void restoreKeepsBackupForLaterReverts ()
  {
    write ("libhamlib-4.dll", download);
    write ("libhamlib-4_old.dll", loaded);
    write ("libhamlib-4_new.dll", older);
    QCOMPARE (files ().restore_backup ().outcome, Outcome::Changed);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_old.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_new.dll"), older);
    QCOMPARE (read ("libhamlib-4_reverting.dll"), download);
    QCOMPARE (files (failing ({"remove:libhamlib-4_reverting.dll", "rename:libhamlib-4.dll"})).restore_backup ().outcome, Outcome::AlreadyMatches);
    QCOMPARE (read ("libhamlib-4.dll"), loaded);
  }

  void restoreWithoutBackupChangesNothing ()
  {
    write ("libhamlib-4.dll", download);
    QCOMPARE (files ().restore_backup ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4.dll"), download);
  }

  void restorePutsLibraryBackWhenBackupCannotBeCopied ()
  {
    write ("libhamlib-4.dll", download);
    write ("libhamlib-4_old.dll", loaded);
    auto const result = files (failing ({"copy:libhamlib-4_old.dll"})).restore_backup ();
    QCOMPARE (result.outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4.dll"), download);
    QCOMPARE (read ("libhamlib-4_old.dll"), loaded);
  }

  void restoreFailureKeepsRecoveryFileAcrossDownloadAndRetry ()
  {
    writeUpdate ();
    auto const result = files (failing ({"copy:libhamlib-4_old.dll", "rename:libhamlib-4_reverting.dll"}))
      .restore_backup ();
    QCOMPARE (result.outcome, Outcome::Failed);
    QVERIFY (result.detail.contains (QDir::toNativeSeparators (path ("libhamlib-4_reverting.dll"))));
    write ("libhamlib-4_new.dll", "retry");
    QCOMPARE (files ().install_staged ().outcome, Outcome::Failed);
    QCOMPARE (files ().restore_backup ().outcome, Outcome::Failed);
    QCOMPARE (read ("libhamlib-4_reverting.dll"), loaded);
    QCOMPARE (read ("libhamlib-4_old.dll"), older);
    QVERIFY (!exists ("libhamlib-4.dll"));
  }

  void backupIsCreatedOnlyOnce ()
  {
    write ("libhamlib-4.dll", loaded);
    QCOMPARE (files ().ensure_backup (), HamlibLibraryFiles::Backup::Created);
    write ("libhamlib-4.dll", download);
    QCOMPARE (files ().ensure_backup (), HamlibLibraryFiles::Backup::Present);
    QCOMPARE (read ("libhamlib-4_old.dll"), loaded);
  }

  void backupFailureIsReported ()
  {
    write ("libhamlib-4.dll", loaded);
    QCOMPARE (files (failing ({"copy:libhamlib-4.dll"})).ensure_backup (), HamlibLibraryFiles::Backup::Failed);
    QVERIFY (!exists ("libhamlib-4_old.dll"));
  }
};

QTEST_GUILESS_MAIN (TestHamlibLibraryFiles)

#include "test_hamlib_library_files.moc"
