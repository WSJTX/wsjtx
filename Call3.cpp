#include "Call3.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>

#include "validators/CallsignValidator.hpp"
#include "validators/MaidenheadLocatorValidator.hpp"

namespace
{
  QByteArray const bom {"\xef\xbb\xbf"};

  QByteArray callsign (QByteArray const& line)
  {
    auto const comma = line.indexOf (',');
    if (comma <= 0 || line.startsWith ("//")) return {};
    return line.left (comma).trimmed ().toUpper ();
  }

  using GridLength = MaidenheadLocatorValidator::Length;

  bool normalizeGrid (QString& grid, GridLength length)
  {
    int pos = 0;
    return MaidenheadLocatorValidator {nullptr, length}.validate (grid, pos) == QValidator::Acceptable;
  }

  void replaceGrid (QByteArray& line, QByteArray const& grid)
  {
    auto const start = line.indexOf (',') + 1;
    auto end = start;
    while (end < line.size () && line.at (end) != ',' && line.at (end) != '\r' && line.at (end) != '\n')
      ++end;
    line.replace (start, end - start, grid);
  }

  QString fileError (QFileDevice const& file)
  {
    return QCoreApplication::translate ("MainWindow", "Cannot update \"%1\": %2")
      .arg (file.fileName (), file.errorString ());
  }
}

QString Call3::lookup (QDir const& directory, QString const& call)
{
  auto const key = call.trimmed ().toUpper ().toLatin1 ();
  QFile file {directory.filePath ("CALL3.TXT")};
  if (key.isEmpty () || !file.open (QIODevice::ReadOnly)) return {};
  while (!file.atEnd ())
    {
      auto line = file.readLine ();
      if (line.isNull ()) break;
      if (line.startsWith (bom)) line.remove (0, bom.size ());
      if (callsign (line) != key) continue;
      auto grid = QString::fromLatin1 (line.split (',').at (1).trimmed ());
      if (normalizeGrid (grid, GridLength::extended)) return grid.left (6);
    }
  return {};
}

QString Call3::update (QDir const& directory, QString call, QString grid,
                       std::function<bool (QString const&)> const& confirmReplacement)
{
  int pos = 0;
  if (CallsignValidator {}.validate (call, pos) != QValidator::Acceptable
      || call.startsWith ("//") || call.startsWith ("ZZZZ"))
    return QCoreApplication::translate ("MainWindow", "Please enter a valid callsign");
  if (!normalizeGrid (grid, GridLength::subsquare))
    return QCoreApplication::translate ("MainWindow", "Please enter a valid grid locator");

  auto const key = call.toLatin1 ();
  auto const path = directory.filePath ("CALL3.TXT");
  QFile input {path};
  bool const exists = input.exists ();
  if (exists && !input.open (QIODevice::ReadOnly)) return fileError (input);

  QByteArray original;
  QByteArray updated;
  qsizetype insertAt = -1;
  QString existingEntry;
  while (exists && !input.atEnd ())
    {
      auto line = input.readLine ();
      if (line.isNull ()) return fileError (input);
      if (original.isEmpty () && line.startsWith (bom))
        {
          original += bom;
          updated += bom;
          line.remove (0, bom.size ());
        }
      original += line;
      auto const other = callsign (line);
      if (other == key)
        {
          if (existingEntry.isEmpty ()) existingEntry = QString::fromUtf8 (line.trimmed ());
          replaceGrid (line, grid.toLatin1 ());
        }
      else if (insertAt < 0 && (other > key || line.trimmed () == "ZZZZZZ"))
        insertAt = updated.size ();
      updated += line;
    }
  if (input.error () != QFile::NoError) return fileError (input);
  input.close ();

  if (!existingEntry.isEmpty ())
    {
      if (!confirmReplacement (existingEntry)) return {};
      // The replacement prompt runs a nested event loop where a download can replace the file.
      if (!input.open (QIODevice::ReadOnly)) return fileError (input);
      auto const current = input.readAll ();
      if (input.error () != QFile::NoError) return fileError (input);
      input.close ();
      if (current != original)
        return QCoreApplication::translate ("MainWindow", "CALL3.TXT changed. Please try again.");
    }
  else
    {
      QByteArray newline = original.contains ("\r\n") ? "\r\n" : "\n";
#ifdef Q_OS_WIN
      if (!original.contains ('\n')) newline = "\r\n";
#endif
      if (insertAt < 0)
        {
          if (!updated.isEmpty () && !updated.endsWith ('\n')) updated += newline;
          insertAt = updated.size ();
        }
      updated.insert (insertAt, key + ',' + grid.toLatin1 () + ",,," + newline);
      if (original.isEmpty ()) updated += "ZZZZZZ" + newline;
    }

  QSaveFile output {path};
  if (!output.open (QIODevice::WriteOnly) || output.write (updated) != updated.size ())
    return fileError (output);
  if (exists)
    {
      QFileInfo const previous {directory.filePath ("CALL3.OLD")};
      if (previous.isSymLink () || previous == QFileInfo {path})
        return QCoreApplication::translate ("MainWindow", "Cannot use \"%1\" as a backup.")
          .arg (previous.filePath ());
      QSaveFile backup {previous.filePath ()};
      if (!backup.open (QIODevice::WriteOnly) || backup.write (original) != original.size ()
          || !backup.commit ()) return fileError (backup);
    }
  if (!output.commit ()) return fileError (output);
  return {};
}
