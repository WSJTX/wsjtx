// SPDX-License-Identifier: GPL-3.0-or-later
#include "GuiTestWorkspace.hpp"

#include <QElapsedTimer>
#include <QLockFile>
#include <QProcess>
#include <QThread>
#include <iostream>

namespace
{
  QByteArray contents (QString const& path)
  {
    QFile file {path};
    return file.open (QIODevice::ReadOnly) ? file.readAll () : QByteArray {};
  }

  bool exited (QProcess& process)
  {
    return (process.state () == QProcess::NotRunning || process.waitForFinished (20000))
      && process.exitStatus () == QProcess::NormalExit;
  }

  bool exercise (QString const& program)
  {
    auto env = QProcessEnvironment::systemEnvironment ();
    QDir root {env.value ("WSJT_TEST_ROOT")};
    if (!root.isAbsolute () || env.value ("WSJT_TEST_ROLE") != "main") return false;
    auto const main = root.filePath ("main/");
    auto const other = root.filePath ("replay/");
    QStringList const args {"--contest-log-test", "--rig-name", QString (190, 'X')};
    QLockFile owner {main + "instance.lock"};
    if (!owner.tryLock ()) return false;
    QProcess contender;
    contender.start (program, args);
    if (!contender.waitForStarted () || !exited (contender) || contender.exitCode () == 0
        || !contents (main + "phases").contains ("phase=instance.acquire\n")
        || contents (main + "phases").contains ("phase=backup.startup")
        || QFileInfo::exists (main + "config/settings.ini")
        || !QFileInfo::exists (main + "instance.lock")) return false;
    owner.unlock ();

    auto peer = env;
    if (!GuiTest::prepare (peer, root, "replay")
        || peer.value ("WSJT_QMAP_SHARED_MEMORY_KEY") == env.value ("WSJT_QMAP_SHARED_MEMORY_KEY"))
      return false;

    // Hold the real writer locks until both processes own their instance locks.
    QLockFile first {main + "config/settings.ini.lock"};
    QLockFile second {other + "config/settings.ini.lock"};
    if (!first.tryLock () || !second.tryLock ()) return false;
    QProcess a, b;
    b.setProcessEnvironment (peer);
    for (auto process : {&a, &b})
      {
        process->setProcessChannelMode (QProcess::ForwardedChannels);
        process->start (program, args);
        if (!process->waitForStarted ()) return false;
      }
    QElapsedTimer watchdog;
    watchdog.start ();
    while (!contents (main + "phases").contains ("phase=settings.initial-sync\n")
           || !contents (other + "phases").contains ("phase=settings.initial-sync\n"))
      {
        if (watchdog.elapsed () > 15000) return false;
        QThread::msleep (10);
      }
    if (!QFileInfo::exists (main + "instance.lock") || !QFileInfo::exists (other + "instance.lock"))
      return false;
    first.unlock ();
    if (!exited (a) || a.exitCode () || !QFileInfo::exists (other + "instance.lock")
        || !contents (other + "config/settings.ini").isEmpty ()) return false;
    auto const saved = contents (main + "config/settings.ini");
    second.unlock ();
    return exited (b) && !b.exitCode () && !saved.isEmpty ()
      && contents (main + "config/settings.ini") == saved;
  }
}

int main (int argc, char ** argv)
{
  QCoreApplication app {argc, argv};
  if (app.arguments ().size () != 2 || !exercise (app.arguments ().at (1)))
    {
      std::cerr << "Concurrent GUI profile or instance exclusion check failed" << std::endl;
      return 1;
    }
  return 0;
}
