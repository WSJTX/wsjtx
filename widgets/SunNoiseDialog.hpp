// -*- Mode: C++ -*-
#ifndef WSJTX_WIDGETS_SUN_NOISE_DIALOG_HPP
#define WSJTX_WIDGETS_SUN_NOISE_DIALOG_HPP

#include <functional>
#include <vector>

#include <QWidget>

#include "logbook/SunNoise.hpp"

class QSettings;
class QBoxLayout;
class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QDoubleSpinBox;
class QLabel;
class QNetworkAccessManager;
class QPushButton;
class QShowEvent;
class QTimer;

//! Tools | Sun noise predictor: the expected cold-sky-to-Sun and
//! cold-sky-to-Moon noise steps in dB at a chosen frequency, from the receive
//! chain, the dish, the day's quiet-Sun flux (Learmonth's four quiet-Sun
//! fluxes, fetched on request or typed in) and the Moon's distance. Three
//! tabs: Predict (the inputs you change and the two answers), Settings (set
//! once) and Details (the full working). See logbook/SunNoise.hpp.
class SunNoiseDialog final
  : public QWidget
{
  Q_OBJECT

public:
  //! moon_now, if given, says how far away the Moon is from the station now;
  //! it is asked once a minute while "Moon distance now" is ticked and the
  //! window is visible, and not at all while it is hidden.
  using MoonNowFunction = std::function<SunNoise::MoonNow ()>;

  explicit SunNoiseDialog (QSettings *, MoonNowFunction moon_now = {}, QWidget * parent = nullptr);
  ~SunNoiseDialog ();

  SunNoise::Result result () const {return result_;}
  //! Flux at the chosen frequency now in use (sfu); 0 if the flux inputs are unusable.
  double flux () const {return flux_;}
  //! Feed a fetched Learmonth page as if it had just arrived.
  void learmonth_page (QString const& page);

  QDialogButtonBox * addCloseButton ();
  void write_settings ();

protected:
  //! The window stays alive when closed, so the Moon's distance is brought up
  //! to date each time it is shown again.
  bool eventFilter (QObject *, QEvent *) override;
  void showEvent (QShowEvent *) override;
  void closeEvent (QCloseEvent *) override;
  void changeEvent (QEvent *) override;
  void resizeEvent (QResizeEvent *) override;
  void keyPressEvent (QKeyEvent *) override;

private:
  void style_results ();
  void read_settings ();
  void fetch ();
  void recalculate ();
  double frequency () const;   // MHz as typed or chosen; 0 if not a number

  static constexpr int anchor_count = 4;

  QBoxLayout * predict_layout_ {};
  QBoxLayout * settings_columns_ {};
  QBoxLayout * settings_answers_ {};
  QSettings * settings_;
  QNetworkAccessManager * network_;
  MoonNowFunction moon_now_;
  QTimer * moon_timer_;
  QComboBox * freq_;          // editable, band presets; MHz
  QDoubleSpinBox * loss_;
  QDoubleSpinBox * nf_;
  QDoubleSpinBox * t_phys_;   // degrees C
  QDoubleSpinBox * nf_k_;
  QDoubleSpinBox * dish_;
  QDoubleSpinBox * efficiency_;
  QDoubleSpinBox * t_ant_;
  QDoubleSpinBox * sun_deg_;  // 0 = automatic
  QCheckBox * beam_fill_;
  QDoubleSpinBox * moon_k_;
  QCheckBox * moon_auto_;
  QDoubleSpinBox * moon_km_;
  QDoubleSpinBox * anchor_[anchor_count];   // 1415, 2695, 4995, 15400 MHz
  QLabel * quality_[anchor_count];
  QPushButton * fetch_button_;
  QLabel * fetch_status_;
  QLabel * sun_value_ {};
  QLabel * moon_value_;
  QLabel * settings_sun_;     // the same two answers on the Settings tab
  QLabel * settings_moon_;
  QLabel * info_label_;
  QLabel * warning_label_;
  QLabel * details_label_;
  SunNoise::Result result_;
  std::vector<SunNoise::Anchor> theirs_;   // Learmonth's own interpolated values
  double flux_ {0.0};
};

#endif
