#include "SettingsBackup.hpp"

#include <algorithm>
#include <functional>
#include <memory>

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryFile>
#include <QUuid>

namespace
{
#if defined(Q_OS_WIN)
  // %LOCALAPPDATA%\WSJT-X is the program's own folder
  char const * const backup_folder = "backup";
#else
  // ~/.config and ~/Library/Preferences are shared with other programs
  char const * const backup_folder = "WSJT-X-backup";
#endif

  QString native (QString const& path)
  {
    return QDir::toNativeSeparators (path);
  }

  QString date_stamp (QDateTime const& when)
  {
    return QLocale::c ().toString (when.date (), "yyyyMMdd");
  }

  QString time_stamp (QDateTime const& when)
  {
    return QLocale::c ().toString (when, "yyyyMMdd-HHmmss");
  }

  // files of the form <settings file name><suffix pattern> in the
  // backup folder, newest (largest date) first
  QStringList matching_in (QString const& folder, QString const& settings_path,
                           QString const& suffix_pattern)
  {
    QFileInfo const settings {settings_path};
    QDir const dir {folder};
    QRegularExpression const re {'^' + QRegularExpression::escape (settings.fileName ())
                                 + suffix_pattern + '$'};
    auto names = dir.entryList (QDir::Files | QDir::NoDotAndDotDot);
    QStringList result;
    for (auto const& name : names)
      {
        if (re.match (name).hasMatch ()) result << name;
      }
    // the date is part of the name, so name order is date order
    std::sort (result.begin (), result.end (), std::greater<QString> {});
    for (auto& name : result) name = dir.absoluteFilePath (name);
    return result;
  }

  QStringList matching (QString const& settings_path, QString const& suffix_pattern)
  {
    return matching_in (SettingsBackup::backup_directory (settings_path), settings_path,
                        suffix_pattern);
  }

  QStringList damaged_copies (QString const& settings_path)
  {
    return matching (settings_path, R"(\.damaged-\d{8}-\d{6})");
  }

  QStringList replaced_copies (QString const& settings_path)
  {
    return matching (settings_path, R"(\.replaced-\d{8}-\d{6})");
  }

  QStringList manual_copies (QString const& settings_path)
  {
    return matching (settings_path, R"(\.manual-\d{8}-\d{6})");
  }

  // When a copy was made, from its name.  A daily backup has only a date;
  // its time of day comes from the file's own modification time when that
  // is on the same date (it is the moment the backup was written), so a
  // backup made at 17:00 sorts after a copy saved by hand at noon.  If the
  // modification time is of another date (the file was copied or restored
  // later) the backup counts as midnight.
  QString candidate_key (QString const& settings_path, QString const& file)
  {
    auto const name = QFileInfo {file}.fileName ().mid (QFileInfo {settings_path}.fileName ().size ());
    static QRegularExpression const re {R"((\d{8})(?:-(\d{6}))?)"};
    auto const m = re.match (name);
    if (!m.hasMatch ()) return {};
    QString time {m.captured (2)};
    if (time.isEmpty ())
      {
        auto const modified = QFileInfo {file}.lastModified ();
        time = modified.isValid () && date_stamp (modified) == m.captured (1)
          ? QLocale::c ().toString (modified.time (), "HHmmss")
          : QString {"000000"};
      }
    return m.captured (1) + '-' + time;
  }

  QStringList newest_first (QString const& settings_path, QStringList list)
  {
    std::sort (list.begin (), list.end (), [&settings_path] (QString const& a, QString const& b)
               {
                 auto const ka = candidate_key (settings_path, a);
                 auto const kb = candidate_key (settings_path, b);
                 return ka != kb ? ka > kb : a > b;
               });
    return list;
  }

  // what automatic recovery may use: daily backups and copies saved by hand
  QStringList recovery_candidates (QString const& settings_path)
  {
    return newest_first (settings_path,
                         SettingsBackup::backups (settings_path) + manual_copies (settings_path));
  }

