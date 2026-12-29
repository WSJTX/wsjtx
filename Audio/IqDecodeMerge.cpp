#include "IqDecodeMerge.hpp"

#include <cmath>
#include <cstddef>

namespace
{
  std::string squeeze (std::string const& s)
  {
    std::string out;
    bool space = false;
    for (char c : s)
      {
        if (c == ' ' || c == '\t')
          {
            space = !out.empty ();
          }
        else
          {
            if (space) out += ' ';
            space = false;
            out += c;
          }
      }
    return out;
  }

  bool has_ooo (std::string const& squeezed)
  {
    return squeezed.size () > 4 && squeezed.compare (squeezed.size () - 4, 4, " OOO") == 0;
  }

  bool better (IqChannelDecode const& a, IqChannelDecode const& b)
  {
    return a.snr > b.snr || (a.snr == b.snr && a.channel < b.channel);
  }
}

std::vector<IqChannelDecode> mergeChannelDecodes (std::vector<IqChannelDecode> const& in,
                                                  double tolerance_hz)
{
  std::vector<std::string> key;
  std::vector<bool> ooo;                    // the message ended in " OOO"
  key.reserve (in.size ());
  for (auto const& d : in)
    {
      // JT65 adds "OOO" to a message sent with an inverted sync; channels that hear the same
      // signal can differ in that, so it is not part of what makes two decodes the same
      std::string k = squeeze (d.message);
      ooo.push_back (has_ooo (k));
      if (ooo.back ()) k.resize (k.size () - 4);
      key.push_back (std::move (k));
    }

  std::vector<IqChannelDecode> out;
  std::vector<std::string> out_key;
  std::vector<bool> out_ooo;
  for (std::size_t i = 0; i < in.size (); ++i)
    {
      bool merged = false;
      for (std::size_t j = 0; j < out.size () && !merged; ++j)
        {
          if (out_key[j] == key[i]
              && std::fabs (out[j].rf_offset_hz - in[i].rf_offset_hz) < tolerance_hz)
            {
              if (better (in[i], out[j])) out[j] = in[i];
              out_ooo[j] = out_ooo[j] || ooo[i];
              merged = true;
            }
        }
      if (!merged)
        {
          out.push_back (in[i]);
          out_key.push_back (key[i]);
          out_ooo.push_back (ooo[i]);
        }
    }
  // the signal was heard with an inverted sync by one of the copies: the line says so, whichever copy is best
  for (std::size_t j = 0; j < out.size (); ++j)
    if (out_ooo[j] && !has_ooo (squeeze (out[j].message))) out[j].message = out_key[j] + " OOO";
  return out;
}
