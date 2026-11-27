#include "SunNoise.hpp"

#include <algorithm>
#include <cmath>

#include <QRegularExpression>

namespace SunNoise
{
  namespace
  {
    constexpr double pi = 3.14159265358979323846;

    // Radio / optical solar radius ratio (secondhand summary of radio
    // observations at the 1999 eclipse; known only for 237-1420 MHz).
    struct Ratio {double freq_mhz; double ratio;};
    constexpr Ratio radius_ratio[] = {{237.0, 1.30}, {327.0, 1.23}, {408.0, 1.17}, {1420.0, 1.14}};
  }

  double preamp_temperature (double nf20_db, double t_phys, double k)
  {
    auto const te20 = reference_temperature * (std::pow (10.0, nf20_db / 10.0) - 1.0);
    auto const scale = 1.0 + k * (t_phys - nf_measured_at);
    return te20 * (scale > 0.0 ? scale : 0.0);
  }

  double effective_nf_db (double nf20_db, double t_phys, double k)
  {
    return 10.0 * std::log10 (1.0 + preamp_temperature (nf20_db, t_phys, k) / reference_temperature);
  }

  double receiver_temperature (double loss_db, double nf20_db, double t_phys, double k)
  {
    auto const l = std::pow (10.0, loss_db / 10.0);
    return (l - 1.0) * t_phys + l * preamp_temperature (nf20_db, t_phys, k);
  }

  double sun_temperature (double dish_m, double efficiency, double flux_sfu)
  {
    auto const radius = dish_m / 2.0;
    auto const ae = efficiency * pi * radius * radius;
    return ae * (flux_sfu * 1e-22) / (2.0 * boltzmann);
  }

  double y_factor (double t_sys_cold, double t_sun)
  {
    return (t_sys_cold + t_sun) / t_sys_cold;
  }

  double step_db (double t_sys_cold, double t_sun)
  {
    return 10.0 * std::log10 (y_factor (t_sys_cold, t_sun));
  }

  double beam_width_deg (double freq_mhz, double dish_m, double k)
  {
    return k * (299.792458 / freq_mhz) / dish_m;
  }

  double sun_disk_deg (double freq_mhz)
  {
    constexpr auto n = sizeof (radius_ratio) / sizeof (radius_ratio[0]);
    double r = radius_ratio[n - 1].ratio;
    if (freq_mhz <= radius_ratio[0].freq_mhz)
      {
        r = radius_ratio[0].ratio;
      }
    else if (freq_mhz < radius_ratio[n - 1].freq_mhz)
      {
        for (std::size_t i = 0; i + 1 < n; ++i)
          {
            auto const& a = radius_ratio[i];
            auto const& b = radius_ratio[i + 1];
            if (freq_mhz >= a.freq_mhz && freq_mhz <= b.freq_mhz)
              {
                auto const t = std::log (freq_mhz / a.freq_mhz) / std::log (b.freq_mhz / a.freq_mhz);
                r = a.ratio + t * (b.ratio - a.ratio);
                break;
              }
          }
      }
    return optical_sun_deg * r;
  }

  double moon_angle_deg (double distance_km)
  {
    return 2.0 * std::atan (moon_diameter_km / (2.0 * distance_km)) * 180.0 / pi;
  }

  double beam_fill (double disk_deg, double beam_deg)
  {
    auto const ratio = disk_deg / beam_deg;
    return 1.0 - std::pow (2.0, -ratio * ratio);
  }

  double dilution (double disk_deg, double beam_deg)
  {
    auto const ratio = disk_deg / beam_deg;
    auto const r2 = ratio * ratio;
    return r2 > 0.0 ? beam_fill (disk_deg, beam_deg) / (std::log (2.0) * r2) : 1.0;
  }

  FluxAt flux_at (double freq_mhz, std::vector<Anchor> anchors)
  {
    FluxAt r;
    anchors.erase (std::remove_if (anchors.begin (), anchors.end (),
                                   [] (Anchor const& a) {return a.freq_mhz <= 0.0 || a.flux <= 0.0;}),
                   anchors.end ());
    std::sort (anchors.begin (), anchors.end (),
               [] (Anchor const& a, Anchor const& b) {return a.freq_mhz < b.freq_mhz;});
    if (anchors.size () < 2 || freq_mhz <= 0.0) return r;
    for (auto const& a : anchors)
      {
        if (a.freq_mhz == freq_mhz)
          {
            r.valid = true;
            r.flux = a.flux;
            r.kind = FluxKind::measured;
            return r;
          }
      }
    std::size_t i {0};
    if (freq_mhz < anchors.front ().freq_mhz)
      {
        r.kind = FluxKind::extrapolated_below;
      }
    else if (freq_mhz > anchors.back ().freq_mhz)
      {
        i = anchors.size () - 2;
        r.kind = FluxKind::extrapolated_above;
      }
    else
      {
        while (i + 2 < anchors.size () && freq_mhz > anchors[i + 1].freq_mhz) ++i;
        r.kind = FluxKind::interpolated;
      }
    auto const& lo = anchors[i];
    auto const& hi = anchors[i + 1];
    r.index = std::log (hi.flux / lo.flux) / std::log (hi.freq_mhz / lo.freq_mhz);
    r.flux = lo.flux * std::pow (freq_mhz / lo.freq_mhz, r.index);
    r.valid = true;
    return r;
  }