  QString pending_path (QString const& settings_path)
  {
    return QDir {SettingsBackup::backup_directory (settings_path)}
      .absoluteFilePath (QFileInfo {settings_path}.fileName () + ".pending-restore");
  }

  // names the copy a staged restore was made from
  QString pending_source_path (QString const& settings_path)
  {
    return pending_path (settings_path) + ".from";
  }

  void clear_pending (QString const& settings_path)
  {
    QFile::remove (pending_path (settings_path));
    QFile::remove (pending_source_path (settings_path));
  }

  // Read a file and make sure it did not change while we read it (an
  // external writer may be at work); one retry.
  bool read_stable (QString const& path, QByteArray * bytes)
  {
    for (int attempt {0}; attempt < 2; ++attempt)
      {
        QFileInfo const before {path};
        QFile f {path};
        if (!f.open (QIODevice::ReadOnly)) return false;
        *bytes = f.readAll ();
        bool const read_ok {QFileDevice::NoError == f.error ()};
        f.close ();
        QFileInfo const after {path};
        if (read_ok
            && bytes->size () == before.size ()
            && after.size () == before.size ()
            && after.lastModified () == before.lastModified ())
          {
            return true;
          }
      }
    return false;
  }

  // atomic: temporary file next to the target, renamed on commit; the
  // old target is untouched if anything fails.  The settings hold
  // credentials: with owner_only the temporary file is made private
  // BEFORE any byte is written to it (QSaveFile creates it with the
  // process umask, 0644 under the usual one) and the copy is not made if
  // that fails or the final file turns out not to be private.  Without it
  // (the live settings file, a thumb drive that has no permissions) the
  // restriction is applied if the file system allows it.
  bool write_file (QString const& path, QByteArray const& bytes, bool owner_only)
  {
    constexpr auto private_mode = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    QSaveFile f {path};
    if (!f.open (QIODevice::WriteOnly)) return false;
    bool const private_before = f.setPermissions (private_mode);
    if (owner_only && !private_before)
      {
        f.cancelWriting ();
        return false;
      }
    if (f.write (bytes) != bytes.size ()) {f.cancelWriting (); return false;}
    if (!f.commit ()) return false;
    if (!QFile::setPermissions (path, private_mode) && owner_only)
      {
        QFile::remove (path);
        return false;
      }
    return true;
  }

  void prune (QStringList const& newest_first, int keep)
  {
    for (int i {std::max (keep, 1)}; i < newest_first.size (); ++i)
      {
        QFile::remove (newest_first[i]);
      }
  }

  // A private copy of some settings bytes, read with a QSettings of its
  // own.  QSettings caches what it read by file name: validating the
  // real file with a plain QSettings left text decoded without the
  // program's UTF-8 codec in that cache (Montreal with an acute e came
  // back garbled for the program's own settings), and a file reported
  // malformed by the first QSettings was accepted by the next one on the
  // same name.  A new name each time, and the program's codec, avoid both.
  class Snapshot
  {
  public:
    Snapshot (QByteArray const& bytes, QString const& fallback_dir)
    {
      for (auto const& dir : {QDir::tempPath (), fallback_dir})
        {
          if (dir.isEmpty ()) continue;
          temp_.reset (new QTemporaryFile {QDir {dir}.absoluteFilePath ("WSJT-X-check-XXXXXX.ini")});
          if (temp_->open ())
            {
              ok_ = bytes.size () == temp_->write (bytes) && temp_->flush ();
              temp_->close ();
              if (ok_) break;
            }
        }
      if (ok_)
        {
          settings_.reset (new QSettings {temp_->fileName (), QSettings::IniFormat});
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
          settings_->setIniCodec ("UTF-8");
#endif
        }
    }
    bool ok () const {return ok_;}
    QSettings * settings () const {return settings_.get ();}

