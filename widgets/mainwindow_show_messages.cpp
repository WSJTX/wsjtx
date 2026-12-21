#include "mainwindow.h"
#include "Theme.hpp"
#include "MessageBox.hpp"
#include "TxOutputFaultPolicy.hpp"
#include <QProcess>
#include <QStringList>
#include <QSplashScreen>
#include <QStatusBar>
#include <QTimer>

void MainWindow::showSoundInError(const QString& errorMsg)
{
  if (m_closing) return;
  if (m_splash && m_splash->isVisible ()) m_splash->hide ();
  MessageBox::critical_message (this, tr ("Error in Sound Input"), errorMsg);
}

void MainWindow::invalidateSoundOutDevice(TxEvidence::TxOutputError const& error)
{
  TxEvidence::TxPlaybackContext active;
  if (m_txEvidenceSession == m_txEvidenceSourceSession)
    active = {m_txEvidenceSession, m_txEvidenceGeneration};
  bool const jtty = m_jttyTxLifecycle.active () || !m_jttyTransmitQueue.empty ();
  if (TxOutputFaultPolicy::decide (error, active, jtty) == TxOutputFaultPolicy::Action::Ignore) return;
  m_config.invalidate_audio_output_device (error.message);
}

void MainWindow::showSoundOutError(TxEvidence::TxOutputError const& error)
{
  if (m_closing) return;
  TxEvidence::TxPlaybackContext active;
  if (m_txEvidenceSession == m_txEvidenceSourceSession)
    active = {m_txEvidenceSession, m_txEvidenceGeneration};
  bool const jtty = m_jttyTxLifecycle.active () || !m_jttyTransmitQueue.empty ();
  auto const action = TxOutputFaultPolicy::decide (error, active, jtty);
  if (action == TxOutputFaultPolicy::Action::Ignore) return;

  auto const& errorMsg = error.message;
  noteTxStopReason (TxEvidence::TxStopReason::Error);
  if (action == TxOutputFaultPolicy::Action::Stop)
    requestTxStop (TxEvidence::TxStopReason::Error);
  if (jtty) {
    m_jttyQueueNotice = errorMsg;
    updateJttySendButton ();
  }
  showSoundOutMessage (errorMsg);
}

void MainWindow::showSoundOutMessage (QString const& message)
{
  if (m_closing) return;
  if (m_splash && m_splash->isVisible ()) m_splash->hide ();
  MessageBox::critical_message (this, tr ("Error in Sound Output"), message);
}

void MainWindow::showStatusMessage(const QString& statusMsg)
{
  statusBar()->showMessage(statusMsg, 5000);
}

// Like showStatusMessage, but with the whole bar red until the message
// expires or is replaced, for refusals an operator would otherwise miss.
void MainWindow::showStatusWarning(const QString& statusMsg)
{
  auto * const bar = statusBar ();
  if (m_statusWarningConnection) {
    disconnect (m_statusWarningConnection);
  }
  Theme::setState (bar, Theme::State::Error);
  bar->showMessage (statusMsg, 8000);
  // Connected after showMessage, so only a later change restores the style.
  m_statusWarningConnection = connect (bar, &QStatusBar::messageChanged, this, [this, bar] {
    disconnect (m_statusWarningConnection);
    m_statusWarningConnection = {};
    Theme::setState (bar, Theme::State::Normal);
  });
}

bool MainWindow::subProcessFailed (QProcess * process, int exit_code, QProcess::ExitStatus status)
{
  return subProcessFailed (process->program (), process->arguments (), exit_code, status,
                           m_valid && (exit_code || QProcess::NormalExit != status)
                           ? process->readAllStandardError () : QByteArray {});
}

bool MainWindow::subProcessFailed (QString const& program, QStringList const& processArguments,
                                   int exit_code, QProcess::ExitStatus status,
                                   QByteArray const& standardError)
{
  if (m_valid && (exit_code || QProcess::NormalExit != status))
    {
      QStringList arguments;
      for (auto argument: processArguments)
        {
          if (argument.contains (' ')) argument = '"' + argument + '"';
          arguments << argument;
        }
      if (m_splash && m_splash->isVisible ()) m_splash->hide ();
      MessageBox::critical_message (this, tr ("Subprocess Error")
                                    , tr ("Subprocess failed with exit code %1")
                                    .arg (exit_code)
                                    , tr ("Running: %1\n%2")
                                    .arg (program + ' ' + arguments.join (' '))
                                    .arg (QString {standardError}));
      return true;
    }
  return false;
}

void MainWindow::subProcessError (QProcess * process, QProcess::ProcessError)
{
  subProcessError (process->program (), process->arguments (), process->errorString ());
}

void MainWindow::subProcessError (QString const& program, QStringList const& processArguments,
                                  QString const& detail)
{
  if (m_valid)
    {
      QStringList arguments;
      for (auto argument: processArguments)
        {
          if (argument.contains (' ')) argument = '"' + argument + '"';
          arguments << argument;
        }
      if (m_splash && m_splash->isVisible ()) m_splash->hide ();
      MessageBox::critical_message (this, tr ("Subprocess error")
                                    , tr ("Running: %1\n%2")
                                    .arg (program + ' ' + arguments.join (' '))
                                    .arg (detail));
      m_valid = false;              // ensures exit if still constructing
      QTimer::singleShot (0, this, SLOT (close ()));
    }
}
