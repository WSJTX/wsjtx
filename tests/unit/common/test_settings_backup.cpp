#include <QtTest>

#include <QDateTime>
#include <QDir>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>

#include "SettingsBackup.hpp"

using SettingsBackup::Result;

namespace
{
  QDateTime day (int d, int hour = 9)
  {
    // December 2026, local time
    return QDateTime {QDate {2026, 12, d}, QTime {hour, 30, 15}};
  }

  QByteArray good_ini (QString const& call = "K1ABC", int extra_keys = 0)
  {
    QByteArray b {"[Common]\nMode=FT8\n\n[Configuration]\nMyCall=" + call.toUtf8 () + "\nMyGrid=FN42\n"};
    for (int i {0}; i < extra_keys; ++i) b += "Extra" + QByteArray::number (i) + "=some value\n";
    return b;
  }

  void write (QString const& path, QByteArray const& bytes)
  {
    QFile f {path};
    QVERIFY2 (f.open (QIODevice::WriteOnly | QIODevice::Truncate), qPrintable (path));
    f.write (bytes);
  }

  QByteArray read (QString const& path)
  {
    QFile f {path};
    return f.open (QIODevice::ReadOnly) ? f.readAll () : QByteArray {"<unreadable>"};
  }

  // can this process replace the file (a read-only file can be replaced by
  // rename on Unix, not on Windows)?  The same bytes are written back.
  bool can_replace (QString const& path)
  {
    auto const bytes = read (path);
    QSaveFile f {path};
    return f.open (QIODevice::WriteOnly) && f.write (bytes) == bytes.size () && f.commit ();
  }
}

class SettingsBackupTest : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir dir_;
  QString ini_;

  QString backup_dir () const {return SettingsBackup::backup_directory (ini_);}

private Q_SLOTS:
  void init ()
  {
    QVERIFY (dir_.isValid ());
    QDir {dir_.path ()}.removeRecursively ();
    QVERIFY (QDir {}.mkpath (dir_.path ()));
    ini_ = dir_.filePath ("WSJT-X.ini");
  }

  void manual_copy_includes_settings_flushed_in_this_session ()
  {
    write (ini_, good_ini ());
    QSettings settings {ini_, QSettings::IniFormat};
    settings.setValue ("MainWindow/adsState", QByteArray {"current layout"});
    settings.setValue ("LiveCQView/geometry", QByteArray {"open window geometry"});
    QVERIFY (!read (ini_).contains ("adsState"));

    QVERIFY (SettingsBackup::sync_current_settings (settings));
    auto const copy = SettingsBackup::save_copy (ini_, dir_.filePath ("manual.ini"));
    QVERIFY (copy.ok);
    QSettings snapshot {copy.file, QSettings::IniFormat};
    QCOMPARE (snapshot.value ("MainWindow/adsState").toByteArray (), QByteArray {"current layout"});
    QCOMPARE (snapshot.value ("LiveCQView/geometry").toByteArray (), QByteArray {"open window geometry"});
  }

  void flush_fails_until_the_settings_file_can_be_written ()
  {
    auto const parent = dir_.filePath ("blocked");
    write (parent, "a file prevents creating the settings directory");
    auto const path = QDir {parent}.filePath ("settings.ini");
    QSettings settings {path, QSettings::IniFormat};
    settings.setValue ("Common/Mode", "FT8");
    QVERIFY (!SettingsBackup::sync_current_settings (settings));
    QVERIFY (QFile::remove (parent));
    QVERIFY (SettingsBackup::sync_current_settings (settings));
    QVERIFY (read (path).contains ("Mode=FT8"));
  }

  void no_file_is_left_alone ()
  {
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::nothing);
    QVERIFY (!QFile::exists (ini_));
    QVERIFY (!QDir {backup_dir ()}.exists ());
  }

  void the_backup_folder_belongs_to_the_program ()
  {
    QCOMPARE (QFileInfo {backup_dir ()}.absolutePath (), QFileInfo {ini_}.absolutePath ());
#if !defined(Q_OS_WIN)
    // ~/.config is shared with other programs: an app-named folder
    QVERIFY (backup_dir ().endsWith ("WSJT-X-backup"));
#endif
  }

  void first_run_makes_a_backup ()
  {
    write (ini_, good_ini ());
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    QVERIFY (SettingsBackup::backups (ini_).first ().endsWith ("WSJT-X.ini.20261201.bak"));
    QCOMPARE (read (r.backup_file), good_ini ());
    QCOMPARE (read (ini_), good_ini ());   // original untouched
    QVERIFY (SettingsBackup::check (r.backup_file).isEmpty ());
  }

  void a_backup_is_private ()
  {
#if defined(Q_OS_WIN)
    QSKIP ("Windows has no owner/group/other permission bits");
#else
    write (ini_, good_ini ());
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::backed_up);
    auto const permissions = QFileInfo {r.backup_file}.permissions ();
    QVERIFY (permissions & QFileDevice::ReadOwner);
    QVERIFY (!(permissions & (QFileDevice::ReadGroup | QFileDevice::ReadOther
                              | QFileDevice::WriteGroup | QFileDevice::WriteOther)));