  private:
    std::unique_ptr<QTemporaryFile> temp_;
    std::unique_ptr<QSettings> settings_;    // destroyed before temp_
    bool ok_ {false};
  };

  QString check_bytes (QByteArray const& bytes, QString const& fallback_dir)
  {
    if (bytes.isEmpty ()) return "it is empty";
    if (bytes.contains ('\0')) return "it contains NUL bytes";
    if (!bytes.endsWith ('\n')) return "it ends in the middle of a line";

    Snapshot snapshot {bytes, fallback_dir};
    if (!snapshot.ok ()) return "it could not be checked (no temporary file can be made)";
    auto const keys = snapshot.settings ()->allKeys ();       // forces the read
    if (QSettings::NoError != snapshot.settings ()->status ()) return "it is not a valid settings file";
    for (auto const& key : keys)
      {
        if (key.startsWith ("Configuration/") || key.startsWith ("Common/")
            || key.startsWith ("MultiSettings/"))
          {
            return {};
          }
      }
    return "it holds no WSJT-X settings";
  }

  // Read a file once and check those very bytes; whoever uses the file
  // uses these bytes, never a second read of the path (a sync client may
  // replace the file in between).  Returns why not, or nothing if good.
  QString read_checked (QString const& file, QByteArray * bytes)
  {
    if (!read_stable (file, bytes)) return "it cannot be read";
    return check_bytes (*bytes, QFileInfo {file}.absolutePath ());
  }

  // the newest file that passes the check, with the bytes that passed
  struct Good
  {
    QString file;
    QByteArray bytes;
  };

  Good newest_good (QStringList const& newest_first)
  {
    for (auto const& file : newest_first)
      {
        Good g;
        if (read_checked (file, &g.bytes).isEmpty ())
          {
            g.file = file;
            return g;
          }
      }
    return {};
  }

  SettingsBackup::Result failure (QString const& message,
                                  SettingsBackup::Result::Action action = SettingsBackup::Result::Action::failed)
  {
    SettingsBackup::Result r;
    r.action = action;
    r.message = message;
    return r;
  }

  // damaged_bytes = the bytes of the settings file that failed the check
  // (kept as they were checked, not read again)
  SettingsBackup::Result restore (QString const& settings_path, QString const& why,
                                  QByteArray const& damaged_bytes, QDateTime const& now)
  {
    using Action = SettingsBackup::Result::Action;
    SettingsBackup::Result r;
    auto const shown = native (settings_path);
    auto const found = newest_good (recovery_candidates (settings_path));
    auto const& good = found.file;
    if (good.isEmpty ())
      {
        // Qt keeps whatever it can parse and writes that back over the file,
        // so keep a copy of the damaged file for repair by hand
        r.action = Action::damaged_no_backup;
        r.message = QString {"%1 cannot be used (%2) and no usable backup of it exists; "
                             "it was left as it is"}.arg (shown, why);
        QDir const dir {SettingsBackup::backup_directory (settings_path)};
        auto const name = QFileInfo {settings_path}.fileName ();
        auto const copy = dir.absoluteFilePath (name + ".damaged-" + time_stamp (now));
        bool already_kept {false};
        for (auto const& earlier : damaged_copies (settings_path))
          {
            QByteArray earlier_bytes;
            if (read_stable (earlier, &earlier_bytes) && earlier_bytes == damaged_bytes)
              {
                already_kept = true;
                r.damaged_copy = earlier;
                break;
              }
          }
        if (!already_kept && dir.mkpath (".")
            && write_file (copy, damaged_bytes, true))
          {
            r.damaged_copy = copy;
            prune (damaged_copies (settings_path), SettingsBackup::damaged_keep);
          }
        if (!r.damaged_copy.isEmpty ())
          {
            r.message += QString {"; a copy of it was kept as %1"}.arg (native (r.damaged_copy));
          }
        return r;
      }
    auto const& bytes = found.bytes;      // exactly what passed the check

    QFileInfo const settings {settings_path};
    QDir const dir {SettingsBackup::backup_directory (settings_path)};
    if (!dir.mkpath ("."))
      {
        return failure (QString {"%1 cannot be used (%2); cannot create \"%3\" to keep it"}
                        .arg (shown, why, native (dir.path ())), Action::restore_failed);
      }
    auto const damaged = dir.absoluteFilePath (settings.fileName () + ".damaged-" + time_stamp (now));
    QFile::remove (damaged);    // same second as an earlier one
    // Keep a verified copy of the damaged file, but leave the file where
    // it is until the replacement is committed (write_file is atomic): the
    // settings path is never missing, even if the program or the PC stops
    // in between.
    QByteArray kept;
    if (!write_file (damaged, damaged_bytes, true)
        || !read_stable (damaged, &kept) || kept != damaged_bytes)
      {
        QFile::remove (damaged);
        return failure (QString {"%1 cannot be used (%2); a copy of it could not be kept, "
                                 "so it was left as it is"}.arg (shown, why), Action::restore_failed);
      }
    if (!write_file (settings_path, bytes, false))
      {
        // the damaged file stays where it is and may be rewritten by Qt:
        // the copy just made is then the only original, so it is kept
        return failure (QString {"%1 cannot be used (%2); restoring %3 failed; the damaged "
                                 "file was kept as %4"}
                        .arg (shown, why, native (good), native (damaged)), Action::restore_failed);
      }
    prune (damaged_copies (settings_path), SettingsBackup::damaged_keep);
    r.action = Action::restored;
    r.backup_file = good;
    r.damaged_copy = damaged;
    r.message = QString {"%1 could not be read (%2); restored from %3; the damaged file "
                         "was kept as %4"}.arg (shown, why, native (good), native (damaged));
    return r;
  }

