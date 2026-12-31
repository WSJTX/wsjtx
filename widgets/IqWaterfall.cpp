#include "IqWaterfall.hpp"

#include "Audio/IqStreamRate.hpp"
#include "WindowGeometryGuard.hpp"

#include <algorithm>
#include <cmath>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <QComboBox>
#include <QDateTime>
#include <QFontMetrics>
#include <QSlider>
#include <QHideEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QApplication>
#include <QSpinBox>
#include <QWheelEvent>

#include "moc_IqWaterfall.cpp"

namespace
{
  QString wide_tooltip ()
  {
    return QObject::tr ("Decode FT8, JT65 and Q65 over as much of the displayed span as the channel limit and the "
                        "stream allow, not only the 5 kHz of the decoder audio. The part that is not decoded is "
                        "darkened. Uses one decoder process per 3 kHz of span, up to the channel limit; a slow "
                        "machine then decodes late or skips periods.");
  }

  constexpr int toolbar_height = 58;           // two rows of controls
  constexpr int row_height = 28;
  constexpr int wheel_pause_ms = 350;          // least time between wheel jumps
  constexpr int zero_min_db = -160;
  constexpr int zero_max_db = -30;
  constexpr double auto_margin_db = 4.0;       // auto zero sits this far below the noise floor
  constexpr int axis_height = 18;
  constexpr double decode_low_hz = 200.0;      // dial + audio offset
  constexpr double decode_high_hz = 5000.0;

  struct Stop {double at; int r, g, b;};

  // 0 .. 1 through the stops of a palette
  template<std::size_t N>
  QRgb through (Stop const (&stops)[N], double t)
  {
    t = std::max (0.0, std::min (1.0, t));
    for (std::size_t i = 1; i < N; ++i)
      {
        if (t <= stops[i].at)
          {
            double const f = (t - stops[i - 1].at) / (stops[i].at - stops[i - 1].at);
            return qRgb (static_cast<int> (stops[i - 1].r + f * (stops[i].r - stops[i - 1].r)),
                         static_cast<int> (stops[i - 1].g + f * (stops[i].g - stops[i - 1].g)),
                         static_cast<int> (stops[i - 1].b + f * (stops[i].b - stops[i - 1].b)));
          }
      }
    return qRgb (stops[N - 1].r, stops[N - 1].g, stops[N - 1].b);
  }

  constexpr int palette_count = 4;

  char const * palette_name (int i)
  {
    static char const * const names[palette_count] = {"Blue - red", "Hot", "Gray", "Green"};
    return names[i];
  }

  QRgb colour_of (int palette, double t)
  {
    static Stop const blue_red[] = {{0.00, 0, 0, 20}, {0.20, 0, 0, 160}, {0.40, 0, 170, 220},
                                    {0.60, 40, 200, 60}, {0.80, 240, 220, 0}, {1.00, 255, 40, 0}};
    static Stop const hot[] = {{0.00, 0, 0, 0}, {0.35, 160, 0, 0}, {0.70, 255, 200, 0}, {1.00, 255, 255, 255}};
    static Stop const gray[] = {{0.00, 0, 0, 0}, {1.00, 255, 255, 255}};
    static Stop const green[] = {{0.00, 0, 8, 0}, {0.50, 0, 150, 40}, {1.00, 200, 255, 200}};
    switch (palette)
      {
      case 1: return through (hot, t);
      case 2: return through (gray, t);
      case 3: return through (green, t);
      default: return through (blue_red, t);
      }
  }

  QString span_text (double hz)
  {
    return hz >= 1000.0 ? QString::number (hz / 1000.0, 'f', 0) + QStringLiteral (" kHz")
      : QString::number (hz, 'f', 0) + QStringLiteral (" Hz");
  }
}

