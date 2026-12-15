#ifndef MODE_SPECTRUM_PROFILE_HPP
#define MODE_SPECTRUM_PROFILE_HPP

#include <QString>

enum class PrimarySpectrum
{
  Wide,
  Fast
};

struct ModeSpectrumProfile
{
  PrimarySpectrum primary {PrimarySpectrum::Wide};
  bool echoSupplement {false};
  bool jt9Fast {false};

  bool fastProcessing () const {return primary == PrimarySpectrum::Fast;}
};

ModeSpectrumProfile modeSpectrumProfile (QString const& mode, bool jt9FastRequested,
                                         bool vhfFeatures, int submode);

#endif
