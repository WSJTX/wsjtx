#ifndef WSJTX_LOGBOOK_SUN_NOISE_HPP
#define WSJTX_LOGBOOK_SUN_NOISE_HPP

#include <vector>

#include <QString>

//! Prediction of the cold-sky-to-Sun noise step (dB) as read on a spectrum
//! display, at any frequency, from the receive chain, the dish and the day's
//! quiet-Sun flux. Pure functions, no GUI.
//!
//!   L        = 10^(loss/10)
//!   Te       = Te20 (1 + k (T - 20 C)),  Te20 = 290 (10^(NF/10) - 1)
//!   Trx      = (L - 1) * Tphys + L * Te
//!   Tsys     = Trx + Tant_cold_sky
//!   Tsun     = Ae * S * 1e-22 / (2 k) * dilution,   Ae = eta * pi * (D/2)^2
//!   step(dB) = 10 log10 ((Tsys + Tsun) / Tsys)
//!
//! The factor 2 assumes a single-polarisation receiver. The cold-sky antenna
//! temperature (spillover + ground + sky) is an input, not computed. The
//! dilution (<= 1) allows for the Sun no longer being a point source in the
//! dish beam: see beam_fill() and dilution().
namespace SunNoise
{
  constexpr double boltzmann = 1.380649e-23;   // J/K
  constexpr double default_freq_mhz = 1296.0;
  constexpr double default_physical_temperature = 290.0;

  constexpr double reference_temperature = 290.0;   // IEEE, defines NF
  constexpr double nf_measured_at = 293.15;         // K (+20 C): the NF entered
  constexpr double default_nf_coefficient = 0.0034; // per K, ~ proportional to absolute T

  constexpr double optical_sun_deg = 0.533;    // mean optical diameter
  constexpr double default_beam_k = 70.0;      // HPBW = k lambda / D (typical taper)

  constexpr double moon_diameter_km = 3474.8;
  constexpr double default_moon_temperature = 240.0;   // K, brightness temperature
  constexpr double mean_moon_distance_km = 384400.0;

  //! The Moon as seen from the station now: what the astronomical data code
  //! knows. valid is false when it could not be worked out.
  struct MoonNow
  {
    bool valid {false};
    double distance_km {0.0};
    double elevation_deg {0.0};
  };

  //! Preamp equivalent input noise temperature (K) at physical temperature
  //! t_phys (K), from its noise figure measured at +20 C:
  //!   Te = Te20 * (1 + k (t_phys - 293.15)),  Te20 = 290 (10^(NF/10) - 1)
  //! The NF-to-Te conversion always uses 290 K. k is an empirical coefficient
  //! (0.0034 = proportional to absolute temperature), not a universal figure.
  double preamp_temperature (double nf20_db, double t_phys, double k);

  //! The noise figure (dB) that temperature corresponds to.
  double effective_nf_db (double nf20_db, double t_phys, double k);

  //! Receiver noise temperature (K), referred to the input of the lossy
  //! section ahead of the preamp; cable and preamp both at t_phys.
  double receiver_temperature (double loss_db, double nf20_db, double t_phys, double k);

  //! Antenna temperature (K) contributed by the Sun as a point source; flux
  //! in sfu, D in m, efficiency 0..1.
  double sun_temperature (double dish_m, double efficiency, double flux_sfu);

  //! Y-factor and its dB value.
  double y_factor (double t_sys_cold, double t_sun);
  double step_db (double t_sys_cold, double t_sun);

  //! Half-power beam width (deg) = k lambda / D.
  double beam_width_deg (double freq_mhz, double dish_m, double k = default_beam_k);

  //! Radio disk diameter (deg) of the Sun: the optical diameter times the
  //! radio/optical radius ratio (a sparse secondhand table known only for
  //! 237-1420 MHz; log-frequency interpolation, the end values held outside).
  double sun_disk_deg (double freq_mhz);

  //! Angular diameter of the Moon (deg) seen from distance_km, centre to centre.
  double moon_angle_deg (double distance_km);

