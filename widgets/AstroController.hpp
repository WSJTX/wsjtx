#ifndef ASTRO_CONTROLLER_HPP
#define ASTRO_CONTROLLER_HPP

#include <functional>
#include <optional>
#include <utility>

#include <QDateTime>
#include <QDir>
#include <QObject>

#include "Radio.hpp"

class QSettings;

class AstroController final : public QObject
{
  Q_OBJECT

public:
  using Frequency = Radio::Frequency;
  using FrequencyDelta = Radio::FrequencyDelta;

  struct Paths
  {
    std::function<QDir ()> azel_directory;
    std::optional<QDir> data_dir;
  };

  explicit AstroController (QSettings * settings, Paths paths = {});
  void write_settings () const;

  struct Correction
  {
    Correction ()
      : rx {0}
      , tx {0}
      , dop {0}
      , width {0}
      , techo {0}
    {}
    Correction (Correction const&) = default;
    Correction& operator = (Correction const&) = default;

    // testing facility used to test Doppler corrections on
    // terrestrial links
    void reverse ()
    {
      std::swap (rx, tx);
    }

    FrequencyDelta rx;
    FrequencyDelta tx;
    double dop;
    double width;
    double techo;
  };

  //! The Moon as seen from the station at time t, from the same ephemeris
  //! code as the astronomical data (azel.dat is not touched): distance in km
  //! and elevation in degrees. False if the date or the ephemeris is unusable.
  static bool moon_now (QDateTime const& t, QString const& mygrid,
                        bool use_home_coordinates, double home_latitude,
                        double home_longitude, QString const& jpleph_file,
                        double& distance_km, double& elevation_deg);

  //! The Moon figures of the last astroUpdate, the ones the window shows:
  //! distance in km and elevation in degrees, and the time they are for.
  //! False until an update has produced them. Lets another window use them
  //! instead of asking the ephemeris code (and its saved state) again.
  bool moon_distance_elevation (double& distance_km, double& elevation_deg,
                                QDateTime * when = nullptr) const;

  Correction astroUpdate(QDateTime const& t,
                         QString const& mygrid,
                         QString const& hisgrid,
                         bool use_home_coordinates,
                         double home_latitude,
                         double home_longitude,
                         Frequency frequency,
                         bool bEchoMode,
                         bool bTx,
                         bool useOwnPath,
                         bool no_tx_QSY,
                         double TR_period);

  bool tracking_selected () const { return tracking_selected_; }
  bool doppler_tracking () const
  {
    return tracking_selected_ && (doppler_method_ == 10 ? shift_enabled_ : doppler_method_ != 0);
  }
  int DopplerMethod () const { return doppler_method_; }
  int nfRIT () const { return doppler_method_ == 0 ? rit_ : 0; }
  double getDgrd () const { return m_dgrd; }

  bool dither () const { return dither_; }
  bool shift_enabled () const { return shift_enabled_; }
  int shift_mhz () const { return shift_mhz_; }
  bool sked_locked () const { return sked_locked_; }
  bool rit_enabled () const { return rit_enabled_; }
  int rit () const { return rit_; }
  double sked_frequency () const { return sked_frequency_; }
  Frequency nominal_rx () const { return nominal_rx_; }
  Frequency nominal_tx () const { return nominal_tx_; }
  bool nominal_tx_shifted () const { return nominal_tx_shifted_; }
  QString const& ephemeris_text () const { return ephemeris_text_; }

  void set_tracking_selected (bool selected);
  void set_doppler_method (int method);
  void set_dither (bool enabled) { dither_ = enabled; }
  void set_shift_enabled (bool enabled);
  void set_shift_mhz (int mhz) { shift_mhz_ = qBound (-30, mhz, 30); }
  void set_sked_locked (bool locked) { sked_locked_ = locked; }
  void set_rit (int hz) { rit_ = hz; }
  void set_sked_frequency (double mhz);
  void nominal_frequency (Frequency rx, Frequency tx, bool control_pressed);

  Q_SIGNAL void tracking_update ();
  Q_SIGNAL void ephemeris_updated ();
  Q_SIGNAL void nominal_frequency_changed ();
  Q_SIGNAL void sked_frequency_changed ();

private:
  QSettings * settings_;
  Paths paths_;
  bool tracking_selected_;
  int doppler_method_;
  bool shift_enabled_ {false};
  int shift_mhz_;
  bool sked_locked_;
  bool dither_ {false};
  int rit_ {0};
  bool rit_enabled_ {false};
  double sked_frequency_ {1296.065};
  Frequency nominal_rx_ {0};
  Frequency nominal_tx_ {0};
  bool nominal_tx_shifted_ {false};
  bool nominal_initialized_ {false};
  QString ephemeris_text_;

  int m_ephemeris_result {-1};
  double m_dgrd {0.0};
  bool m_moon_known {false};
  double m_moon_distance_km {0.0};
  double m_moon_elevation_deg {0.0};
  QDateTime m_moon_time;
};

#endif