IqWaterfall::IqWaterfall (QSettings * settings, QWidget * parent)
  : QWidget {parent, Qt::Window}
  , settings_ {settings}
  , span_box_ {new QComboBox {this}}
  , res_box_ {new QComboBox {this}}
  , rate_box_ {new QComboBox {this}}
  , antenna_box_ {new QComboBox {this}}
  , tx_antenna_box_ {new QComboBox {this}}
  , palette_box_ {new QComboBox {this}}
  , zero_slider_ {new QSlider {Qt::Horizontal, this}}
  , range_slider_ {new QSlider {Qt::Horizontal, this}}
  , zero_label_ {new QLabel {this}}
  , range_label_ {new QLabel {this}}
  , zero_title_ {new QLabel {tr ("Zero"), this}}
  , range_title_ {new QLabel {tr ("Range"), this}}
  , auto_zero_box_ {new QCheckBox {tr ("Auto zero"), this}}
  , calls_box_ {new QCheckBox {tr ("Calls"), this}}
  , wide_box_ {new QCheckBox {tr ("Wide decode"), this}}
  , channels_box_ {new QSpinBox {this}}
  , center_box_ {new QDoubleSpinBox {this}}
  , readout_ {new QLabel {this}}
{
  setWindowTitle (tr ("Radio IQ Spectrum"));
  setMinimumSize (930, 300 + panel_height);
  setMouseTracking (true);
  setAttribute (Qt::WA_OpaquePaintEvent, false);

  span_box_->setToolTip (tr ("Width of the display; Ctrl+wheel also zooms.\n"
                             "The widths offered fit the IQ stream rate."));
  for (int r : IqStreamRate::rates_hz) rate_box_->addItem (tr ("IQ %1 kHz").arg (r / 1000), r);
  rate_box_->setToolTip (tr ("Rate of the radio's IQ stream. The stream is the largest share of the\n"
                             "radio's network traffic (about 6.8 Mbit/s at 96 kHz, 3.4 at 48, 1.7 at 24).\n"
                             "On a slow or shared link the radio's replies, including the ones that key\n"
                             "the transmitter, wait behind it: lower the rate there. A lower rate narrows\n"
                             "the span the IQ window can show and decode. Changing it restarts the IQ stream."));
  res_box_->addItem (tr ("FT8 / FT4   5.9 Hz"));
  res_box_->addItem (tr ("JT65 / Q65   2.9 Hz"));
  res_box_->addItem (tr ("Carrier / CW   0.5 Hz"));
  res_box_->setToolTip (tr ("Frequency resolution. Fine bins show weak steady carriers but refresh only every 2 s; "
                            "coarser bins suit signals that change tone quickly."));
  antenna_box_->addItem (tr ("Antenna: ANT1"));
  antenna_box_->addItem (tr ("Antenna: ANT2"));
  antenna_box_->addItem (tr ("Antenna: RX A"));
  antenna_box_->addItem (tr ("Antenna: XVTR A"));
  antenna_box_->addItem (tr ("Antenna: RX B"));
  antenna_box_->addItem (tr ("Antenna: XVTR B"));
  tx_antenna_box_->addItem (tr ("Tx: ANT1"), 1);
  tx_antenna_box_->addItem (tr ("Tx: ANT2"), 2);
  tx_antenna_box_->addItem (tr ("Tx: XVTR A"), 4);
  tx_antenna_box_->addItem (tr ("Tx: XVTR B"), 6);
  tx_antenna_box_->setCurrentIndex (-1);
  tx_antenna_box_->setToolTip (tr ("Transmit antenna of the slice, independent of the receive antenna; it shows the port the\n"
                                   "radio reports, or your choice for the band until the radio has reported one. Inside a\n"
                                   "band, Enable Tx and Tune are held until the radio reports the\n"
                                   "antenna you chose or confirmed for that band (outlined while they are held). The choice\n"
                                   "is remembered for the band and sent when you return to it."));
  antenna_box_->setToolTip (tr ("Receive antenna of the slice, remembered for each band. Until you choose one here "
                                "nothing is sent and the radio keeps its own antenna (this box shows ANT1 until then)."));
  for (int i = 0; i < palette_count; ++i) palette_box_->addItem (tr (palette_name (i)));
  palette_box_->setToolTip (tr ("Color palette"));
  zero_slider_->setRange (zero_min_db, zero_max_db);
  zero_slider_->setToolTip (tr ("Level shown as the bottom color (dB re a unit tone). Ignored with Auto zero."));
  range_slider_->setRange (20, 90);
  range_slider_->setToolTip (tr ("Sensitivity: dB from the bottom color to the top one; less is more sensitive."));
  auto_zero_box_->setToolTip (tr ("Follow the noise floor of the newest row"));
  calls_box_->setToolTip (tr ("Mark the stations decoded in FT8, FT4, JT65, Q65 and WSPR"));
  calls_box_->setChecked (true);
  wide_box_->setToolTip (wide_tooltip ());
  channels_box_->setRange (1, IqStreamRate::maxChannels (IqStreamRate::default_hz));
  channels_box_->setValue (24);
  channels_box_->setSuffix (tr (" ch"));
  channels_box_->setToolTip (tr ("Most decoder channels used for Wide decode; the span is cut to fit."));
  int antenna = 1;
  int rate = IqStreamRate::default_hz;
  if (settings_)
    {
      settings_->beginGroup ("IqWaterfall");
      rate = IqStreamRate::validOrDefault (settings_->value ("StreamRate", rate).toInt ());
      tier_ = std::max (0, std::min (tiers - 1, settings_->value ("Resolution", tier_).toInt ()));
      span_wanted_ = settings_->value ("Span", span_wanted_).toDouble ();
      palette_box_->setCurrentIndex (std::max (0, std::min (palette_count - 1, settings_->value ("Palette", 0).toInt ())));
      zero_slider_->setValue (settings_->value ("Zero", -120).toInt ());
      range_slider_->setValue (settings_->value ("Range", 55).toInt ());
      auto_zero_box_->setChecked (settings_->value ("AutoZero", true).toBool ());
      calls_box_->setChecked (settings_->value ("Calls", true).toBool ());
      wide_box_->setChecked (settings_->value ("WideDecode", false).toBool ());
      channels_wanted_ = std::max (1, settings_->value ("MaxChannels", 24).toInt ());
      channels_box_->setValue (channels_wanted_);
      panel_h_ = std::max (150, std::min (800, settings_->value ("PanelHeight", panel_height).toInt ()));
      antenna = std::max (1, std::min (antenna_box_->count (), settings_->value ("RxAntenna", 1).toInt ()));
      WindowGeometryGuard::restore (*this, settings_->value ("Geometry").toByteArray ());
      settings_->endGroup ();
    }
  else
    {
      zero_slider_->setValue (-120);
      range_slider_->setValue (55);
      auto_zero_box_->setChecked (true);
    }
  antenna_box_->setCurrentIndex (antenna - 1);
  connect (tx_antenna_box_, QOverload<int>::of (&QComboBox::activated), this,
           [this] (int index) {Q_EMIT txAntennaChosen (tx_antenna_box_->itemData (index).toInt ());});
  connect (antenna_box_, QOverload<int>::of (&QComboBox::activated), this,
           [this] (int index) {Q_EMIT rxAntennaChosen (index + 1);});
  connect (palette_box_, QOverload<int>::of (&QComboBox::activated), this, [this] (int) {update ();});
  connect (zero_slider_, &QSlider::valueChanged, this, [this] (int) {update_colour_controls (); update ();});
  connect (range_slider_, &QSlider::valueChanged, this, [this] (int) {update_colour_controls (); update ();});
  connect (auto_zero_box_, &QCheckBox::toggled, this, [this] (bool) {update_colour_controls (); update ();});
  connect (calls_box_, &QCheckBox::toggled, this, [this] (bool) {update ();});
  connect (wide_box_, &QCheckBox::toggled, this, [this] (bool) {Q_EMIT wideDecodeChanged ();});
  click_timer_.setSingleShot (true);
  click_timer_.setTimerType (Qt::PreciseTimer);     // not before the double-click interval is over
  connect (&click_timer_, &QTimer::timeout, this, [this] {
      Q_EMIT frequencyClicked (pending_click_.rf_hz, pending_click_.target);
    });
  connect (channels_box_, QOverload<int>::of (&QSpinBox::valueChanged), this, [this] (int value) {
      if (!applying_rate_) channels_wanted_ = value;
      Q_EMIT wideDecodeChanged ();
    });
  center_box_->setRange (0.0, 300000.0);            // the bands go up to 250 GHz
  center_box_->setDecimals (4);
  center_box_->setSingleStep (0.001);
  center_box_->setSuffix (tr (" MHz"));
  center_box_->setSpecialValueText (tr ("dial"));
  center_box_->setKeyboardTracking (false);
  center_box_->setToolTip (tr ("The IQ center: the middle of the stream the radio sends. It follows the dial unless\n"
                               "you set it here (type a frequency in MHz and press Enter); it is then kept for this\n"
                               "band until the dial moves out of its reach. Enter on a blank box or 0 makes it\n"
                               "follow the dial again."));
  connect (center_box_, QOverload<double>::of (&QDoubleSpinBox::valueChanged), this, [this] (double mhz) {
      ++center_emits_;
      Q_EMIT centerRequested (mhz * 1e6);
    });
  center_box_->installEventFilter (this);
  update_colour_controls ();
  apply_stream_rate (rate);
  connect (span_box_, QOverload<int>::of (&QComboBox::activated), this, [this] (int i) {
      setSpanHz (span_box_->itemData (i).toDouble ());
    });
  connect (rate_box_, QOverload<int>::of (&QComboBox::activated), this, [this] (int i) {
      int const chosen = rate_box_->itemData (i).toInt ();
      if (chosen == rate_hz_) return;
      apply_stream_rate (chosen);
      Q_EMIT streamRateChanged (chosen);
      Q_EMIT wideDecodeChanged ();          // the channel plan depends on the rate
    });
  res_box_->setCurrentIndex (tier_);
  connect (res_box_, QOverload<int>::of (&QComboBox::activated), this, [this] (int i) {
      tier_ = i;
      update ();
    });
  readout_->setText (tr ("no data yet"));
  layout_controls ();
}

