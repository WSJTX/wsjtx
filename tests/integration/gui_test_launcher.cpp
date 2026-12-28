// SPDX-License-Identifier: GPL-3.0-or-later
#include "GuiTestWorkspace.hpp"
#include "DecoderIpc.hpp"
#include "lib/DecoderWorkerLock.hpp"
#include "lib/NativeSharedMemory.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QLockFile>
#include <QProcess>
#include <QSharedMemory>
#include <QThread>
#include <iostream>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <signal.h>
#include <unistd.h>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#include <sys/wait.h>
#endif
#endif

namespace
{
  bool releaseProfile (QDir const& profile, QString const& id, bool native, bool& passed)
  {
    auto const name = "WSJT-X - CTEST-Q65-" + QString::fromLatin1 (
      QCryptographicHash::hash (profile.path ().toUtf8 (), QCryptographicHash::Md5).toHex ()) + " - test";
    auto const lock = profile.filePath (native ? "tmp/" + name + ".lock" : QString {"instance.lock"});
    auto const ini = profile.filePath (native ? ".qttest/config/" + name + ".ini" : QString {"config/settings.ini"});
    QFile journal {profile.filePath ("phases")};
    auto const trace = journal.open (QIODevice::ReadOnly) ? journal.readAll () : QByteArray {};
    if (!native && !trace.endsWith ("phase=application.complete\n")) passed = false;
    QLockFile instance {lock};
    instance.setStaleLockTime (0);
    if (QFileInfo::exists (lock)) passed = false;
    if (!instance.tryLock ()) return false;
    DecoderWorkerLock worker {QFile::encodeName (lock + ".decoder").constData ()};
    if (!worker.tryLock ()) return false;
    auto const key = DecoderIpc::memoryName (lock).toStdString ();
    NativeSharedMemory mapping;
    if (mapping.attach (key))
      {
        passed = false;
        if (!mapping.detach ()) return false;
#ifdef Q_OS_WIN
        return false;
#else
        if (!NativeSharedMemory::remove (key)) return false;
#endif
      }
    else if (!mapping.notFound ()) return false;
    if (passed)
      {
        QFile file {ini};
        QLockFile writer {ini + ".lock"};
        if (!file.open (QIODevice::ReadOnly)
            || (!native && (!file.readAll ().contains ("CompletedRun=" + id.toLatin1 ())
                            || !QFileInfo {profile.filePath ("data/db.sqlite")}.isFile ()))
            || QFileInfo::exists (ini + ".lock") || !writer.tryLock ())
          passed = false;
        else
          {
            writer.unlock ();
            if (QFileInfo::exists (ini + ".lock")) passed = false;
          }
      }
    if (!passed)
      {
#ifndef Q_OS_WIN
        // A killed Qt client cannot detach its System V segment. Use the
        // same key directory after confirming the whole process tree exited.
        if (!qputenv ("TMPDIR", QFile::encodeName (profile.filePath ("tmp")))) return false;
        QSharedMemory qmap {"wj-" + id + "-" + profile.dirName ()};
        if (qmap.attach ())
          {
            if (!qmap.detach ()) return false;
          }
        else if (qmap.error () != QSharedMemory::NotFound) return false;
#endif
        QFile writer {ini + ".lock"};
        auto const owner = writer.open (QIODevice::ReadOnly) ? writer.readLine (32).trimmed () : QByteArray {};
        std::cerr << "role=" << profile.dirName ().toStdString ()
                  << " iniLockLength=" << writer.fileName ().size ()
                  << " lockPresent=" << writer.exists ()
                  << " lockMatchesProcess=" << (!owner.isEmpty () && trace.contains (" pid=" + owner + " "))
                  << std::endl << trace.right (2048).constData () << std::flush;
      }
    instance.unlock ();
    return !QFileInfo::exists (lock);
  }

  // Descendants must be contained before the first instruction of the driver.
  class Driver final : public QProcess
  {
  public:
    bool waitForTreeExit (int timeoutMs) const
    {
      QDeadlineTimer const deadline {timeoutMs};
      while (!empty ())
        {
          if (deadline.hasExpired ()) return false;
          QThread::msleep (10);
        }
      return true;
    }

#ifdef Q_OS_WIN
    ~Driver () override
    {
      if (attributes_) DeleteProcThreadAttributeList (attributes_);
      if (job_) CloseHandle (job_);
    }

    bool prepare ()
    {
      job_ = CreateJobObjectW (nullptr, nullptr);
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
      limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      if (!job_ || !SetInformationJobObject (job_, JobObjectExtendedLimitInformation,
                                              &limits, sizeof limits)) return false;
      SIZE_T size {0};
      InitializeProcThreadAttributeList (nullptr, 1, 0, &size);
      storage_.resize (int (size));
      auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (storage_.data ());
      if (!InitializeProcThreadAttributeList (list, 1, 0, &size)) return false;
      attributes_ = list;
      // MinGW exposes the attribute number without the JOB_LIST macro.
      auto const jobList = ProcThreadAttributeValue (ProcThreadAttributeJobList, FALSE, TRUE, FALSE);
      if (!UpdateProcThreadAttribute (list, 0, jobList,
                                      &job_, sizeof job_, nullptr, nullptr)) return false;
      setCreateProcessArgumentsModifier ([this] (CreateProcessArguments * args) {
        startup_.StartupInfo = *args->startupInfo;
        startup_.StartupInfo.cb = sizeof startup_;
        startup_.lpAttributeList = attributes_;
        args->startupInfo = &startup_.StartupInfo;
        args->flags |= EXTENDED_STARTUPINFO_PRESENT;
      });
      return true;
    }