  double worst_difference (std::vector<Anchor> const& anchors, std::vector<Anchor> const& theirs)
  {
    double worst {-1.0};
    for (auto const& t : theirs)
      {
        auto const ours = flux_at (t.freq_mhz, anchors);
        if (ours.valid) worst = std::max (worst, std::abs (ours.flux - t.flux));
      }
    return worst;
  }

  Result predict (Inputs const& in)
  {
    Result r;
    if (in.t_phys <= 0.0 || in.freq_mhz <= 0.0 || in.dish_m <= 0.0 || in.efficiency <= 0.0
        || in.loss_db < 0.0 || in.nf_db < 0.0 || in.t_ant_cold < 0.0
        || in.beam_k <= 0.0 || in.sun_deg < 0.0)
      return r;
    r.nf_effective_db = effective_nf_db (in.nf_db, in.t_phys, in.nf_coefficient);
    r.t_rx = receiver_temperature (in.loss_db, in.nf_db, in.t_phys, in.nf_coefficient);
    r.t_sys_cold = r.t_rx + in.t_ant_cold;
    if (r.t_sys_cold <= 0.0) return r;
    r.valid = true;
    r.beam_deg = beam_width_deg (in.freq_mhz, in.dish_m, in.beam_k);

    // the Sun needs a usable flux
    r.sun_deg = in.sun_deg > 0.0 ? in.sun_deg : sun_disk_deg (in.freq_mhz);
    if (in.flux > 0.0)
      {
        r.t_sun_point = sun_temperature (in.dish_m, in.efficiency, in.flux);
        r.dilution = in.beam_fill ? dilution (r.sun_deg, r.beam_deg) : 1.0;
        r.t_sun = r.t_sun_point * r.dilution;
        r.y = y_factor (r.t_sys_cold, r.t_sun);
        r.step_db = step_db (r.t_sys_cold, r.t_sun);
        r.sun_valid = true;
      }

    // the Moon: its brightness temperature times the share of the beam it fills
    // (a beam narrower than the Moon sees nearly all of it, a wide beam only a part)
    if (in.moon_temp >= 0.0 && in.moon_km > 0.0)
      {
        r.moon_deg = moon_angle_deg (in.moon_km);
        r.moon_fill = beam_fill (r.moon_deg, r.beam_deg);
        r.t_moon = in.moon_temp * r.moon_fill;
        r.moon_step_db = step_db (r.t_sys_cold, r.t_moon);
        r.moon_valid = true;
      }
    return r;
  }

  Learmonth parse_learmonth (QString const& page)
  {
    Learmonth out;
    auto text = page;
    text.remove (QRegularExpression {"<[^>]*>"});
    text.replace ("&nbsp;", " ");

    static QRegularExpression const updated {R"(\(last updated ([^)]+)\))"};
    auto const stamp = updated.match (text);
    if (stamp.hasMatch ()) out.updated = stamp.captured (1).simplified ();

    // First row: "Learmonth  24/11/26  04:11  final  1415  62  good"; the
    // following rows carry only "freq  flux  quality".
    static QRegularExpression const first {
      R"(Learmonth\s+(\d\d/\d\d/\d\d)\s+(\d\d:\d\d)\s+(\w+))"};
    auto const head = first.match (text);
    if (head.hasMatch ())
      {
        out.date = head.captured (1);
        out.time = head.captured (2);
        out.status = head.captured (3);
      }
    static QRegularExpression const row {
      R"((?m)^(?:[ \t]*Learmonth[ \t]+\d\d/\d\d/\d\d[ \t]+\d\d:\d\d[ \t]+\w+)?[ \t]*(\d{3,5})[ \t]+(\d+(?:\.\d+)?)(?:[ \t]+(\S+))?[ \t\r]*$)"};
    auto it = row.globalMatch (text);
    while (it.hasNext ())
      {
        auto const m = it.next ();
        Learmonth::Row r {m.captured (1).toDouble (), m.captured (2).toDouble (), m.captured (3)};
        auto const seen = std::any_of (out.rows.begin (), out.rows.end (),
                                       [&r] (Learmonth::Row const& x) {return x.freq_mhz == r.freq_mhz;});
        if (!seen && r.flux > 0.0) out.rows.push_back (r);
      }
    static QRegularExpression const interp {R"(Interpolated value for (\d+)\s*MHz:\s*(\d+(?:\.\d+)?))"};
    auto jt = interp.globalMatch (text);
    while (jt.hasNext ())
      {
        auto const m = jt.next ();
        out.interpolated.push_back ({m.captured (1).toDouble (), m.captured (2).toDouble ()});
      }
    out.valid = out.rows.size () >= 2;
    return out;
  }
}
