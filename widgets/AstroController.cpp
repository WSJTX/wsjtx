#include "AstroController.hpp"

#include <algorithm>
#include <cmath>

#include <QDebug>
#include <QDir>
#include <QSettings>
#include <QTextStream>

#include "Configuration.hpp"

#include "moc_AstroController.cpp"

extern "C" {
  void astrosub(int nyear, int month, int nday, double uth, double freqMoon,
                const char * mygrid, const char * hisgrid, bool use_home_coordinates,
                double home_latitude, double home_longitude,
                double * azsun, double * elsun, double * azmoon,
                double * elmoon, double * azmoondx, double * elmoondx, int * ntsky,
                int * ndop, int * ndop00, double * ramoon, double * decmoon, double * dgrd,
                double * poloffset, double * xnr, bool extraazel, double * techo, double * width1,
                double * width2, bool bTx, const char * AzElFileName,
                const char * jpleph, int * ephemeris_result);
}

namespace
{
  constexpr int ephemeris_jpl = 0;
  constexpr int ephemeris_analytic_fallback = 1;
  constexpr int ephemeris_invalid_input = 2;
  constexpr int ephemeris_unavailable = 3;
  constexpr double half_light_second_km = 149896.229;   // echo delay -> distance

  // Topocentric angular separation (degrees) of the Sun and Moon from their
  // azimuths and elevations (degrees); spherical law of cosines.
  double sun_moon_separation (double azsun, double elsun, double azmoon, double elmoon)
  {
    constexpr double deg = 3.14159265358979323846 / 180.0;
    double c = std::sin (elsun * deg) * std::sin (elmoon * deg)
      + std::cos (elsun * deg) * std::cos (elmoon * deg) * std::cos ((azsun - azmoon) * deg);
    return std::acos (std::max (-1.0, std::min (1.0, c))) / deg;
  }
}

AstroController::AstroController (QSettings * settings, Configuration const * configuration)
  : settings_ {settings}
  , configuration_ {configuration}
  , tracking_selected_ {settings_->value ("Astro/DopplerTracking", false).toBool ()}
  , doppler_method_ {settings_->value ("Astro/DopplerMethod", 0).toInt ()}
  , shift_mhz_ {qBound (-30, settings_->value ("Astro/ShiftValue", 0).toInt (), 30)}
  , sked_locked_ {settings_->value ("Astro/LockSkedFreq", false).toBool ()}
{
  // Transmit shift always starts disarmed in a new session.
}

void AstroController::write_settings () const
{
  settings_->setValue ("Astro/DopplerTracking", tracking_selected_);
  settings_->setValue ("Astro/DopplerMethod", doppler_method_);
  settings_->setValue ("Astro/EnableShift", shift_enabled_);
  settings_->setValue ("Astro/ShiftValue", shift_mhz_);
  settings_->setValue ("Astro/LockSkedFreq", sked_locked_);
}

void AstroController::set_tracking_selected (bool selected)
{
  if (tracking_selected_ == selected) return;
  tracking_selected_ = selected;
  Q_EMIT tracking_update ();
}

void AstroController::set_doppler_method (int method)
{
  if (doppler_method_ == method) return;
  doppler_method_ = method;
  Q_EMIT tracking_update ();
}

void AstroController::set_shift_enabled (bool enabled)
{
  if (shift_enabled_ == enabled) return;
  shift_enabled_ = enabled;
  if (doppler_method_ == 10) Q_EMIT tracking_update ();
}

void AstroController::nominal_frequency (Frequency rx, Frequency tx, bool control_pressed)
{
  if (!sked_locked_ || !nominal_initialized_ || control_pressed)
    {
      nominal_rx_ = rx;
      nominal_tx_ = tx;
      nominal_tx_shifted_ = shift_enabled_;
      if (rx > 450000) nominal_initialized_ = true;
      Q_EMIT nominal_frequency_changed ();
    }
}

void AstroController::set_sked_frequency (double mhz)
{
  sked_frequency_ = mhz;
  Q_EMIT sked_frequency_changed ();
}

bool AstroController::moon_now (QDateTime const& t, QString const& mygrid, bool use_home_coordinates,
                      double home_latitude, double home_longitude, QString const& jpleph_file,
                      double& distance_km, double& elevation_deg)
{
  double azsun, elsun, azmoon, elmoon, azmoondx, elmoondx;
  double ramoon, decmoon, dgrd, poloffset, xnr, techo, width1, width2;
  int ntsky, ndop, ndop00, ephemeris_result;
  double const uth {t.time().hour () + t.time().minute () / 60.0
                    + (t.time().second () + 0.001 * t.time().msec ()) / 3600.0};
  astrosub (t.date().year (), t.date().month (), t.date().day (), uth,
            144000000.0,                 // only the Doppler depends on this
            mygrid.toLatin1 ().data (), "", use_home_coordinates,
            home_latitude, home_longitude,
            &azsun, &elsun, &azmoon, &elmoon, &azmoondx, &elmoondx, &ntsky,
            &ndop, &ndop00, &ramoon, &decmoon, &dgrd, &poloffset, &xnr,
            false, &techo, &width1, &width2, false,
            nullptr,                     // don't overwrite azel.dat
            jpleph_file.toLocal8Bit ().constData (), &ephemeris_result);
  if (ephemeris_result == ephemeris_invalid_input || ephemeris_result == ephemeris_unavailable
      || techo <= 0.0)
    return false;
  distance_km = techo * half_light_second_km;   // half the round trip at the speed of light
  elevation_deg = elmoon;
  return true;
}