void IqWaterfall::callUpdate (QString const& destination, QString const& sender, bool cq,
                              double audio_hz, double dial_hz, double period_s, QString const& my_call,
                              QString const& line, double width_hz)
{
  auto const found = WaterfallCalls::messageCall (destination, sender, cq, my_call);
  if (!found.valid ()) return;
  Marker m;
  m.rf_hz = dial_hz + audio_hz;
  m.width_hz = width_hz;
  m.kind = found.kind;
  m.line = line;
  m.until_ms = QDateTime::currentMSecsSinceEpoch () + WaterfallCalls::holdForPeriod (period_s);
  markers_[found.call] = m;                // one per call: the newest decode
  if (isVisible ()) update ();
}

void IqWaterfall::setAudioMarks (double rx_hz, double tx_hz, double rx_width_hz, double tx_width_hz,
                                 double tx_offset_hz)
{
  if (rx_hz == rx_audio_hz_ && tx_hz == tx_audio_hz_ && rx_width_hz == rx_width_hz_
      && tx_width_hz == tx_width_hz_ && tx_offset_hz == tx_offset_hz_) return;
  rx_audio_hz_ = rx_hz;
  tx_audio_hz_ = tx_hz;
  rx_width_hz_ = rx_width_hz;
  tx_width_hz_ = tx_width_hz;
  tx_offset_hz_ = tx_offset_hz;
  if (isVisible ()) update ();
}

void IqWaterfall::clearCalls ()
{
  markers_.clear ();
  update ();
}

void IqWaterfall::removeCallLabels (std::function<bool (QString const&, WaterfallCalls::Kind)> const& remove)
{
  auto const previous_count = markers_.size ();
  for (auto it = markers_.begin (); it != markers_.end ();)
    it = remove (it.key (), it->kind) ? markers_.erase (it) : std::next (it);
  if (markers_.size () != previous_count) update ();
}

void IqWaterfall::removeCallLabelsWhere (std::function<bool (QString const&, WaterfallCalls::Kind, QString const&)> const& remove)
{
  auto const previous_count = markers_.size ();
  for (auto it = markers_.begin (); it != markers_.end ();)
    it = remove (it.key (), it->kind, it->line) ? markers_.erase (it) : std::next (it);
  if (markers_.size () != previous_count) update ();
}

void IqWaterfall::clearCallsWhere (std::function<bool (QString const& line)> const& drop)
{
  for (auto it = markers_.begin (); it != markers_.end ();)
    it = drop (it->line) ? markers_.erase (it) : std::next (it);
  update ();
}

int IqWaterfall::rxAntenna () const
{
  return antenna_box_->currentIndex () + 1;
}

void IqWaterfall::setRxAntenna (int antenna)
{
  antenna_box_->setCurrentIndex (std::max (1, std::min (antenna_box_->count (), antenna)) - 1);
}

void IqWaterfall::showTxAntenna (int port, bool confirmed)
{
  int const index = tx_antenna_box_->findData (port);
  tx_antenna_box_->setCurrentIndex (index);     // -1 when the radio reports none of the four
  // A style sheet: Theme::setState colours the palette, which a native combo box ignores.
  tx_antenna_box_->setStyleSheet (confirmed ? QString {} : QStringLiteral ("QComboBox {border: 2px solid #d00000;}"));
}

void IqWaterfall::update_colour_controls ()
{
  bool const automatic = auto_zero_box_->isChecked ();
  zero_slider_->setEnabled (!automatic);
  range_label_->setText (tr ("%1 dB").arg (range_slider_->value ()));
  zero_label_->setText (tr ("%1 dB").arg (automatic ? static_cast<int> (std::lround (bottom_db_)) : zero_slider_->value ()));
}

int IqWaterfall::tier_of_bin_hz (double bin_hz)
{
  // 5.9, 2.9 and 0.49 Hz bins, at every stream rate
  return bin_hz > 4.0 ? 0 : bin_hz > 1.5 ? 1 : 2;
}

std::deque<IqSpectrumRow> const& IqWaterfall::rows () const
{
  // the chosen resolution, or the nearest one that has data
  for (int d = 0; d < tiers; ++d)
    {
      for (int t : {tier_ - d, tier_ + d})
        if (t >= 0 && t < tiers && !tier_rows_[t].empty ()) return tier_rows_[t];
    }
  return tier_rows_[tier_];
}

