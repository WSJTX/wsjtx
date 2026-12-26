// SPDX-License-Identifier: GPL-3.0-or-later
// Optional platform diagnostic. A second sync can block inside Qt, so each
// trial runs in a disposable child with an independent parent deadline.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <iostream>

namespace
{
  bool trial (QString const& mode, QString const& ini)
  {
    auto const path = ini + ".lock";
    if (mode == "read")
      return QSettings {ini, QSettings::IniFormat}.value ("counter").toInt () == 2;
    bool ok = true;
    if (mode == "write")
      {
        QSettings settings {ini, QSettings::IniFormat};
        for (int i = 1; i <= 2; ++i)
          {
            settings.setValue ("counter", i);
            std::cout << " sync" << i << ".begin" << std::flush;
            settings.sync ();
            QFile file {ini}, lock {path};
            bool const saved = file.open (QIODevice::ReadOnly | QIODevice::Text)
              && file.readAll ().split ('\n').contains ("counter=" + QByteArray::number (i))
              && settings.status () == QSettings::NoError;
            bool const self = lock.open (QIODevice::ReadOnly)
              && lock.readLine ().trimmed ().toLongLong () == QCoreApplication::applicationPid ();
            std::cout << " saved=" << saved << " left=" << lock.exists () << " self=" << self << std::flush;
            if (!saved || lock.exists ()) ok = false;
          }
      }
    else
      {
        QLockFile first {path};
        if (!first.tryLock ()) return false;
        std::cout << " unlock.begin" << std::flush;
        first.unlock ();
        QFile lock {path};
        bool const self = lock.open (QIODevice::ReadOnly)
          && lock.readLine ().trimmed ().toLongLong () == QCoreApplication::applicationPid ();
        std::cout << " left=" << lock.exists () << " self=" << self << std::flush;
        if (lock.exists ()) ok = false;
      }
    QLockFile next {path};
    bool const acquired = next.tryLock ();
    if (acquired) next.unlock ();
    std::cout << " reacquired=" << acquired << std::flush;
    return ok && acquired && !QFileInfo::exists (path);
  }

  bool invoke (QString const& mode, QString const& ini)
  {
    QProcess child;
    child.setProcessChannelMode (QProcess::ForwardedChannels);
    child.start (QCoreApplication::applicationFilePath (), {mode, ini});
    if (!child.waitForStarted ()) return false;
    // Qt can spend nearly eight seconds retrying a failed Windows unlock.
    // Let the first sync return so the trace can distinguish a second-sync hang.
    if (!child.waitForFinished (15000))
      {
        child.kill ();
        child.waitForFinished ();
        std::cout << " timeout" << std::flush;
        return false;
      }
    return child.exitStatus () == QProcess::NormalExit && child.exitCode () == 0;
  }
}

int main (int argc, char ** argv)
{
  QCoreApplication app {argc, argv};
  auto const args = app.arguments ();
  if (args.size () == 3) return trial (args.at (1), args.at (2)) ? 0 : 1;
  if (args.size () != 1) return 2;
  std::cout << "Qt " << qVersion () << std::endl;
  bool passed = true;
  for (int length : {259, 260, 261, 262})
    for (bool deep : {false, true})
      for (auto const& mode : {QString {"lock"}, QString {"write"}})
        {
          QTemporaryDir root {QDir::temp ().filePath ("wj-XXXXXX")};
          if (!root.isValid ()) return 2;
          auto path = QDir {root.path ()}.canonicalPath () + "/";
          int const room = length - int (path.size ()) - 9; // .ini.lock
          if (room < 12 || room > 246) return 2;
          if (deep) path += QString (room - 9, 'd') + "/";
          if (!QDir {}.mkpath (path)) return 2;
          auto const ini = path + QString (deep ? 8 : room, 'x') + ".ini";
          if (ini.size () + 5 != length) return 2;
          std::cout << mode.toStdString () << " length=" << length << " deep=" << deep << std::flush;
          bool const ok = invoke (mode, ini) && (mode == "lock" || invoke ("read", ini));
          bool const removed = root.remove ();
          std::cout << " passed=" << ok << " removed=" << removed << std::endl;
          if (!ok || !removed) passed = false;
        }
  return passed ? 0 : 1;
}
