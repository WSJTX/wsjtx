#include <QtTest>

#include <QDateTime>
#include <QDir>
#include <QRegularExpression>
#include <QFile>
#include <QFileInfo>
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
}

class SettingsBackupTest : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir dir_;
  QString ini_;

private Q_SLOTS:
  void init ()
  {
    QVERIFY (dir_.isValid ());
    QDir {dir_.path ()}.removeRecursively ();
    QVERIFY (QDir {}.mkpath (dir_.path ()));
    ini_ = dir_.filePath ("WSJT-X.ini");
  }

  void no_file_is_left_alone ()
  {
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::nothing);
    QVERIFY (!QFile::exists (ini_));
    QVERIFY (!QDir {SettingsBackup::backup_directory (ini_)}.exists ());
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
    QCOMPARE (QDir {SettingsBackup::backup_directory (ini_)}.entryList ({"*.damaged-*"}, QDir::Files).size (), 1);
    // a different damage is kept too, newest 5 at most
    for (int i {0}; i < 8; ++i)
      {
        write (ini_, QByteArray {"[Configuration]\nMyCa"} + QByteArray::number (i));
        SettingsBackup::run (ini_, day (3).addSecs (i));
      }
    QCOMPARE (QDir {SettingsBackup::backup_directory (ini_)}.entryList ({"*.damaged-*"}, QDir::Files).size (),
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
    QDir backup_dir {SettingsBackup::backup_directory (ini_)};
    auto const blocked = backup_dir.absoluteFilePath ("WSJT-X.ini.20261202.bak");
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
    write (SettingsBackup::backup_directory (ini_), "a file where the folder should be");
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
    QDir backup_dir {SettingsBackup::backup_directory (ini_)};
    auto const damaged = backup_dir.entryList ({"WSJT-X.ini.damaged-*"}, QDir::Files);
    QCOMPARE (damaged.size (), SettingsBackup::damaged_keep);
    QVERIFY (damaged.contains ("WSJT-X.ini.damaged-20261209-093015"));   // newest kept
  }

  // optional: SETTINGS_BACKUP_REAL_INI=<a real WSJT-X.ini>; only a COPY is used
  void manual_save_goes_to_both_places ()
  {
    write (ini_, good_ini ("K1NOW"));
    auto const usb = dir_.filePath ("usb");
    auto const a = SettingsBackup::save_copy (ini_, SettingsBackup::backup_directory (ini_), day (1));
    auto const b = SettingsBackup::save_copy (ini_, usb, day (1), SettingsBackup::Naming::rolling);
    QVERIFY2 (a.ok, qPrintable (a.message));
    QVERIFY2 (b.ok, qPrintable (b.message));
    QVERIFY (a.file.contains (".manual-20261201-093015"));
    QVERIFY (b.file.endsWith ("WSJT-X.ini.saved"));
    QCOMPARE (read (a.file), good_ini ("K1NOW"));
    QCOMPARE (read (b.file), good_ini ("K1NOW"));
    QCOMPARE (read (ini_), good_ini ("K1NOW"));
    QCOMPARE (SettingsBackup::backups (ini_).size (), 0);          // not an automatic copy
    QCOMPARE (SettingsBackup::restore_candidates (ini_).size (), 1);
  }

  void manual_save_refuses_a_damaged_file ()
  {
    auto cut = good_ini ("K1NOW");
    cut.chop (6);
    write (ini_, cut);
    auto const r = SettingsBackup::save_copy (ini_, dir_.filePath ("usb"), day (1));
    QVERIFY (!r.ok);
    QVERIFY (!r.message.isEmpty ());
    QVERIFY (!QDir {dir_.filePath ("usb")}.exists ());
  }

  void manual_save_failure_in_one_place_does_not_stop_the_other ()
  {
    write (ini_, good_ini ());
    write (dir_.filePath ("blocker"), "a file, not a folder");
    auto const bad = SettingsBackup::save_copy (ini_, dir_.filePath ("blocker/sub"), day (1));
    auto const good = SettingsBackup::save_copy (ini_, SettingsBackup::backup_directory (ini_), day (1));
    QVERIFY (!bad.ok);
    QVERIFY2 (bad.message.contains ("does not exist and could not be created"), qPrintable (bad.message));
    QVERIFY (SettingsBackup::save_copy (ini_, {}, day (1)).message.contains ("no folder"));
    QVERIFY (good.ok);
  }

  void manual_copies_are_pruned_only_in_the_default_folder ()
  {
    write (ini_, good_ini ());
    SettingsBackup::run (ini_, day (1));                              // one automatic copy
    auto const usb = dir_.filePath ("usb");
    for (int i {0}; i < SettingsBackup::manual_keep + 5; ++i)
      {
        QVERIFY (SettingsBackup::save_copy (ini_, SettingsBackup::backup_directory (ini_), day (2).addSecs (i)).ok);
        QVERIFY (SettingsBackup::save_copy (ini_, usb, day (2).addSecs (i), SettingsBackup::Naming::rolling).ok);
      }
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);             // automatic one kept
    QCOMPARE (SettingsBackup::restore_candidates (ini_).size (), 1 + SettingsBackup::manual_keep);
    QCOMPARE (QDir {usb}.entryList (QDir::Files).size (), 1);          // same content each time: one file
  }

  void another_folder_keeps_at_most_two_files ()
  {
    using SettingsBackup::Naming;
    auto const usb = dir_.filePath ("usb");
    write (ini_, good_ini ("K1ONE"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (1), Naming::rolling).ok);
    QCOMPARE (SettingsBackup::saved_copies_in (ini_, usb).size (), 1);
    write (ini_, good_ini ("K1TWO"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (2), Naming::rolling).ok);
    write (ini_, good_ini ("K1THREE"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (3), Naming::rolling).ok);
    write (ini_, good_ini ("K1FOUR"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (4), Naming::rolling).ok);
    auto const found = SettingsBackup::saved_copies_in (ini_, usb);
    QCOMPARE (found.size (), 2);
    QVERIFY (found[0].endsWith ("WSJT-X.ini.saved"));
    QVERIFY (found[1].endsWith ("WSJT-X.ini.saved-previous"));
    QCOMPARE (read (found[0]), good_ini ("K1FOUR"));
    QCOMPARE (read (found[1]), good_ini ("K1THREE"));
    QCOMPARE (QDir {usb}.entryList (QDir::Files).size (), 2);   // nothing else is left behind
    QVERIFY (SettingsBackup::saved_copies_in (ini_, dir_.filePath ("missing")).isEmpty ());
    QVERIFY (SettingsBackup::saved_copies_in (ini_, {}).isEmpty ());
  }

  void the_default_folder_also_keeps_at_most_two_manual_files ()
  {
    using SettingsBackup::Naming;
    auto const dir = SettingsBackup::backup_directory (ini_);
    write (ini_, good_ini ("K1ONE"));
    SettingsBackup::run (ini_, day (1));                              // an automatic copy
    for (int i {0}; i < 5; ++i)
      {
        write (ini_, good_ini (QString {"K1N%1"}.arg (i)));
        QVERIFY (SettingsBackup::save_copy (ini_, dir, day (2).addSecs (i), Naming::rolling).ok);
      }
    QCOMPARE (QDir {dir}.entryList ({"*.saved*"}, QDir::Files).size (), 2);
    QCOMPARE (SettingsBackup::backups (ini_).size (), 1);             // automatic one untouched
    auto const all = SettingsBackup::restore_candidates (ini_);
    QCOMPARE (all.size (), 3);
    QVERIFY (all.filter (QRegularExpression {"\\.saved$"}).size () == 1);
    QVERIFY (all.filter (QRegularExpression {"\\.saved-previous$"}).size () == 1);
  }

  void saving_the_same_content_again_changes_nothing ()
  {
    using SettingsBackup::Naming;
    auto const usb = dir_.filePath ("usb");
    write (ini_, good_ini ("K1ONE"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (1), Naming::rolling).ok);
    write (ini_, good_ini ("K1TWO"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (2), Naming::rolling).ok);
    // press Save again with nothing changed: both files stay as they are
    auto const again = SettingsBackup::save_copy (ini_, usb, day (3), Naming::rolling);
    QVERIFY (again.ok);
    QVERIFY (again.unchanged);
    QCOMPARE (read (usb + "/WSJT-X.ini.saved"), good_ini ("K1TWO"));
    QCOMPARE (read (usb + "/WSJT-X.ini.saved-previous"), good_ini ("K1ONE"));   // still the older version
    QVERIFY (!SettingsBackup::save_copy (ini_, usb, day (3), Naming::rolling).message.size ());
  }

  void the_previous_copy_keeps_the_time_it_was_saved ()
  {
    using SettingsBackup::Naming;
    auto const usb = dir_.filePath ("usb");
    write (ini_, good_ini ("K1ONE"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (1), Naming::rolling).ok);
    auto const long_ago = QDateTime {QDate {2026, 11, 20}, QTime {8, 15, 0}};
    {
      QFile f {usb + "/WSJT-X.ini.saved"};
      QVERIFY (f.open (QIODevice::ReadWrite));
      QVERIFY (f.setFileTime (long_ago, QFileDevice::FileModificationTime));
    }
    write (ini_, good_ini ("K1TWO"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (2), Naming::rolling).ok);
    QCOMPARE (read (usb + "/WSJT-X.ini.saved-previous"), good_ini ("K1ONE"));
    QCOMPARE (QFileInfo {usb + "/WSJT-X.ini.saved-previous"}.lastModified ().toSecsSinceEpoch (),
              long_ago.toSecsSinceEpoch ());
    QVERIFY (QFileInfo {usb + "/WSJT-X.ini.saved"}.lastModified () > long_ago);
  }

  void another_folder_never_loses_its_last_good_copy ()
  {
    using SettingsBackup::Naming;
    auto const usb = dir_.filePath ("usb");
    write (ini_, good_ini ("K1ONE"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (1), Naming::rolling).ok);
    write (ini_, good_ini ("K1TWO"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (2), Naming::rolling).ok);
    // the live file is damaged: nothing is written, both copies stay
    write (ini_, "[Common]\nMode=FT8\n\n[Config");
    QVERIFY (!SettingsBackup::save_copy (ini_, usb, day (3), Naming::rolling).ok);
    QCOMPARE (read (usb + "/WSJT-X.ini.saved"), good_ini ("K1TWO"));
    QCOMPARE (read (usb + "/WSJT-X.ini.saved-previous"), good_ini ("K1ONE"));
    // a damaged .saved is not rolled over a good previous copy
    write (usb + "/WSJT-X.ini.saved", "garbage");
    write (ini_, good_ini ("K1NEW"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (4), Naming::rolling).ok);
    QCOMPARE (read (usb + "/WSJT-X.ini.saved"), good_ini ("K1NEW"));
    QCOMPARE (read (usb + "/WSJT-X.ini.saved-previous"), good_ini ("K1ONE"));
    // a copy found there can be staged for restore
    QVERIFY (SettingsBackup::stage_restore (ini_, usb + "/WSJT-X.ini.saved-previous").isEmpty ());
  }

  void a_failed_new_copy_leaves_both_generations ()
  {
    using SettingsBackup::Naming;
    auto const usb = dir_.filePath ("usb");
    write (ini_, good_ini ("K1ONE"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (1), Naming::rolling).ok);
    write (ini_, good_ini ("K1TWO"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (2), Naming::rolling).ok);
    // the new copy cannot be written (a directory is in the way of its
    // temporary file): nothing is moved, both generations stay
    QVERIFY (QDir {}.mkpath (usb + "/WSJT-X.ini.saved.new"));
    write (ini_, good_ini ("K1THREE"));
    auto const failed = SettingsBackup::save_copy (ini_, usb, day (3), Naming::rolling);
    QVERIFY (!failed.ok);
    QVERIFY (!failed.message.isEmpty ());
    QCOMPARE (read (usb + "/WSJT-X.ini.saved"), good_ini ("K1TWO"));
    QCOMPARE (read (usb + "/WSJT-X.ini.saved-previous"), good_ini ("K1ONE"));
    // once it can be written the save rolls as usual and leaves nothing behind
    QVERIFY (QDir {}.rmdir (usb + "/WSJT-X.ini.saved.new"));
    QVERIFY (SettingsBackup::save_copy (ini_, usb, day (4), Naming::rolling).ok);
    QCOMPARE (read (usb + "/WSJT-X.ini.saved"), good_ini ("K1THREE"));
    QCOMPARE (read (usb + "/WSJT-X.ini.saved-previous"), good_ini ("K1TWO"));
    QVERIFY (!QFileInfo::exists (usb + "/WSJT-X.ini.saved.new"));
  }

  void a_restore_that_cannot_keep_a_copy_leaves_the_file_in_place ()
  {
    write (ini_, good_ini ("K1ABC", 40));
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    auto const cut = good_ini ("K1ABC", 40).left (70);       // ends in the middle of a line
    write (ini_, cut);
    // the damaged copy cannot be written (a directory has its name)
    auto const folder = SettingsBackup::backup_directory (ini_);
    QVERIFY (QDir {}.mkpath (folder + "/WSJT-X.ini.damaged-20261202-093015"));
    auto const r = SettingsBackup::run (ini_, day (2));
    QVERIFY2 (Result::Action::failed == r.action, qPrintable (r.message));
    QVERIFY (QFileInfo::exists (ini_));      // never missing
    QCOMPARE (read (ini_), cut);             // and not changed
    // a chosen restore: same
    QVERIFY (QDir {}.rmdir (folder + "/WSJT-X.ini.damaged-20261202-093015"));
    write (ini_, good_ini ("K1NEW"));
    QVERIFY (SettingsBackup::stage_restore (ini_, SettingsBackup::backups (ini_).first ()).isEmpty ());
    QVERIFY (QDir {}.mkpath (folder + "/WSJT-X.ini.replaced-20261202-093015"));
    auto const chosen = SettingsBackup::run (ini_, day (2));
    QCOMPARE (chosen.action, Result::Action::failed);
    QVERIFY (QFileInfo::exists (ini_));
    QCOMPARE (read (ini_), good_ini ("K1NEW"));
    QVERIFY (!SettingsBackup::restore_pending (ini_));
  }

  void staged_restore_is_applied_at_the_next_start ()
  {
    write (ini_, good_ini ("K1OLD"));
    auto const saved = SettingsBackup::save_copy (ini_, dir_.filePath ("usb"), day (1));
    QVERIFY (saved.ok);
    write (ini_, good_ini ("K1NEW"));

    QVERIFY (!SettingsBackup::restore_pending (ini_));
    QVERIFY2 (SettingsBackup::stage_restore (ini_, saved.file).isEmpty (), "stage failed");
    QVERIFY (SettingsBackup::restore_pending (ini_));
    QCOMPARE (read (ini_), good_ini ("K1NEW"));                       // nothing changes until the start

    auto const r = SettingsBackup::run (ini_, day (2));
    QCOMPARE (r.action, Result::Action::restored_chosen);
    QVERIFY (r.needs_attention ());
    QCOMPARE (read (ini_), good_ini ("K1OLD"));
    QCOMPARE (read (r.damaged_copy), good_ini ("K1NEW"));             // what it replaced is kept
    QVERIFY (r.damaged_copy.contains (".replaced-20261202-093015"));
    QVERIFY (!SettingsBackup::restore_pending (ini_));
    QCOMPARE (read (saved.file), good_ini ("K1OLD"));                 // the source is untouched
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
    QCOMPARE (SettingsBackup::run (ini_, day (1)).action, Result::Action::backed_up);
    QCOMPARE (read (ini_), good_ini ("K1NEW"));
  }

  void a_staged_copy_that_went_bad_is_dropped ()
  {
    write (ini_, good_ini ("K1NEW"));
    QVERIFY (QDir {}.mkpath (SettingsBackup::backup_directory (ini_)));
    write (SettingsBackup::pending_restore_file (ini_), "garbage with no newline");
    auto const r = SettingsBackup::run (ini_, day (1));
    QCOMPARE (r.action, Result::Action::failed);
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
    QCOMPARE (QDir {SettingsBackup::backup_directory (ini_)}.entryList ({"*.replaced-*"}, QDir::Files).size (),
              SettingsBackup::damaged_keep);
  }

  // optional: SETTINGS_BACKUP_ROOT_DIR=E:\ (a drive root, e.g. a thumb drive);
  // the copy made is removed again
  void save_to_an_existing_folder_or_drive_root ()
  {
    auto const folder = qEnvironmentVariable ("SETTINGS_BACKUP_ROOT_DIR");
    if (folder.isEmpty ()) QSKIP ("SETTINGS_BACKUP_ROOT_DIR not set");
    write (ini_, good_ini ("K1ROOT"));
    auto const r = SettingsBackup::save_copy (ini_, folder, day (1));
    if (r.ok) QFile::remove (r.file);
    QVERIFY2 (r.ok, qPrintable (r.message));
  }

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
