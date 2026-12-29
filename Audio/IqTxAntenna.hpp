#ifndef IQ_TX_ANTENNA_HPP__
#define IQ_TX_ANTENNA_HPP__

#include <optional>

// What the Radio IQ window shows for the transmit antenna of the band in use, and whether
// transmission is held. Ports are numbered as the receive ports (1 ANT1, 2 ANT2, 4 XVTR A, 6 XVTR B).
struct IqTxAntennaView
{
  enum class Hold
  {
    None,
    Unconfirmed,   // the operator has not chosen or confirmed a port for this band
    Unknown,       // a port is confirmed but the radio has not reported its transmit port
    Mismatch       // the radio reports a port other than the confirmed one
  };

  Hold hold;
  int shown_port;  // 0 shows nothing
  bool settled;    // false: the box is outlined and Tx is held
};

// iq_in_use: radio IQ is the receive source. band_known: the dial is inside a band of the band
// list. stored: the port confirmed for the band. reported: the radio's transmit port, 0 unknown.
inline IqTxAntennaView iq_tx_antenna_view (bool iq_in_use, bool band_known,
                                           std::optional<int> stored, int reported)
{
  using Hold = IqTxAntennaView::Hold;
  if (!iq_in_use || !band_known) return {Hold::None, reported, true};
  if (!stored) return {Hold::Unconfirmed, reported, false};
  if (reported <= 0) return {Hold::Unknown, *stored, false};
  if (reported != *stored) return {Hold::Mismatch, reported, false};
  return {Hold::None, *stored, true};
}

#endif
