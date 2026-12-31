#ifndef QMAP_TRANSMIT_POLICY_H
#define QMAP_TRANSMIT_POLICY_H

// The transmit period for which QMAP must mute its receiver, or 0 to keep
// receiving.  wsjtxPeriod is WSJT-X's published value: its T/R period while
// it transmits, otherwise 0.  receiveDuringTx is for stations whose receiver
// can be used while WSJT-X transmits, for example on satellites.
constexpr int qmapMutingPeriod (int wsjtxPeriod, bool receiveDuringTx) noexcept
{
  return !receiveDuringTx && wsjtxPeriod > 0 ? wsjtxPeriod : 0;
}

// The self-Doppler to remove from a decode's scheduled frequency.  QMAP
// assumes the sender holds a constant frequency on the Moon.  A satellite
// signal has no lunar Doppler, so none is removed with receiveDuringTx.
constexpr int qmapSelfDoppler (int lunarSelfDoppler, bool receiveDuringTx) noexcept
{
  return receiveDuringTx ? 0 : lunarSelfDoppler;
}

#endif // QMAP_TRANSMIT_POLICY_H
