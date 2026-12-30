// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CONTEXT_MENU_TEST_SUPPORT_HPP
#define CONTEXT_MENU_TEST_SUPPORT_HPP

#include <functional>
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMetaObject>
#include <QPointer>

namespace ContextMenuTest
{
  inline QStringList open (QAbstractScrollArea& view, QPoint const& point, QString const& trigger = {},
                           std::function<void ()> beforeTrigger = {},
                           QContextMenuEvent::Reason reason = QContextMenuEvent::Mouse)
  {
    QCoreApplication::processEvents ();
    QStringList labels;
    QObject scope;
    // QMenu::exec runs a nested event loop until the popup closes.
    // Use a queued invocation rather than a 0 ms timer so macOS Cocoa does not
    // close the popup re-entrantly while QCocoaWindow::setVisible is still on stack.
    QMetaObject::invokeMethod (&scope, [&] {
      QPointer<QMenu> menu {qobject_cast<QMenu *> (QApplication::activePopupWidget ())};
      if (!menu) return;
      QPointer<QAction> selected;
      for (auto * action : menu->actions ())
        {
          labels << (action->isSeparator () ? QString {} : action->text ());
          if (!trigger.isEmpty () && action->text () == trigger) selected = action;
        }
      if (beforeTrigger) beforeTrigger ();
      if (selected) selected->trigger ();
      if (menu) menu->close ();
    }, Qt::QueuedConnection);
    auto * target = reason == QContextMenuEvent::Keyboard ? static_cast<QWidget *> (&view) : view.viewport ();
    QContextMenuEvent event {reason, point, target->mapToGlobal (point)};
    QApplication::sendEvent (target, &event);
    QCoreApplication::processEvents ();
    return labels;
  }
}

#endif
