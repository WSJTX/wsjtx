#ifndef IQ_CENTER_HPP_
#define IQ_CENTER_HPP_

#include <QString>

// Where the operator may put the IQ center, and what a band gets back when it is revisited.
// The center is an RF frequency in Hz; 0 means "follow the dial".
namespace IqCenter
{
  // The center range (Hz) that leaves the dial inside what the stream carries with the main
  // receive channel's whole passband, 200 to 5800 Hz above the dial. False when none fits.
  bool allowedRange (double dial_hz, int input_rate_hz, double usable_fraction,
                     double& lowest_hz, double& highest_hz);

  // The center to ask for when the operator enters requested_hz: 0 stays 0, anything else is
  // brought into the allowed range.
  double clampRequest (double requested_hz, double dial_hz, int input_rate_hz,
                       double usable_fraction);

  struct Restore
  {
    double held_hz;     // the center to hold on this band, 0 = follow the dial
    double store_hz;    // what to keep for the band, 0 = nothing
  };

  // What a band returns to: the center stored for it when the dial is still covered, the dial
  // itself (stored in place of the old value) when it is not, and 0 (follow the dial) when
  // nothing was stored.
  Restore onBandReturn (double stored_hz, double dial_hz, int input_rate_hz, double usable_fraction);

  struct DialMove
  {
    bool changed;       // the held center is replaced
    double held_hz;
    double store_hz;
  };

  // The dial moved. The center held for held_band is replaced by the dial when the dial is no
  // longer covered by it. Nothing changes while the dial is in another band than the one the
  // center was held for: a band change arrives as a dial move first, and the dial of the new band
  // must never replace the center of the band being left. A frequency outside every band has the
  // empty band name, which counts as a band of its own.
  DialMove onDialMove (double held_hz, QString const& held_band, QString const& dial_band, double dial_hz,
                       int input_rate_hz, double usable_fraction);
}

#endif
