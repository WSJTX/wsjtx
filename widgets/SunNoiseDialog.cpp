#include "SunNoiseDialog.hpp"
#include "WindowGeometryGuard.hpp"

#include <utility>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShowEvent>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "KeyboardFocusFrame.hpp"
#include "SettingsGroup.hpp"

#include "moc_SunNoiseDialog.cpp"

namespace
{
  char const * const learmonth_url = "https://www.sws.bom.gov.au/Solar/3/4/2";
  constexpr double anchor_freq[] = {1415.0, 2695.0, 4995.0, 15400.0};
  constexpr char const * const anchor_key[] = {"S1415", "S2695", "S4995", "S15400"};
  constexpr double min_freq_mhz = 1000.0;
  constexpr double band_mhz[] = {1296.0, 2320.0, 3400.0, 5760.0, 10368.0, 24048.0};

  // every number box is as wide as its longest sensible value, no wider
  int field_width (QWidget const * w)
  {
    return w->fontMetrics ().horizontalAdvance (QStringLiteral ("00000.000 sfu")) + 34;
  }

  QDoubleSpinBox * spin (double lo, double hi, int decimals, double step, QString const& suffix,
                         double value, QString const& tip)
  {
    auto * s = new QDoubleSpinBox;
    s->setRange (lo, hi);
    s->setDecimals (decimals);
    s->setSingleStep (step);
    s->setSuffix (suffix);
    s->setValue (value);
    s->setToolTip (tip);
    s->setAlignment (Qt::AlignRight);
    s->setFixedWidth (field_width (s));
    return s;
  }

  QFormLayout * form (QGroupBox * box)
  {
    auto * f = new QFormLayout {box};
    f->setFieldGrowthPolicy (QFormLayout::FieldsStayAtSizeHint);
    return f;
  }
}