void IqWaterfall::setSpanHz (double hz)
{
  // kept when this rate cannot show it: a request for more than the widest span offered here
  // (the wheel at the widest) does not replace a wider span asked for at a higher rate, and
  // never exceeds the widest span of any rate
  span_wanted_ = hz >= spans_.front ()
    ? std::min (std::max (span_wanted_, hz), IqStreamRate::spansHz (IqStreamRate::default_hz).front ())
    : hz;
  apply_span (hz);
}

void IqWaterfall::apply_span (double hz)
{
  span_hz_ = std::max (spans_.back (), std::min (spans_.front (), hz));
  int nearest = 0;
  for (int i = 0; i < static_cast<int> (spans_.size ()); ++i)
    if (std::abs (spans_[i] - span_hz_) < std::abs (spans_[nearest] - span_hz_)) nearest = i;
  span_box_->setCurrentIndex (nearest);
  update ();
}

void IqWaterfall::apply_stream_rate (int rate_hz)
{
  rate_hz_ = IqStreamRate::validOrDefault (rate_hz);
  spans_ = IqStreamRate::spansHz (rate_hz_);
  span_box_->clear ();
  for (double s : spans_) span_box_->addItem (span_text (s), s);
  // The box shows what this rate allows of the number the user asked for.
  applying_rate_ = true;
  int const limit = IqStreamRate::maxChannels (rate_hz_);
  channels_box_->setRange (1, limit);
  channels_box_->setValue (std::min (channels_wanted_, limit));
  applying_rate_ = false;
  for (int i = 0; i < rate_box_->count (); ++i)
    if (rate_box_->itemData (i).toInt () == rate_hz_) rate_box_->setCurrentIndex (i);
  apply_span (span_wanted_);
  layout_controls ();                    // the span entries changed, and with them the width of the box
}

int IqWaterfall::runningRateHz () const
{
  return running_rate_hz_ ? running_rate_hz_ : rate_hz_;
}

double IqWaterfall::sizing_mhz () const
{
  double const mhz = std::max (dial_hz_, centre_hz_) / 1e6;
  return mhz > 0.0 ? std::min (mhz, center_box_->maximum ()) : 0.0;     // also for inf and NaN
}

int IqWaterfall::readout_width_needed () const
{
  QFontMetrics const fm {readout_->fontMetrics ()};
  double const mhz = sizing_mhz ();
  int const idle = fm.horizontalAdvance (tr ("dial %1 MHz").arg (mhz, 0, 'f', 5));
  // under the pointer: the frequency there and its offset from the dial (a held center can put the
  // view's edge beyond 100 kHz from it)
  int const hover = fm.horizontalAdvance (tr ("%1 MHz   (dial %2 kHz)").arg (mhz, 0, 'f', 5)
                                          .arg (-999.99, 0, 'f', 2, QLatin1Char {'+'}));
  return std::max ({idle, hover, fm.horizontalAdvance (tr ("no data yet"))}) + 8;
}

int IqWaterfall::center_digits () const
{
  double const mhz = sizing_mhz ();
  int digits = 2;
  while (mhz >= std::pow (10.0, digits)) ++digits;
  return digits;
}

void IqWaterfall::addRow (IqSpectrumRow const& row, double dial_hz)
{
  centre_hz_ = row.centre_hz;
  dial_hz_ = dial_hz;
  // a dial with more digits needs a wider box and readout
  if (center_digits () != center_digits_ || readout_width_needed () != readout_need_) layout_controls ();
  if (!center_box_->hasFocus () && centre_hz_ > 0.0)
    {
      // shows where the stream really is; a typed value that the radio could not honour shows up here
      double const mhz = std::round (centre_hz_ / 100.0) / 1e4;
      if (std::fabs (center_box_->value () - mhz) > 1e-6)
        {
          QSignalBlocker block {center_box_};
          center_box_->setValue (mhz);
        }
    }
  if (int const rate = IqStreamRate::rateOfRow (row.bin_hz, row.db.size ())) running_rate_hz_ = rate;
  if (!isVisible ()) return;               // history is kept only while it can be seen
  auto& store = tier_rows_[tier_of_bin_hz (row.bin_hz)];
  store.push_front (row);
  while (store.size () > max_rows_) store.pop_back ();
  if (!underMouse ()) show_idle_readout ();
  update ();
}

int IqWaterfall::panel_now () const
{
  // the plot keeps at least 120 px; a smaller window than the one the height was saved for
  // shrinks the list, not the plot or the controls
  int const most = height () - toolbar_height - axis_height - panel_handle - 120;
  return std::max (0, std::min (panel_h_, most));
}

QRect IqWaterfall::plot_rect () const
{
  int const panel = panel_ ? panel_now () + panel_handle : 0;
  return QRect {0, toolbar_height + axis_height, width (),
                std::max (0, height () - toolbar_height - axis_height - panel)};
}

void IqWaterfall::setBottomPanel (QWidget * panel)
{
  panel_ = panel;
  if (panel_) panel_->setParent (this);
  layout_controls ();
  update ();
}

void IqWaterfall::view_range (double& lo, double& hi) const
{
  // Centre on the dial, but keep the view inside what the stream carries.
  auto const& shown = rows ();
  double const half_stream = shown.empty () ? 0.5 * rate_hz_
    : 0.5 * shown.front ().bin_hz * static_cast<double> (shown.front ().db.size ());
  double const limit = std::max (0.0, half_stream - 0.5 * span_hz_);
  double const dial_rel = dial_hz_ - centre_hz_;
  double const mid = std::max (-limit, std::min (limit, dial_rel));
  lo = mid - 0.5 * span_hz_;
  hi = mid + 0.5 * span_hz_;
}

double IqWaterfall::rfAt (int x) const
{
  if (rows ().empty () || width () <= 0) return 0.0;
  double lo = 0.0, hi = 0.0;
  view_range (lo, hi);
  double const f = lo + (hi - lo) * (static_cast<double> (x) + 0.5) / static_cast<double> (width ());
  return centre_hz_ + f;
}