  // a restore the user staged in the dialog; the settings file itself
  // is only touched once the staged copy has been read and checked again
  SettingsBackup::Result apply_pending (QString const& settings_path, QDateTime const& now)
  {
    using Action = SettingsBackup::Result::Action;
    auto const shown = native (settings_path);
    auto const pending = pending_path (settings_path);
    QByteArray bytes;      // read once; these are the bytes checked and applied
    auto const why = read_checked (pending, &bytes);
    if (!why.isEmpty ())
      {
        clear_pending (settings_path);
        return failure (QString {"The restore of %1 you asked for was not done: the staged "
                                 "copy cannot be used (%2); the file was left as it is"}
                        .arg (shown, why), Action::restore_failed);
      }
    QString replaced;
    if (QFileInfo::exists (settings_path))
      {
        QDir const dir {SettingsBackup::backup_directory (settings_path)};
        replaced = dir.absoluteFilePath (QFileInfo {settings_path}.fileName ()
                                         + ".replaced-" + time_stamp (now));
        QFile::remove (replaced);
        // keep a verified copy, but leave the file itself in place until the
        // staged copy is committed over it (see restore ())
        QByteArray current, kept;
        if (!read_stable (settings_path, &current) || !write_file (replaced, current, true)
            || !read_stable (replaced, &kept) || kept != current)
          {
            QFile::remove (replaced);
            clear_pending (settings_path);
            return failure (QString {"The restore of %1 you asked for was not done: a copy of "
                                     "the current file could not be kept; the file was "
                                     "left as it is, try again from the dialog"}.arg (shown), Action::restore_failed);
          }
      }
    if (!write_file (settings_path, bytes, false))
      {
        clear_pending (settings_path);
        return failure (QString {"The restore of %1 you asked for failed while writing; "
                                 "the file was left as it was, try again from the dialog"}
                        .arg (shown), Action::restore_failed);
      }
    // The restore is done. If the staged copy cannot be removed it would be
    // applied again at the next start and wipe out what is changed in
    // between: empty it instead (an empty copy is refused), and say so if
    // that fails too.
    QFile::remove (pending_source_path (settings_path));
    QString stuck;
    if (!QFile::remove (pending) && QFileInfo::exists (pending))
      {
        QFile f {pending};
        if (!f.open (QIODevice::WriteOnly | QIODevice::Truncate)) stuck = pending;
      }
    prune (replaced_copies (settings_path), SettingsBackup::damaged_keep);
    SettingsBackup::Result r;
    r.action = Action::restored_chosen;
    r.damaged_copy = replaced;
    r.message = replaced.isEmpty ()
      ? QString {"%1 was restored from the copy you chose"}.arg (shown)
      : QString {"%1 was restored from the copy you chose; the file it replaced was kept as %2"}
          .arg (shown, native (replaced));
    if (!stuck.isEmpty ())
      {
        r.message += QString {"; %1 could not be removed and may be applied again at the next "
                              "start: delete it"}.arg (native (stuck));
      }
    return r;
  }