SunNoiseDialog::SunNoiseDialog (QSettings * settings, MoonNowFunction moon_now, QWidget * parent)
  : QWidget {parent}
  , settings_ {settings}
  , network_ {new QNetworkAccessManager {this}}
  , moon_now_ {std::move (moon_now)}
  , moon_timer_ {new QTimer {this}}
{
  if (isWindow ()) setWindowFlags (Qt::Dialog);
  setWindowTitle (tr ("Sun and Moon noise predictor"));

  freq_ = new QComboBox;
  freq_->setEditable (true);
  freq_->setAccessibleName (tr ("Frequency (MHz)"));
  freq_->lineEdit ()->setAccessibleName (freq_->accessibleName ());
  freq_->setInsertPolicy (QComboBox::NoInsert);
  freq_->setToolTip (tr ("Frequency in MHz, 1000 or more: choose a band or type any frequency."));
  for (auto mhz : band_mhz) freq_->addItem (QString::number (mhz, 'f', 0));
  {
    auto * validator = new QDoubleValidator {min_freq_mhz, 100000.0, 3, freq_};
    validator->setLocale (QLocale::c ());
    freq_->setValidator (validator);
  }
  freq_->setCurrentText (QString::number (SunNoise::default_freq_mhz, 'f', 0));
  freq_->setFixedWidth (field_width (freq_));
  freq_->lineEdit ()->setAlignment (Qt::AlignRight);   // as the other number boxes

  loss_ = spin (0, 30, 2, 0.1, tr (" dB"), 0.3,
                tr ("Loss of the cable, relay and adapters ahead of the preamp."));
  nf_ = spin (0, 20, 2, 0.1, tr (" dB"), 0.4,
              tr ("Noise figure of the preamp as measured at room temperature (+20 C)."));
  t_phys_ = spin (-80, 60, 0, 1, tr (" C"), 17,
                  tr ("Physical temperature of the cable and the preamp (assumed the same). "
                      "17 C is about the IEEE reference of 290 K."));
  nf_k_ = spin (0, 0.02, 4, 0.0005, {}, SunNoise::default_nf_coefficient,
                tr ("Preamp noise temperature changes by this fraction per degree C away from +20 C. "
                    "0.0034 is proportional to absolute temperature; a rough estimate, "
                    "the real value depends on the transistor and the design. 0 = no change."));
  dish_ = spin (0.1, 100, 2, 0.1, tr (" m"), 3.0, tr ("Dish diameter."));
  efficiency_ = spin (1, 100, 0, 1, tr (" %"), 55, tr ("Aperture efficiency."));
  t_ant_ = spin (0, 500, 1, 1, tr (" K"), 25,
                 tr ("Antenna temperature on cold sky: spillover + ground + real sky, "
                     "without the receiver. Often the weakest input; best found from "
                     "repeated Sun / cold-sky measurements with known hardware."));
  sun_deg_ = spin (0, 2, 3, 0.01, tr (" deg"), 0.0,
                   tr ("Diameter of the Sun's radio disk. Automatic = the optical diameter times a "
                       "radio/optical ratio that is only known up to 1.4 GHz (held above that, a guess)."));
  sun_deg_->setSpecialValueText (tr ("auto"));
  beam_fill_ = new QCheckBox {tr ("Apply beam fill to the Sun")};
  beam_fill_->setFocusPolicy (Qt::StrongFocus);
  beam_fill_->setChecked (true);
  beam_fill_->setToolTip (tr ("When the dish beam is not much wider than the Sun, the Sun is no longer "
                              "a point source and the Sun noise is lower than Ae S / 2k. Negligible "
                              "below about 3 GHz for a 2-3 m dish. The Moon always gets its beam fill."));
  moon_k_ = spin (0, 400, 0, 5, tr (" K"), SunNoise::default_moon_temperature,
                  tr ("Brightness temperature of the Moon, the same on every band."));
  moon_auto_ = new QCheckBox {tr ("Moon distance now, from my station")};
  moon_auto_->setFocusPolicy (Qt::StrongFocus);
  moon_auto_->setChecked (true);
  moon_auto_->setToolTip (tr ("Takes the Moon's distance from your station and the present time, the "
                              "same way as the Astronomical Data window, and keeps it up to date."));
  moon_km_ = spin (300000, 420000, 0, 1000, tr (" km"), SunNoise::mean_moon_distance_km,
                   tr ("Distance to the Moon, which sets its apparent size: about 356500 km at "
                       "perigee, 384400 km on average, 406700 km at apogee."));

  for (int i = 0; i < anchor_count; ++i)
    {
      anchor_[i] = spin (0, 5000, 1, 1, tr (" sfu"), 0,
                         tr ("Quiet-Sun flux at %1 MHz. 0 = not used.").arg (anchor_freq[i], 0, 'f', 0));
      anchor_[i]->setAccessibleName (tr ("Quiet-Sun flux at %1 MHz").arg (anchor_freq[i], 0, 'f', 0));
      quality_[i] = new QLabel;
    }
  fetch_button_ = new QPushButton {tr ("Fetch from Learmonth")};
  fetch_button_->setFocusPolicy (Qt::StrongFocus);
  fetch_button_->setToolTip (tr ("Reads the BOM Space Weather Services quiet-Sun page "
                                 "(sws.bom.gov.au). Nothing about you is sent."));
  fetch_status_ = new QLabel;
  fetch_status_->setWordWrap (true);
  fetch_status_->hide ();          // shown once there is something to say

  sun_value_ = new QLabel;
  moon_value_ = new QLabel;
  settings_sun_ = new QLabel;
  settings_moon_ = new QLabel;
  style_results ();
  info_label_ = new QLabel;
  info_label_->setWordWrap (true);
  if (isWindow ()) info_label_->setMinimumWidth (300);
  info_label_->setTextInteractionFlags (Qt::TextSelectableByMouse);
  warning_label_ = new QLabel;
  warning_label_->setObjectName (QStringLiteral ("sunNoiseWarning"));
  warning_label_->setWordWrap (true);
  details_label_ = new QLabel;
  details_label_->setTextFormat (Qt::RichText);
  details_label_->setAlignment (Qt::AlignTop | Qt::AlignLeft);
  details_label_->setTextInteractionFlags (Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  details_label_->setFocusPolicy (Qt::StrongFocus);
  details_label_->setMargin (3);
  new KeyboardFocusFrame {details_label_};

  // ---- tab 1: Predict: what you change, and the two answers ---------------
  auto * where = new QGroupBox {tr ("Frequency and dish")};
  auto * where_form = form (where);
  where_form->addRow (freq_->accessibleName (), freq_);
  where_form->addRow (tr ("Dish diameter"), dish_);
  where_form->addRow (tr ("Aperture efficiency"), efficiency_);

  auto * rx = new QGroupBox {tr ("Receiver")};
  auto * rx_form = form (rx);
  rx_form->addRow (tr ("Loss ahead of preamp"), loss_);
  rx_form->addRow (tr ("Preamp noise figure (at +20 C)"), nf_);
  rx_form->addRow (tr ("Cold-sky antenna temperature"), t_ant_);

  auto * flux = new QGroupBox {tr ("Solar flux")};
  auto * flux_layout = new QVBoxLayout {flux};
  flux_layout->addWidget (fetch_button_);
  flux_layout->addWidget (fetch_status_);

  auto * inputs = new QVBoxLayout;
  inputs->addWidget (where);
  inputs->addWidget (rx);
  inputs->addWidget (flux);
  inputs->addStretch ();

  auto * answers = new QVBoxLayout;
  answers->addWidget (new QLabel {tr ("Cold sky to Sun")});
  answers->addWidget (sun_value_);
  answers->addSpacing (10);
  answers->addWidget (new QLabel {tr ("Cold sky to Moon")});
  answers->addWidget (moon_value_);
  answers->addSpacing (10);
  answers->addWidget (info_label_);
  answers->addWidget (warning_label_);
  answers->addStretch ();

  auto * predict = new QWidget;
  auto * predict_layout = new QHBoxLayout {predict};
  predict_layout->addLayout (inputs);
  predict_layout->addLayout (answers, 1);

  // ---- tab 2: Settings: set once ------------------------------------------
  auto * chain = new QGroupBox {tr ("Receiver")};
  auto * chain_form = form (chain);
  chain_form->addRow (tr ("Cable and preamp temperature"), t_phys_);
  chain_form->addRow (tr ("Preamp NF change per degree C"), nf_k_);

  auto * beam = new QGroupBox {tr ("Beam")};
  auto * beam_form = form (beam);
  beam_form->addRow (tr ("Sun disk diameter"), sun_deg_);
  beam_form->addRow (beam_fill_);

  auto * moon = new QGroupBox {tr ("Moon")};
  auto * moon_form = form (moon);
  moon_form->addRow (tr ("Moon temperature"), moon_k_);
  moon_form->addRow (moon_auto_);
  moon_form->addRow (tr ("Moon distance"), moon_km_);

  auto * settings_left = new QVBoxLayout;
  settings_left->addWidget (chain);
  settings_left->addWidget (beam);
  settings_left->addWidget (moon);
  settings_left->addStretch ();

  auto * learmonth = new QGroupBox {tr ("Quiet-Sun flux (Learmonth)")};
  auto * learmonth_form = form (learmonth);
  for (int i = 0; i < anchor_count; ++i)
    {
      auto * cell = new QWidget;
      auto * cell_layout = new QHBoxLayout {cell};
      cell_layout->setContentsMargins (0, 0, 0, 0);
      cell_layout->addWidget (anchor_[i]);
      cell_layout->addWidget (quality_[i]);
      learmonth_form->addRow (tr ("%1 MHz").arg (anchor_freq[i], 0, 'f', 0), cell);
    }
  auto * learmonth_note = new QLabel {tr ("Filled in by Fetch from Learmonth on the Predict tab, "
                                          "or type your own values.")};
  learmonth_note->setWordWrap (true);
  learmonth_form->addRow (learmonth_note);

  auto * settings_right = new QVBoxLayout;
  settings_right->addWidget (learmonth);
  settings_right->addStretch ();

  // the two answers again, so a change made here shows its effect at once
  auto * settings_answers = new QHBoxLayout;
  settings_answers->addWidget (new QLabel {tr ("Cold sky to Sun")});
  settings_answers->addWidget (settings_sun_);
  settings_answers->addSpacing (24);
  settings_answers->addWidget (new QLabel {tr ("Cold sky to Moon")});
  settings_answers->addWidget (settings_moon_);
  settings_answers->addStretch ();

  auto * settings_columns = new QHBoxLayout;
  settings_columns->addLayout (settings_left);
  settings_columns->addLayout (settings_right, 1);

  auto * settings_tab = new QWidget;
  auto * settings_layout = new QVBoxLayout {settings_tab};
  settings_layout->addLayout (settings_columns, 1);
  settings_layout->addLayout (settings_answers);

  // ---- tab 3: Details ------------------------------------------------------
  auto * details_tab = new QWidget;
  auto * details_layout = new QVBoxLayout {details_tab};
  details_layout->addWidget (details_label_);
  details_layout->addStretch ();

  auto make_note = [] {
    auto * note = new QLabel {tr ("Single-polarisation receiver assumed. Fluxes outside Learmonth's "
                                  "measured frequencies are extrapolations, not measurements.")};
    note->setWordWrap (true);
    return note;
  };
  auto * tabs = new QTabWidget;
  tabs->tabBar ()->setFocusPolicy (Qt::StrongFocus);
  new KeyboardFocusFrame {tabs->tabBar ()};
  auto page = [this, &make_note] (QWidget * content) -> QWidget * {
    if (isWindow ()) return content;
    auto * container = new QWidget;
    auto * container_layout = new QVBoxLayout {container};
    container_layout->setContentsMargins (0, 0, 0, 0);
    container_layout->setSpacing (0);
    container_layout->addWidget (content, 1);
    auto * note = make_note ();
    auto const margins = content->layout () ? content->layout ()->contentsMargins () : QMargins {9, 0, 9, 9};
    note->setContentsMargins (margins.left (), 0, margins.right (), margins.bottom ());
    container_layout->addWidget (note);
    auto * scroll = new QScrollArea;
    scroll->setBackgroundRole (QPalette::Window);
    scroll->setFocusPolicy (Qt::NoFocus);
    scroll->setFrameShape (QFrame::NoFrame);
    scroll->setWidgetResizable (true);
    scroll->setWidget (container);
    return scroll;
  };
  tabs->addTab (page (predict), tr ("Predict"));
  tabs->addTab (page (settings_tab), tr ("Settings"));
  tabs->addTab (page (details_tab), tr ("Details"));
  if (!isWindow ())
    {
      for (auto * f : {where_form, rx_form, chain_form, beam_form, moon_form, learmonth_form})
        f->setRowWrapPolicy (QFormLayout::WrapLongRows);
      predict_layout_ = predict_layout;
      settings_columns_ = settings_columns;
      settings_answers_ = settings_answers;
    }

  auto * layout = new QVBoxLayout {this};
  layout->addWidget (tabs, 1);
  if (isWindow ())
    {
      layout->addWidget (make_note ());
      connect (addCloseButton (), &QDialogButtonBox::rejected, this, &QWidget::close);
    }
  else
    {
      // Avoid accidental spinbox or combo edits while scrolling a docked panel.
      for (auto * box : findChildren<QAbstractSpinBox *> ())
        {
          box->setFocusPolicy (Qt::StrongFocus);
          box->installEventFilter (this);
        }
      for (auto * combo : findChildren<QComboBox *> ())
        {
          combo->setFocusPolicy (Qt::StrongFocus);
          combo->installEventFilter (this);
        }
    }

  read_settings ();

  QList<QDoubleSpinBox *> boxes {loss_, nf_, t_phys_, nf_k_, dish_, efficiency_, t_ant_,
                                 sun_deg_, moon_k_, moon_km_};
  for (auto * a : anchor_) boxes << a;
  for (auto * box : boxes)
    connect (box, QOverload<double>::of (&QDoubleSpinBox::valueChanged), this, [this] (double) {recalculate ();});
  connect (beam_fill_, &QCheckBox::toggled, this, [this] (bool) {recalculate ();});
  connect (moon_auto_, &QCheckBox::toggled, this, [this] (bool) {recalculate ();});
  connect (freq_, &QComboBox::currentTextChanged, this, [this] (QString const&) {recalculate ();});
  connect (fetch_button_, &QPushButton::clicked, this, &SunNoiseDialog::fetch);

  // the Moon moves: keep its distance up to date, but only while the window is
  // on screen (it stays alive when closed; showEvent catches up on reopening)
  moon_timer_->setInterval (60 * 1000);
  connect (moon_timer_, &QTimer::timeout, this, [this] {
    if (isVisible () && moon_auto_->isChecked () && moon_now_) recalculate ();
  });
  moon_timer_->start ();

  recalculate ();
}

SunNoiseDialog::~SunNoiseDialog ()
{
  write_settings ();
}

QDialogButtonBox * SunNoiseDialog::addCloseButton ()
{
  auto * buttons = new QDialogButtonBox {QDialogButtonBox::Close};
  buttons->button (QDialogButtonBox::Close)->setFocusPolicy (Qt::StrongFocus);
  layout ()->addWidget (buttons);
  return buttons;
}

void SunNoiseDialog::read_settings ()
{
  SettingsGroup group {settings_, "SunNoise"};
  if (isWindow ()) WindowGeometryGuard::restore (*this, settings_->value ("window/geometryTabs").toByteArray ());
  auto const saved_freq = settings_->value ("FreqMhz", SunNoise::default_freq_mhz).toDouble ();
  freq_->setCurrentText (QString::number (saved_freq >= min_freq_mhz ? saved_freq : SunNoise::default_freq_mhz, 'g', 8));
  loss_->setValue (settings_->value ("LossDb", loss_->value ()).toDouble ());
  nf_->setValue (settings_->value ("NfDb", nf_->value ()).toDouble ());
  t_phys_->setValue (settings_->value ("PhysicalC", t_phys_->value ()).toDouble ());
  nf_k_->setValue (settings_->value ("NfCoefficient", nf_k_->value ()).toDouble ());
  dish_->setValue (settings_->value ("DishM", dish_->value ()).toDouble ());
  efficiency_->setValue (settings_->value ("EfficiencyPercent", efficiency_->value ()).toDouble ());
  t_ant_->setValue (settings_->value ("ColdSkyK", t_ant_->value ()).toDouble ());
  sun_deg_->setValue (settings_->value ("SunDiskDeg", 0.0).toDouble ());
  beam_fill_->setChecked (settings_->value ("BeamFill", true).toBool ());
  moon_k_->setValue (settings_->value ("MoonK", moon_k_->value ()).toDouble ());
  moon_auto_->setChecked (settings_->value ("MoonAuto", true).toBool ());
  moon_km_->setValue (settings_->value ("MoonKm", moon_km_->value ()).toDouble ());
  for (int i = 0; i < anchor_count; ++i)
    anchor_[i]->setValue (settings_->value (anchor_key[i], 0.0).toDouble ());
}

void SunNoiseDialog::write_settings ()
{
  SettingsGroup group {settings_, "SunNoise"};
  if (isWindow ()) settings_->setValue ("window/geometryTabs", saveGeometry ());
  if (frequency () >= min_freq_mhz) settings_->setValue ("FreqMhz", frequency ());
  settings_->setValue ("LossDb", loss_->value ());
  settings_->setValue ("NfDb", nf_->value ());
  settings_->setValue ("PhysicalC", t_phys_->value ());
  settings_->setValue ("NfCoefficient", nf_k_->value ());
  settings_->setValue ("DishM", dish_->value ());
  settings_->setValue ("EfficiencyPercent", efficiency_->value ());
  settings_->setValue ("ColdSkyK", t_ant_->value ());
  settings_->setValue ("SunDiskDeg", sun_deg_->value ());
  settings_->setValue ("BeamFill", beam_fill_->isChecked ());
  settings_->setValue ("MoonK", moon_k_->value ());
  settings_->setValue ("MoonAuto", moon_auto_->isChecked ());
  settings_->setValue ("MoonKm", moon_km_->value ());
  for (int i = 0; i < anchor_count; ++i)
    settings_->setValue (anchor_key[i], anchor_[i]->value ());
}

void SunNoiseDialog::fetch ()
{
  fetch_button_->setEnabled (false);
  fetch_status_->setText (tr ("Fetching ..."));
  fetch_status_->show ();
  QNetworkRequest request {QUrl {QString::fromLatin1 (learmonth_url)}};
  request.setHeader (QNetworkRequest::UserAgentHeader, QStringLiteral ("WSJT-X"));
  auto * reply = network_->get (request);
  connect (reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater ();
    fetch_button_->setEnabled (true);
    if (reply->error () != QNetworkReply::NoError)
      {
        fetch_status_->setText (tr ("Could not fetch: %1").arg (reply->errorString ()));
        fetch_status_->show ();
        return;
      }
    learmonth_page (QString::fromUtf8 (reply->readAll ()));
  });
}

