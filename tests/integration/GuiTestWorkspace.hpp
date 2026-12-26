// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QCoreApplication>
#include <QRegularExpression>
#include <stdexcept>
#include "../../ApplicationPaths.hpp"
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
        auto const parent = QDir {base}.canonicalPath ();
        if (parent.isEmpty ()) continue;
        auto const pattern = QDir {parent}.filePath ("wj-XXXXXX");
#ifdef Q_OS_WIN
        // Leave room for role names, recordings, backups and lock suffixes.
        if (pattern.size () > 150) continue;
#else
        if (QFile::encodeName (pattern).size () > 360) continue;
#endif
        auto root = std::make_unique<QTemporaryDir> (pattern);
        if (!root->isValid ()) continue;
        auto const path = QDir {root->path ()}.canonicalPath ();
        if (path.isEmpty () || QDir {path}.absolutePath () != root->path ()) continue;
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
    env.remove ("WSJT_TEST_NATIVE_PROFILE");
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

  inline void selectProfile (std::unique_ptr<QTemporaryDir>& owner)
  {
    auto env = QProcessEnvironment::systemEnvironment ();
    if (!env.contains ("WSJT_TEST_ROOT"))
      {
        owner = allocate ({});
        if (!owner) throw std::runtime_error {"Cannot allocate GUI workspace. Set WSJT_TEST_BASE."};
        auto const original = env;
        env.insert ("WSJT_TEST_ID", identity ());
        if (!prepare (env, QDir {QDir {owner->path ()}.canonicalPath ()}, "main"))
          throw std::runtime_error {"Cannot prepare GUI workspace"};
        for (auto const& key : env.keys ())
          if (env.value (key) != original.value (key))
            qputenv (key.toLatin1 ().constData (), env.value (key).toLocal8Bit ());
      }
    auto const role = env.value ("WSJT_TEST_ROLE");
    auto const id = env.value ("WSJT_TEST_ID");
    QDir const root {env.value ("WSJT_TEST_ROOT")};
    if (!QRegularExpression {"^[a-f0-9]{16}$"}.match (id).hasMatch ()
        || !QStringList {"main", "restart", "hound", "compound", "replay"}.contains (role)
        || !root.isAbsolute () || root.canonicalPath () != root.path ()
        || !root.dirName ().startsWith ("wj-")
        || env.value ("WSJT_QMAP_SHARED_MEMORY_KEY") != "wj-" + id + "-" + role)
      throw std::runtime_error {"Invalid managed GUI assignment"};
    auto const profile = root.filePath (role);
    for (auto const& child : {"tmp", "config", "data", "cache", "runtime"})
      {
        auto const path = QDir {profile}.filePath (child);
        if (!QFileInfo {path}.isDir () || QDir {path}.canonicalPath () != path)
          throw std::runtime_error {"Invalid managed GUI directory"};
      }
    if (QDir {QDir::tempPath ()}.canonicalPath () != profile + "/tmp")
      throw std::runtime_error {"Unexpected effective GUI temporary directory"};
#ifdef Q_OS_LINUX
    if (QDir::homePath () != profile
        || QStandardPaths::writableLocation (QStandardPaths::ConfigLocation) != profile + "/.qttest/config"
        || !QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation).startsWith (profile + "/.qttest/")
        || !QStandardPaths::writableLocation (QStandardPaths::CacheLocation).startsWith (profile + "/.qttest/"))
      throw std::runtime_error {"Unexpected effective GUI home or test paths"};
#endif
    ApplicationPaths::profile = profile;
    QCoreApplication::setApplicationName ("WSJT-X - " + id + "-" + role + " - test");
  }
}