  // the daily backup of a file that has been checked and found good
  // bytes = the settings file as it was checked; they are what is copied
  SettingsBackup::Result make_backup (QString const& settings_path, QByteArray const& bytes,
                                      QDateTime const& now, int keep)
  {
    using Result = SettingsBackup::Result;
    Result r;
    auto const shown = native (settings_path);
    auto const existing = SettingsBackup::backups (settings_path);
    QFileInfo const settings {settings_path};
    QDir const dir {SettingsBackup::backup_directory (settings_path)};
    auto const target = dir.absoluteFilePath (settings.fileName () + '.' + date_stamp (now) + ".bak");

    if (existing.contains (target) && SettingsBackup::check (target).isEmpty ())
      {
        r.action = Result::Action::already_today;
        r.backup_file = target;
        r.message = QString {"%1: today's backup already exists"}.arg (shown);
        return r;
      }

    auto const newest = newest_good (existing);
    auto const& reference = newest.file;
    if (!reference.isEmpty ())
      {
        auto const& reference_bytes = newest.bytes;
        if (bytes == reference_bytes)
          {
            r.action = Result::Action::unchanged;
            r.backup_file = reference;
            r.message = QString {"%1 is the same as the newest backup %2; no backup made"}
              .arg (shown, native (reference));
            return r;
          }
        // a much smaller file is not trusted for a few days; after that
        // the shrink is taken as deliberate (configurations deleted) and
        // the file becomes the new reference, so backups never stay
        // off for good
        auto const reference_date = QDate::fromString (
          QFileInfo {reference}.fileName ().section ('.', -2, -2), "yyyyMMdd");
        bool const reference_is_stale = reference_date.isValid ()
          && reference_date.daysTo (now.date ()) >= SettingsBackup::stale_reference_days;
        if (bytes.size () * SettingsBackup::suspicious_ratio < reference_bytes.size ()
            && !reference_is_stale)
          {
            r.action = Result::Action::suspicious;
            r.backup_file = reference;
            r.message = QString {"%1 is much smaller (%2 bytes) than the newest backup %3 "
                                 "(%4 bytes); no backup made, older backups kept"}
              .arg (shown).arg (bytes.size ()).arg (native (reference)).arg (reference_bytes.size ());
            return r;
          }
      }

    if (!dir.mkpath ("."))
      {
        return failure (QString {"No backup of %1: cannot create \"%2\""}
                        .arg (shown, native (dir.path ())));
      }
    if (!write_file (target, bytes, true))
      {
        return failure (QString {"No backup of %1: cannot write %2 (owner-only)"}
                        .arg (shown, native (target)));
      }
    QByteArray written;
    if (!read_stable (target, &written) || written != bytes)
      {
        QFile::remove (target);
        return failure (QString {"No backup of %1: the copy %2 did not read back correctly"}
                        .arg (shown, native (target)));
      }

    // only now that the new copy is in place and verified
    prune (SettingsBackup::backups (settings_path), keep);

    r.action = Result::Action::backed_up;
    r.backup_file = target;
    r.message = QString {"Backed up %1 to %2"}.arg (shown, native (target));
    return r;
  }