void SunNoiseDialog::learmonth_page (QString const& page)
{
  auto const data = SunNoise::parse_learmonth (page);
  if (!data.valid)
    {
      fetch_status_->setText (tr ("The page had fewer than two quiet-Sun fluxes."));
      fetch_status_->show ();
      return;
    }
  for (int i = 0; i < anchor_count; ++i)
    {
      double flux {0.0};
      QString quality;
      for (auto const& row : data.rows)
        {
          if (row.freq_mhz == anchor_freq[i])
            {
              flux = row.flux;
              quality = row.quality;
            }
        }
      anchor_[i]->blockSignals (true);
      anchor_[i]->setValue (flux);
      anchor_[i]->blockSignals (false);
      quality_[i]->setText (!quality.isEmpty () && quality.compare ("good", Qt::CaseInsensitive) != 0
                            ? tr ("quality: %1").arg (quality) : QString {});
    }
  theirs_ = data.interpolated;
  fetch_status_->setText (tr ("Learmonth %1 %2 UTC (%3); page updated %4")
                          .arg (data.date, data.time, data.status, data.updated));
  fetch_status_->show ();
  recalculate ();
}

void SunNoiseDialog::closeEvent (QCloseEvent * event)
{
  write_settings ();
  QWidget::closeEvent (event);
}

