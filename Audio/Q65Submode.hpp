#ifndef Q65_SUBMODE_HPP__
#define Q65_SUBMODE_HPP__

// The widest Q65 submode offered for a T/R period, as an index: 0 is A. The main window and the
// radio IQ decoders share it. The decoder itself accepts at least as much (q65_max_submode).
inline int q65HighestSubmode (int period_s)
{
  switch (period_s)
    {
    case 15: return 2;
    case 30: return 3;
    case 120: return 5;
    default: return 4;
    }
}

#endif
