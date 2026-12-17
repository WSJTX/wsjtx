// -*- Mode: C++ -*-
#ifndef MODE_TRAITS_HPP_
#define MODE_TRAITS_HPP_

#include <QString>

namespace ModeTraits
{
  // Typed text goes out as it is entered, with no T/R sequence.
  inline bool isLiveEntry (QString const& mode)
  {
    return mode == QStringLiteral ("JTTY") || mode == QStringLiteral ("CW");
  }

  // CW is transmit only: the waterfall runs for tuning, but nothing decodes.
  inline bool hasDecoder (QString const& mode)
  {
    return mode != QStringLiteral ("CW");
  }

  inline bool usesJt9Process (QString const& mode, bool fast9)
  {
    return !isLiveEntry (mode) && mode != QStringLiteral ("WSPR") && mode != QStringLiteral ("MSK144")
      && !fast9;
  }
}

#endif
