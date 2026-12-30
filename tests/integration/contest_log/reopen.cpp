#include "widgets/mainwindow.h"

#include <QLineEdit>
#include <QSignalBlocker>

#include "DockWidget.h"
#include "ui_mainwindow.h"
#include "models/CabrilloLog.hpp"
#include "widgets/CabrilloLogWindow.hpp"

QString MainWindow::checkContestLogTest ()
{
  ui->contest_log_action->trigger ();
  m_contestLogDock->closeDockWidget ();
  ui->contest_log_action->trigger ();
  auto * count = m_contestLogWindow->findChild<QLineEdit *> ("nQSO_lineEdit");
  if (!count || !count->isVisible ()) return "Reopening the Cabrillo log did not show the QSO count.";

  auto const original = count->text ();
  int updates = 0;
  QString last_update;
  QObject observer;
  connect (count, &QLineEdit::textChanged, &observer, [&] (QString const& text) {
    ++updates;
    last_update = text;
    // Identical text would hide duplicate slot calls.
    QSignalBlocker blocked {count};
    count->setText (original);
  });

  auto * log = m_logBook.contest_log ();
  int const new_count = log->n_qso () + 1;
  Q_EMIT log->qso_count_changed (new_count);
  if (updates != 1 || last_update != QStringLiteral ("%1  QSOs").arg (new_count))
    return QStringLiteral ("Expected one Cabrillo QSO count update after reopening, got %1.").arg (updates);
  return {};
}
