#include "astro.h"

#include <QApplication>
#include <QFile>
#include <QTextStream>
#include <QSettings>
#include <QDateTime>
#include <QTimeZone>
#include <QDir>
#include <QCloseEvent>
#include <QScreen>
#include <QRegion>
#include <QDebug>
#include <math.h>
#include <algorithm>
#include <cmath>

#include "Configuration.hpp"
#include "SettingsGroup.hpp"
#include "qt_helpers.hpp"
#include "mycustomspinbox.h"

#include "ui_astro.h"
#include "moc_astro.cpp"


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

Astro::Astro(QSettings * settings, Configuration const * configuration, QWidget * parent)
  : QWidget {parent}
  , settings_ {settings}
  , configuration_ {configuration}
  , ui_ {new Ui::Astro}
  , m_DopplerMethod {0}
  , m_dop {0}
  , m_dop00 {0}
  //, m_dx_two_way_dop {0}
{
  ui_->setupUi (this);
  if (isWindow ()) setWindowFlags (Qt::Dialog | Qt::WindowTitleHint);
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Astronomical Data"));
  setBackgroundRole (QPalette::Base);
  setAutoFillBackground (true);
  ui_->sbSked_kHz->setAccessibleName (tr ("Sked frequency (kHz)"));
  ui_->sbibShift->setAccessibleName (tr ("Transmit shift (MHz)"));
  ui_->cbEnableShift->setAccessibleName (tr ("Enable transmit shift"));
  ui_->sbRIT->setAccessibleName (tr ("Receiver incremental tuning (Hz)"));
  ui_->cbDither->setAccessibleName (tr ("Echo dither"));
  ui_->cbLockSkedFreq->setAccessibleName (tr ("Lock sked frequency"));
  for (auto * box : {ui_->cbDopplerTracking, ui_->cbEnableShift, ui_->cbDither, ui_->cbLockSkedFreq})
    box->setFocusPolicy (Qt::StrongFocus);

  connect (ui_->cbDopplerTracking, &QAbstractButton::toggled, ui_->doppler_widget, &QWidget::setVisible);
  read_settings ();
  for (auto * button : ui_->dt_groupBox->findChildren<QRadioButton *> ())
    {
      auto const updateFocus = [button] (bool checked) {
        button->setFocusPolicy (checked ? Qt::StrongFocus : Qt::ClickFocus);
      };
      updateFocus (button->isChecked ());
      connect (button, &QRadioButton::toggled, button, updateFocus);
    }
  ui_->text_label->clear ();
}

Astro::~Astro ()
{
  Q_EMIT tracking_update ();
  if (isVisible ()) write_settings ();
}

void Astro::closeEvent (QCloseEvent * e)
{
  write_settings ();
  e->ignore ();                 // do not allow closure by the window system
}

void Astro::read_settings ()
{
  SettingsGroup g (settings_, "Astro");
  bool b=settings_->value("DopplerTracking",false).toBool();
//  bool sh=settings_->value("EnableShift",false).toBool();
  ui_->cbDopplerTracking->setChecked(b);
  ui_->doppler_widget->setVisible (ui_->cbDopplerTracking->isChecked ());
//  ui_->cbEnableShift->setChecked(sh);
  m_DopplerMethod=settings_->value("DopplerMethod",0).toInt();
  int shVal=settings_->value("ShiftValue",0).toInt();
  ui_->sbibShift->setValue(shVal);
  bool c=settings_->value("LockSkedFreq",false).toBool();
  ui_->cbLockSkedFreq->setChecked(c);
 
  switch (m_DopplerMethod)
    {
    case 0: ui_->rbNoDoppler->setChecked (true); break;
    case 1: ui_->rbFullTrack->setChecked (true); break;
    case 2: ui_->rbConstFreqOnMoon->setChecked (true); break;
    case 3: ui_->rbOwnEcho->setChecked (true); break;
    case 4: ui_->rbOnDxEcho->setChecked (true); break;
    case 5: ui_->rbCallDx->setChecked (true); break;
    case 10: ui_->rbNoDoppler->setChecked (true); break;
    }
  if (isWindow ()) move (settings_->value ("window/pos", pos ()).toPoint ());
}

