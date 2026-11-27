// -*- Mode: C++ -*-
#ifndef ASTRO_H
#define ASTRO_H

#include <utility>

#include <QDateTime>
#include <QDialog>
#include <QScopedPointer>

#include "Radio.hpp"

class QSettings;
class Configuration;
namespace Ui {
  class Astro;
}

class Astro final
  : public QDialog
{
  Q_OBJECT;

public:
  using Frequency = Radio::Frequency;
  using FrequencyDelta = Radio::FrequencyDelta;

  explicit Astro(QSettings * settings, Configuration const *, QWidget * parent = nullptr);
  ~Astro ();
  double getDgrd() const;  // added for Bob KA1GT
  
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
                         bool dx_is_self,
                         bool bTx,
                         bool bAuto,
                         bool no_tx_QSY,
                         double TR_period);

  bool doppler_tracking () const;
  bool bDither();
  void selectOwnEcho();
  void selectOnDxEcho();
  void setSkedFreq(double freqMHz);
  qint32 nfRIT();
  qint32 DopplerMethod();
  qint32 largeOffset();

  Q_SLOT void nominal_frequency (Frequency rx, Frequency tx);
  Q_SIGNAL void tracking_update () const;
  Q_SIGNAL void skedFreq(double freqMHz) const;

protected:
  void showEvent (QShowEvent *) override;
  void resizeEvent (QResizeEvent *) override;
  void hideEvent (QHideEvent *) override;
  void closeEvent (QCloseEvent *) override;

private slots:
  void on_rbConstFreqOnMoon_clicked(bool);
  void on_rbFullTrack_clicked(bool);
  void on_rbNoDoppler_clicked(bool);
  void on_rbOwnEcho_clicked(bool);
  void on_rbOnDxEcho_clicked(bool);
  void on_rbCallDx_clicked(bool);
  void on_cbDopplerTracking_toggled(bool);
  void on_pbSet_clicked();

private:
  void read_settings ();
  void write_settings ();
  void check_split ();
  void ensure_visible ();

  QSettings * settings_;
  Configuration const * configuration_;
  QScopedPointer<Ui::Astro> ui_;

  double m_skedFreq {1296.065};
  qint32 m_DopplerMethod;
  int m_dop;
  int m_dop00;
  int m_ephemeris_result {-1};
  int ibShift;
  //int m_dx_two_way_dop;
  bool astroStart = true;
  double m_dgrd = 0.0; // added for Bob KA1GT
  bool m_moon_known {false};
  double m_moon_distance_km {0.0};
  double m_moon_elevation_deg {0.0};
  QDateTime m_moon_time;
};

inline
bool operator == (Astro::Correction const& lhs, Astro::Correction const& rhs)
{
  return lhs.rx == rhs.rx && lhs.tx == rhs.tx;
}

inline
bool operator != (Astro::Correction const& lhs, Astro::Correction const& rhs)
{
  return !(lhs == rhs);
}

#endif // ASTRO_H
