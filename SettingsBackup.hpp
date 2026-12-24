#ifndef SETTINGS_BACKUP_HPP__
#define SETTINGS_BACKUP_HPP__

#include <QDateTime>
#include <QString>
#include <QStringList>

class QSettings;

//
// SettingsBackup - a daily, versioned copy of the settings (.ini) file
//
// run () is called once at start-up, BEFORE QSettings first reads the
// file (QSettings merges whatever it manages to parse and writes it
// back, so a damaged file that loads is saved over the original within
// the session).  run_at_exit () makes the same daily copy when the
// program closes, so a first session, or a long one, is covered too.
//
//  * A file that reads correctly is copied to
//    <backup folder>/<file name>.<yyyyMMdd>.bak, at most one copy a
//    day, none if the content equals the newest good backup.
//    The copy is written to a temporary name and renamed into place
//    (QSaveFile), read back and compared; only then are the oldest
//    copies removed, so the newest `keep` copies always survive a
//    failed attempt.  Backups are owner-readable only (the file holds
//    passwords and API keys); the permissions are set before any
//    settings are written to the copy, and a copy that cannot be made
//    private is not made.
//  * A file that is much smaller than the newest good backup is not
//    backed up (it is not trusted) and no old backup is removed, but it
//    is not restored either: deleting a configuration can legitimately
//    shrink it.  When the newest backup is stale_reference_days or more
//    old, the smaller file is taken as deliberate and backed up, so a
//    real deletion does not switch the daily backup off for good.
//  * A file that cannot be read (empty, cut off in the middle of a
//    line, NUL bytes, QSettings format error, none of WSJT-X's groups
//    in it) is kept as <file name>.damaged-<yyyyMMdd-HHmmss> and
//    replaced by the newest daily backup or copy saved by hand that
//    reads correctly.
//
// A file is checked by reading a private temporary copy of its bytes
// with a QSettings of its own: QSettings caches what it read by path,
// and a cached read made with the wrong text codec, or one that kept
// the keys of a file it reported as malformed, must never be seen by
// the program's own settings or by a later check.
//
// A missing file is left alone (first start, or deleted on purpose).
// Nothing here throws; failures are reported in Result.
//
// Not detected: a file cut off exactly at the end of a line.
//
namespace SettingsBackup
{
  int constexpr default_keep {7};         // backups kept, newest first
  int constexpr damaged_keep {5};         // damaged copies kept
  qint64 constexpr suspicious_ratio {2};  // smaller than 1/2 of newest backup
  int constexpr stale_reference_days {3}; // a newest backup this old no longer
                                          // makes a smaller file suspicious

  struct Result
  {
    enum class Action
      {
        nothing,            // no settings file yet
        backed_up,          // new backup written
        already_today,      // a backup of today exists
        unchanged,          // identical to the newest good backup
        suspicious,         // much smaller than newest backup, not copied
        restored,           // damaged, replaced from a backup
        restored_chosen,    // replaced by a restore the user asked for
        damaged_no_backup,  // damaged, but no usable backup, file untouched
        restore_failed,     // could not restore the settings file
        failed              // could not read or back up the settings file
      };

    Action action {Action::nothing};
    QString message;        // for the log
    QString backup_file;    // written, or restored from
    QString damaged_copy;   // where the damaged original was kept

    bool restored () const {return Action::restored == action;}
    // true when the user should be told
    bool needs_attention () const
    {
      return Action::restored == action
        || Action::restored_chosen == action
        || Action::damaged_no_backup == action
        || Action::restore_failed == action
        || Action::failed == action;
    }
  };

  // folder holding the backups of a settings file (app-named, as the
  // settings folder is shared with other programs on Linux and macOS)
  QString backup_directory (QString const& settings_path);

  // the daily backups of a settings file, newest first
  QStringList backups (QString const& settings_path);

  // empty if the file reads correctly, else the reason it does not
  QString check (QString const& file);

  // true if the file, read afresh, holds a key ending in key_suffix with
  // that value (used to prove that a write reached the disk)
  bool file_holds_value (QString const& file, QString const& key_suffix,
                         QString const& value);

  // Sync the current settings and verify that this write reached the file.
  bool sync_current_settings (QSettings& settings);

  // at start-up: apply a restore the user staged, repair a damaged file,
  // make the daily backup
  Result run (QString const& settings_path,
              QDateTime const& now = QDateTime::currentDateTime (),
              int keep = default_keep);

  // at exit, after the settings were written: only the daily backup (a
  // damaged file is not repaired here, and a staged restore is left for the
  // next start)
  Result run_at_exit (QString const& settings_path,
                      QDateTime const& now = QDateTime::currentDateTime (),
                      int keep = default_keep);

  //
  // Copies made by hand and restores (the "Settings backup" dialog)
  //
  // save_copy () writes the settings file, as it is on disk now, to the
  // file the user chose.  The caller flushes the program's settings to
  // the file first.  A file that does not read correctly is refused (a
  // bad copy is worse than none).  The copy is written atomically, read
  // back and compared.  A copy made in the backup folder is owner-only;
  // elsewhere (a thumb drive may not support permissions) the owner-only
  // mode is applied if the drive allows it.  Copies named
  // <file name>.manual-<stamp> in the backup folder beyond the newest
  // manual_keep are removed; nothing else is ever removed.
  //
  // A restore cannot replace the file while the program runs (it writes
  // its settings over the file on exit), so stage_restore () only puts
  // the chosen copy beside the backups as <file name>.pending-restore;
  // run () applies it at the next start, before the settings are read,
  // keeping the file it replaces as <file name>.replaced-<stamp>
  // (newest damaged_keep kept).  The settings file is overwritten
  // atomically, never moved away first.
  //
  int constexpr manual_keep {20};

  struct SaveResult
  {
    QString file;           // the copy, if made
    QString message;        // why not, if not made
    bool ok {false};
  };

  // a name for a copy made now: <file name>.manual-<stamp>
  QString suggested_copy_name (QString const& settings_path,
                               QDateTime const& now = QDateTime::currentDateTime ());

  SaveResult save_copy (QString const& settings_path, QString const& target_file);

  // daily backups, copies saved by hand and the files kept by a restore
  // (".replaced-"), in the backup folder, newest first
  QStringList restore_candidates (QString const& settings_path);

  // empty if staged, else why not (the copy must read correctly)
  QString stage_restore (QString const& settings_path, QString const& source_file);
  QString pending_restore_file (QString const& settings_path);
  // the file the staged restore was made from, if known
  QString pending_source (QString const& settings_path);
  bool restore_pending (QString const& settings_path);
  void cancel_restore (QString const& settings_path);
}

#endif