void Astro::write_settings ()
{
  SettingsGroup g (settings_, "Astro");
  settings_->setValue ("DopplerTracking", ui_->cbDopplerTracking->isChecked());
  settings_->setValue ("DopplerMethod",m_DopplerMethod);
  if (isWindow ()) settings_->setValue ("window/pos", pos ());
  settings_->setValue ("EnableShift", ui_->cbEnableShift->isChecked());
  settings_->setValue ("ShiftValue",ui_->sbibShift->value());
  settings_->setValue ("LockSkedFreq",ui_->cbLockSkedFreq->isChecked());
}

void Astro::showEvent (QShowEvent * event)
{
  QWidget::showEvent (event);
  ensure_visible ();
}

void Astro::resizeEvent (QResizeEvent * event)
{
  QWidget::resizeEvent (event);
  if (isVisible ()) ensure_visible ();
}

void Astro::ensure_visible ()
{
  if (!isWindow ()) return;
  auto const frame = frameGeometry ();
  auto screen = QGuiApplication::primaryScreen ();
  int largest_overlap = 0;
  for (auto candidate : QGuiApplication::screens ())
    {
      auto const available = candidate->availableGeometry ();
      if (available.contains (frame)) return;
      QRegion uncovered {frame};
      for (auto sibling : candidate->virtualSiblings ())
        uncovered -= QRegion {sibling->availableGeometry ()};
      if (uncovered.isEmpty ()) return;
      auto const overlap = frame.intersected (available);
      auto const area = overlap.width () * overlap.height ();
      if (area > largest_overlap)
        {
          screen = candidate;
          largest_overlap = area;
        }
    }
  if (!screen) return;

  auto const available = screen->availableGeometry ();
  // Oversized fixed layouts stay anchored at the top so the title bar is reachable.
  auto const x = qBound (available.left (), frame.left (),
                        qMax (available.left (), available.right () - frame.width () + 1));
  auto const y = qBound (available.top (), frame.top (),
                        qMax (available.top (), available.bottom () - frame.height () + 1));
  move (pos () + QPoint {x, y} - frame.topLeft ());
}

