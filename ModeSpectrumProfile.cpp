#include "ModeSpectrumProfile.hpp"

ModeSpectrumProfile modeSpectrumProfile (QString const& mode, bool jt9FastRequested,
                                         bool vhfFeatures, int submode)
{
  auto const jt9Fast = mode == "JT9" && jt9FastRequested && vhfFeatures
    && submode >= 4 && submode <= 7;
  auto const fastProcessing = mode == "MSK144" || jt9Fast;
  return {fastProcessing ? PrimarySpectrum::Fast : PrimarySpectrum::Wide,
          mode == "Echo", jt9Fast};
}
