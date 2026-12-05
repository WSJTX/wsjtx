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
    if (!QFile::rename (settings_path, damaged))
      {
        return failure (QString {"%1 cannot be used (%2); it could not be moved aside"}
                        .arg (shown, why));
      }
    if (!write_file (settings_path, bytes))
      {
        QFile::remove (settings_path);
        QFile::rename (damaged, settings_path); // put back what was there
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
            if (bytes.size () * suspicious_ratio < reference_bytes.size ())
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
}
