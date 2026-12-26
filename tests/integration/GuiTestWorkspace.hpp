// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QUuid>
#include <memory>

namespace GuiTest
{
  inline std::unique_ptr<QTemporaryDir> allocate (QString const& fallback)
  {
    for (auto const& base : {qEnvironmentVariable ("WSJT_TEST_BASE"), QDir::tempPath (), fallback})
      {
        if (!QDir::isAbsolutePath (base) || !QFileInfo {base}.isDir ()) continue;
        auto root = std::make_unique<QTemporaryDir> (QDir {base}.filePath ("wj-XXXXXX"));
        if (!root->isValid ()) continue;
        auto const path = QDir {root->path ()}.canonicalPath ();
        if (path.isEmpty () || QFile::encodeName (path).size () > 360) continue;
#ifdef Q_OS_WIN
        // Reserve room for the role, generated recording names, backups and lock suffixes.
        if (path.size () > 150) continue;
#endif
        return root;
      }
    return {};
  }

  inline QString identity ()
  {
    return QUuid::createUuid ().toString (QUuid::Id128).left (16);
  }

  inline bool prepare (QProcessEnvironment& env, QDir const& root, QString const& role)
  {
    if (!root.mkdir (role)) return false;
    QDir dir {root.filePath (role)};
    for (auto const& child : {"tmp", "config", "data", "cache", "runtime"})
      if (!dir.mkdir (child)) return false;
    env.insert ("WSJT_TEST_ROOT", root.absolutePath ());
    env.insert ("WSJT_TEST_ROLE", role);
    env.insert ("WSJT_QMAP_SHARED_MEMORY_KEY", "wj-" + env.value ("WSJT_TEST_ID") + "-" + role);
    for (auto const& name : {"TMPDIR", "TEMP", "TMP"}) env.insert (name, dir.filePath ("tmp"));
#ifdef Q_OS_LINUX
    if (env.value ("XAUTHORITY").isEmpty ())
      env.insert ("XAUTHORITY", QDir::home ().filePath (".Xauthority"));
    if (!QFile::setPermissions (dir.filePath ("runtime"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
      return false;
    env.insert ("HOME", dir.absolutePath ());
    env.insert ("XDG_RUNTIME_DIR", dir.filePath ("runtime"));
    env.insert ("XDG_CONFIG_HOME", dir.filePath (".qttest/config"));
    env.insert ("XDG_DATA_HOME", dir.filePath (".qttest/share"));
    env.insert ("XDG_CACHE_HOME", dir.filePath (".qttest/cache"));
#endif
    return true;
  }
}
