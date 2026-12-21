// CW mode: the transmit path from typed text to the live-entry audio queue.
// Tx only -- received CW is copied by the operator, so there is no decoder
// side to this mode. The queue, PTT and live-entry machinery are JTTY's,
// reached through liveEntryMode (); only the audio is generated here.

#include "mainwindow.h"
#include "ui_mainwindow.h"

#include "widgets/CwTransmit.hpp"

namespace
{
  // Half a dit short of nothing. Below this the operator cannot usefully type
  // and the generator's rounding starts to matter.
  constexpr int kMinCwWpm = 5;
  constexpr int kMaxCwWpm = 35;
}

double MainWindow::cwWpm() const
{
  return std::clamp (ui->sbCwWpm->value (), kMinCwWpm, kMaxCwWpm);
}

// Pinned for the whole over: queued audio and the Tx dial both depend on it,
// so a change made mid-over waits for the next over. Doppler still retunes
// the tone through the audio offset.
int MainWindow::cwTxFreq() const
{
  return m_jttyTxLifecycle.active () && m_cwOverTxFreq > 0
    ? m_cwOverTxFreq : ui->TxFreqSpinBox_2->value ();
}

// The tone the generator sends, in the same audio frame everything else uses.
double MainWindow::cwToneHz() const
{
  return cwTxFreq () - m_operatingFrequency.audioOffset ();
}

void MainWindow::syncCwGenerator()
{
  if (!m_jttyTxLifecycle.active ()) m_cwOverTxFreq = ui->TxFreqSpinBox_2->value ();
  m_cwGenerator.setWpm (cwWpm ());
  m_cwGenerator.setToneHz (cwToneHz ());
}

// The Tx dial offset belongs to the rig's CW dial convention, so it follows
// the Rx VFO's mode: commanded by WSJT-X, or reported by the rig when the
// operator set it with mode control off. The commanded mode counts at once,
// so the dial is placed before the first over rather than after it.
bool MainWindow::cwReceiveModeActive() const
{
  if (m_mode != "CW") return false;
  if (m_config.split_receive_mode_available ()
      && m_config.receive_mode_override () == Transceiver::CW) return true;
  return m_rigState.mode () == Transceiver::CW
    || m_rigState.mode () == Transceiver::CW_R;
}

// Records what the mode wants, not what the rig can do: send_transceiver ()
// applies the same gate when it builds each command, so testing it here too
// would latch a false answer whenever the mode is established before the rig
// is open -- CW restored at startup, for one.
void MainWindow::applyCwReceiveMode()
{
  if (storeCwReceiveMode ()) m_config.send_receive_mode ();
}

// Without sending it, so a mode switch's QSY can carry it. Returns whether
// it changed.
bool MainWindow::storeCwReceiveMode()
{
  return m_config.receive_mode_override (m_mode == "CW" && ui->cbCwRxVfoCw->isChecked ()
                                         ? Transceiver::CW : Transceiver::UNK, false);
}

// Greyed out where it has no effect: Mode = None, Split other than Rig, or
// a rig that cannot hold separate VFO modes. Those can change as the rig
// opens, so this follows rig updates as well as Settings.
void MainWindow::updateCwRxVfoCwEnabled()
{
  ui->cbCwRxVfoCw->setEnabled (m_config.split_receive_mode_available ());
}

// The Tx dial offset follows the Rx VFO's mode, so it moves with it.
void MainWindow::on_cbCwRxVfoCw_toggled (bool)
{
  if (m_mode != "CW") return;
  applyCwReceiveMode ();
  setXIT (ui->TxFreqSpinBox->value ());
}

// The report %R sends: what is typed, or the usual EME exchange if nothing is.
QString MainWindow::cwReport() const
{
  auto const typed = ui->cwReportEntry->text ().trimmed ().toUpper ();
  return typed.isEmpty () ? QStringLiteral ("55N") : typed;
}

MainWindow::Frequency MainWindow::transmittedFrequency () const
{
  return Cw::transmittedFrequency (m_operatingFrequency.rx (),
                                   ui->TxFreqSpinBox->value (),
                                   cwReceiveModeActive ());
}

void MainWindow::clearCwQsoFields()
{
  ui->cwReportEntry->clear ();
  ui->cwNameEntry->clear ();
  m_cwReportSent.clear ();
}

void MainWindow::on_pbCwClear_clicked()
{
  clearCwQsoFields ();
}

// The thresholds derive from the generator's unit, and words are rendered as
// they are committed, so a new speed applies from the next word.
void MainWindow::on_sbCwWpm_valueChanged (int)
{
  if (m_mode != "CW") return;
  syncCwGenerator ();
}

// Below one frame for JTTY; below two average characters for CW, which keeps
// the operator's lead the same number of characters at any speed.
qint64 MainWindow::liveEntryCommitThreshold() const
{
  if (m_mode != "CW") return Jtty::samplesPerFrame;
  return m_cwGenerator.silenceSamples (Cw::commitUnits);
}

// Lead time for queueing the next filler; covers the enqueue round trip.
qint64 MainWindow::liveEntryFillerLead() const
{
  if (m_mode != "CW") return Jtty::samplesPerFrame / 2;
  return m_cwGenerator.silenceSamples (Cw::fillerUnits);
}

// One segment per character, so each can be painted on its own.
// The generator is persistent: phase and the sub-sample timing residue carry
// across calls, so a long over neither drifts nor clicks at a character edge.
void MainWindow::execute_cw_tx(qint64 requestId, QString message)
{
  syncCwGenerator ();
  if (!m_jttyTxLifecycle.active ()) m_cwAfterSpace = true;
  auto segments = Cw::segmentText (m_cwGenerator, message,
                                   cwTxFreq (), m_cwAfterSpace);
  if (segments.isEmpty ()) {
    Q_EMIT jttyTextRejected (requestId, JttyTxRejectReason::Empty);
    return;
  }
  m_jttyQueueNotice = segments.size () < message.size ()
    ? tr ("Characters with no Morse form were dropped.")
    : QString {};
  enqueueJttySegments (requestId, std::move (segments));
}