bool IqWaterfall::eventFilter (QObject * watched, QEvent * event)
{
  if (watched != center_box_) return QWidget::eventFilter (watched, event);
  // A wheel notch that drifts onto the box must not set a center; the arrows and keys still step it.
  if (event->type () == QEvent::Wheel) return true;
  if (event->type () == QEvent::KeyPress)
    {
      auto const key = static_cast<QKeyEvent *> (event)->key ();
      if (key == Qt::Key_Return || key == Qt::Key_Enter)
        {
          // The box shows where the center is, so typing the number it already shows changes nothing
          // and sends no valueChanged: Enter then asks by itself, once the box has read what was typed.
          // A blank box reverts to its old value there, so it is read before the key is handled.
          bool const blank = center_box_->cleanText ().trimmed ().isEmpty ();     // without the " MHz"
          QTimer::singleShot (0, this, [this, blank, before = center_emits_] {
              if (center_emits_ == before)
                {
                  double hz = blank ? 0.0 : center_box_->value () * 1e6;
                  // the box shows the center to 100 Hz: Enter on what it shows holds the true center
                  if (hz > 0.0 && centre_hz_ > 0.0 && std::fabs (hz - centre_hz_) <= 50.0) hz = centre_hz_;
                  Q_EMIT centerRequested (hz);
                }
              center_box_->clearFocus ();      // so that the box shows the center in use again
            });
        }
    }
  return QWidget::eventFilter (watched, event);
}

void IqWaterfall::layout_controls ()
{
  int const h = row_height - 6;
  // each box is as wide as its longest entry needs, plus the arrow and the frame
  auto fit = [] (QComboBox const* box) {
    int widest = 0;
    for (int i = 0; i < box->count (); ++i)
      widest = std::max (widest, box->fontMetrics ().horizontalAdvance (box->itemText (i)));
    // what the entries need, or what the style makes of the box, whichever is wider
    return std::max (widest + 52, box->sizeHint ().width () + 12);
  };
  int x = 6;
  for (QComboBox * box : {span_box_, res_box_, antenna_box_, tx_antenna_box_, rate_box_})
    {
      int const w = fit (box);
      box->setGeometry (x, 3, w, h);
      x += w + 6;
    }
  center_digits_ = center_digits ();
  readout_need_ = readout_width_needed ();
  int const center_w = center_box_->fontMetrics ().horizontalAdvance (
    QString (center_digits_, QLatin1Char {'0'}) + QStringLiteral (".0000 MHz")) + 60;
  center_box_->setGeometry (x, 3, center_w, h);
  x += center_w + 6;
  readout_->setGeometry (x, 3, std::max (10, width () - x - 6), h);
  // The readout is not cut off: a microwave dial needs more room than 930 px gives it
  int const wanted = std::max (930, x + readout_need_ + 6);
  if (minimumWidth () != wanted) setMinimumWidth (wanted);
  int const y2 = row_height + 3;
  palette_box_->setGeometry (6, y2, 90, h);
  zero_title_->setGeometry (104, y2, 34, h);
  zero_slider_->setGeometry (140, y2, 130, h);
  zero_label_->setGeometry (274, y2, 54, h);
  range_title_->setGeometry (334, y2, 42, h);
  range_slider_->setGeometry (378, y2, 110, h);
  range_label_->setGeometry (492, y2, 50, h);
  auto_zero_box_->setGeometry (548, y2, 100, h);
  calls_box_->setGeometry (654, y2, 70, h);
  wide_box_->setGeometry (730, y2, 100, h);
  channels_box_->setGeometry (836, y2, 88, h);
  if (panel_)
    {
      panel_->setGeometry (0, height () - panel_now (), width (), panel_now ());
      panel_->show ();
    }
}

void IqWaterfall::resizeEvent (QResizeEvent *)
{
  layout_controls ();
}

void IqWaterfall::wheelEvent (QWheelEvent * event)
{
  // Only over the axis and the plot: a wheel turned over the controls or the other-modes list
  // reaches this window when the child cannot use it (a list at its end), and must not tune.
  if (event->position ().y () < toolbar_height || event->position ().y () >= plot_rect ().bottom () + 1)
    {
      event->accept ();
      return;
    }
  if (event->modifiers () & Qt::ControlModifier)
    {
      setSpanHz (span_hz_ * (event->angleDelta ().y () > 0 ? 0.75 : 1.0 / 0.75));
      event->accept ();
    }
  else
    {
      // One notch (120) moves the dial by an eighth of the view, in a round
      // step. A jump is not allowed until the previous one has had time to
      // show on the waterfall, so a fast spin or a touchpad does not run away.
      if (wheel_timer_.isValid () && wheel_timer_.elapsed () < wheel_pause_ms)
        {
          event->accept ();
          return;
        }
      wheel_remainder_ += event->angleDelta ().y ();
      int const notches = wheel_remainder_ / 120 > 0 ? 1 : wheel_remainder_ / 120 < 0 ? -1 : 0;   // one step per jump
      if (notches)
        {
          wheel_remainder_ = 0;
          wheel_timer_.start ();
          static double const steps[] = {250.0, 500.0, 1000.0, 2500.0, 5000.0, 10000.0};
          double step = steps[0];
          for (double s : steps)
            if (std::abs (s - span_hz_ / 8.0) < std::abs (step - span_hz_ / 8.0)) step = s;
          Q_EMIT tuneRequested (notches * step);
        }
      event->accept ();
    }
}

namespace
{
  // QMouseEvent::x/y/pos are deprecated in Qt 6; position() does not exist in Qt 5.
  QPoint mousePoint (QMouseEvent const * event)
  {
#if QT_VERSION >= QT_VERSION_CHECK (6, 0, 0)
    return event->position ().toPoint ();
#else
    return event->pos ();
#endif
  }
}

bool IqWaterfall::on_panel_handle (int y) const
{
  return panel_ && y >= height () - panel_now () - panel_handle && y < height () - panel_now ();
}

void IqWaterfall::mousePressEvent (QMouseEvent * event)
{
  // the release that ends a double click has no press of its own: a flag still set here is left over
  // (a box opened by the double click took that release)
  swallow_release_ = false;
  if (event->button () == Qt::LeftButton && on_panel_handle (mousePoint (event).y ()))
    {
      dragging_panel_ = true;
      event->accept ();
      return;
    }
  QWidget::mousePressEvent (event);
}

