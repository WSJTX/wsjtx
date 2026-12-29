#include "IqHuntRun.hpp"

#include <cstdlib>
#include <sstream>

namespace IqHuntRun
{
  double periodSeconds (Slot const& s)
  {
    switch (s.mode)
      {
      case Mode::FT8: return 15.0;
      case Mode::FT4: return 7.5;
      case Mode::JT65: return 60.0;
      case Mode::Q65: return s.period_s;
      case Mode::WSPR: return 120.0;
      }
    return 15.0;
  }

  std::vector<std::string> jt9Args (Slot const& s, std::string const& dir, std::string const& wav,
                                    std::string const& mycall)
  {
    std::vector<std::string> a;
    auto const sub = std::string (1, s.submode);
    switch (s.mode)
      {
      case Mode::FT8: a = {"--ft8", "-p", "15", "-d", "3"}; break;
      case Mode::FT4: a = {"--ft4", "-p", "7", "-d", "3"}; break;
      case Mode::JT65:
        // depth 35 = deep search, which reads CALL3.TXT from the -a directory
        a = {"--jt65", "-b", sub, "-p", "60", "-d", "35", "-f", "1500", "-F", "1000", "-X", "64"};
        break;
      case Mode::Q65:
        a = {"--q65", "-b", sub, "-p", std::to_string (s.period_s), "-d", "3",
             "-f", "1500", "-F", "1000", "-X", "64"};
        break;
      case Mode::WSPR: return {};
      }
    a.insert (a.end (), {"-L", "200", "-H", "4900"});
    if (!mycall.empty ()) a.insert (a.end (), {"-c", mycall});
    a.insert (a.end (), {"-a", dir, "-t", dir, wav});
    return a;
  }

  std::vector<std::string> wsprdArgs (std::string const& dir, std::string const& wav, double dial_mhz)
  {
    std::ostringstream f;
    f.precision (6);
    f << std::fixed << dial_mhz;
    return {"-a", dir, "-f", f.str (), wav};
  }

  std::optional<WsprSpot> parseWsprLine (std::string const& line)
  {
    std::istringstream in {line};
    std::vector<std::string> t;
    for (std::string w; in >> w;) t.push_back (w);
    if (t.size () < 7) return std::nullopt;
    auto number = [] (std::string const& s, double& v)
      {
        char * end = nullptr;
        v = std::strtod (s.c_str (), &end);
        return end && *end == '\0' && !s.empty ();
      };
    WsprSpot r;
    double snr, dt, f, p;
    if (t[0].size () != 6 || t[1].size () != 4 || !number (t[2], snr) || !number (t[3], dt)
        || !number (t[4], f))
      return std::nullopt;
    r.utc = t[1];
    r.snr = static_cast<int> (snr);
    r.dt = dt;
    r.freq_mhz = f;
    r.call = t[5];
    if (number (t[6], p))
      {
        // type 2 message: call and power only, no grid
        r.power_dbm = static_cast<int> (p);
        return r;
      }
    if (t.size () < 8 || !number (t[7], p)) return std::nullopt;
    r.grid = t[6];
    r.power_dbm = static_cast<int> (p);
    return r;
  }
}