bool Astro::moon_now (QDateTime const& t, QString const& mygrid, bool use_home_coordinates,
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

bool Astro::moon_distance_elevation (double& distance_km, double& elevation_deg, QDateTime * when) const
{
  if (!m_moon_known) return false;
  distance_km = m_moon_distance_km;
  elevation_deg = m_moon_elevation_deg;
  if (when) *when = m_moon_time;
  return true;
}

auto Astro::astroUpdate(QDateTime const& t, QString const& mygrid, QString const& hisgrid,
     bool use_home_coordinates, double home_latitude, double home_longitude, Frequency freq,
     bool bEchoMode, bool bTx, bool bAuto, bool no_tx_QSY, double TR_period) -> Correction
{
  Frequency freq_moon {freq};
  double azsun,elsun,azmoon,elmoon,azmoondx,elmoondx;
  double ramoon,decmoon,dgrd,poloffset,xnr,techo,width1,width2;
  int ntsky, ephemeris_result;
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
  SettingsGroup g (settings_, "Configuration");
  bool extraazel=settings_->value("AzElExtraLines",false).toBool();
  
  // changed argument from &dgrd to &m_dgrd added for Bob KA1GT 
  astrosub(nyear, month, nday, uth, static_cast<double> (freq_moon),
           mygrid.toLatin1 ().data (),
           hisgrid.toLatin1().data(), use_home_coordinates, home_latitude, home_longitude,
           &azsun, &elsun, &azmoon, &elmoon,
           &azmoondx, &elmoondx, &ntsky, &m_dop, &m_dop00, &ramoon, &decmoon,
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
      ui_->text_label->setText (" " + date + "\nUTC:  " + utc
                                + "\nEphem: Invalid input");
      return {};
    }
  if (ephemeris_result == ephemeris_unavailable)
    {
      ui_->text_label->setText (" " + date + "\nUTC:  " + utc
                                + "\nEphem: Unavailable");
      return {};
    }

  QString message;
  {
    QTextStream out {&message};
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
      "SelfDop:" << m_dop00 << "\n"
      "Width:  " << int(width1+0.5) << "\n"
      << qSetRealNumberPrecision (2)
      << "Delay:  " << techo << "\n"
      << qSetRealNumberPrecision (1)
      << "DxAz:   " << azmoondx << "\n"
      "DxEl:   " << elmoondx << "\n"
      "DxDop:  " << m_dop << "\n"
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
        "Dist:   " << int((techo*149896)) << "\n" //wdg
        "Dgrd:   " << m_dgrd; //changed dgrd to m_dgrd added for Bob KA1GT	
    }
  }
  ui_->text_label->setText(message);

  Correction correction;
  correction.dop=m_dop00;
  correction.width=width1;
  if(hisgrid!="" and !bAuto) {
    correction.dop=m_dop;
    correction.width=width2;
  }
  //ibShift=2000000;
  
  if (ui_->cbEnableShift->isChecked()) {
  ibShift=ui_->sbibShift->value();
  ibShift=1000000*ibShift;
  }else{
	ibShift=0;  
  }
	  
  if (ui_->cbDopplerTracking->isChecked()) {
    ui_->sbRIT->setEnabled(bEchoMode and m_DopplerMethod==0);
    switch (m_DopplerMethod)
      {
    case 10:  correction.rx = 0;
        break;
      case 1: // All Doppler correction done here; DX station stays at nominal dial frequency.
        correction.rx =  m_dop; 
        break;
      case 4: // All Doppler correction done here; DX station stays at nominal dial frequency. (Trial for OnDxEcho)
        correction.rx =  m_dop;
        break;
        //case 5: // All Doppler correction done here; DX station stays at nominal dial frequency.
      case 3: // Both stations do full correction on Rx and none on Tx
        //correction.rx = bEchoMode ? m_dop00 : m_dop;
        correction.rx =  m_dop00; // Now always sets RX to *own* echo freq
        break;
      case 2:
        // Doppler correction to constant frequency on Moon
        correction.rx = m_dop00 / 2;
        break;
      default: correction.rx = 0;
          break;
      }
    switch (m_DopplerMethod)
      {
      case 10:  correction.tx = ibShift;
          break;
      case 1: correction.tx = -correction.rx + ibShift;
        break;
      //case 2: correction.tx = -correction.rx;
	  case 2: correction.tx = -correction.rx + ibShift;
        break;
      case 3: correction.tx = 0;
        break;
      case 4: // correction.tx = m_dop - m_dop00;
        correction.tx = ibShift+(2 * (m_dop - (m_dop00/2))) - m_dop;
        break;
      case 5: correction.tx = ibShift- m_dop00;
        break;
      default: correction.tx = ibShift;
        break;
      }
    
    
    if(bEchoMode && m_DopplerMethod == 1) correction.rx = 0;
    if(10==m_DopplerMethod) {
        correction.tx = ibShift;
        correction.rx = 0;
    }

    if (no_tx_QSY && 3 != m_DopplerMethod && 0 != m_DopplerMethod)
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
                  &azmoondx, &elmoondx, &ntsky, &m_dop, &m_dop00, &ramoon, &decmoon,
                  &dgrd, &poloffset, &xnr, extraazel, &techo, &width1, &width2,
                  bTx,
                  nullptr,      // don't overwrite azel.dat
                  jpleph.toLocal8Bit ().constData (), &ephemeris_result);

        report_ephemeris_transition (ephemeris_result);
        if (ephemeris_result == ephemeris_invalid_input
            || ephemeris_result == ephemeris_unavailable)
          {
            return {};
          }

        FrequencyDelta offset {0};
        switch (m_DopplerMethod)
          {
          case 10:
            offset = -ibShift;// version for _7// maybe +?
            break;
          case 1:
            // All Doppler correction done here; DX station stays at nominal dial frequency.
            offset = bEchoMode ? (m_dop00 - ibShift) : (m_dop - ibShift);
            break;

          case 2:
            // Doppler correction to constant frequency on Moon
            offset = (m_dop00 / 2) - ibShift;
            break;

          case 4:
            // Doppler correction for OnDxEcho
            offset = m_dop - (2 * (m_dop - (m_dop00/2))) - ibShift;// maybe +?
            break;

            //case 5: correction.tx = - m_dop00;
          case 5: offset = m_dop00 - ibShift;// version for _7// maybe +?
            break;
          default: offset = -ibShift;// version for _7// maybe +?
              break;
          }
        correction.tx = -offset;
        //qDebug () << "correction.tx (no tx qsy):" << correction.tx;
      }
  }
  correction.techo=techo;
