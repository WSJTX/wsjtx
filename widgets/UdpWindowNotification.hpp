// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef UDP_WINDOW_NOTIFICATION_HPP
#define UDP_WINDOW_NOTIFICATION_HPP

#include <QtCore/Qt>

template<typename Window, typename Alert>
void notifyUdpWindow (Window& window, bool notify, bool restore, Alert alert)
{
  bool const restoring = restore && window.isMinimized ();
  if (restoring) window.setWindowState (window.windowState () & ~Qt::WindowMinimized);

  // Some window managers restore a minimized window on activation.
  bool const activate = notify && !window.isMinimized ();
  if (restoring || activate) window.show ();
  if (activate)
    {
      window.raise ();
      window.activateWindow ();
    }
  if (notify) alert ();
}

#endif