void IqWaterfall::mouseMoveEvent (QMouseEvent * event)
{
  if (dragging_panel_)
    {
      // the plot keeps at least 120 px, the list at least 150
      int const most = height () - toolbar_height - axis_height - panel_handle - 120;
      panel_h_ = std::max (150, std::min (most, std::min (800, height () - mousePoint (event).y ())));
      layout_controls ();
      update ();
      return;
    }
  setCursor (on_panel_handle (mousePoint (event).y ()) ? Qt::SplitVCursor : Qt::ArrowCursor);
  double const rf = rfAt (mousePoint (event).x ());
  if (rf > 0.0 && dial_hz_ > 0.0)
    {
      readout_->setText (tr ("%1 MHz   (dial %2 kHz)")
                         .arg (rf / 1e6, 0, 'f', 5)
                         .arg ((rf - dial_hz_) / 1e3, 0, 'f', 2, QLatin1Char {'+'}));
    }
}

IqWaterfall::LabelBox const * IqWaterfall::label_at (QPoint const& pos) const
{
  for (auto const& l : label_boxes_)
    if (l.box.contains (pos) && markers_.contains (l.call)) return &l;
  return nullptr;
}

void IqWaterfall::mouseDoubleClickEvent (QMouseEvent * event)
{
  // a double click on a call label sets up a QSO with it (never enabling Tx);
  // elsewhere a left double click decodes again, and a right double click
  // sets Rx and Tx to the pointer and decodes again
  click_timer_.stop ();                    // the first click of this double click is not a click
  if (mousePoint (event).y () < toolbar_height || on_panel_handle (mousePoint (event).y ())) return;
  swallow_release_ = true;
  if (event->button () == Qt::LeftButton)
    {
      if (auto const * label = label_at (mousePoint (event)))
        {
          if (!label->line.isEmpty ()) Q_EMIT callDoubleClicked (label->line, event->modifiers ());
          return;
        }
      Q_EMIT decodeAgainRequested ();
    }
  else if (event->button () == Qt::RightButton)
    {
      double const rf = rfAt (std::max (0, std::min (width () - 1, mousePoint (event).x ())));
      if (rf > 0.0) Q_EMIT frequencyClicked (rf, Target::Both);
      Q_EMIT decodeAgainRequested ();
    }
  else
    {
      QWidget::mouseDoubleClickEvent (event);
    }
}

void IqWaterfall::mouseReleaseEvent (QMouseEvent * event)
{
  if (dragging_panel_)
    {
      dragging_panel_ = false;
      return;
    }
  bool const right = event->button () == Qt::RightButton;
  if (swallow_release_)
    {
      swallow_release_ = false;
      QWidget::mouseReleaseEvent (event);
      return;
    }
  // Only the axis and the plot: the other-modes list and its handle reach this window when the
  // child does not use the click, and must not tune (as for the wheel)
  if ((event->button () == Qt::LeftButton || right) && mousePoint (event).y () >= toolbar_height
      && mousePoint (event).y () < plot_rect ().bottom () + 1)
    {
      // a click on a call label means that signal's frequency, not the pointer's
      auto const * label = label_at (mousePoint (event));
      double const rf = label ? label->rf_hz : rfAt (std::max (0, std::min (width () - 1, mousePoint (event).x ())));
      auto const target = (event->modifiers () & Qt::ControlModifier) && !right ? Target::Both
        : (right || (event->modifiers () & Qt::ShiftModifier)) ? Target::Tx : Target::Rx;
      if (rf > 0.0)
        {
          double const offset = rf - dial_hz_;
          if (dial_hz_ > 0.0 && (offset < decode_low_hz || offset > decode_high_hz))
            {
              // a label out there is for a double click, which sets up the QSO; a single click
              // on it does not retune. Elsewhere a click retunes, once it is clear it is single.
              click_timer_.stop ();
              if (!label)
                {
                  pending_click_ = {rf, target};
                  click_timer_.start (QApplication::doubleClickInterval ());
                }
            }
          else
            {
              click_timer_.stop ();
              Q_EMIT frequencyClicked (rf, target);
            }
        }
    }
  QWidget::mouseReleaseEvent (event);
}

void IqWaterfall::show_idle_readout ()
{
  readout_->setText (rows ().empty () || dial_hz_ <= 0.0 ? tr ("no data yet")
                     : tr ("dial %1 MHz").arg (dial_hz_ / 1e6, 0, 'f', 5));
}

void IqWaterfall::leaveEvent (QEvent *)
{
  show_idle_readout ();
}

void IqWaterfall::setRadioIqActive (bool active)
{
  setEnabled (active);
  if (active) return;
  hide ();     // also drops a click still waiting for its double click
  // Hiding the window keeps the history for when it is shown again; another radio has no use for it.
  for (auto& store : tier_rows_) store.clear ();
  show_idle_readout ();
}

void IqWaterfall::hideEvent (QHideEvent *)
{
  click_timer_.stop ();
  swallow_release_ = false;
  saveSettings ();
}

bool IqWaterfall::wideDecode () const
{
  return wide_box_->isChecked () && wide_box_->isEnabled ();
}

int IqWaterfall::maxChannels () const
{
  return channels_box_->value ();
}

void IqWaterfall::setWideDecodeAvailable (bool available, QString const& why)
{
  bool const changed = wide_box_->isEnabled () != available;
  wide_box_->setEnabled (available);
  channels_box_->setEnabled (available);
  if (!available)
    {
      wide_box_->setToolTip (why);
    }
  else
    {
      wide_box_->setToolTip (wide_tooltip ());
    }
  if (changed) Q_EMIT wideDecodeChanged ();
}

void IqWaterfall::setWideCoverage (bool on, std::vector<std::pair<double, double>> const& ranges)
{
  if (on == wide_covered_ && (!on || ranges == wide_ranges_)) return;
  wide_covered_ = on;
  wide_ranges_ = on ? ranges : std::vector<std::pair<double, double>> {};
  update ();
}