void SunNoiseDialog::keyPressEvent (QKeyEvent * e)
{
  if (isWindow () && e->matches (QKeySequence::Cancel))
    {
      close ();
      return;
    }
  QWidget::keyPressEvent (e);
}

void SunNoiseDialog::style_results ()
{
  auto const dark = palette ().color (QPalette::Window).lightness () < 128;
  auto style = [this, dark] (QLabel * label, QString const& colour, double scale) {
    auto const size = font ().pixelSize () > 0
      ? QStringLiteral ("%1px").arg (qRound (font ().pixelSize () * scale))
      : QStringLiteral ("%1pt").arg (font ().pointSizeF () * scale);
    label->setStyleSheet (QStringLiteral ("font-weight: bold; font-size: %1; color: %2;")
                          .arg (size, dark ? QStringLiteral ("palette(window-text)") : colour));
  };
  style (sun_value_, "#b06000", 2.4);
  style (moon_value_, "#305090", 2.4);
  style (settings_sun_, "#b06000", 1.5);
  style (settings_moon_, "#305090", 1.5);
}

void SunNoiseDialog::changeEvent (QEvent * event)
{
  QWidget::changeEvent (event);
  if (sun_value_ && (event->type () == QEvent::PaletteChange || event->type () == QEvent::FontChange))
    style_results ();
}