bool AstroController::moon_distance_elevation (double& distance_km, double& elevation_deg, QDateTime * when) const
{
  if (!m_moon_known) return false;
  distance_km = m_moon_distance_km;
  elevation_deg = m_moon_elevation_deg;
  if (when) *when = m_moon_time;
  return true;
}

auto AstroController::astroUpdate(QDateTime const& t, QString const& mygrid, QString const& hisgrid,
     bool use_home_coordinates, double home_latitude, double home_longitude, Frequency freq,
     bool bEchoMode, bool bTx, bool useOwnPath, bool no_tx_QSY, double TR_period) -> Correction
{
  Frequency freq_moon {freq};
  double azsun,elsun,azmoon,elmoon,azmoondx,elmoondx;
  double ramoon,decmoon,dgrd,poloffset,xnr,techo,width1,width2;
  int ntsky, dop, dop00, ephemeris_result;
  QString date {t.date().toString("yyyy MMM dd").trimmed ()};
  QString utc {t.time().toString().trimmed ()};
  int nyear {t.date().year()};
  int month {t.date().month()};
  int nday {t.date().day()};
  int nhr {t.time().hour()};
  int nmin {t.time().minute()};
  double sec {t.time().second() + 0.001*t.time().msec()};
  double uth {nhr + nmin/60.0 + sec/3600.0};
  if(freq_moon < 1) freq_moon = 144000000;
  // (without a configuration, as in the unit tests, there is no azel.dat to write
  // and no JPLEPH to find: the analytic ephemeris is used)
  QString const AzElFileName = configuration_
    ? QDir::toNativeSeparators (configuration_->azel_directory ().absoluteFilePath ("azel.dat"))
    : QString {};
  QString const jpleph = configuration_ ? configuration_->data_dir ().absoluteFilePath ("JPLEPH") : QString {};
  bool const extraazel = settings_->value ("Configuration/AzElExtraLines", false).toBool ();

  astrosub(nyear, month, nday, uth, static_cast<double> (freq_moon),
           mygrid.toLatin1 ().data (),
           hisgrid.toLatin1().data(), use_home_coordinates, home_latitude, home_longitude,
           &azsun, &elsun, &azmoon, &elmoon,
           &azmoondx, &elmoondx, &ntsky, &dop, &dop00, &ramoon, &decmoon,
           &m_dgrd, &poloffset, &xnr, extraazel, &techo, &width1, &width2,
           bTx,
           configuration_ ? AzElFileName.toLocal8Bit ().constData () : nullptr,
           jpleph.toLocal8Bit ().constData (), &ephemeris_result);

  // keep the Moon figures of this update for others (before techo is reused below)
  m_moon_known = ephemeris_result != ephemeris_invalid_input
    && ephemeris_result != ephemeris_unavailable && techo > 0.0;
  if (m_moon_known)
    {
      m_moon_distance_km = techo * half_light_second_km;
      m_moon_elevation_deg = elmoon;
      m_moon_time = t;
    }

  auto report_ephemeris_transition = [this] (int result)
    {
      if (result == m_ephemeris_result)
        {
          return;
        }
      if (result == ephemeris_analytic_fallback)
        {
          qWarning () << "JPL ephemeris unavailable; using analytic fallback";
        }
      else if (result == ephemeris_invalid_input)
        {
          qWarning () << "Invalid astronomical date or time";
        }
      else if (result == ephemeris_unavailable)
        {
          qWarning () << "No valid lunar ephemeris result";
        }
      else if (result == ephemeris_jpl && m_ephemeris_result >= 0)
        {
          qInfo () << "JPL ephemeris available again";
        }
      m_ephemeris_result = result;
    };

  report_ephemeris_transition (ephemeris_result);
  if (ephemeris_result == ephemeris_invalid_input)
    {
      ephemeris_text_ = " " + date + "\nUTC:  " + utc + "\nEphem: Invalid input";
      Q_EMIT ephemeris_updated ();
      return {};
    }
  if (ephemeris_result == ephemeris_unavailable)
    {
      ephemeris_text_ = " " + date + "\nUTC:  " + utc + "\nEphem: Unavailable";
      Q_EMIT ephemeris_updated ();
      return {};
    }

  ephemeris_text_.clear ();
  {
    QTextStream out {&ephemeris_text_};
    out << " " << date << "\n"
      "UTC:  " << utc << "\n"
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        << Qt::fixed
#else
      << fixed
#endif
      << qSetFieldWidth (6)
      << qSetRealNumberPrecision (1)
      << "Az:     " << azmoon << "\n"
      "El:     " << elmoon << "\n"
      "SelfDop:" << dop00 << "\n"
      "Width:  " << int(width1+0.5) << "\n"
      << qSetRealNumberPrecision (2)
      << "Delay:  " << techo << "\n"
      << qSetRealNumberPrecision (1)
      << "DxAz:   " << azmoondx << "\n"
      "DxEl:   " << elmoondx << "\n"
      "DxDop:  " << dop << "\n"
      "DxWid:  " << int(width2+0.5) << "\n"
      "Dec:    " << decmoon << "\n"
      "SunAz:  " << azsun << "\n"
      "SunEl:  " << elsun << "\n"
      "SunSep: " << sun_moon_separation (azsun, elsun, azmoon, elmoon) << "\n"
      "Freq:   " << freq / 1.e6 << "\n";
    if (ephemeris_result == ephemeris_analytic_fallback)
      {
        out << "Ephem: Analytic fallback\n";
      }
    if(freq>=5000000ull) {                     //Suppress data not relevant below VHF
      out << "Tsky:   " << ntsky << "\n"
        "Dpol:   " << poloffset << "\n"
        "MNR:    " << xnr << "\n"
        "Dist:   " << int((techo*149896)) << "\n"
        "Dgrd:   " << m_dgrd;
    }
  }

  Correction correction;
  correction.dop=dop00;
  correction.width=width1;
  if(hisgrid!="" and !useOwnPath) {
    correction.dop=dop;
    correction.width=width2;
  }
  int const ibShift = shift_enabled_ ? 1000000 * shift_mhz_ : 0;
  if (tracking_selected_) {
    rit_enabled_ = bEchoMode && doppler_method_ == 0;
    switch (doppler_method_)
      {
      case 1:
      case 4:
        correction.rx = dop;
        break;
      case 3: // Both stations do full correction on Rx and none on Tx
        correction.rx = dop00;
        break;
      case 2:
        // Doppler correction to constant frequency on Moon
        correction.rx = dop00 / 2;
        break;
      default:
        break;
      }
    switch (doppler_method_)
      {
      case 1:
      case 2: correction.tx = -correction.rx + ibShift;
        break;
      case 3: correction.tx = 0;
        break;
      case 4:
        correction.tx = ibShift + (2 * (dop - (dop00 / 2))) - dop;
        break;
      case 5: correction.tx = ibShift - dop00;
        break;
      default: correction.tx = ibShift;
        break;
      }
    if (bEchoMode && doppler_method_ == 1) correction.rx = 0;

    if (no_tx_QSY && 3 != doppler_method_ && 0 != doppler_method_)
      {
       // calculate a single correction for transmit half way through
       // the period as a compromise for rigs that can't CAT QSY
       // while transmitting
        //
        // use a base time of (secs-since-epoch + 2) so as to be sure
        // we do the next period if we calculate just before it starts
        auto sec_since_epoch = t.toMSecsSinceEpoch ()/1000 + 2;
        auto target_sec = sec_since_epoch - fmod(double(sec_since_epoch),TR_period) + 0.5*TR_period;
        auto target_date_time = QDateTime::fromMSecsSinceEpoch (target_sec * 1000, Qt::UTC);
        int nyear {target_date_time.date().year()};
        int month {target_date_time.date().month()};
        int nday {target_date_time.date().day()};
        int nhr {target_date_time.time().hour()};
        int nmin {target_date_time.time().minute()};
        double sec {target_date_time.time().second() + 0.001*target_date_time.time().msec()};
        double uth {nhr + nmin/60.0 + sec/3600.0};
        astrosub(nyear, month, nday, uth, static_cast<double> (freq_moon),
                  mygrid.toLatin1 ().data (),
                  hisgrid.toLatin1().data(), use_home_coordinates, home_latitude, home_longitude,
                  &azsun, &elsun, &azmoon, &elmoon,
                  &azmoondx, &elmoondx, &ntsky, &dop, &dop00, &ramoon, &decmoon,
                  &dgrd, &poloffset, &xnr, extraazel, &techo, &width1, &width2,
                  bTx,
                  nullptr,      // don't overwrite azel.dat
                  jpleph.toLocal8Bit ().constData (), &ephemeris_result);

        report_ephemeris_transition (ephemeris_result);
        if (ephemeris_result == ephemeris_invalid_input
            || ephemeris_result == ephemeris_unavailable)
          {
            Q_EMIT ephemeris_updated ();
            return {};
          }

        FrequencyDelta offset {0};
        switch (doppler_method_)
          {
          case 1:
            // All Doppler correction done here; DX station stays at nominal dial frequency.
            offset = bEchoMode ? (dop00 - ibShift) : (dop - ibShift);
            break;

          case 2:
            // Doppler correction to constant frequency on Moon
            offset = (dop00 / 2) - ibShift;
            break;

          case 4:
            // Doppler correction for OnDxEcho
            offset = dop - (2 * (dop - (dop00 / 2))) - ibShift;
            break;

          case 5: offset = dop00 - ibShift;
            break;
          default: offset = -ibShift;
              break;
          }
        correction.tx = -offset;

      }
  }
  correction.techo=techo;
  Q_EMIT ephemeris_updated ();
  return correction;
}
