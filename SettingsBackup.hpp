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
//    shrink it.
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
}

#endif
