#include "AdifLog.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QLockFile>
#include <QSaveFile>
#include <QUuid>

#include "Logger.hpp"
#include "qt_helpers.hpp"
#include "revision_utils.hpp"

namespace
{
  QByteArray header ()
  {
    auto const timestamp = QDateTime::currentDateTimeUtc ().toString ("yyyyMMdd HHmmss");
    auto const ver = version (true);
    return QString {"ADIF Export\n"
                    "<adif_ver:5>3.1.8\n"
                    "<created_timestamp:15>%0\n"
                    "<programid:6>WSJT-X\n"
                    "<programversion:%1>%2\n"
                    "<eoh>\n"}.arg (timestamp).arg (ver.size ()).arg (ver).toUtf8 ();
  }

  class LockedLog final
  {
  public:
    explicit LockedLog (QString const& path)
      : lock_ {path + ".lock"}
      , file_ {path}
    {
      // A slow writer on another host can still own the lock at any age.
      lock_.setStaleLockTime (0);
    }

    bool acquire (int timeout)
    {
      ensure_parent_directory (file_.fileName ());
      return lock_.tryLock (timeout);
    }

    bool open ()
    {
      Q_ASSERT (lock_.isLocked ());
      if (!file_.open (QIODevice::WriteOnly | QIODevice::Append))
        {
          LOG_ERROR ("Error opening ADIF log file: " << file_.fileName () << " - " << file_.errorString ());
          return false;
        }
      return true;
    }

    bool append (AdifLog::Append& result)
    {
      result.offset = file_.size ();
      if (!result.offset) result.bytes.prepend (header ());
#ifdef Q_OS_WIN
      result.bytes.replace ("\n", "\r\n");
#endif
      if (file_.write (result.bytes) != result.bytes.size () || !file_.flush ())
        {
          LOG_ERROR ("Error writing ADIF log file: " << file_.fileName () << " - " << file_.errorString ());
          if (!file_.resize (result.offset)) LOG_ERROR ("Could not roll back ADIF log: " << file_.fileName ());
          return false;
        }
      result.state = AdifLog::Append::Written;
      return true;
    }

  private:
    QLockFile lock_;
    QFile file_;
  };
}

AdifLog::AdifLog (QString const& path, QDir const& data)
  : path_ {path}
{
  // Bind recovery to the configured absolute path even when the share is offline.
  auto const key = QCryptographicHash::hash (path.toUtf8 (), QCryptographicHash::Sha256).toHex ();
  recovery_ = QDir {data.filePath ("pending-adif/" + QString::fromLatin1 (key))};
}

QStringList AdifLog::files (QString const& filter) const
{
  QStringList paths;
  for (auto const& name : recovery_.entryList ({filter}, QDir::Files | QDir::NoSymLinks, QDir::Name))
    paths.append (recovery_.filePath (name));
  return paths;
}

QStringList AdifLog::pending () const {return files ("*.pending");}
QStringList AdifLog::for_review () const {return files ("*.review");}

AdifLog::Append AdifLog::append (QByteArray const& record) const
{
  Append result;
  result.bytes = record + " <eor>\n";
  LockedLog log {path_};
  if (log.acquire (2000) && log.open ())
    {
      log.append (result);
      return result;
    }

  auto const name = QString::number (QDateTime::currentMSecsSinceEpoch ()) + "-"
    + QUuid::createUuid ().toString (QUuid::WithoutBraces) + ".pending";
  QSaveFile saved {recovery_.filePath (name)};
  if (recovery_.mkpath (".") && saved.open (QIODevice::WriteOnly)
      && saved.write (result.bytes) == result.bytes.size () && saved.commit ())
    {
      LOG_WARN ("ADIF log unavailable, saved QSO locally: " << saved.fileName ());
      result.state = Append::Pending;
    }
  else LOG_ERROR ("Could not save pending QSO: " << saved.fileName () << " - " << saved.errorString ());
  return result;
}

bool AdifLog::retry () const
{
  LockedLog log {path_};
  if (!log.acquire (0)) return false;
  // Enumerate under the lock so two instances cannot replay the same copy.
  auto const paths = pending ();
  if (paths.isEmpty ()) return true;
  if (!log.open ()) return false;
  bool changed = false;
  for (auto const& path : paths)
    {
      QFile saved {path};
      if (!saved.open (QIODevice::ReadOnly)) continue;
      Append result;
      result.bytes = saved.readAll ();
      if (saved.error () != QFile::NoError) continue;
      saved.close ();
      // A crash after the append but before removal leaves a copy for manual
      // comparison. Never replay a record whose write outcome is unknown.
      if (!saved.rename (path + ".review")) continue;
      changed = true;
      if (!result.bytes.endsWith (" <eor>\n")) continue;
      if (!log.append (result)) break;
      if (!saved.remove ()) LOG_WARN ("Could not remove saved QSO: " << saved.fileName ());
    }
  return changed;
}

bool AdifLog::erase () const
{
  LockedLog log {path_};
  if (!log.acquire (2000) || !pending ().isEmpty () || !for_review ().isEmpty ()) return false;
  return !QFile::exists (path_) || QFile::remove (path_);
}
