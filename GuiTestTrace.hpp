// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ApplicationPaths.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <cstdio>

namespace GuiTestTrace
{
  inline QElapsedTimer elapsed;
  inline bool failed {};

  // The driver may buffer stderr until exit. Keep a separate record for its watchdog.
  inline void phase (char const * event)
  {
    if (!ApplicationPaths::managed ()) return;
    if (!elapsed.isValid ()) elapsed.start ();
    QByteArray line = "role=" + QFileInfo {ApplicationPaths::profile}.fileName ().toLatin1 ()
      + " pid=" + QByteArray::number (QCoreApplication::applicationPid ())
      + " ms=" + QByteArray::number (elapsed.elapsed ()) + " phase=" + event + '\n';
    QFile journal {ApplicationPaths::profile + "/phases"};
    if (!journal.open (QIODevice::WriteOnly | QIODevice::Append)
        || journal.write (line) != line.size () || !journal.flush ()) failed = true;
    std::fputs (line.constData (), stderr);
    std::fflush (stderr);
  }
}
