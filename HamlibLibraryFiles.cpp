#include "HamlibLibraryFiles.hpp"

#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <cstdio>
#endif

namespace
{
  QString native (QString const& path)
  {
    return QDir::toNativeSeparators (path);
  }

  // QFile::rename refuses an existing target and may fall back to copy and remove.
  // Both paths are in the installation directory, so commit the backup in one rename.
  bool replace_file (QString const& from, QString const& to)
  {
#ifdef Q_OS_WIN
    return MoveFileExW (reinterpret_cast<LPCWSTR> (native (from).utf16 ()),
                        reinterpret_cast<LPCWSTR> (native (to).utf16 ()), MOVEFILE_REPLACE_EXISTING);
#else
    return std::rename (QFile::encodeName (from).constData (), QFile::encodeName (to).constData ()) == 0;
#endif
  }

  bool same_contents (QString const& first, QString const& second)
  {
    QFile a {first}, b {second};
    if (!a.open (QIODevice::ReadOnly) || !b.open (QIODevice::ReadOnly) || a.size () != b.size ())
      return false;
    while (!a.atEnd ())
      {
        auto const bytes = a.read (65536);
        if (bytes.isEmpty () || bytes != b.read (bytes.size ())) return false;
      }
    return a.error () == QFile::NoError && b.error () == QFile::NoError && b.atEnd ();
  }
}

HamlibLibraryFiles::HamlibLibraryFiles (QDir const& directory, Operations operations)
  : directory_ {directory}
  , operations_ {std::move (operations)}
{
}

QString HamlibLibraryFiles::live_path () const
{
  return directory_.absoluteFilePath ("libhamlib-4.dll");
}

QString HamlibLibraryFiles::backup_path () const
{
  return directory_.absoluteFilePath ("libhamlib-4_old.dll");
}

QString HamlibLibraryFiles::staged_path () const
{
  return directory_.absoluteFilePath ("libhamlib-4_new.dll");
}

HamlibLibraryFiles::Backup HamlibLibraryFiles::ensure_backup () const
{
  if (QFileInfo::exists (backup_path ())) return Backup::Present;
  return operations_.copy (live_path (), backup_path ()) ? Backup::Created : Backup::Failed;
}

HamlibLibraryFiles::Result HamlibLibraryFiles::install_staged () const
{
  if (!QFileInfo::exists (staged_path ()))
    return {Outcome::Failed, tr ("The downloaded Hamlib library %1 was not found.").arg (native (staged_path ()))};
  auto const displaced = directory_.absoluteFilePath ("libhamlib-4_updating.dll");
  if (QFileInfo::exists (displaced))
    return {Outcome::Failed, tr ("A previous Hamlib update needs recovery. The displaced library is %1.").arg (native (displaced))};
  if (!operations_.rename (live_path (), displaced))
    return {Outcome::Failed, tr ("Could not move %1 aside.").arg (native (live_path ()))};
  if (!operations_.rename (staged_path (), live_path ()))
    return put_back (displaced, tr ("Could not install the downloaded Hamlib library."));
  if (operations_.replace (displaced, backup_path ())) return {Outcome::Changed, {}};
  auto const failure = tr ("Could not replace the Hamlib backup %1.").arg (native (backup_path ()));
  if (!operations_.rename (live_path (), staged_path ()))
    return {Outcome::Failed, failure + ' ' + tr ("Before restarting, move %1 aside and rename %2 to %1.")
      .arg (native (live_path ()), native (displaced))};
  return put_back (displaced, failure);
}

HamlibLibraryFiles::Result HamlibLibraryFiles::restore_backup () const
{
  if (!QFileInfo::exists (backup_path ()))
    return {Outcome::Failed, tr ("No Hamlib backup %1 was found.").arg (native (backup_path ()))};
  if (same_contents (live_path (), backup_path ())) return {Outcome::AlreadyMatches, {}};
  auto const displaced = directory_.absoluteFilePath ("libhamlib-4_reverting.dll");
  if (!QFileInfo::exists (live_path ()))
    return {Outcome::Failed, tr ("The installed Hamlib library %1 is missing.").arg (native (live_path ()))};
  auto const updating = directory_.absoluteFilePath ("libhamlib-4_updating.dll");
  if (QFileInfo::exists (updating))
    return {Outcome::Failed, tr ("A previous Hamlib update needs recovery. The displaced library is %1.").arg (native (updating))};
  // Windows can keep the displaced DLL mapped until the application exits.
  if (QFileInfo::exists (displaced) && !operations_.remove (displaced))
    return {Outcome::Failed, tr ("Could not remove the previous displaced library %1.").arg (native (displaced))};
  if (!operations_.rename (live_path (), displaced))
    return {Outcome::Failed, tr ("Could not move %1 aside.").arg (native (live_path ()))};
  if (operations_.copy (backup_path (), live_path ())) return {Outcome::Changed, {}};
  return put_back (displaced, tr ("Could not restore the Hamlib backup."));
}

HamlibLibraryFiles::Result HamlibLibraryFiles::put_back (QString const& displaced, QString const& failure) const
{
  if (operations_.rename (displaced, live_path ()))
    return {Outcome::Failed, failure + ' ' + tr ("The current Hamlib was kept.")};
  return {Outcome::Failed, failure + ' ' + tr ("Hamlib could not be put back. Before restarting, rename %1 to %2.")
      .arg (native (displaced), native (live_path ()))};
}

HamlibLibraryFiles::Operations HamlibLibraryFiles::file_operations ()
{
  return {
    [] (QString const& from, QString const& to) { return QFile::rename (from, to); },
    [] (QString const& from, QString const& to) { return QFile::copy (from, to); },
    [] (QString const& path) { return QFile::remove (path); },
    replace_file,
  };
}