  //! Fraction of a Gaussian beam of half-power width beam_deg filled by a
  //! uniform disk of diameter disk_deg centred in it: 1 - 2^-(disk/beam)^2.
  double beam_fill (double disk_deg, double beam_deg);

  //! Factor on the point-source Sun temperature: beam_fill / (ln 2 (disk/beam)^2).
  //! 1 for a small disk, falling as the Sun stops being a point source.
  double dilution (double disk_deg, double beam_deg);

  //! A measured (or quiet-Sun) flux at one frequency.
  struct Anchor
  {
    double freq_mhz;
    double flux;       // sfu
  };

  enum class FluxKind {measured, interpolated, extrapolated_below, extrapolated_above};

  struct FluxAt
  {
    bool valid {false};
    double flux {0.0};
    FluxKind kind {FluxKind::interpolated};
    double index {0.0};    // spectral index used; 0 for a measured point
  };

  //! Flux at freq_mhz by log-log (power law) interpolation between the two
  //! neighbouring anchors, as Learmonth does. Below the lowest / above the
  //! highest anchor the slope of the two nearest anchors is extrapolated.
  //! Non-positive anchors are ignored; fewer than two valid ones = not valid.
  FluxAt flux_at (double freq_mhz, std::vector<Anchor> anchors);

  //! Largest |flux_at - theirs| (sfu) over the given values; -1 if none usable.
  double worst_difference (std::vector<Anchor> const& anchors, std::vector<Anchor> const& theirs);

  struct Inputs
  {
    double freq_mhz {default_freq_mhz};
    double loss_db {0.0};
    double nf_db {0.0};
    double t_phys {default_physical_temperature};   // cable and preamp, K
    double nf_coefficient {default_nf_coefficient}; // per K, see preamp_temperature
    double dish_m {0.0};
    double efficiency {0.0};      // 0..1
    double t_ant_cold {0.0};      // K
    double flux {0.0};            // sfu at freq_mhz
    double beam_k {default_beam_k};
    double sun_deg {0.0};         // 0 = sun_disk_deg (freq)
    bool beam_fill {true};
    double moon_temp {default_moon_temperature};   // K
    double moon_km {mean_moon_distance_km};        // km, sets the Moon's apparent size
  };

  struct Result
  {
    bool valid {false};            // the receive chain could be worked out
    bool sun_valid {false};        // ... and a usable flux gave the Sun noise
    bool moon_valid {false};       // ... and the Moon inputs were usable
    double t_moon {0.0};           // antenna temperature of the Moon after beam fill
    double moon_fill {0.0};        // share of the beam the Moon fills
    double moon_deg {0.0};
    double moon_step_db {0.0};
    double nf_effective_db {0.0};  // preamp NF at the physical temperature
    double t_rx {0.0};
    double t_sys_cold {0.0};
    double t_sun_point {0.0};      // as a point source
    double t_sun {0.0};            // after the dilution
    double dilution {1.0};
    double beam_deg {0.0};
    double sun_deg {0.0};
    double y {1.0};
    double step_db {0.0};
  };

  Result predict (Inputs const&);

  //! Fluxes (sfu) found in the text of the BOM Learmonth "Quiet Solar (IFLUX)"
  //! page (HTML tags tolerated): the measured rows and Learmonth's own
  //! interpolated values.
  struct Learmonth
  {
    struct Row
    {
      double freq_mhz;
      double flux;
      QString quality;      // e.g. good, ?
    };
    bool valid {false};     // at least two rows
    std::vector<Row> rows;
    std::vector<Anchor> interpolated;   // "Interpolated value for 1540MHz: 64.6"
    QString date;           // as published, e.g. 24/11/26
    QString time;           // e.g. 04:11
    QString status;         // e.g. final
    QString updated;        // "last updated 24 Nov 2026 07:30 UT" (without the words)
  };

  Learmonth parse_learmonth (QString const& page);
}

#endif
