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

// The tone the generator sends, in the same audio frame everything else uses.
double MainWindow::cwToneHz() const
{
  return ui->TxFreqSpinBox_2->value () - m_operatingFrequency.audioOffset ();
}

void MainWindow::syncCwGenerator()
{
  m_cwGenerator.setWpm (cwWpm ());
  m_cwGenerator.setToneHz (cwToneHz ());
}

// Below one frame for JTTY; below two average characters for CW, which keeps
// the operator's lead the same number of characters at any speed.
qint64 MainWindow::liveEntryCommitThreshold() const
{
  if (m_mode != "CW") return Jtty::samplesPerFrame;
  return m_cwGenerator.silenceSamples (Cw::commitUnits);
}

qint64 MainWindow::liveEntryFillerLead() const
{
  if (m_mode != "CW") return Jtty::samplesPerFrame / 2;
  return m_cwGenerator.silenceSamples (Cw::fillerUnits);
}

// Half the inter-character gap puts the cut clear of the elements, and far
// enough ahead of the next character that a 25 ms progress poll cannot overrun
// into its first mark -- half a gap is 51 ms even at 35 WPM.
qint64 MainWindow::cwAbortPoint() const
{
  return Cw::abortPoint (
    m_jttyTransmitQueue.requests (), m_jttyQueueProgress.served_samples,
    m_cwGenerator.silenceSamples (Cw::unitsBetweenCharacters / 2.0));
}

// True once the deferred abort has been armed and is waiting for its sample.
bool MainWindow::cwAbortPending() const
{
  return m_cwAbortAtSample > 0;
}

void MainWindow::maybeFinishCwAbort()
{
  if (!cwAbortPending ()
      || m_jttyQueueProgress.served_samples < m_cwAbortAtSample) return;
  m_cwAbortAtSample = 0;
  abort_jtty_tx ();
}

// One segment per character, so each can be painted and stopped at on its own.
// The generator is persistent: phase and the sub-sample timing residue carry
// across calls, so a long over neither drifts nor clicks at a character edge.
void MainWindow::execute_cw_tx(qint64 requestId, QString message)
{
  syncCwGenerator ();
  auto segments = Cw::segmentText (m_cwGenerator, message,
                                   ui->TxFreqSpinBox_2->value ());
  if (segments.isEmpty ()) {
    Q_EMIT jttyTextRejected (requestId, JttyTxRejectReason::Empty);
    return;
  }
  m_jttyQueueNotice = segments.size () < message.size ()
    ? tr ("Characters with no Morse form were dropped.")
    : QString {};
  enqueueJttySegments (requestId, std::move (segments));
}
