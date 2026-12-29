// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QStandardPaths>

// A managed GUI run selects one profile before logging or worker startup.
// Native discovery remains lazy so interactive profile changes keep working.
namespace ApplicationPaths
{
  inline QString profile;

  inline bool managed () {return !profile.isEmpty ();}

  inline QString data ()
  {
    return managed () ? profile + "/data"
      : QStandardPaths::writableLocation (QStandardPaths::AppLocalDataLocation);
  }

  inline QString config ()
  {
    return managed () ? profile + "/config"
      : QStandardPaths::writableLocation (QStandardPaths::ConfigLocation);
  }

  inline QString cache ()
  {
    return managed () ? profile + "/cache"
      : QStandardPaths::writableLocation (QStandardPaths::CacheLocation);
  }

  inline QString configurationFile (QStandardPaths::StandardLocation location, QString const& name)
  {
    return managed () ? QDir {config ()}.filePath (name) : QStandardPaths::locate (location, name);
  }
}
