#include "mainwindow.h"
#include "activeStations.h"
#include "Decoder/decodedtext.h"

void MainWindow::ARRL_Digi_Update(DecodedText dt)
{
  QString call, grid;
  dt.deCallAndGrid (call, grid);
  if (grid.contains (grid_regexp))
    {
      auto& station = m_activeCall[call];
      if (station.grid4 != grid)
        {
          int az, km;
          station.grid4 = grid;
          station.points = azimuth_and_km (grid.left (4) + QStringLiteral ("mm"), az, km)
            ? arrlDigiPoints (km) : 0;
        }
    }

  m_points = -1;
  auto const station = m_activeCall.constFind (call);
  if (station != m_activeCall.cend () && station->points > 0
      && !station->workedBands.contains (nominalRxBand ()))
    m_points = station->points;
  updateRate ();
}

void MainWindow::ARRL_Digi_Display()
{
  if(m_mode=="Q65") {
    displayQ65ActiveStations();
    return;
  }
  if (m_mode == "FT8" && m_specOp == SpecOp::FOX) {
    if (m_ActiveStationsWidget != NULL) {
      m_ActiveStationsWidget->setClickOK(true);
    }
    return;
  }
  // DisplayMode::Standard is rendered by the live Call Roster rather than the
  // legacy plain-text list.
}
