#include "SettingsBackup.hpp"

#include <algorithm>
#include <functional>

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

namespace
{
  char const * const backup_folder = "backup";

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

  QString pending_path (QString const& settings_path)
  {
    return QDir {SettingsBackup::backup_directory (settings_path)}
      .absoluteFilePath (QFileInfo {settings_path}.fileName () + ".pending-restore");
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
  // old target is untouched if anything fails
  bool write_file (QString const& path, QByteArray const& bytes)
  {
    QSaveFile f {path};
    if (!f.open (QIODevice::WriteOnly)) return false;
    if (f.write (bytes) != bytes.size ()) {f.cancelWriting (); return false;}
    if (!f.commit ()) return false;
    // credentials live in these files
    QFile::setPermissions (path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
  }

  void prune (QStringList const& newest_first, int keep)
  {
    for (int i {std::max (keep, 1)}; i < newest_first.size (); ++i)
      {
        QFile::remove (newest_first[i]);
      }
  }

  QString newest_good (QStringList const& newest_first)
  {
    for (auto const& file : newest_first)
      {
        if (SettingsBackup::check (file).isEmpty ()) return file;
      }
    return {};
  }

  SettingsBackup::Result failure (QString const& message)
  {
    SettingsBackup::Result r;
    r.action = SettingsBackup::Result::Action::failed;
    r.message = message;
    return r;
  }

  SettingsBackup::Result restore (QString const& settings_path, QString const& why,
                                  QDateTime const& now)
  {
    using Action = SettingsBackup::Result::Action;
    SettingsBackup::Result r;
    auto const shown = native (settings_path);
    auto const good = newest_good (SettingsBackup::backups (settings_path));
    if (good.isEmpty ())
      {
        // Qt keeps whatever it can parse and writes that back over the file,
        // so keep a copy of the damaged file for repair by hand
        r.action = Action::damaged_no_backup;
        r.message = QString {"%1 cannot be used (%2) and no usable backup of it exists; "
                             "it was left as it is"}.arg (shown, why);
        QByteArray damaged_bytes;
        QDir const dir {SettingsBackup::backup_directory (settings_path)};
        auto const name = QFileInfo {settings_path}.fileName ();
        auto const copy = dir.absoluteFilePath (name + ".damaged-" + time_stamp (now));
        bool already_kept {false};
        for (auto const& earlier : damaged_copies (settings_path))
          {
            QByteArray earlier_bytes;
            if (read_stable (settings_path, &damaged_bytes) && read_stable (earlier, &earlier_bytes)
                && earlier_bytes == damaged_bytes)
              {
                already_kept = true;
                r.damaged_copy = earlier;
                break;
              }
          }
        if (!already_kept && read_stable (settings_path, &damaged_bytes) && dir.mkpath (".")
            && write_file (copy, damaged_bytes))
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
    QByteArray bytes;
    if (!read_stable (good, &bytes))
      {
        return failure (QString {"%1 cannot be used (%2); the backup %3 could not be read"}
                        .arg (shown, why, native (good)));
      }

    QFileInfo const settings {settings_path};
    QDir const dir {SettingsBackup::backup_directory (settings_path)};
    if (!dir.mkpath ("."))
      {
        return failure (QString {"%1 cannot be used (%2); cannot create \"%3\" to keep it"}
                        .arg (shown, why, native (dir.path ())));
      }
    auto const damaged = dir.absoluteFilePath (settings.fileName () + ".damaged-" + time_stamp (now));
    QFile::remove (damaged);    // same second as an earlier one
    // Keep a verified copy of the damaged file, but leave the file where
    // it is until the replacement is committed (write_file is atomic): the
    // settings path is never missing, even if the program or the PC stops
    // in between.
    QByteArray damaged_bytes, kept;
    if (!read_stable (settings_path, &damaged_bytes) || !write_file (damaged, damaged_bytes)
        || !read_stable (damaged, &kept) || kept != damaged_bytes)
      {
        QFile::remove (damaged);
        return failure (QString {"%1 cannot be used (%2); a copy of it could not be kept, "
                                 "so it was left as it is"}.arg (shown, why));
      }
    if (!write_file (settings_path, bytes))
      {
        QFile::remove (damaged);    // nothing was replaced
        return failure (QString {"%1 cannot be used (%2); restoring %3 failed"}
                        .arg (shown, why, native (good)));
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
    auto const why = SettingsBackup::check (pending);
    if (!why.isEmpty ())
      {
        QFile::remove (pending);
        return failure (QString {"The restore of %1 you asked for was not done: the staged "
                                 "copy cannot be used (%2); the file was left as it is"}
                        .arg (shown, why));
      }
    QByteArray bytes;
    if (!read_stable (pending, &bytes))
      {
        QFile::remove (pending);
        return failure (QString {"The restore of %1 you asked for was not done: the staged "
                                 "copy could not be read; try again from the dialog"}
                        .arg (shown));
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
        if (!read_stable (settings_path, &current) || !write_file (replaced, current)
            || !read_stable (replaced, &kept) || kept != current)
          {
            QFile::remove (replaced);
            QFile::remove (pending);
            return failure (QString {"The restore of %1 you asked for was not done: a copy of "
                                     "the current file could not be kept; the file was "
                                     "left as it is, try again from the dialog"}.arg (shown));
          }
      }
    if (!write_file (settings_path, bytes))
      {
        if (!replaced.isEmpty ()) QFile::remove (replaced);   // nothing was replaced
        QFile::remove (pending);
        return failure (QString {"The restore of %1 you asked for failed while writing; "
                                 "the file was left as it was, try again from the dialog"}
                        .arg (shown));
      }
    QFile::remove (pending);
    prune (replaced_copies (settings_path), SettingsBackup::damaged_keep);
    SettingsBackup::Result r;
    r.action = Action::restored_chosen;
    r.damaged_copy = replaced;
    r.message = replaced.isEmpty ()
      ? QString {"%1 was restored from the copy you chose"}.arg (shown)
      : QString {"%1 was restored from the copy you chose; the file it replaced was kept as %2"}
          .arg (shown, native (replaced));
    return r;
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
    if (bytes.isEmpty ()) return "it is empty";
    if (bytes.contains ('\0')) return "it contains NUL bytes";
    if (!bytes.endsWith ('\n')) return "it ends in the middle of a line";

    QSettings s {file, QSettings::IniFormat};
    auto const keys = s.allKeys ();       // forces the read
    if (QSettings::NoError != s.status ()) return "it is not a valid settings file";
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

  Result run (QString const& settings_path, QDateTime const& now, int keep)
  {
    Result r;
    // a restore the user asked for wins over everything else
    if (QFileInfo::exists (pending_path (settings_path)))
      {
        return apply_pending (settings_path, now);
      }
    if (!QFileInfo::exists (settings_path)) return r;  // first start, or removed on purpose

    auto const shown = native (settings_path);
    auto const why = check (settings_path);
    if (!why.isEmpty ()) return restore (settings_path, why, now);

    auto const existing = backups (settings_path);
    QFileInfo const settings {settings_path};
    QDir const dir {backup_directory (settings_path)};
    auto const target = dir.absoluteFilePath (settings.fileName () + '.' + date_stamp (now) + ".bak");

    if (existing.contains (target) && check (target).isEmpty ())
      {
        r.action = Result::Action::already_today;
        r.backup_file = target;
        r.message = QString {"%1: today's backup already exists"}.arg (shown);
        return r;
      }

    QByteArray bytes;
    if (!read_stable (settings_path, &bytes))
      {
        return failure (QString {"%1 was changing while it was read; no backup made"}.arg (shown));
      }

    auto const reference = newest_good (existing);
    if (!reference.isEmpty ())
      {
        QByteArray reference_bytes;
        if (read_stable (reference, &reference_bytes))
          {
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
              && reference_date.daysTo (now.date ()) >= stale_reference_days;
            if (bytes.size () * suspicious_ratio < reference_bytes.size ()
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
      }

    if (!dir.mkpath ("."))
      {
        return failure (QString {"No backup of %1: cannot create \"%2\""}
                        .arg (shown, native (dir.path ())));
      }
    if (!write_file (target, bytes))
      {
        return failure (QString {"No backup of %1: cannot write %2"}.arg (shown, native (target)));
      }
    QByteArray written;
    if (!read_stable (target, &written) || written != bytes)
      {
        QFile::remove (target);
        return failure (QString {"No backup of %1: the copy %2 did not read back correctly"}
                        .arg (shown, native (target)));
      }

    // only now that the new copy is in place and verified
    prune (backups (settings_path), keep);

    r.action = Result::Action::backed_up;
    r.backup_file = target;
    r.message = QString {"Backed up %1 to %2"}.arg (shown, native (target));
    return r;
  }

  SaveResult save_copy (QString const& settings_path, QString const& folder,
                        QDateTime const& now, Naming naming)
  {
    SaveResult r;
    r.folder = folder;
    auto const shown = native (settings_path);
    if (!QFileInfo::exists (settings_path))
      {
        r.message = QString {"%1 does not exist"}.arg (shown);
        return r;
      }
    auto const why = check (settings_path);
    if (!why.isEmpty ())
      {
        r.message = QString {"%1 was not saved: %2"}.arg (shown, why);
        return r;
      }
    QByteArray bytes;
    if (!read_stable (settings_path, &bytes))
      {
        r.message = QString {"%1 was changing while it was read; try again"}.arg (shown);
        return r;
      }
    QDir const dir {folder};
    // mkpath fails on a folder that exists but is a drive root (E:\)
    if (folder.isEmpty ())
      {
        r.message = "no folder was given";
        return r;
      }
    if (!dir.exists () && !dir.mkpath ("."))
      {
        r.message = QString {"the folder \"%1\" does not exist and could not be created "
                             "(is the drive connected?)"}.arg (native (folder));
        return r;
      }
    auto const name = QFileInfo {settings_path}.fileName ();
    auto const target = Naming::rolling == naming
      ? dir.absoluteFilePath (name + ".saved")
      : dir.absoluteFilePath (name + ".manual-" + time_stamp (now));
    QString staged;     // rolling: the new copy, written and verified first
    if (Naming::rolling == naming)
      {
        // at most two files: the copy being replaced becomes the previous
        // one - but only a copy that reads correctly, so a good previous
        // copy is never replaced by a bad one
        auto const previous = dir.absoluteFilePath (name + ".saved-previous");
        QByteArray old;
        bool const have_old = QFileInfo::exists (target) && check (target).isEmpty ()
          && read_stable (target, &old);
        if (have_old && old == bytes)
          {
            // nothing new to keep: leave both files alone
            r.file = target;
            r.ok = true;
            r.unchanged = true;
            return r;
          }
        // The new copy goes to a temporary file first and is read back. Only
        // when that has worked is anything moved, so a failure here (a full
        // or write-protected drive) leaves both existing generations as
        // they are.
        staged = target + ".new";
        QFile::remove (staged);
        QByteArray staged_bytes;
        if (!write_file (staged, bytes) || !read_stable (staged, &staged_bytes)
            || staged_bytes != bytes)
          {
            QFile::remove (staged);
            r.message = QString {"cannot write %1 (is the drive full or write-protected?)"}
              .arg (native (target));
            return r;
          }
        if (have_old)
          {
            auto const made = QFileInfo {target}.lastModified ();
            if (!write_file (previous, old))
              {
                QFile::remove (staged);
                r.message = QString {"cannot write %1"}.arg (native (previous));
                return r;
              }
            // show when that version was saved, not when it was moved
            QFile stamp {previous};
            if (stamp.open (QIODevice::ReadWrite))
              {
                stamp.setFileTime (made, QFileDevice::FileModificationTime);
              }
          }
      }
    if (!write_file (target, bytes))
      {
        r.message = QString {"cannot write %1 (is the drive full or write-protected?)"}
          .arg (native (target));
        if (!staged.isEmpty ())
          {
            // the verified new copy stays, the older ones are untouched
            r.message += QString {"; the new copy is kept as %1"}.arg (native (staged));
          }
        return r;
      }
    QByteArray written;
    if (!read_stable (target, &written) || written != bytes)
      {
        QFile::remove (target);
        r.message = QString {"the copy %1 did not read back correctly"}.arg (native (target));
        return r;
      }
    if (!staged.isEmpty ()) QFile::remove (staged);
    r.file = target;
    r.ok = true;
    if (Naming::timestamped == naming
        && QFileInfo {folder}.absoluteFilePath () == QFileInfo {backup_directory (settings_path)}.absoluteFilePath ())
      {
        prune (manual_copies (settings_path), manual_keep);
      }
    return r;
  }

  QStringList restore_candidates (QString const& settings_path)
  {
    QStringList all = backups (settings_path) + manual_copies (settings_path)
      + saved_copies_in (settings_path, backup_directory (settings_path));
    std::sort (all.begin (), all.end (), [] (QString const& a, QString const& b)
               {
                 return QFileInfo {a}.lastModified () > QFileInfo {b}.lastModified ();
               });
    return all;
  }

  QStringList saved_copies_in (QString const& settings_path, QString const& folder)
  {
    QStringList result;
    if (folder.isEmpty () || !QDir {folder}.exists ()) return result;
    QDir const dir {folder};
    auto const name = QFileInfo {settings_path}.fileName ();
    for (auto const& suffix : {QString {".saved"}, QString {".saved-previous"}})
      {
        auto const file = dir.absoluteFilePath (name + suffix);
        if (QFileInfo::exists (file)) result << file;
      }
    return result;
  }

  QString pending_restore_file (QString const& settings_path)
  {
    return pending_path (settings_path);
  }

  bool restore_pending (QString const& settings_path)
  {
    return QFileInfo::exists (pending_path (settings_path));
  }

  void cancel_restore (QString const& settings_path)
  {
    QFile::remove (pending_path (settings_path));
  }

  QString stage_restore (QString const& settings_path, QString const& source_file)
  {
    auto const why = check (source_file);
    if (!why.isEmpty ())
      {
        return QString {"%1 cannot be used: %2"}.arg (native (source_file), why);
      }
    QByteArray bytes;
    if (!read_stable (source_file, &bytes))
      {
        return QString {"%1 could not be read"}.arg (native (source_file));
      }
    QDir const dir {backup_directory (settings_path)};
    if (!dir.mkpath ("."))
      {
        return QString {"cannot create \"%1\""}.arg (native (dir.path ()));
      }
    auto const pending = pending_path (settings_path);
    if (!write_file (pending, bytes))
      {
        return QString {"cannot write %1"}.arg (native (pending));
      }
    QByteArray written;
    if (!read_stable (pending, &written) || written != bytes)
      {
        QFile::remove (pending);
        return QString {"the staged copy did not read back correctly"};
      }
    return {};
  }
}