  // everything except a staged restore
  SettingsBackup::Result run_normal (QString const& settings_path, QDateTime const& now, int keep)
  {
    SettingsBackup::Result r;
    if (!QFileInfo::exists (settings_path)) return r;  // first start, or removed on purpose
    QByteArray bytes;
    if (!read_stable (settings_path, &bytes))
      {
        // locked or being rewritten: nothing is judged, nothing is touched
        return failure (QString {"%1 could not be read steadily (is another program writing it?); "
                                 "it was left as it is"}.arg (native (settings_path)));
      }
    auto const why = check_bytes (bytes, QFileInfo {settings_path}.absolutePath ());
    if (!why.isEmpty ()) return restore (settings_path, why, bytes, now);
    return make_backup (settings_path, bytes, now, keep);
  }
}

namespace SettingsBackup
{
  QString backup_directory (QString const& settings_path)
  {
    return QFileInfo {settings_path}.absoluteDir ().absoluteFilePath (backup_folder);
  }

  QStringList backups (QString const& settings_path)
  {
    return matching (settings_path, R"(\.\d{8}\.bak)");
  }

  QString check (QString const& file)
  {
    QByteArray bytes;
    if (!read_stable (file, &bytes)) return "it cannot be read";
    return check_bytes (bytes, QFileInfo {file}.absolutePath ());
  }

  bool file_holds_value (QString const& file, QString const& key_suffix, QString const& value)
  {
    QByteArray bytes;
    if (!read_stable (file, &bytes)) return false;
    Snapshot snapshot {bytes, QFileInfo {file}.absolutePath ()};
    if (!snapshot.ok ()) return false;
    auto * s = snapshot.settings ();
    for (auto const& key : s->allKeys ())
      {
        if (key.endsWith (key_suffix) && s->value (key).toString () == value) return true;
      }
    return false;
  }

  bool sync_current_settings (QSettings& settings)
  {
    // QSettings retains an earlier error status even after a successful write.
    auto const stamp = QUuid::createUuid ().toString (QUuid::WithoutBraces);
    settings.setValue ("SettingsBackup/FlushStamp", stamp);
    settings.sync ();
    return file_holds_value (settings.fileName (), "SettingsBackup/FlushStamp", stamp);
  }

  Result run (QString const& settings_path, QDateTime const& now, int keep)
  {
    // a restore the user asked for wins over everything else
    if (!QFileInfo::exists (pending_path (settings_path)))
      {
        return run_normal (settings_path, now, keep);
      }
    auto const pending_result = apply_pending (settings_path, now);
    if (Result::Action::restored_chosen == pending_result.action) return pending_result;

    // The staged copy was refused or could not be applied: go on as if none
    // had been staged, so a damaged settings file is still repaired, and
    // report the refusal as well.
    auto r = run_normal (settings_path, now, keep);
    r.message = r.message.isEmpty () ? pending_result.message
      : pending_result.message + "; " + r.message;
    if (!r.needs_attention () || r.action == Result::Action::failed) r.action = pending_result.action;
    return r;
  }

  Result run_at_exit (QString const& settings_path, QDateTime const& now, int keep)
  {
    Result r;
    auto const shown = native (settings_path);
    if (QFileInfo::exists (pending_path (settings_path)))
      {
        r.message = QString {"%1: a restore is waiting, no backup made at exit"}.arg (shown);
        return r;
      }
    if (!QFileInfo::exists (settings_path)) return r;
    QByteArray bytes;
    auto const why = read_checked (settings_path, &bytes);
    if (!why.isEmpty ())
      {
        r.message = QString {"%1 cannot be used (%2); no backup made at exit"}.arg (shown, why);
        return r;
      }
    return make_backup (settings_path, bytes, now, keep);
  }