#endif
  }

  void once_a_day ()
  {
    write (ini_, good_ini ());
    QCOMPARE (SettingsBackup::run (ini_, day (1, 8)).action, Result::Action::backed_up);
    write (ini_, good_ini ("K1XYZ"));
    QCOMPARE (SettingsBackup::run (ini_, day (1, 20)).action, Result::Action::already_today);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    QCOMPARE (read (SettingsBackup::backups (ini_).first ()), good_ini ());
  }

  void unchanged_content_makes_no_new_backup ()
  {
    write (ini_, good_ini ());
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::run (ini_, day (2)).action, Result::Action::unchanged);
    QCOMPARE (SettingsBackup::run (ini_, day (3)).action, Result::Action::unchanged);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    write (ini_, good_ini ("K1XYZ"));
    QCOMPARE (SettingsBackup::run (ini_, day (4)).action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 2);
  }

  void keeps_only_the_newest ()
  {
    for (int d {1}; d <= 6; ++d)
      {
        write (ini_, good_ini (QString {"K1A%1"}.arg (d)));
        QCOMPARE (SettingsBackup::run (ini_, day (d), 3).action, Result::Action::backed_up);
      }
    auto const list = SettingsBackup::backups (ini_);
    QCOMPARE (list.size (), 3);
    QVERIFY (list[0].endsWith ("20261206.bak"));
    QVERIFY (list[1].endsWith ("20261205.bak"));
    QVERIFY (list[2].endsWith ("20261204.bak"));
    QCOMPARE (read (list[0]), good_ini ("K1A6"));
  }

  void other_settings_files_are_separate ()
  {
    auto const other = dir_.filePath ("WSJT-X - rig2.ini");
    write (ini_, good_ini ());
    write (other, good_ini ("K1OTH"));
    QCOMPARE (SettingsBackup::run (ini_, day (1), 1).action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::run (other, day (1), 1).action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    QCOMPARE (SettingsBackup::backups (other).size (), 1);
    write (ini_, good_ini ("K1XYZ"));
    QCOMPARE (SettingsBackup::run (ini_, day (2), 1).action, Result::Action::backed_up);
    // pruning one file's backups never touches the other's
    QCOMPARE (SettingsBackup::backups (other).size (), 1);
    QCOMPARE (read (SettingsBackup::backups (other).first ()), good_ini ("K1OTH"));
  }

  void damaged_file_is_restored_and_kept ()
  {
    write (ini_, good_ini ("K1ABC", 40));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    auto const full = good_ini ("K1ABC", 40);
    write (ini_, full.left (full.size () / 2));         // cut in half
    auto const r = SettingsBackup::run (ini_, day (2));
    QCOMPARE (r.action, Result::Action::restored);
    QVERIFY (r.needs_attention ());
    QCOMPARE (read (ini_), full);
    QVERIFY (QFile::exists (r.damaged_copy));
    QCOMPARE (read (r.damaged_copy), full.left (full.size () / 2));
    QVERIFY (r.damaged_copy.contains ("WSJT-X.ini.damaged-20261202-093015"));
    // the restored file is the one QSettings now reads
    QSettings s {ini_, QSettings::IniFormat};
    QCOMPARE (s.value ("Configuration/MyCall").toString (), QString {"K1ABC"});
    QCOMPARE (s.status (), QSettings::NoError);
  }

  void each_kind_of_damage_is_seen ()
  {
    write (ini_, good_ini ());
    QVERIFY (SettingsBackup::check (ini_).isEmpty ());

    write (ini_, QByteArray {});
    QVERIFY (!SettingsBackup::check (ini_).isEmpty ());

    write (ini_, good_ini ().chopped (3));                  // no final newline
    QVERIFY (SettingsBackup::check (ini_).contains ("middle of a line"));

    write (ini_, good_ini () + QByteArray (64, '\0'));      // zero filled
    QVERIFY (SettingsBackup::check (ini_).contains ("NUL"));

    write (ini_, "this is not\na settings file\n");         // text, no WSJT-X group
    QVERIFY (!SettingsBackup::check (ini_).isEmpty ());

    write (ini_, "[General]\nSomething=1\n");               // valid ini, not ours
    QVERIFY (SettingsBackup::check (ini_).contains ("no WSJT-X settings"));

    QVERIFY (!SettingsBackup::check (dir_.filePath ("missing.ini")).isEmpty ());
  }

  void a_check_leaves_the_programs_own_read_alone ()
  {
    // QSettings caches what it read by file name. Checking the real file with
    // a plain QSettings used to leave Latin-1 decoded text in that cache, so
    // the program, reading with its UTF-8 codec afterwards, saw "MontrÃ©al".
    // (a free-text field the user can type: the Cabrillo dialog's City)
    auto const ini = QByteArray {"[Common]\nMode=FT8\n\n[Configuration]\nMyCall=K1ABC\n\n"
                                 "[EmeCabrillo]\nCity=Montr\xc3\xa9" "al\n"};
    write (ini_, ini);
    QVERIFY (SettingsBackup::check (ini_).isEmpty ());
    QVERIFY (SettingsBackup::check (ini_).isEmpty ());
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    QSettings s {ini_, QSettings::IniFormat};
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    s.setIniCodec ("UTF-8");
#endif
    QCOMPARE (s.value ("EmeCabrillo/City").toString (), QString::fromUtf8 ("Montr\xc3\xa9" "al"));
    // and a backup of it holds the same bytes
    QCOMPARE (read (SettingsBackup::backups (ini_).first ()), ini);
  }

  void the_same_malformed_file_is_refused_every_time ()
  {
    // the first QSettings to read such a file reported an error and the next
    // one on the same name kept the keys it had parsed and reported none
    auto const bad = good_ini () + "this line has no equals sign\n[unterminated\n";
    write (ini_, bad);
    auto const first = SettingsBackup::check (ini_);
    QVERIFY2 (!first.isEmpty (), "a malformed line is accepted");
    for (int i {0}; i < 3; ++i) QCOMPARE (SettingsBackup::check (ini_), first);
    // a restore of it is refused, then a copy of it too
    QVERIFY (!SettingsBackup::stage_restore (ini_, ini_).isEmpty ());
    write (ini_, good_ini ());
    auto const copy = dir_.filePath ("copy.ini");
    write (copy, bad);
    QVERIFY (!SettingsBackup::stage_restore (ini_, copy).isEmpty ());
    QVERIFY (!SettingsBackup::stage_restore (ini_, copy).isEmpty ());
  }

  void empty_file_is_restored ()
  {
    write (ini_, good_ini ());
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    write (ini_, QByteArray {});
    QCOMPARE (SettingsBackup::run (ini_, day (2)).action, Result::Action::restored);
    QCOMPARE (read (ini_), good_ini ());
  }

  void a_bad_newest_backup_is_skipped ()
  {
    for (int d {1}; d <= 3; ++d)
      {
        write (ini_, good_ini (QString {"K1A%1"}.arg (d)));
        QCOMPARE (SettingsBackup::run (ini_, day (d)).action, Result::Action::backed_up);
      }
    // the newest backup got damaged too
    write (SettingsBackup::backups (ini_).first (), QByteArray {});
    write (ini_, QByteArray {"[Configuration]\nMyCa"});
    auto const r = SettingsBackup::run (ini_, day (4));
    QCOMPARE (r.action, Result::Action::restored);
    QVERIFY (r.backup_file.endsWith ("20261202.bak"));
    QCOMPARE (read (ini_), good_ini ("K1A2"));
  }

  void a_copy_saved_by_hand_is_used_by_automatic_recovery ()
  {
    write (ini_, good_ini ("K1MORN"));
    QCOMPARE (SettingsBackup::run (ini_, day (1, 8)).action, Result::Action::backed_up);
    // later the same day: more set-up, saved by hand into the backup folder
    write (ini_, good_ini ("K1NOON"));
    auto const saved = SettingsBackup::save_copy (
      ini_, QDir {backup_dir ()}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, day (1, 12))));
    QVERIFY2 (saved.ok, qPrintable (saved.message));
    // then the file is damaged: the copy saved at noon is newer than the morning backup
    write (ini_, good_ini ("K1NOON").left (40));
    auto const r = SettingsBackup::run (ini_, day (2));
    QCOMPARE (r.action, Result::Action::restored);
    QVERIFY (r.backup_file.contains (".manual-"));
    QCOMPARE (read (ini_), good_ini ("K1NOON"));
    // a daily backup made after that copy wins over it
    write (ini_, good_ini ("K1NEXT"));
    QCOMPARE (SettingsBackup::run (ini_, day (3)).action, Result::Action::backed_up);
    write (ini_, QByteArray {});
    QCOMPARE (SettingsBackup::run (ini_, day (4)).action, Result::Action::restored);
    QCOMPARE (read (ini_), good_ini ("K1NEXT"));
  }

  // the order of a daily backup and a copy saved by hand on the SAME day
  // follows the time each was written, not the kind of file
  void same_day_copies_are_ordered_by_when_they_were_written ()
  {
    auto set_modified = [] (QString const& path, QDateTime const& when)
      {
        QFile f {path};
        QVERIFY2 (f.open (QIODevice::ReadWrite), qPrintable (path));
        QVERIFY (f.setFileTime (when, QFileDevice::FileModificationTime));
        f.close ();
        QCOMPARE (QFileInfo {path}.lastModified (), when);
      };

    // the daily backup was written at 17:00, after the copy saved at 12:30
    write (ini_, good_ini ("K1EVE"));
    QCOMPARE (SettingsBackup::run (ini_, day (1, 17)).action, Result::Action::backed_up);
    auto const daily = SettingsBackup::backups (ini_).first ();
    set_modified (daily, day (1, 17));
    write (ini_, good_ini ("K1NOON"));
    auto const saved = SettingsBackup::save_copy (
      ini_, QDir {backup_dir ()}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, day (1, 12))));
    QVERIFY2 (saved.ok, qPrintable (saved.message));
    write (ini_, good_ini ("K1NOON").left (40));
    auto r = SettingsBackup::run (ini_, day (2));
    QCOMPARE (r.action, Result::Action::restored);
    QVERIFY (r.backup_file.endsWith (".bak"));
    QCOMPARE (read (ini_), good_ini ("K1EVE"));

    // written at 08:00, before the copy of 12:30: the copy is the newer one
    set_modified (daily, day (1, 8));
    write (ini_, good_ini ("K1NOON").left (40));
    r = SettingsBackup::run (ini_, day (3));
    QCOMPARE (r.action, Result::Action::restored);
    QVERIFY (r.backup_file.contains (".manual-"));
    QCOMPARE (read (ini_), good_ini ("K1NOON"));

    // a modification time of another date says nothing: the backup counts as midnight
    set_modified (daily, QDateTime {QDate {2026, 11, 20}, QTime {23, 0}});
    write (ini_, good_ini ("K1NOON").left (40));
    r = SettingsBackup::run (ini_, day (4));
    QVERIFY (r.backup_file.contains (".manual-"));
  }

  void damaged_without_backup_is_left_alone ()
  {
    write (ini_, QByteArray {"[Configuration]\nMyCa"});
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::damaged_no_backup);
    QVERIFY (r.needs_attention ());
    QCOMPARE (read (ini_), QByteArray {"[Configuration]\nMyCa"});
    QVERIFY (SettingsBackup::backups (ini_).isEmpty ());
    // a copy of the damaged file is kept for repair by hand
    QVERIFY (r.damaged_copy.contains (".damaged-20261201-093015"));
    QCOMPARE (read (r.damaged_copy), QByteArray {"[Configuration]\nMyCa"});
    // starting again with the same damaged file does not pile up copies
    auto const again = SettingsBackup::run (ini_, day (2));
    QCOMPARE (again.action, Result::Action::damaged_no_backup);
    QCOMPARE (QDir {backup_dir ()}.entryList ({"*.damaged-*"}, QDir::Files).size (), 1);
    // a different damage is kept too, newest 5 at most
    for (int i {0}; i < 8; ++i)
      {
        write (ini_, QByteArray {"[Configuration]\nMyCa"} + QByteArray::number (i));
        SettingsBackup::run (ini_, day (3).addSecs (i));
      }
    QCOMPARE (QDir {backup_dir ()}.entryList ({"*.damaged-*"}, QDir::Files).size (),
              SettingsBackup::damaged_keep);
  }

  void damaged_file_is_never_backed_up ()
  {
    write (ini_, good_ini ());
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    write (ini_, good_ini ().chopped (5));
    QCOMPARE (SettingsBackup::run (ini_, day (2)).action, Result::Action::restored);
    // the only .bak is still the good one
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    QCOMPARE (read (SettingsBackup::backups (ini_).first ()), good_ini ());
  }

  void much_smaller_file_is_not_trusted_but_not_restored ()
  {
    write (ini_, good_ini ("K1ABC", 200));
    QCOMPARE (SettingsBackup::run (ini_, day (1), 2).action, Result::Action::backed_up);
    write (ini_, good_ini ("K1XYZ", 10));    // still valid, but far smaller
    auto const r = SettingsBackup::run (ini_, day (2), 2);
    QCOMPARE (r.action, Result::Action::suspicious);
    QVERIFY (!r.needs_attention ());
    QCOMPARE (read (ini_), good_ini ("K1XYZ", 10));          // not restored
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);    // nothing new, nothing lost
    QCOMPARE (read (SettingsBackup::backups (ini_).first ()), good_ini ("K1ABC", 200));
  }

  void a_deliberate_shrink_is_accepted_after_a_few_days ()
  {
    write (ini_, good_ini ("K1ABC", 200));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    write (ini_, good_ini ("K1XYZ", 10));    // configurations deleted: far smaller
    // the first days it is not trusted and the old backup is kept
    QCOMPARE (SettingsBackup::run (ini_, day (2)).action, Result::Action::suspicious);
    QCOMPARE (SettingsBackup::run (ini_, day (3)).action, Result::Action::suspicious);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    // once the newest backup is stale_reference_days old the smaller file
    // is the new reference: daily backups go on
    auto const r = SettingsBackup::run (ini_, day (1 + SettingsBackup::stale_reference_days));
    QCOMPARE (r.action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 2);
    QCOMPARE (read (SettingsBackup::backups (ini_).first ()), good_ini ("K1XYZ", 10));
    QCOMPARE (read (ini_), good_ini ("K1XYZ", 10));
    // and from then on it is compared with the new, smaller reference
    write (ini_, good_ini ("K1XYZ", 11));
    QCOMPARE (SettingsBackup::run (ini_, day (5)).action, Result::Action::backed_up);
  }

  void a_damaged_file_is_still_restored_when_the_backup_is_stale ()
  {
    write (ini_, good_ini ("K1ABC", 200));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    write (ini_, good_ini ("K1ABC", 200).left (50));       // cut off
    auto const r = SettingsBackup::run (ini_, day (20));
    QCOMPARE (r.action, Result::Action::restored);
    QCOMPARE (read (ini_), good_ini ("K1ABC", 200));
  }

  void failed_backup_keeps_the_old_ones ()
  {
    write (ini_, good_ini ());
    QCOMPARE (SettingsBackup::run (ini_, day (1), 1).action, Result::Action::backed_up);
    auto const old_backup = SettingsBackup::backups (ini_).first ();
    // the next backup's name is taken by a non-empty folder: it cannot be written
    write (ini_, good_ini ("K1XYZ"));
    QDir dir {backup_dir ()};
    auto const blocked = dir.absoluteFilePath ("WSJT-X.ini.20261202.bak");
    QVERIFY (QDir {}.mkpath (blocked + "/inner"));
    auto const r = SettingsBackup::run (ini_, day (2), 1);
    QCOMPARE (r.action, Result::Action::failed);
    QVERIFY (r.needs_attention ());
    QCOMPARE (read (old_backup), good_ini ());               // still there
    QCOMPARE (read (ini_), good_ini ("K1XYZ"));              // original untouched
  }

  void backup_folder_cannot_be_created ()
  {
    write (ini_, good_ini ());
    write (backup_dir (), "a file where the folder should be");
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::failed);
    QCOMPARE (read (ini_), good_ini ());
  }

  void damaged_copies_are_limited ()
  {
    write (ini_, good_ini ());
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    for (int d {2}; d <= 9; ++d)
      {
        write (ini_, QByteArray {"[Configuration]\nMyCa"});
        QCOMPARE (SettingsBackup::run (ini_, day (d)).action, Result::Action::restored);
      }
    QDir dir {backup_dir ()};
    auto const damaged = dir.entryList ({"WSJT-X.ini.damaged-*"}, QDir::Files);
    QCOMPARE (damaged.size (), SettingsBackup::damaged_keep);
    QVERIFY (damaged.contains ("WSJT-X.ini.damaged-20261209-093015"));   // newest kept
  }

  void a_failed_restore_write_keeps_the_damaged_copy ()
  {
    write (ini_, good_ini ("K1ABC", 40));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    auto const cut = good_ini ("K1ABC", 40).left (70);
    write (ini_, cut);
    // the settings file cannot be replaced (read-only; Windows refuses the
    // rename over it, Unix does not)
    QVERIFY (QFile::setPermissions (ini_, QFileDevice::ReadOwner));
    if (can_replace (ini_))
      {
        QFile::setPermissions (ini_, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QSKIP ("this platform replaces a read-only file by rename");
      }
    auto const r = SettingsBackup::run (ini_, day (2));
    QFile::setPermissions (ini_, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QCOMPARE (r.action, Result::Action::restore_failed);
    QCOMPARE (read (ini_), cut);                           // unchanged, still there
    // Qt may now rewrite the damaged file: the copy made first is the original
    auto const copies = QDir {backup_dir ()}.entryList ({"*.damaged-*"}, QDir::Files);
    QCOMPARE (copies.size (), 1);
    QCOMPARE (read (QDir {backup_dir ()}.absoluteFilePath (copies.first ())), cut);
  }

  // ---- copies made by hand

  void a_copy_goes_where_the_user_chooses ()
  {
    write (ini_, good_ini ("K1NOW"));
    auto const usb = dir_.filePath ("usb/my settings.ini");
    auto const in_default = QDir {backup_dir ()}.absoluteFilePath (
      SettingsBackup::suggested_copy_name (ini_, day (1)));
    auto const a = SettingsBackup::save_copy (ini_, in_default);
    auto const b = SettingsBackup::save_copy (ini_, usb);
    QVERIFY2 (a.ok, qPrintable (a.message));
    QVERIFY2 (b.ok, qPrintable (b.message));      // the folder is made
    QVERIFY (a.file.contains (".manual-20261201-093015"));
    QCOMPARE (b.file, usb);
    QCOMPARE (read (a.file), good_ini ("K1NOW"));
    QCOMPARE (read (b.file), good_ini ("K1NOW"));
    QCOMPARE (read (ini_), good_ini ("K1NOW"));
    QCOMPARE (SettingsBackup::backups (ini_).size (), 0);          // not an automatic copy
    QCOMPARE (SettingsBackup::restore_candidates (ini_).size (), 1);
    // an existing file is overwritten atomically by the new copy
    write (ini_, good_ini ("K1TWO"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb).ok);
    QCOMPARE (read (usb), good_ini ("K1TWO"));
  }

  void a_copy_in_the_backup_folder_is_private ()
  {
#if defined(Q_OS_WIN)
    QSKIP ("Windows has no owner/group/other permission bits");
#else
    write (ini_, good_ini ());
    auto const r = SettingsBackup::save_copy (
      ini_, QDir {backup_dir ()}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, day (1))));
    QVERIFY (r.ok);
    QVERIFY (!(QFileInfo {r.file}.permissions () & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
  }

  void a_copy_refuses_a_damaged_file ()
  {
    auto cut = good_ini ("K1NOW");
    cut.chop (6);
    write (ini_, cut);
    auto const target = dir_.filePath ("usb/copy.ini");
    auto const r = SettingsBackup::save_copy (ini_, target);
    QVERIFY (!r.ok);
    QVERIFY (r.message.contains ("not saved"));
    QVERIFY (!QFileInfo::exists (target));
    QVERIFY (!SettingsBackup::save_copy (dir_.filePath ("missing.ini"), target).ok);
  }

  void a_copy_is_never_written_over_the_settings_file ()
  {
    write (ini_, good_ini ("K1NOW"));
    QVERIFY (!SettingsBackup::save_copy (ini_, ini_).ok);
    QVERIFY (!SettingsBackup::save_copy (ini_, QString {}).ok);
    QCOMPARE (read (ini_), good_ini ("K1NOW"));
  }

  void a_failing_target_does_not_touch_other_copies ()
  {
    write (ini_, good_ini ("K1NOW"));
    auto const good = SettingsBackup::save_copy (
      ini_, QDir {backup_dir ()}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, day (1))));
    QVERIFY (good.ok);
    // a folder where the file should be: the copy cannot be written
    auto const blocked = dir_.filePath ("usb/copy.ini");
    QVERIFY (QDir {}.mkpath (blocked + "/inner"));
    auto const bad = SettingsBackup::save_copy (ini_, blocked);
    QVERIFY (!bad.ok);
    QVERIFY (!bad.message.isEmpty ());
    QCOMPARE (read (good.file), good_ini ("K1NOW"));
    // a "drive" that is a file: the folder cannot be made
    write (dir_.filePath ("notafolder"), "x");
    QVERIFY (!SettingsBackup::save_copy (ini_, dir_.filePath ("notafolder/copy.ini")).ok);
  }

  void manual_copies_are_pruned_only_in_the_backup_folder ()
  {
    write (ini_, good_ini ("K1NOW"));
    auto const usb = dir_.filePath ("usb");
    for (int i {0}; i < SettingsBackup::manual_keep + 5; ++i)
      {
        auto const stamp = day (2).addSecs (i);
        QVERIFY (SettingsBackup::save_copy (
                   ini_, QDir {backup_dir ()}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, stamp))).ok);
        QVERIFY (SettingsBackup::save_copy (
                   ini_, QDir {usb}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, stamp))).ok);
      }
    QCOMPARE (SettingsBackup::restore_candidates (ini_).size (), SettingsBackup::manual_keep);
    QCOMPARE (QDir {usb}.entryList (QDir::Files).size (), SettingsBackup::manual_keep + 5);
    // a file with a name of the user's own is never pruned
    auto const mine = QDir {backup_dir ()}.absoluteFilePath ("before the upgrade.ini");
    QVERIFY (SettingsBackup::save_copy (ini_, mine).ok);
    QVERIFY (SettingsBackup::save_copy (
               ini_, QDir {backup_dir ()}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, day (3)))).ok);
    QVERIFY (QFileInfo::exists (mine));
  }

  void manual_copies_are_pruned_through_a_backup_folder_alias ()
  {
    write (ini_, good_ini ());
    QVERIFY (QDir {}.mkpath (backup_dir ()));
#if defined (Q_OS_WIN)
    auto const folder = dir_.filePath (QFileInfo {backup_dir ()}.fileName ().toUpper ());
    if (!QDir {folder}.exists () || folder == backup_dir ()) QSKIP ("No case alias available");
#else
    auto const folder = dir_.filePath ("alias");
    if (!QFile::link (backup_dir (), folder)) QSKIP ("Cannot create a directory symlink");
#endif
    for (int i {0}; i <= SettingsBackup::manual_keep; ++i)
      {
        auto const name = SettingsBackup::suggested_copy_name (ini_, day (2).addSecs (i));
        QVERIFY (SettingsBackup::save_copy (ini_, QDir {folder}.absoluteFilePath (name)).ok);
      }
    QCOMPARE (SettingsBackup::restore_candidates (ini_).size (), SettingsBackup::manual_keep);
  }

  // ---- restores

  void staged_restore_is_applied_at_the_next_start ()
  {
    write (ini_, good_ini ("K1OLD"));
    auto const saved = SettingsBackup::save_copy (ini_, dir_.filePath ("usb/old.ini"));
    QVERIFY (saved.ok);
    write (ini_, good_ini ("K1NEW"));

    QVERIFY (!SettingsBackup::restore_pending (ini_));
    QVERIFY2 (SettingsBackup::stage_restore (ini_, saved.file).isEmpty (), "stage failed");
    QVERIFY (SettingsBackup::restore_pending (ini_));
    QCOMPARE (QFileInfo {SettingsBackup::pending_source (ini_)}.absoluteFilePath (),
              QFileInfo {saved.file}.absoluteFilePath ());           // the queued copy is named
    QCOMPARE (read (ini_), good_ini ("K1NEW"));                       // nothing changes until the start

    auto const r = SettingsBackup::run (ini_, day (2));
    QCOMPARE (r.action, Result::Action::restored_chosen);
    QVERIFY (r.needs_attention ());
    QCOMPARE (read (ini_), good_ini ("K1OLD"));
    QCOMPARE (read (r.damaged_copy), good_ini ("K1NEW"));             // what it replaced is kept
    QVERIFY (r.damaged_copy.contains (".replaced-20261202-093015"));
    QVERIFY (!SettingsBackup::restore_pending (ini_));
    QVERIFY (SettingsBackup::pending_source (ini_).isEmpty ());
    QVERIFY (!QFileInfo::exists (SettingsBackup::pending_restore_file (ini_) + ".from"));
    QCOMPARE (read (saved.file), good_ini ("K1OLD"));                 // the source is untouched
    // what it replaced can be restored again: it is in the list
    auto const listed = SettingsBackup::restore_candidates (ini_).filter (".replaced-");
    QCOMPARE (listed.size (), 1);
    QCOMPARE (read (listed.first ()), good_ini ("K1NEW"));
    // and the next start goes back to ordinary behaviour
    QCOMPARE (SettingsBackup::run (ini_, day (3)).action, Result::Action::backed_up);
  }

  void staged_restore_refuses_a_bad_source ()
  {
    write (ini_, good_ini ());
    auto const source = dir_.filePath ("source.ini");
    write (source, "[Common]\nMode=FT8\n\n[Config");
    QVERIFY (!SettingsBackup::stage_restore (ini_, source).isEmpty ());
    write (source, "[Other]\nthing=1\n");
    QVERIFY (!SettingsBackup::stage_restore (ini_, source).isEmpty ());
    QVERIFY (!SettingsBackup::stage_restore (ini_, dir_.filePath ("missing.ini")).isEmpty ());
    QVERIFY (!SettingsBackup::restore_pending (ini_));
  }

  void staged_restore_works_without_a_settings_file ()
  {
    auto const source = dir_.filePath ("source.ini");
    write (source, good_ini ("K1SRC"));
    QVERIFY (SettingsBackup::stage_restore (ini_, source).isEmpty ());
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::restored_chosen);
    QCOMPARE (read (ini_), good_ini ("K1SRC"));
    QVERIFY (r.damaged_copy.isEmpty ());
  }

  void staged_restore_can_be_cancelled ()
  {
    write (ini_, good_ini ("K1NEW"));
    auto const source = dir_.filePath ("source.ini");
    write (source, good_ini ("K1SRC"));
    QVERIFY (SettingsBackup::stage_restore (ini_, source).isEmpty ());
    SettingsBackup::cancel_restore (ini_);
    QVERIFY (!SettingsBackup::restore_pending (ini_));
    QVERIFY (SettingsBackup::pending_source (ini_).isEmpty ());
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    QCOMPARE (read (ini_), good_ini ("K1NEW"));
  }

  void a_staged_copy_that_went_bad_is_dropped ()
  {
    write (ini_, good_ini ("K1NEW"));
    QVERIFY (QDir {}.mkpath (backup_dir ()));
    write (SettingsBackup::pending_restore_file (ini_), "garbage with no newline");
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::restore_failed);
    QVERIFY (r.needs_attention ());
    QVERIFY (r.message.contains ("restore"));
    QCOMPARE (read (ini_), good_ini ("K1NEW"));
    QVERIFY (!SettingsBackup::restore_pending (ini_));
  }

  void a_bad_staged_copy_does_not_stop_the_repair_of_a_damaged_file ()
  {
    write (ini_, good_ini ("K1GOOD", 20));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    // the live file is cut off AND the staged copy is bad
    write (ini_, good_ini ("K1GOOD", 20).left (60));
    write (SettingsBackup::pending_restore_file (ini_), "garbage with no newline");
    auto const r = SettingsBackup::run (ini_, day (2));
    QCOMPARE (r.action, Result::Action::restored);                 // repaired all the same
    QVERIFY (r.message.contains ("you asked for"));                // and the refusal is reported
    QCOMPARE (read (ini_), good_ini ("K1GOOD", 20));
    QVERIFY (!SettingsBackup::restore_pending (ini_));
  }

  void a_restore_that_cannot_keep_a_copy_leaves_the_file_in_place ()
  {
    write (ini_, good_ini ("K1ABC", 40));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    auto const cut = good_ini ("K1ABC", 40).left (70);       // ends in the middle of a line
    write (ini_, cut);
    // the damaged copy cannot be written (a directory has its name)
    auto const folder = backup_dir ();
    QVERIFY (QDir {}.mkpath (folder + "/WSJT-X.ini.damaged-20261202-093015"));
    auto const r = SettingsBackup::run (ini_, day (2));
    QVERIFY2 (Result::Action::restore_failed == r.action, qPrintable (r.message));
    QVERIFY (r.needs_attention ());
    QVERIFY (QFileInfo::exists (ini_));      // never missing
    QCOMPARE (read (ini_), cut);             // and not changed
    // a chosen restore: same
    QVERIFY (QDir {}.rmdir (folder + "/WSJT-X.ini.damaged-20261202-093015"));
    write (ini_, good_ini ("K1NEW"));
    QVERIFY (SettingsBackup::stage_restore (ini_, SettingsBackup::backups (ini_).first ()).isEmpty ());
    QVERIFY (QDir {}.mkpath (folder + "/WSJT-X.ini.replaced-20261202-093015"));
    auto const chosen = SettingsBackup::run (ini_, day (2));
    QCOMPARE (chosen.action, Result::Action::restore_failed);
    QVERIFY (QFileInfo::exists (ini_));
    QCOMPARE (read (ini_), good_ini ("K1NEW"));
    QVERIFY (!SettingsBackup::restore_pending (ini_));
  }

  void replaced_files_are_limited ()
  {
    write (ini_, good_ini ("K1NEW"));
    auto const source = dir_.filePath ("source.ini");
    write (source, good_ini ("K1SRC"));
    for (int i {0}; i < SettingsBackup::damaged_keep + 3; ++i)
      {
        QVERIFY (SettingsBackup::stage_restore (ini_, source).isEmpty ());
        QCOMPARE (SettingsBackup::run (ini_, day (1).addSecs (i)).action, Result::Action::restored_chosen);
      }
    QCOMPARE (QDir {backup_dir ()}.entryList ({"*.replaced-*"}, QDir::Files).size (),
              SettingsBackup::damaged_keep);
  }

  // ---- the backup when the program closes

  void a_first_session_is_backed_up_when_it_closes ()
  {
    // nothing existed at the start (run does nothing), the file is written
    // during the session, and the close makes the first backup
    QCOMPARE (SettingsBackup::run (ini_, day (1, 8)).action, Result::Action::nothing);
    write (ini_, good_ini ("K1NEW"));
    auto const r = SettingsBackup::run_at_exit (ini_, day (1, 10));
    QCOMPARE (r.action, Result::Action::backed_up);
    QCOMPARE (read (r.backup_file), good_ini ("K1NEW"));
    // closing again the same day changes nothing
    QCOMPARE (SettingsBackup::run_at_exit (ini_, day (1, 20)).action, Result::Action::already_today);
    // a session that went on past midnight is backed up on the next day
    write (ini_, good_ini ("K1MORE"));
    QCOMPARE (SettingsBackup::run_at_exit (ini_, day (2, 1)).action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 2);
  }

  void closing_never_repairs_and_never_backs_up_a_damaged_file ()
  {
    write (ini_, good_ini ("K1GOOD"));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    write (ini_, QByteArray {"[Configuration]\nMyCa"});
    auto const r = SettingsBackup::run_at_exit (ini_, day (2));
    QCOMPARE (r.action, Result::Action::nothing);
    QVERIFY (r.message.contains ("no backup made at exit"));
    QCOMPARE (read (ini_), QByteArray {"[Configuration]\nMyCa"});    // not restored here
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);
    QCOMPARE (QDir {backup_dir ()}.entryList ({"*.damaged-*"}, QDir::Files).size (), 0);
  }

  void closing_leaves_a_waiting_restore_for_the_next_start ()
  {
    write (ini_, good_ini ("K1NEW"));
    auto const source = dir_.filePath ("source.ini");
    write (source, good_ini ("K1SRC"));
    QVERIFY (SettingsBackup::stage_restore (ini_, source).isEmpty ());
    QCOMPARE (SettingsBackup::run_at_exit (ini_, day (1)).action, Result::Action::nothing);
    QVERIFY (SettingsBackup::restore_pending (ini_));
    QCOMPARE (read (ini_), good_ini ("K1NEW"));
    QVERIFY (SettingsBackup::backups (ini_).isEmpty ());
    QCOMPARE (SettingsBackup::run (ini_, day (2)).action, Result::Action::restored_chosen);
    QCOMPARE (read (ini_), good_ini ("K1SRC"));
    // the start that applied the restore made no daily backup: the close does
    QCOMPARE (SettingsBackup::run_at_exit (ini_, day (2, 12)).action, Result::Action::backed_up);
    QCOMPARE (SettingsBackup::run_at_exit (ini_, day (2, 13)).action, Result::Action::already_today);
    // no file at all: nothing to do
    QFile::remove (ini_);
    QCOMPARE (SettingsBackup::run_at_exit (ini_, day (3)).action, Result::Action::nothing);
  }

  // ---- proof that a write reached the file (the dialog's flush check)

  void a_value_is_found_only_when_it_is_in_the_file ()
  {
    {
      QSettings s {ini_, QSettings::IniFormat};
      s.setValue ("Configuration/MyCall", "G3WDG");
      s.beginGroup ("Configuration");
      s.beginGroup ("SettingsBackup");
      s.setValue ("FlushStamp", "123456");
      s.endGroup ();
      s.endGroup ();
      s.sync ();
    }
    QVERIFY (SettingsBackup::file_holds_value (ini_, "SettingsBackup/FlushStamp", "123456"));
    QVERIFY (!SettingsBackup::file_holds_value (ini_, "SettingsBackup/FlushStamp", "123457"));
    QVERIFY (!SettingsBackup::file_holds_value (ini_, "SettingsBackup/Other", "123456"));
    QVERIFY (!SettingsBackup::file_holds_value (dir_.filePath ("missing.ini"), "x", "y"));
  }

  void an_earlier_write_failure_does_not_hide_a_later_good_write ()
  {
    // QSettings::status () stays at the first error after a later sync ()
    // succeeds; what counts is whether the stamp is in the file
    {
      QSettings seed {ini_, QSettings::IniFormat};
      seed.setValue ("Configuration/MyCall", "G3WDG");
      seed.sync ();
    }
    QSettings s {ini_, QSettings::IniFormat};
    QVERIFY (QFile::setPermissions (ini_, QFileDevice::ReadOwner));
    s.setValue ("Configuration/SettingsBackup/FlushStamp", "1");
    s.sync ();                                  // refused where read-only files cannot be replaced
    if (QSettings::NoError == s.status ())
      {
        QFile::setPermissions (ini_, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QSKIP ("this platform replaces a read-only settings file");
      }
    QVERIFY (!SettingsBackup::file_holds_value (ini_, "SettingsBackup/FlushStamp", "1"));
    QVERIFY (QFile::setPermissions (ini_, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    s.setValue ("Configuration/SettingsBackup/FlushStamp", "2");
    s.sync ();
    QVERIFY (SettingsBackup::file_holds_value (ini_, "SettingsBackup/FlushStamp", "2"));
  }

  // optional: SETTINGS_BACKUP_ROOT_DIR=E:\ (a drive root, e.g. a thumb drive);
  // the copy made is removed again
  void save_to_an_existing_folder_or_drive_root ()
  {
    auto const folder = qEnvironmentVariable ("SETTINGS_BACKUP_ROOT_DIR");
    if (folder.isEmpty ()) QSKIP ("SETTINGS_BACKUP_ROOT_DIR not set");
    write (ini_, good_ini ("K1ROOT"));
    auto const r = SettingsBackup::save_copy (
      ini_, QDir {folder}.absoluteFilePath (SettingsBackup::suggested_copy_name (ini_, day (1))));
    if (r.ok) QFile::remove (r.file);
    QVERIFY2 (r.ok, qPrintable (r.message));
  }

  // optional: SETTINGS_BACKUP_REAL_INI=<a real WSJT-X.ini>; only a COPY is used
  void real_settings_file_optional ()
  {
    auto const real = qEnvironmentVariable ("SETTINGS_BACKUP_REAL_INI");
    if (real.isEmpty ()) QSKIP ("SETTINGS_BACKUP_REAL_INI not set");
    auto const original = read (real);
    QVERIFY (original.size () > 100);
    write (ini_, original);
    QElapsedTimer timer;
    timer.start ();
    auto const verdict = SettingsBackup::check (ini_);
    qInfo ("check () of %lld bytes took %lld ms", static_cast<long long> (original.size ()),
           static_cast<long long> (timer.elapsed ()));
    QVERIFY2 (verdict.isEmpty (), qPrintable (verdict));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    QCOMPARE (read (SettingsBackup::backups (ini_).first ()), original);
    // cut at three places, each in the middle of a line
    for (auto const cut : {original.size () / 3, original.size () / 2, original.size () - 7})
      {
        auto at = cut;
        while (at > 0 && ('\n' == original[at] || '\n' == original[at - 1])) --at;
        write (ini_, original.left (at));
        auto const r = SettingsBackup::run (ini_, day (2));
        QCOMPARE (r.action, Result::Action::restored);
        QCOMPARE (read (ini_), original);
      }
  }

  void real_qsettings_file_round_trip ()
  {
    {
      QSettings s {ini_, QSettings::IniFormat};
      s.setValue ("Configuration/MyCall", "G3WDG");
      s.setValue ("Configuration/MyGrid", "IO91");
      s.setValue ("Common/Mode", "Q65");
      s.setValue ("MultiSettings/CurrentName", "Default");
      s.sync ();
    }
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    {
      QSettings s {ini_, QSettings::IniFormat};
      s.setValue ("Configuration/MyCall", "G3XXX");
      s.sync ();
    }
    QCOMPARE (SettingsBackup::run (ini_, day (2)).action, Result::Action::backed_up);
    // cut the file in the middle of a line
    auto const bytes = read (ini_);
    write (ini_, bytes.left (bytes.lastIndexOf ('=') + 2));
    auto const r = SettingsBackup::run (ini_, day (3));
    QCOMPARE (r.action, Result::Action::restored);
    QSettings s {ini_, QSettings::IniFormat};
    QCOMPARE (s.value ("Configuration/MyCall").toString (), QString {"G3XXX"});
    QCOMPARE (s.value ("Common/Mode").toString (), QString {"Q65"});
    QCOMPARE (s.status (), QSettings::NoError);
  }
};

QTEST_MAIN (SettingsBackupTest)
#include "test_settings_backup.moc"
