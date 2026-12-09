#include "HamlibLibraryFiles.hpp"

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#include <string>
#else
#include <cstdio>
#endif

namespace
{
  QString native (QString const& path)
  {
    return QDir::toNativeSeparators (path);
  }

#ifdef Q_OS_WIN
  QString extended_path (QString const& path)
  {
    auto const name = native (path);
    if (name.startsWith (QStringLiteral (R"(\\?\)"))) return name;
    if (name.startsWith (QStringLiteral (R"(\\)")))
      return QStringLiteral (R"(\\?\UNC\)") + name.mid (2);
    return QStringLiteral (R"(\\?\)") + name;
  }

  QByteArray mapped_library_digest ()
  {
    auto const module = GetModuleHandleW (L"libhamlib-4.dll");
    if (!module) return {};
    std::wstring name (32768, L'\0');
    auto const length = K32GetMappedFileNameW (GetCurrentProcess (), module, name.data (),
                                               static_cast<DWORD> (name.size ()));
    if (!length || length >= name.size ()) return {};
    name.resize (length);
    if (name.compare (0, 8, L"\\Device\\") != 0) return {};
    // The loader's original path can name a replacement DLL after a rename.
    auto const path = LR"(\\?\GLOBALROOT)" + name;
    auto const handle = CreateFileW (path.c_str (), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    QCryptographicHash hash {QCryptographicHash::Sha256};
    char buffer[65536];
    DWORD size;
    while (ReadFile (handle, buffer, sizeof buffer, &size, nullptr))
      {
        if (!size)
          {
            CloseHandle (handle);
            return hash.result ();
          }
        hash.addData (QByteArray::fromRawData (buffer, static_cast<int> (size)));
      }
    CloseHandle (handle);
    return {};
  }
#endif

  // QFile::rename refuses an existing target and may fall back to copy and remove.
  // Both paths are in the installation directory, so commit the backup in one rename.
  bool replace_file (QString const& from, QString const& to)
  {
#ifdef Q_OS_WIN
    return MoveFileExW (reinterpret_cast<LPCWSTR> (extended_path (from).utf16 ()),
                        reinterpret_cast<LPCWSTR> (extended_path (to).utf16 ()), MOVEFILE_REPLACE_EXISTING);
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

QString HamlibLibraryFiles::acquire () const
{
  if (lock_) return {};
  auto lock = std::make_unique<QLockFile> (directory_.absoluteFilePath ("libhamlib-4.lock"));
  lock->setStaleLockTime (0);
  if (lock->tryLock ())
    {
      lock_ = std::move (lock);
      return {};
    }
  if (lock->error () == QLockFile::LockFailedError)
    return tr ("Another WSJT-X instance is working on Hamlib. Try again when it finishes.");
  return tr ("Could not lock the Hamlib installation directory %1.")
    .arg (native (directory_.absolutePath ()));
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
  if (!acquire ().isEmpty ()) return Backup::Failed;
  if (QFileInfo::exists (backup_path ())) return Backup::Present;
  return operations_.copy (live_path (), backup_path ()) ? Backup::Created : Backup::Failed;
}

HamlibLibraryFiles::Result HamlibLibraryFiles::install_staged () const
{
  if (auto const error = acquire (); !error.isEmpty ()) return {Outcome::Failed, error};
  if (!QFileInfo::exists (staged_path ()))
    return {Outcome::Failed, tr ("The downloaded Hamlib library %1 was not found.").arg (native (staged_path ()))};
  auto const displaced = directory_.absoluteFilePath ("libhamlib-4_updating.dll");
  if (QFileInfo::exists (displaced))
    return {Outcome::Failed, tr ("A previous Hamlib update needs recovery. The displaced library is %1.").arg (native (displaced))};
  if (same_contents (live_path (), staged_path ()))
    {
      if (!operations_.remove (staged_path ()))
        return {Outcome::Failed, tr ("Could not remove the redundant download %1.").arg (native (staged_path ()))};
      return {Outcome::AlreadyMatches, {}};
    }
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
  if (auto const error = acquire (); !error.isEmpty ()) return {Outcome::Failed, error};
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

HamlibUpdateState::Installed HamlibUpdateState::installed_library (HamlibLibraryFiles const& files)
{
#ifdef Q_OS_WIN
  if (!files.acquire ().isEmpty ()) return observed_installation_;
  observed_installation_ = Installed::Unknown;
  if (loaded_digest_.isEmpty ()) loaded_digest_ = mapped_library_digest ();
  QFile live {files.live_path ()};
  if (!loaded_digest_.isEmpty () && live.open (QIODevice::ReadOnly))
    {
      QCryptographicHash hash {QCryptographicHash::Sha256};
      if (hash.addData (&live))
        observed_installation_ = hash.result () == loaded_digest_ ? Installed::Current : Installed::RestartNeeded;
    }
  return observed_installation_;
#else
  Q_UNUSED (files);
  return Installed::Unknown;
#endif
}
