#ifndef HAMLIB_LIBRARY_FILES_HPP_
#define HAMLIB_LIBRARY_FILES_HPP_

#include <functional>

#include <QCoreApplication>
#include <QDir>
#include <QString>

// Manages the installed Windows Hamlib DLL and its rollback copy.
class HamlibLibraryFiles final
{
  Q_DECLARE_TR_FUNCTIONS (HamlibLibraryFiles)

public:
  struct Operations
  {
    std::function<bool (QString const& from, QString const& to)> rename;
    std::function<bool (QString const& from, QString const& to)> copy;
    std::function<bool (QString const& path)> remove;
    std::function<bool (QString const& from, QString const& to)> replace;
  };

  enum class Outcome {Changed, AlreadyMatches, Failed};

  struct Result
  {
    Outcome outcome;
    QString detail;
  };

  enum class Backup {Present, Created, Failed};

  explicit HamlibLibraryFiles (QDir const& directory, Operations operations = file_operations ());

  QString live_path () const;
  QString backup_path () const;
  QString staged_path () const;

  // Copies the live library to the backup unless a backup already exists.
  Backup ensure_backup () const;

  // Makes the staged download live and keeps the replaced library as the backup.
  Result install_staged () const;

  // Restores the backup while retaining a copy for later use.
  Result restore_backup () const;

  static Operations file_operations ();

private:
  Result put_back (QString const& displaced, QString const& failure) const;

  QDir directory_;
  Operations operations_;
};

#endif
