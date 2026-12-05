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


  void real_settings_file_optional ()
  {
    auto const real = qEnvironmentVariable ("SETTINGS_BACKUP_REAL_INI");
    if (real.isEmpty ()) QSKIP ("SETTINGS_BACKUP_REAL_INI not set");
    auto const original = read (real);
    QVERIFY (original.size () > 100);
    write (ini_, original);
    QVERIFY2 (SettingsBackup::check (ini_).isEmpty (), qPrintable (SettingsBackup::check (ini_)));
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