void IqWaterfall::saveSettings ()
{
  if (!settings_) return;
  settings_->beginGroup ("IqWaterfall");
  settings_->setValue ("Span", span_wanted_);
  settings_->setValue ("StreamRate", rate_hz_);
  settings_->setValue ("Resolution", tier_);
  settings_->setValue ("Palette", palette_box_->currentIndex ());
  settings_->setValue ("Zero", zero_slider_->value ());
  settings_->setValue ("Range", range_slider_->value ());
  settings_->setValue ("AutoZero", auto_zero_box_->isChecked ());
  settings_->setValue ("Calls", calls_box_->isChecked ());
  settings_->setValue ("WideDecode", wide_box_->isChecked ());
  settings_->setValue ("MaxChannels", channels_wanted_);
  settings_->setValue ("PanelHeight", panel_h_);
  settings_->setValue ("RxAntenna", rxAntenna ());
  settings_->setValue ("Geometry", saveGeometry ());
  settings_->endGroup ();
}

void IqWaterfall::paintEvent (QPaintEvent *)
{
  QPainter p {this};
  label_boxes_.clear ();
  int const palette = palette_box_->currentIndex ();
  p.fillRect (rect (), colour_of (palette, 0.0));
  if (panel_) p.fillRect (QRect {0, height () - panel_now () - panel_handle, width (), panel_handle}, QColor (90, 90, 90));
  p.fillRect (QRect {0, 0, width (), toolbar_height}, this->palette ().window ());   // control labels need the normal background
  QRect const plot = plot_rect ();
  auto const& shown = rows ();
  if (shown.empty () || plot.height () <= 0 || plot.width () <= 0)
    {
      p.setPen (Qt::white);
      p.drawText (rect (), Qt::AlignCenter, tr ("Waiting for the radio's IQ stream"));
      return;
    }

  double lo = 0.0, hi = 0.0;
  view_range (lo, hi);
  int const w = plot.width ();
  double const per_px = (hi - lo) / static_cast<double> (w);
  int const nrows = std::min<int> (plot.height (), static_cast<int> (shown.size ()));

  // column power for every pixel of every row, then colours from a scale set
  // by the newest row
  std::vector<float> raw (static_cast<std::size_t> (w) * static_cast<std::size_t> (nrows));
  for (int y = 0; y < nrows; ++y)
    {
      IqSpectrumRow const& r = shown[static_cast<std::size_t> (y)];
      for (int x = 0; x < w; ++x)
        {
          double const f = (centre_hz_ - r.centre_hz) + lo + per_px * x;   // a row may be at another centre
          raw[static_cast<std::size_t> (y) * static_cast<std::size_t> (w) + static_cast<std::size_t> (x)]
            = iqSpectrumColumn (r, f, f + per_px, -200.0f);
        }
    }
  // zero: the noise floor of the newest row (auto) or the slider
  double bottom = zero_slider_->value ();
  if (auto_zero_box_->isChecked ())
    {
      bottom = static_cast<double> (iqNoiseFloorDb (std::vector<float> (raw.begin (), raw.begin () + w))) - auto_margin_db;
      bottom_db_ = bottom;
      update_colour_controls ();
    }
  double const range = range_slider_->value ();
  QImage image {w, nrows, QImage::Format_RGB32};
  for (int y = 0; y < nrows; ++y)
    {
      auto * line = reinterpret_cast<QRgb *> (image.scanLine (y));
      for (int x = 0; x < w; ++x)
        line[x] = colour_of (palette, (raw[static_cast<std::size_t> (y) * static_cast<std::size_t> (w) + static_cast<std::size_t> (x)] - bottom) / range);
    }
  p.drawImage (plot.topLeft (), image);

  // marks: the band the decoder reads, and the dial
  double const dial_rel = dial_hz_ - centre_hz_;
  auto x_of = [&] (double rel) {return static_cast<int> (std::lround ((rel - lo) / per_px));};
  // what no decoder reads, with Wide decode on, is darkened
  if (wide_covered_)
    {
      QColor const dim {0, 0, 0, 150};
      auto ranges = wide_ranges_;
      std::sort (ranges.begin (), ranges.end ());
      auto px = [&] (double rel) {return std::max (plot.left (), std::min (plot.right () + 1, plot.left () + x_of (rel)));};
      int cursor = plot.left ();                 // everything left of it is settled
      for (auto const& r : ranges)
        {
          int const x1 = px (r.first), x2 = px (r.second);
          if (x1 > cursor) p.fillRect (QRect {cursor, plot.top (), x1 - cursor, plot.height ()}, dim);
          cursor = std::max (cursor, x2);
        }
      if (cursor <= plot.right ())
        p.fillRect (QRect {cursor, plot.top (), plot.right () + 1 - cursor, plot.height ()}, dim);
    }
  QRect decode {x_of (dial_rel + decode_low_hz), plot.top (),
                std::max (1, x_of (dial_rel + decode_high_hz) - x_of (dial_rel + decode_low_hz)), plot.height ()};
  p.fillRect (decode, QColor (255, 255, 255, 28));
  p.setPen (QPen (QColor (255, 255, 255, 120), 1, Qt::DashLine));
  p.drawLine (decode.left (), plot.top (), decode.left (), plot.bottom ());
  p.drawLine (decode.right (), plot.top (), decode.right (), plot.bottom ());
  p.setPen (QPen (QColor (60, 255, 60), 2));
  p.drawLine (x_of (dial_rel), plot.top (), x_of (dial_rel), plot.bottom ());

  // Rx (green) and Tx (red) audio frequencies, as bars at the signal's edges
  auto bars = [&] (double audio_hz, double width_hz, double offset_hz, QColor colour) {
      if (audio_hz <= 0.0 || width_hz < 0.0) return;
      p.setPen (QPen (colour, 1));
      int const x1 = x_of (dial_rel + audio_hz + offset_hz);
      int const x2 = x_of (dial_rel + audio_hz + offset_hz + width_hz);
      p.drawLine (x1, plot.top (), x1, plot.bottom ());
      p.drawLine (x2, plot.top (), x2, plot.bottom ());
    };
  bars (tx_audio_hz_, tx_width_hz_, tx_offset_hz_, QColor (255, 60, 60));
  bars (rx_audio_hz_, rx_width_hz_, 0.0, QColor (80, 255, 80));

  // axis: ticks about 0.3 inch apart at a round step, labelled every few,
  // as an offset from the dial
  p.fillRect (QRect {0, toolbar_height, width (), axis_height}, QColor (20, 20, 20));
  double const dpi = std::max (60.0, static_cast<double> (logicalDpiX ()));
  double const step = iqTickStepHz (per_px, dpi);
  double const tick_px = step / per_px;
  QFont f = font ();
  f.setPointSizeF (std::max (7.0, f.pointSizeF () - 1.0));
  p.setFont (f);
  // every tick is labelled unless the labels would touch; then every 2nd, 5th ...
  int every = 1;
  {
    int const widest = QFontMetrics {f}.horizontalAdvance (QStringLiteral ("-88.88")) + 6;
    int const wanted = static_cast<int> (std::ceil (widest / tick_px));
    every = wanted <= 1 ? 1 : wanted <= 2 ? 2 : wanted <= 5 ? 5 : wanted <= 10 ? 10 : wanted <= 20 ? 20 : 50;
  }
  bool const in_khz = step * every >= 1000.0;
  int decimals = 0;
  if (in_khz)
    {
      double const label_step = step * every;
      decimals = std::fmod (label_step, 1000.0) == 0.0 ? 0 : std::fmod (label_step, 100.0) == 0.0 ? 1
        : std::fmod (label_step, 10.0) == 0.0 ? 2 : 3;
    }
  p.setPen (QColor (150, 150, 150));
  p.drawText (QRect {2, toolbar_height, 34, axis_height - 5}, Qt::AlignLeft | Qt::AlignVCenter,
              in_khz ? QStringLiteral ("kHz") : QStringLiteral ("Hz"));
  long long const first = static_cast<long long> (std::ceil ((lo - dial_rel) / step));
  long long const last = static_cast<long long> (std::floor ((hi - dial_rel) / step));
  for (long long i = first; i <= last; ++i)
    {
      double const rel = static_cast<double> (i) * step;
      int const x = x_of (dial_rel + rel);
      bool const labelled = (i % every) == 0;
      p.setPen (Qt::white);
      p.drawLine (x, toolbar_height + axis_height - 8, x, toolbar_height + axis_height);
      if (!labelled) continue;
      p.setPen (QColor (255, 255, 255, 36));
      p.drawLine (x, plot.top (), x, plot.bottom ());
      p.setPen (Qt::white);
      QString text = (rel == 0.0) ? QStringLiteral ("0")
        : QString::number (in_khz ? rel / 1000.0 : rel, 'f', decimals);
      if (rel > 0.0) text.prepend ('+');
      p.drawText (QRect {x - 36, toolbar_height, 72, axis_height - 8}, Qt::AlignCenter, text);
    }

  // minor ticks, unlabelled, between the major ones
  double const minor = iqMinorTickStepHz (step);
  if (minor > 0.0 && minor / per_px >= 4.0)
    {
      p.setPen (QColor (170, 170, 170));
      long long const mfirst = static_cast<long long> (std::ceil ((lo - dial_rel) / minor));
      long long const mlast = static_cast<long long> (std::floor ((hi - dial_rel) / minor));
      long long const per_major = static_cast<long long> (std::llround (step / minor));
      for (long long i = mfirst; i <= mlast; ++i)
        {
          if (i % per_major == 0) continue;                       // a major tick is there
          int const x = x_of (dial_rel + static_cast<double> (i) * minor);
          p.drawLine (x, toolbar_height + axis_height - 4, x, toolbar_height + axis_height);
        }
    }

  // decoded stations: a label per call over the signal, in up to six rows (Wide decode
  // can mark many stations in a few kHz, and a label is wider than the signal)
  if (calls_box_->isChecked () && !markers_.isEmpty ())
    {
      auto const now = QDateTime::currentMSecsSinceEpoch ();
      QVector<WaterfallCalls::Label> labels;
      for (auto it = markers_.begin (); it != markers_.end ();)
        {
          if (it->until_ms < now) {it = markers_.erase (it); continue;}
          WaterfallCalls::Label l;
          l.call = it.key ();
          l.freq = static_cast<float> (it->rf_hz - (centre_hz_ + lo));   // from the left edge of the view
          l.width = static_cast<float> (it->width_hz);
          l.kind = it->kind;
          l.firstMs = it->until_ms;
          labels.append (l);
          ++it;
        }
      std::stable_sort (labels.begin (), labels.end (), [] (WaterfallCalls::Label const& a, WaterfallCalls::Label const& b) {
          return a.kind != b.kind ? int (a.kind) < int (b.kind) : a.freq < b.freq;
        });
      QFont mf = font ();
      mf.setPointSizeF (std::max (7.0, mf.pointSizeF () - 1.0));
      mf.setBold (true);
      p.setFont (mf);
      QFontMetrics const fm {mf};
      int const box_h = fm.height () + 2;
      auto const placed = WaterfallCalls::place (
        labels,
        [per_px] (double rel) {return rel / per_px;},
        [&fm] (QString const& call) {return static_cast<double> (fm.horizontalAdvance (call) + 8);},
        static_cast<double> (w), 6);
      for (auto const& pl : placed)
        {
          auto const& l = labels[pl.index];
          QColor colour;
          switch (l.kind)
            {
            case WaterfallCalls::Kind::Me: colour = QColor (255, 80, 80); break;
            case WaterfallCalls::Kind::Own: colour = QColor (255, 220, 60); break;
            case WaterfallCalls::Kind::Cq: colour = QColor (90, 255, 90); break;
            default: colour = QColor (230, 230, 230); break;
            }
          int const tw = fm.horizontalAdvance (l.call) + 8;
          QRect const box {static_cast<int> (std::lround (pl.xCentre)) - tw / 2, plot.top () + 2 + pl.row * (box_h + 2), tw, box_h};
          int const sx = static_cast<int> (std::lround (pl.xCentre));
          auto const marker = markers_.value (l.call);
          label_boxes_.append ({box, marker.rf_hz, marker.line, l.call});
          p.setPen (QPen (colour, 1));
          p.drawLine (sx, box.bottom (), sx, box.bottom () + 6);
          p.fillRect (box, QColor (0, 0, 0, 170));
          p.drawRect (box);
          p.drawText (box, Qt::AlignCenter, l.call);
        }
    }
}