//  qDebug() << "AA0" << m_DopplerMethod << bAuto << correction.tx << correction.rx << correction.width;
  return correction;
}

//added for Bob KA1GT
double Astro::getDgrd() const
{
    return m_dgrd;
}

void Astro::check_split ()
{
  /*  TEMPORARILY DISABLE
  if (doppler_tracking () && configuration_ && !configuration_->split_mode ())
    {
      MessageBox::warning_message (this, tr ("Doppler Tracking Error"),
                                   tr ("Split operating is required for Doppler tracking"),
                                   tr ("Go to \"Menu->File->Settings->Radio\" to enable split operation"));
      ui_->rbNoDoppler->click ();
    }
  */
}

void Astro::on_rbFullTrack_clicked(bool)
{
  m_DopplerMethod = 1;
  check_split ();
  Q_EMIT tracking_update ();
}

void Astro::on_rbOnDxEcho_clicked(bool)
{
  m_DopplerMethod = 4;
  check_split ();
  //if (checked) {
  //  m_dx_two_way_dop = 2 * (m_dop - (m_dop00/2));
  //  qDebug () << "Starting Doppler:" << m_dx_two_way_dop;
  //}
  Q_EMIT tracking_update ();
}

void Astro::on_rbOwnEcho_clicked(bool)
{
  m_DopplerMethod = 3;
  check_split ();
  Q_EMIT tracking_update ();
}

void Astro::on_rbCallDx_clicked(bool)
{
  m_DopplerMethod = 5;
  check_split ();
  Q_EMIT tracking_update ();
}

void Astro::on_rbConstFreqOnMoon_clicked(bool)
{
  m_DopplerMethod = 2;
  check_split ();
  Q_EMIT tracking_update ();
}

void Astro::on_rbNoDoppler_clicked(bool)
{
  if (ui_->cbEnableShift->isChecked()) {
    m_DopplerMethod = 10;
  } else {
    m_DopplerMethod = 0;
  }
  check_split ();
  Q_EMIT tracking_update ();
}

bool Astro::doppler_tracking () const
{
  return ui_->cbDopplerTracking->isChecked () && m_DopplerMethod;
}

void Astro::on_cbDopplerTracking_toggled(bool)
{
  check_split ();
  Q_EMIT tracking_update ();
}

void Astro::nominal_frequency (Frequency rx, Frequency tx)
{
  if (!ui_->cbLockSkedFreq->isChecked() or astroStart or QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier)) {
    ui_->sked_frequency_label->setText (Radio::pretty_frequency_MHz_string (rx));
    ui_->sked_tx_frequency_label->setText (Radio::pretty_frequency_MHz_string (tx));
    if (ui_->cbEnableShift->isChecked()) ui_->sked_tx_frequency_label->setText ("N/A Tx Shift!");
    if (rx > 450000) astroStart = false;
  }
}

void Astro::hideEvent (QHideEvent * e)
{
  Q_EMIT tracking_update ();
  QWidget::hideEvent (e);
}

bool Astro::bDither()
{
  return ui_->cbDither->isChecked();
}

void Astro::selectOwnEcho()
{
  ui_->rbOwnEcho->click();
}

void Astro::selectOnDxEcho()
{
  ui_->rbOnDxEcho->click();
}

qint32 Astro::nfRIT()
{
  if(m_DopplerMethod==0) {
    return ui_->sbRIT->value();
  } else {
    return 0;
  }
}

qint32 Astro::DopplerMethod()
{
  return m_DopplerMethod;
}

void Astro::on_pbSet_clicked()
{
  double freqMHz=int(m_skedFreq) + 0.001*ui_->sbSked_kHz->value();
  if (ui_->pbSet->hasFocus()) emit skedFreq(freqMHz);
}

void Astro::setSkedFreq(double freqMHz)
{
  m_skedFreq=freqMHz;
  int MHz=m_skedFreq;
  int kHz=qRound(1000*(m_skedFreq - MHz));
  ui_->sbSked_kHz->setValue(kHz);
}