void SunNoiseDialog::resizeEvent (QResizeEvent * event)
{
  QWidget::resizeEvent (event);
  if (!predict_layout_) return;
  auto const narrow = width () < fontMetrics ().horizontalAdvance ('0') * 85;
  auto const direction = narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
  for (auto * layout : {predict_layout_, settings_columns_, settings_answers_})
    layout->setDirection (direction);
}

bool SunNoiseDialog::eventFilter (QObject * watched, QEvent * event)
{
  if (event->type () == QEvent::Wheel)
    {
      if (auto * widget = qobject_cast<QWidget *> (watched))
        {
          auto const * focus = QApplication::focusWidget ();
          if (!focus || (focus != widget && !widget->isAncestorOf (focus)))
            {
              event->ignore ();
              return true;
            }
        }
    }
  return QWidget::eventFilter (watched, event);
}

void SunNoiseDialog::showEvent (QShowEvent * event)
{
  QWidget::showEvent (event);
  recalculate ();        // the Moon has moved since the window was last on screen
}

double SunNoiseDialog::frequency () const
{
  return QLocale::c ().toDouble (freq_->currentText ().trimmed ());
}

void SunNoiseDialog::recalculate ()
{
  flux_ = 0.0;
  QStringList warnings;
  QString flux_text;
  QString agreement;
  QString moon_note;
  QString flux_note;
  // the warning area takes no room when there is nothing to say; the window
  // follows when it appears or goes
  auto show_warnings = [this] (QStringList const& list) {
    auto const show = !list.isEmpty ();
    warning_label_->setText (list.join ("<br>"));
    if (show == warning_label_->isHidden ())
      {
        warning_label_->setVisible (show);
        if (isWindow () && isVisible ()) QTimer::singleShot (0, this, [this] {adjustSize ();});
      }
  };
  auto const freq = frequency ();
  if (freq < min_freq_mhz)
    {
      result_ = SunNoise::Result {};
      for (auto * label : {sun_value_, moon_value_, settings_sun_, settings_moon_})
        label->setText (QStringLiteral ("-"));
      info_label_->setText (tr ("Enter a frequency of 1000 MHz or more."));
      details_label_->hide ();
      details_label_->clear ();
      show_warnings ({});
      return;
    }

  std::vector<SunNoise::Anchor> anchors;
  for (int i = 0; i < anchor_count; ++i)
    if (anchor_[i]->value () > 0.0) anchors.push_back ({anchor_freq[i], anchor_[i]->value ()});
  auto const at = SunNoise::flux_at (freq, anchors);
  if (at.valid)
    {
      flux_ = at.flux;
      switch (at.kind)
        {
        case SunNoise::FluxKind::measured:
          flux_note = tr ("measured");
          break;
        case SunNoise::FluxKind::interpolated:
          flux_note = tr ("interpolated, index %1").arg (at.index, 0, 'f', 2);
          break;
        case SunNoise::FluxKind::extrapolated_below:
          flux_note = tr ("extrapolated below, index %1").arg (at.index, 0, 'f', 2);
          break;
        case SunNoise::FluxKind::extrapolated_above:
          flux_note = tr ("extrapolated above, index %1").arg (at.index, 0, 'f', 2);
          break;
        }
      flux_text = tr ("%1 sfu (%2)").arg (at.flux, 0, 'f', 1).arg (flux_note);
      if (at.kind == SunNoise::FluxKind::extrapolated_below || at.kind == SunNoise::FluxKind::extrapolated_above)
        warnings << tr ("The flux is extrapolated beyond Learmonth's measured frequencies: "
                        "less reliable the further out.");
      if (!theirs_.empty ())
        {
          auto const worst = SunNoise::worst_difference (anchors, theirs_);
          if (worst >= 0.0)
            agreement = tr ("Our interpolation vs Learmonth's own: worst %1 sfu").arg (worst, 0, 'f', 2);
        }
    }

  // the Moon's distance: from the station now when asked and known, and only
  // while the window is visible (a hidden one does not ask)
  bool from_station {false};
  if (moon_auto_->isChecked () && moon_now_ && isVisible ())
    {
      auto const now = moon_now_ ();
      if (now.valid)
        {
          from_station = true;
          moon_km_->blockSignals (true);
          moon_km_->setValue (now.distance_km);
          moon_km_->blockSignals (false);
          moon_note = tr ("Moon from your station now: %1 km, elevation %2 deg")
            .arg (now.distance_km, 0, 'f', 0).arg (now.elevation_deg, 0, 'f', 0);
          if (now.elevation_deg < 0.0) warnings << tr ("The Moon is below the horizon now.");
        }
    }
  if (moon_auto_->isChecked () && !from_station && isVisible ())
    moon_note = tr ("The Moon's distance from your station is not available; the typed distance is used.");
  moon_km_->setEnabled (!from_station);

  SunNoise::Inputs in;
  in.freq_mhz = freq;
  in.loss_db = loss_->value ();
  in.nf_db = nf_->value ();
  in.t_phys = t_phys_->value () + 273.15;
  in.nf_coefficient = nf_k_->value ();
  in.dish_m = dish_->value ();
  in.efficiency = efficiency_->value () / 100.0;
  in.t_ant_cold = t_ant_->value ();
  in.flux = flux_;
  in.sun_deg = sun_deg_->value ();
  in.beam_fill = beam_fill_->isChecked ();
  in.moon_temp = moon_k_->value ();
  in.moon_km = moon_km_->value ();
  result_ = SunNoise::predict (in);
  if (nf_k_->value () > 0.01)
    warnings << tr ("NF change per degree looks large; 0.0034 is the usual figure.");

  // Predict tab: the two answers, what they rest on, and any warnings
  QString info = flux_text.isEmpty () ? tr ("Enter the flux values on the Settings tab, or fetch them.")
    : tr ("Flux at %1 MHz: %2").arg (freq, 0, 'f', 0).arg (flux_text);
  if (!moon_note.isEmpty ()) info += '\n' + moon_note;
  info_label_->setText (info);
  auto const sun_text = result_.sun_valid ? tr ("%1 dB").arg (result_.step_db, 0, 'f', 2) : QStringLiteral ("-");
  auto const moon_text = result_.moon_valid ? tr ("%1 dB").arg (result_.moon_step_db, 0, 'f', 2) : QStringLiteral ("-");
  sun_value_->setText (sun_text);
  settings_sun_->setText (sun_text);
  moon_value_->setText (moon_text);
  settings_moon_->setText (moon_text);
  if (!result_.valid)
    {
      details_label_->hide ();
      details_label_->clear ();
      show_warnings (warnings);
      return;
    }
  if (result_.sun_valid && !in.beam_fill && result_.beam_deg < 3.0 * result_.sun_deg)
    warnings << tr ("Beam %1 deg is not much wider than the Sun (%2 deg): the Sun noise is "
                    "overestimated without beam fill.")
      .arg (result_.beam_deg, 0, 'f', 2).arg (result_.sun_deg, 0, 'f', 2);
  show_warnings (warnings);

  // Details tab: the full working, as a table (label, number, unit) so the
  // numbers line up whatever the font
  auto const f = [] (double v, int decimals) {return QString::number (v, 'f', decimals);};
  QString table {QStringLiteral ("<table cellspacing=\"0\" cellpadding=\"2\">")};
  auto const row = [&table] (QString const& label, QString const& number, QString const& unit = {}) {
    table += QStringLiteral ("<tr><td>%1&nbsp;&nbsp;&nbsp;&nbsp;</td><td align=\"right\">%2</td>"
                             "<td>&nbsp;%3</td></tr>")
      .arg (label.toHtmlEscaped (), number.toHtmlEscaped (), unit.toHtmlEscaped ());
  };
  auto const text_row = [&table] (QString const& text) {
    table += QStringLiteral ("<tr><td colspan=\"3\">%1</td></tr>").arg (text.toHtmlEscaped ());
  };
  auto const gap = [&table] {table += QStringLiteral ("<tr><td colspan=\"3\">&nbsp;</td></tr>");};
  if (at.valid)
    {
      row (tr ("Flux at %1 MHz").arg (freq, 0, 'f', 0), f (flux_, 1), tr ("sfu"));
      if (!flux_note.isEmpty ()) text_row (QStringLiteral ("(%1)").arg (flux_note));
    }
  row (tr ("Preamp NF at this temperature"), f (result_.nf_effective_db, 3), tr ("dB"));
  row (tr ("Receiver noise temperature, Trx"), f (result_.t_rx, 1), tr ("K"));
  row (tr ("Tsys on cold sky"), f (result_.t_sys_cold, 1), tr ("K"));
  row (tr ("Dish beam width (70 lambda/D)"), f (result_.beam_deg, 2), tr ("deg"));
  if (result_.sun_valid)
    {
      gap ();
      row (tr ("Sun, point source"), f (result_.t_sun_point, 1), tr ("K"));
      row (tr ("Sun disk diameter"), f (result_.sun_deg, 2), tr ("deg"));
      row (tr ("Beam fill correction"), f (result_.dilution, 3));
      row (tr ("Sun antenna temperature"), f (result_.t_sun, 1), tr ("K"));
      row (tr ("Y-factor"), f (result_.y, 3));
      row (tr ("Cold sky to Sun"), f (result_.step_db, 2), tr ("dB"));
    }
  if (result_.moon_valid)
    {
      gap ();
      row (tr ("Moon disk diameter"), f (result_.moon_deg, 3), tr ("deg"));
      row (tr ("Beam fill"), f (result_.moon_fill, 4));
      row (tr ("Moon antenna temperature"), f (result_.t_moon, 2), tr ("K"));
      row (tr ("Cold sky to Moon"), f (result_.moon_step_db, 2), tr ("dB"));
    }
  if (!moon_note.isEmpty ()) {gap (); text_row (moon_note);}
  if (!agreement.isEmpty ()) {gap (); text_row (agreement);}
  table += QStringLiteral ("</table>");
  details_label_->setText (table);
  details_label_->show ();
}