  QString suggested_copy_name (QString const& settings_path, QDateTime const& now)
  {
    return QFileInfo {settings_path}.fileName () + ".manual-" + time_stamp (now);
  }

  SaveResult save_copy (QString const& settings_path, QString const& target_file)
  {
    SaveResult r;
    auto const shown = native (settings_path);
    if (target_file.isEmpty ())
      {
        r.message = "no file name was given";
        return r;
      }
    if (!QFileInfo::exists (settings_path))
      {
        r.message = QString {"%1 does not exist"}.arg (shown);
        return r;
      }
    QFileInfo const target_info {target_file};
    if (target_info == QFileInfo {settings_path})
      {
        r.message = "a copy cannot be written over the settings file itself";
        return r;
      }
    QByteArray bytes;      // read once: the bytes checked are the bytes copied
    auto const why = read_checked (settings_path, &bytes);
    if (!why.isEmpty ())
      {
        r.message = QString {"%1 was not saved: %2"}.arg (shown, why);
        return r;
      }
    auto const folder = target_info.absolutePath ();
    QDir const dir {folder};
    // mkpath fails on a folder that exists but is a drive root (E:\)
    if (!dir.exists () && !dir.mkpath ("."))
      {
        r.message = QString {"the folder \"%1\" does not exist and could not be created "
                             "(is the drive connected?)"}.arg (native (folder));
        return r;
      }
    bool const in_default = QFileInfo {folder} == QFileInfo {backup_directory (settings_path)};
    if (!write_file (target_file, bytes, in_default))
      {
        r.message = QString {"cannot write %1 (is the drive full or write-protected?)"}
          .arg (native (target_file));
        return r;
      }
    QByteArray written;
    if (!read_stable (target_file, &written) || written != bytes)
      {
        QFile::remove (target_file);
        r.message = QString {"the copy %1 did not read back correctly"}.arg (native (target_file));
        return r;
      }
    r.file = target_file;
    r.ok = true;
    if (in_default) prune (manual_copies (settings_path), manual_keep);
    return r;
  }

  QStringList restore_candidates (QString const& settings_path)
  {
    return newest_first (settings_path,
                         backups (settings_path) + manual_copies (settings_path)
                         + replaced_copies (settings_path));
  }

  QString pending_restore_file (QString const& settings_path)
  {
    return pending_path (settings_path);
  }

  QString pending_source (QString const& settings_path)
  {
    QFile f {pending_source_path (settings_path)};
    if (!f.open (QIODevice::ReadOnly)) return {};
    return QString::fromUtf8 (f.readAll ()).trimmed ();
  }

  bool restore_pending (QString const& settings_path)
  {
    return QFileInfo::exists (pending_path (settings_path));
  }

  void cancel_restore (QString const& settings_path)
  {
    clear_pending (settings_path);
  }

  QString stage_restore (QString const& settings_path, QString const& source_file)
  {
    QByteArray bytes;      // read once: the bytes checked are the bytes staged
    auto const why = read_checked (source_file, &bytes);
    if (!why.isEmpty ())
      {
        return QString {"%1 cannot be used: %2"}.arg (native (source_file), why);
      }
    QDir const dir {backup_directory (settings_path)};
    if (!dir.mkpath ("."))
      {
        return QString {"cannot create \"%1\""}.arg (native (dir.path ()));
      }
    auto const pending = pending_path (settings_path);
    if (!write_file (pending, bytes, true))
      {
        return QString {"cannot write %1"}.arg (native (pending));
      }
    QByteArray written;
    if (!read_stable (pending, &written) || written != bytes)
      {
        QFile::remove (pending);
        return QString {"the staged copy did not read back correctly"};
      }
    // best effort: only for the dialog to name the queued copy
    QFile from {pending_source_path (settings_path)};
    if (from.open (QIODevice::WriteOnly | QIODevice::Truncate))
      {
        from.write (QFileInfo {source_file}.absoluteFilePath ().toUtf8 ());
      }
    return {};
  }
}
