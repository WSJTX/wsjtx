#ifndef SETTINGS_BACKUP_HPP__
#define SETTINGS_BACKUP_HPP__

#include <QDateTime>
#include <QString>
#include <QStringList>

//
// SettingsBackup - a daily, versioned copy of the settings (.ini) file
//
// run () is called once at start-up, BEFORE QSettings first reads the
// file (QSettings merges whatever it manages to parse and writes it
// back, so a damaged file that loads is saved over the original within
// the session).
//
//  * A file that reads correctly is copied to
//    <folder of the file>/backup/<file name>.<yyyyMMdd>.bak, at most
//    one copy a day, none if the content equals the newest good backup.
//    The copy is written to a temporary name and renamed into place
//    (QSaveFile), read back and compared; only then are the oldest
//    copies removed, so the newest `keep` copies always survive a
//    failed attempt.  Backups are owner-readable only (the file holds
//    passwords and API keys).
//  * A file that is much smaller than the newest good backup is not
//    backed up (it is not trusted) and no old backup is removed, but it
//    is not restored either: deleting a configuration can legitimately
//    shrink it.  When the newest backup is stale_reference_days or more
//    old, the smaller file is taken as deliberate and backed up, so a
//    real deletion does not switch the daily backup off for good.
//  * A file that cannot be read (empty, cut off in the middle of a
//    line, NUL bytes, QSettings format error, none of WSJT-X's groups
//    in it) is kept as <file name>.damaged-<yyyyMMdd-HHmmss> and
//    replaced by the newest backup that reads correctly.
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
        failed              // could not back up or restore, file untouched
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
        || Action::failed == action;
    }
  };

  // folder holding the backups of a settings file
  QString backup_directory (QString const& settings_path);

  // the backups of a settings file, newest first
  QStringList backups (QString const& settings_path);

  // empty if the file reads correctly, else the reason it does not
  QString check (QString const& file);

  Result run (QString const& settings_path,
              QDateTime const& now = QDateTime::currentDateTime (),
              int keep = default_keep);

  //
  // Manual save and restore (the "Settings backup" dialog)
  //
  // save_copy () writes the settings file, as it is on disk now, to
  // <folder>/<file name>.manual-<yyyyMMdd-HHmmss>.  The caller flushes
  // the program's settings to the file first.  A file that does not
  // read correctly is refused (a bad copy is worse than none).  The
  // copy is written atomically, read back and compared.  Copies in the
  // default folder (backup_directory) beyond the newest manual_keep
  // manual ones are removed; automatic daily copies are never touched,
  // and nothing is ever removed from another folder.
  //
  // A restore cannot replace the file while the program runs (it writes
  // its settings over the file on exit), so stage_restore () only puts
  // the chosen copy beside the backups as <file name>.pending-restore;
  // run () applies it at the next start, before the settings are read,
  // keeping the file it replaces as <file name>.replaced-<stamp>
  // (newest damaged_keep kept).
  //
  int constexpr manual_keep {20};

  struct SaveResult
  {
    QString folder;         // where it was meant to go
    QString file;           // the copy, if made
    QString message;        // why not, if not made
    bool ok {false};
    bool unchanged {false}; // rolling: already identical to the newest copy, nothing written
  };

  // rolling (what the dialog uses, for the default folder and any other):
  // at most two files, <file name>.saved and the copy it replaced,
  // <file name>.saved-previous; a good copy always remains.  A save that
  // is identical to the newest copy changes nothing (the previous copy
  // stays an older version); the previous copy keeps the modification
  // time of the copy it was made from.
  // timestamped: <file name>.manual-<stamp>, the newest manual_keep kept in
  // the default folder (older versions made these; still listed).
  enum class Naming {timestamped, rolling};

  SaveResult save_copy (QString const& settings_path, QString const& folder,
                        QDateTime const& now = QDateTime::currentDateTime (),
                        Naming naming = Naming::timestamped);

  // automatic and manual copies in the default folder, newest first
  QStringList restore_candidates (QString const& settings_path);

  // the rolling copies (.saved newest, then .saved-previous) found in
  // another folder, if any
  QStringList saved_copies_in (QString const& settings_path, QString const& folder);

  // empty if staged, else why not (the copy must read correctly)
  QString stage_restore (QString const& settings_path, QString const& source_file);
  QString pending_restore_file (QString const& settings_path);
  bool restore_pending (QString const& settings_path);
  void cancel_restore (QString const& settings_path);
}

#endif