    bool empty () const
    {
      JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info {};
      return QueryInformationJobObject (job_, JobObjectBasicAccountingInformation,
                                        &info, sizeof info, nullptr) && !info.ActiveProcesses;
    }

    void stopTree () {TerminateJobObject (job_, 1);}

  private:
    HANDLE job_ {};
    STARTUPINFOEXW startup_ {};
    QByteArray storage_;
    LPPROC_THREAD_ATTRIBUTE_LIST attributes_ {};
#else
    bool prepare ()
    {
#ifdef Q_OS_LINUX
      // Container PID 1 need not reap orphaned decoder processes.
      if (prctl (PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0)) return false;
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
      setChildProcessModifier ([] {if (setpgid (0, 0)) _exit (125);});
#endif
      connect (this, &QProcess::started, this, [this] {group_ = pid_t (processId ());});
      return true;
    }

    bool empty () const
    {
      if (group_ <= 0) return true;
#ifdef Q_OS_LINUX
      if (state () == NotRunning)
        while (waitpid (-group_, nullptr, WNOHANG) > 0) {}
#endif
      return ::kill (-group_, 0) < 0 && errno == ESRCH;
    }
    void stopTree ()
    {
      if (group_ <= 0) return;
      ::kill (-group_, SIGTERM);
      if (state () != NotRunning) waitForFinished (500);
      if (!empty ()) ::kill (-group_, SIGKILL);
    }

  private:
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    void setupChildProcess () override {if (setpgid (0, 0)) _exit (125);}
#endif
    pid_t group_ {};
#endif
  };
}

int main (int argc, char ** argv)
{
  QCoreApplication app {argc, argv};
  auto args = app.arguments ().mid (1);
  if (args.size () < 3) return 2;
  auto const name = args.takeFirst ();
  int const seconds = args.takeFirst ().toInt ();
  if (seconds <= 0 || seconds > 3600) return 2;
  auto const program = args.takeFirst ();
  auto root = GuiTest::allocate (QDir::currentPath ());
  if (!root)
    {
      std::cerr << "Cannot allocate a short writable GUI workspace. Set WSJT_TEST_BASE." << std::endl;
      return 1;
    }
  QDir const dir {QDir {root->path ()}.canonicalPath ()};
  auto env = QProcessEnvironment::systemEnvironment ();
  auto const id = GuiTest::identity ();
  env.insert ("WSJT_TEST_ID", id);
  if (!GuiTest::prepare (env, dir, "main")) return 1;
  std::cerr << name.toStdString () << " run=" << id.toStdString ()
            << " rootLength=" << dir.path ().size () << std::endl;
  Driver driver;
  if (!driver.prepare ()) return 1;
  driver.setProcessEnvironment (env);
  driver.setProcessChannelMode (QProcess::ForwardedChannels);
  QElapsedTimer elapsed;
  elapsed.start ();
  root->setAutoRemove (false);
  driver.start (program, args);
  bool const started = driver.waitForStarted (5000);
  bool const finished = started && (driver.state () == QProcess::NotRunning
      || driver.waitForFinished (int (qMax<qint64> (0, seconds * 1000 - elapsed.elapsed ()))));
  bool ok = finished && driver.exitStatus () == QProcess::NormalExit && driver.exitCode () == 0;
  // Driver exit and the process tree becoming empty are separate events.
  auto const exitBudget = int (qBound (qint64 {0}, seconds * 1000 - elapsed.elapsed (), qint64 {1000}));
  bool treeExited = finished && driver.waitForTreeExit (exitBudget);
  if (!treeExited)
    {
      std::cerr << (!started ? "driver launch failed" : !finished ? "driver timeout" : "surviving descendant")
                << std::endl;
      ok = false;
      driver.stopTree ();
      if (driver.state () != QProcess::NotRunning) driver.waitForFinished (1000);
      treeExited = driver.waitForTreeExit (1000);
    }
  if (!treeExited || driver.state () != QProcess::NotRunning)
    {
      std::cerr << "Cannot confirm process cleanup. Retaining workspace." << std::endl;
      return 1;
    }
  for (auto const& role : {"main", "restart", "hound", "compound", "replay"})
    {
      QDir const profile {dir.filePath (role)};
      if (!profile.exists ()) continue;
      if (profile.canonicalPath () != profile.path () || !releaseProfile (profile, id, name == "test_q65_submode_startup", ok))
        {
          std::cerr << "Unconfirmed GUI resource ownership for " << role << ". Retaining workspace." << std::endl;
          return 1;
        }
    }
  std::cerr << "run=" << id.toStdString () << " phase=process.exit status="
            << (ok ? "verified" : "failed") << std::endl;
  if (!root->remove ())
    {
      std::cerr << "GUI workspace cleanup failed" << std::endl;
      return 1;
    }
  return ok ? 0 : 1;
}
