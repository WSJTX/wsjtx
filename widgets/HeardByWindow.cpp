#include "HeardByWindow.hpp"

#include <algorithm>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QStyle>
#include <QTableView>
#include <QVBoxLayout>

#include "SettingsGroup.hpp"
#include "qt_helpers.hpp"

namespace
{
  QString utc_now_hhmm ()
  {
    return QDateTime::currentDateTimeUtc ().toString ("HH:mm");
  }
}

HeardByWindow::HeardByWindow (QSettings * settings, QFont const& font,
                              ContextProvider context, HeardByModel::BandOf band_of,
                              HeardByModel::DistanceTo distance_to,
                              HeardByModel::BearingTo bearing_to, QWidget * parent)
  : QWidget {parent}
  , settings_ {settings}
  , context_ {std::move (context)}
  , band_of_ {band_of}
  , table_ {new QTableView}
  , banner_ {new QLabel}
  , status_ {new QLabel}
  , credit_ {new QLabel}
  , in_use_ {new QLabel}
  , tls_box_ {new QCheckBox {tr ("Encrypted (TLS)")}}
  , source_box_ {new QComboBox}
  , my_call_box_ {new QCheckBox {tr ("Only my call")}}
  , wanted_box_ {new QCheckBox {tr ("Only wanted")}}
  , livecq_status_ {new QLabel}
{
  clock_.start ();
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Heard by"));
  banner_->setWordWrap (true);
  banner_->hide ();
  credit_->setText (tr ("Data from <a href=\"https://pskreporter.info/\">PSK Reporter</a> by Philip Gladstone. "
                        "Live spots from <a href=\"https://www.mqtt.pskreporter.info/\">mqtt.pskreporter.info</a> by Tom Fanning M0LTE. "
                        "Spots from <a href=\"https://w3sz.com/livecq.html\">LiveCQ</a>."));
  credit_->setOpenExternalLinks (true);
  credit_->setWordWrap (true);               // so it can shrink with the window
  model_.set_band_of (std::move (band_of));
  model_.set_distance_to (std::move (distance_to));
  model_.set_bearing_to (std::move (bearing_to));
  table_->setModel (&model_);
  table_->setSelectionMode (QAbstractItemView::NoSelection);
  table_->setEditTriggers (QAbstractItemView::NoEditTriggers);
  table_->setShowGrid (false);
  table_->verticalHeader ()->hide ();
  table_->verticalHeader ()->setSectionResizeMode (QHeaderView::Fixed);   // one line a row, see change_font
  table_->horizontalHeader ()->setStretchLastSection (false);
  table_->horizontalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  connect (table_->horizontalHeader (), &QHeaderView::sectionResized, this, [this] {fit_width (); });
  // The window may be narrowed until only the first columns show (the
  // table then scrolls), so no label sets a minimum width.
  // (a minimum width of 0 would mean "not set"; Ignored really drops the hint)
  for (auto * label : {in_use_, status_}) label->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  in_use_->setAlignment (Qt::AlignRight | Qt::AlignVCenter);
  status_->setWordWrap (true);

  auto * bottom = new QHBoxLayout;
  bottom->addWidget (status_, 1);
  credit_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  tls_box_->setToolTip (tr ("Connect to PSK Reporter's feed over TLS (port 1884), checking its certificate. "
                            "If the encrypted connection cannot be made it is NOT replaced by a plain one."));
  tls_box_->setObjectName ("tls");
  my_call_box_->setObjectName ("mycall");
  wanted_box_->setObjectName ("wanted");
  source_box_->addItem (tr ("LiveCQ + PSK Reporter"), int (Source::Both));
  source_box_->addItem (tr ("LiveCQ"), int (Source::LiveCq));
  source_box_->addItem (tr ("PSK Reporter"), int (Source::PskReporter));
  source_box_->setToolTip (tr ("Where the spots come from.  A spot that both report is listed once."));
  my_call_box_->setToolTip (tr ("Only the stations that reported your own signal, on every band.  "
                                "Unchecked: the spots of all stations on the band of the main window.  "
                                "PSK Reporter's spots of other stations are read only for Q65 and JT65 on 50 MHz and up."));
  wanted_box_->setToolTip (tr ("Only calls not worked on this band, according to your log and history files, "
                               "on the days chosen in Active Stations if its \"On days\" box (Q65 view) is checked.  "
                               "Not available while \"Only my call\" is checked."));
  // the window may be narrowed until only the first columns show: these keep
  // their natural width but may be squeezed (a minimum of 0 would mean "not set")
  for (QWidget * w : {static_cast<QWidget *> (tls_box_), static_cast<QWidget *> (source_box_),
                      static_cast<QWidget *> (my_call_box_), static_cast<QWidget *> (wanted_box_)})
    w->setMinimumWidth (1);
  livecq_status_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  auto * top = new QHBoxLayout;
  top_ = top;
  top->addWidget (tls_box_);
  top->addWidget (new QLabel {tr ("Source:")});
  top->addWidget (source_box_);
  top->addWidget (my_call_box_);
  top->addWidget (wanted_box_);
  top->addWidget (in_use_, 1);
  auto * layout = new QVBoxLayout {this};
  layout->addLayout (top);
  layout->addWidget (banner_);
  layout->addWidget (table_);
  layout->addLayout (bottom);
  layout->addWidget (livecq_status_);
  layout->addWidget (credit_);

  change_font (font);
  read_settings ();
  tls_box_->setChecked (tls_);
  apply_tls ();
  {
    QSignalBlocker b1 {source_box_}, b2 {my_call_box_}, b3 {wanted_box_};
    source_box_->setCurrentIndex (source_box_->findData (int (source_)));
    my_call_box_->setChecked (only_my_call_);
    wanted_box_->setChecked (only_wanted_);
  }
  connect (source_box_, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] (int) {
      set_source (Source (source_box_->currentData ().toInt ()));
    });
  connect (my_call_box_, &QCheckBox::toggled, this, &HeardByWindow::set_only_my_call);
  connect (wanted_box_, &QCheckBox::toggled, this, &HeardByWindow::set_only_wanted);
  connect (&livecq_, &LiveCQSpots::spots, this, [this] (QList<HeardByReport> const& list) {
      for (auto const& r : list) model_.add_report (r);
      livecq_text_ = tr ("LiveCQ: %1 spots in the reply of %2 UTC").arg (list.size ()).arg (utc_now_hhmm ());
      update_status ();
    });
  connect (&livecq_, &LiveCQSpots::failed, this, [this] (QString const& why) {
      livecq_text_ = why;
      update_status ();
    });
  apply_choices ();
  connect (tls_box_, &QCheckBox::toggled, this, [this] (bool on) {
      tls_ = on;
      apply_tls ();
      if (mqtt_.running ())
        {
          stop_feed ();                  // a new connection, the other way
          last_check_ms_ = -1;
          if (isVisible ()) tick ();
        }
    });
  connect (&mqtt_, &HeardByMqtt::spot, this, [this] (QJsonObject const& s, bool) {on_spot (s); });
  connect (&mqtt_, &HeardByMqtt::status_changed, this, [this] {
      if (mqtt_.subscribed ()) own_ref_ms_ = clock_.elapsed ();      // a new silence starts now
      update_status ();
    });
  connect (&mqtt_, &HeardByMqtt::feed_checked, this, &HeardByWindow::feed_checked);
  timer_.setInterval (1000);
  connect (&timer_, &QTimer::timeout, this, &HeardByWindow::tick);
  update_status ();
}

// Children and members outlive each other in the wrong order (the feed is
// destroyed after members declared later, the table after model_), so let go
// first: no signal may reach a half-destroyed window.
HeardByWindow::~HeardByWindow ()
{
  timer_.stop ();
  disconnect (&mqtt_, nullptr, this, nullptr);     // ~HeardByMqtt () still reports "stopped"
  disconnect (&livecq_, nullptr, this, nullptr);
  table_->horizontalHeader ()->disconnect (this);
  table_->setModel (nullptr);
}

void HeardByWindow::set_mqtt (HeardByMqtt::Options const& feed, Timing const& timing)
{
  mqtt_.set_options (feed);
  timing_ = timing;
  tls_ = feed.tls;                              // the box shows what the feed does
  QSignalBlocker block {tls_box_};
  tls_box_->setChecked (tls_);
}

void HeardByWindow::apply_tls ()
{
  auto o = mqtt_.options ();
  o.tls = tls_;
  mqtt_.set_options (o);
}

void HeardByWindow::stop_feed ()
{
  mqtt_.stop ();
  feed_ = Feed::Unknown;
  feed_topic_.clear ();
  reconnect_pending_ = false;
}

// One line of text a row.  The style sheet's font is in the table's metrics only once the
// table is polished, so this is also done when the window is shown.
void HeardByWindow::fit_row_height ()
{
  table_->ensurePolished ();
  table_->verticalHeader ()->setMinimumSectionSize (1);          // else the size below is raised to the header's own minimum
  table_->verticalHeader ()->setDefaultSectionSize (table_->fontMetrics ().height () + 2);
}

void HeardByWindow::set_wanted (HeardByModel::Wanted wanted)
{
  wanted_ = std::move (wanted);
  wanted_applied_ = wanted_applies ();
  model_.set_only_wanted (wanted_applied_ ? wanted_ : HeardByModel::Wanted {});
  apply_choices ();
}

void HeardByWindow::set_source (Source s)
{
  source_ = s;
  QSignalBlocker block {source_box_};
  source_box_->setCurrentIndex (source_box_->findData (int (s)));
  livecq_key_.clear ();                         // ask again, the new choice counts now
  apply_choices ();
  if (isVisible ()) tick ();
}

void HeardByWindow::set_only_my_call (bool on)
{
  only_my_call_ = on;
  QSignalBlocker block {my_call_box_};
  my_call_box_->setChecked (on);
  apply_choices ();
  if (isVisible ()) tick ();
}

void HeardByWindow::set_only_wanted (bool on)
{
  only_wanted_ = on;
  QSignalBlocker block {wanted_box_};
  wanted_box_->setChecked (on);
  apply_choices ();
}

void HeardByWindow::apply_choices ()
{
  model_.set_my_call (last_.call);
  model_.set_only_sender (only_my_call_ ? last_.call : QString {});
  model_.set_filter ({}, only_my_call_ ? QString {} : last_.band);
  model_.set_sources (uses_psk (), uses_livecq ());
  if (wanted_applies () != wanted_applied_)
    {
      wanted_applied_ = wanted_applies ();
      model_.set_only_wanted (wanted_applied_ ? wanted_ : HeardByModel::Wanted {});
    }
  wanted_box_->setEnabled (!only_my_call_);
  // who heard us is what that list is about: the call and grid are always ours
  table_->setColumnHidden (HeardByModel::Sender, only_my_call_);
  table_->setColumnHidden (HeardByModel::SenderGrid, only_my_call_);
}

// Other stations' spots from PSK Reporter: only the modes that have little traffic
// and only 50 MHz and up; anything else keeps to our own call.
QString HeardByWindow::feed_topic_for (Context const& c) const
{
  if (!only_my_call_)
    {
      auto const mode = HeardByModel::base_mode (c.mode);
      if (("Q65" == mode || "JT65" == mode) && c.dial_hz >= 50000000) return HeardByMqtt::topic_for_mode (mode, HeardByMqtt::bands ().contains (c.band) ? c.band : QString {});
    }
  return HeardByMqtt::topic_for_sender (c.call);
}

void HeardByWindow::ask_livecq (Context const& c)
{
  LiveCQSpots::Query q;
  // the server has the bands from 50 MHz up, so nothing is asked below
  q.band_sum = c.dial_hz < 50000000 ? 0u : only_my_call_ ? 2047u : LiveCQSpots::band_sum_for (c.dial_hz);
  if (!q.band_sum)
    {
      livecq_.abort ();
      livecq_key_.clear ();                       // asked again when a band with spots comes back
      livecq_text_ = c.dial_hz < 50000000 ? tr ("LiveCQ has spots on 50 MHz and up only")
                                          : tr ("LiveCQ does not serve this band");
      return;
    }
  if (only_my_call_) q.callsign = c.call;
  auto const key = QString {"%1|%2"}.arg (q.band_sum).arg (q.callsign);
  auto const t = clock_.elapsed ();
  bool const changed = key != livecq_key_;
  bool const due = livecq_asked_ms_ < 0 || t - livecq_asked_ms_ >= timing_.livecq_every_ms
    || (changed && t - livecq_asked_ms_ >= timing_.livecq_min_gap_ms);
  if (changed && !due && livecq_.busy ())
    {
      livecq_.abort ();                               // the old question is no longer wanted
      livecq_key_.clear ();                           // so going back to it asks again
    }
  if (!due) return;
  // a request still waiting after two intervals is stuck: ask again
  if (livecq_.busy () && !changed && t - livecq_asked_ms_ < 2 * timing_.livecq_every_ms) return;
  livecq_key_ = key;
  livecq_asked_ms_ = t;
  livecq_.fetch (q);
}

void HeardByWindow::on_spot (QJsonObject const& spot)
{
  auto const report = HeardByMqtt::report (spot);
  // the feed of one mode may carry every band: keep the band in use, so that another
  // band's spots do not push its rows out
  // (a spot with no sender cannot be told from ours there)
  if (feed_topic_ == HeardByMqtt::topic_for_sender (last_.call)
      || (!report.sender.isEmpty () && (!band_of_ || band_of_ (report.frequency) == last_.band)))
    model_.add_report (report);
  own_ref_ms_ = clock_.elapsed ();
  feed_ = Feed::Alive;
  reconnected_ = false;
  feed_checked_ = utc_now_hhmm ();
  mqtt_.cancel_check ();                        // a spot of our own answers it
}

void HeardByWindow::feed_checked (bool delivering)
{
  feed_checked_ = utc_now_hhmm ();
  feed_ = delivering ? Feed::Alive : Feed::Silent;
  if (delivering)
    {
      reconnected_ = false;
    }
  else if (timing_.reconnect_on_silent
           && (last_reconnect_ms_ < 0 || clock_.elapsed () - last_reconnect_ms_ >= timing_.reconnect_every_ms))
    {
      reconnect_pending_ = true;               // perhaps the other server delivers
    }
  update_status ();
}

QString HeardByWindow::banner_text () const
{
  return banner_->isHidden () ? QString {} : banner_->text ();
}

void HeardByWindow::change_font (QFont const& font)
{
  table_->setStyleSheet (font_as_stylesheet (font));
  fit_row_height ();
  updateGeometry ();
}

void HeardByWindow::read_settings ()
{
  SettingsGroup g {settings_, "HeardBy"};
  move (settings_->value ("window/pos", pos ()).toPoint ());
  // restoreGeometry () is limited by the maximum width, which fit_width () has already set
  // from the columns of a list that is still empty
  setMaximumWidth (QWIDGETSIZE_MAX);
  restoreGeometry (settings_->value ("geometry").toByteArray ());
  if (settings_->contains ("geometry")) user_width_ = qMax (width (), settings_->value ("userWidth").toInt ());
  tls_ = settings_->value ("tls", true).toBool ();
  auto const source = settings_->value ("source", int (Source::Both)).toInt ();
  source_ = source >= 0 && source <= int (Source::PskReporter) ? Source (source) : Source::Both;
  only_my_call_ = settings_->value ("onlyMyCall", true).toBool ();
  only_wanted_ = settings_->value ("onlyWanted", false).toBool ();
}

void HeardByWindow::write_settings ()
{
  SettingsGroup g {settings_, "HeardBy"};
  settings_->setValue ("window/pos", pos ());
  settings_->setValue ("geometry", saveGeometry ());
  settings_->setValue ("userWidth", qMax (user_width_, width ()));    // the window may be capped narrow now
  settings_->setValue ("tls", tls_);
  settings_->setValue ("source", int (source_));
  settings_->setValue ("onlyMyCall", only_my_call_);
  settings_->setValue ("onlyWanted", only_wanted_);
}

void HeardByWindow::showEvent (QShowEvent * e)
{
  QWidget::showEvent (e);
  if (e->spontaneous ()) return;               // restored from minimized: nothing was let go
  own_ref_ms_ = clock_.elapsed ();
  fit_row_height ();
  if (!user_width_) user_width_ = width ();
  timer_.start ();
  tick ();
  Q_EMIT visibility_changed (true);
}

void HeardByWindow::hideEvent (QHideEvent * e)
{
  if (e->spontaneous ())
    {
      QWidget::hideEvent (e);                  // minimized, or on another desktop: still listening
      return;
    }
  timer_.stop ();
  stop_feed ();                 // nothing is asked while the window is closed
  livecq_.abort ();
  livecq_asked_ms_ = -1;
  QWidget::hideEvent (e);
  Q_EMIT visibility_changed (false);
}

void HeardByWindow::closeEvent (QCloseEvent * e)
{
  timer_.stop ();
  stop_feed ();
  livecq_.abort ();
  livecq_asked_ms_ = -1;
  write_settings ();
  e->accept ();
}

void HeardByWindow::tick ()
{
  auto const c = context_ ();
  auto const grid_changed = c.grid != last_.grid;
  auto const call_changed = c.call != last_.call;
  last_ = c;
  if (call_changed)
    {
      livecq_.abort ();                           // a reply for the old call must not arrive
      livecq_key_.clear ();
      livecq_asked_ms_ = -1;
      model_.clear ();
      stop_feed ();
      own_ref_ms_ = clock_.elapsed ();
      last_check_ms_ = -1;
      last_reconnect_ms_ = -1;
      reconnect_pending_ = false;
      reconnected_ = false;
    }
  if (grid_changed) model_.recompute_distances ();
  apply_choices ();
  in_use_->setText (tr ("WSJT-X: %1 on %2")
                    .arg (c.mode.isEmpty () ? tr ("no mode") : c.mode,
                          c.band.isEmpty () ? tr ("no band") : c.band));
  model_.refresh ();
  fit_width ();
  if (isVisible () && !c.call.trimmed ().isEmpty ())
    {
      if (uses_livecq ()) ask_livecq (c); else livecq_.abort ();
      if (!uses_psk ())
        {
          if (mqtt_.running ()) stop_feed ();
          update_status ();
          return;
        }
      auto const topic = feed_topic_for (c);
      if (mqtt_.running () && topic != feed_topic_)
        {
          stop_feed ();                  // another band or mode, or "only my call" changed
          last_check_ms_ = -1;
        }
      if (reconnect_pending_)
        {
          reconnect_pending_ = false;
          last_reconnect_ms_ = clock_.elapsed ();
          reconnected_ = true;
          mqtt_.stop ();                  // started again just below
        }
      if (!mqtt_.running ())
        {
          own_ref_ms_ = clock_.elapsed ();
          feed_topic_ = topic;
          mqtt_.start (topic, c.call);
        }
      // our own subscription has been quiet for a while: is it the feed or us?
      auto const t = clock_.elapsed ();
      if (mqtt_.subscribed () && !mqtt_.checking () && feed_topic_ == HeardByMqtt::topic_for_sender (c.call)
          && (Feed::Silent == feed_ || t - own_ref_ms_ >= timing_.silent_after_ms)
          && (last_check_ms_ < 0
              || t - last_check_ms_ >= (Feed::Silent == feed_ ? timing_.silent_retry_ms
                                        : timing_.check_every_ms)))
        {
          last_check_ms_ = t;
          mqtt_.check_feed (timing_.check_window_ms);
        }
    }
  update_status ();
}

// Wider than the columns need is only empty space: cap the window there.
void HeardByWindow::fit_width ()
{
  if (!layout ()) return;
  auto const margins = layout ()->contentsMargins ();
  auto const table = table_->horizontalHeader ()->length () + 2 * table_->frameWidth ()
    + style ()->pixelMetric (QStyle::PM_ScrollBarExtent);        // room for the vertical bar
  // (but not narrower than the controls above it)
  auto const cap = qMax (table, top_ ? top_->sizeHint ().width () : 0) + margins.left () + margins.right ();
  // The cap follows the columns (the ones for other stations' calls come and go, and rows
  // arrive after the window is made), so the window goes back to the width it had when the
  // cap allows it again.
  fitting_ = true;
  setMaximumWidth (cap);
  auto const limit = timing_.width_limit > 0 ? timing_.width_limit
    : screen () ? screen ()->availableGeometry ().width () : cap;
  auto const target = qMin (qMin (user_width_, cap), limit);
  if (target > width ()) resize (target, height ());
  fitting_ = false;
}

void HeardByWindow::resizeEvent (QResizeEvent * e)
{
  QWidget::resizeEvent (e);
  if (!fitting_ && isVisible () && e->size ().width () != e->oldSize ().width ()) user_width_ = width ();
}

QString HeardByWindow::status_text () const
{
  return status_->text ();
}

QString HeardByWindow::in_use_text () const
{
  return in_use_->text ();
}

void HeardByWindow::update_status ()
{
  QString text;
  if (last_.call.trimmed ().isEmpty ())
    {
      text = tr ("Set your call in Settings");
    }
  else
    {
      if (only_my_call_)
        text = 1 == model_.rowCount () ? tr ("1 spot of %1.").arg (last_.call)
                                       : tr ("%1 spots of %2.").arg (model_.rowCount ()).arg (last_.call);
      else
        text = 1 == model_.rowCount () ? tr ("1 spot on %1.").arg (last_.band.isEmpty () ? tr ("no band") : last_.band)
                                       : tr ("%1 spots on %2.").arg (model_.rowCount ()).arg (last_.band.isEmpty () ? tr ("no band") : last_.band);
      if (uses_psk ())
        {
          text += tr (" Live feed: %1").arg (mqtt_.status () + (mqtt_.encrypted () ? tr (" (encrypted)") : QString {}));
          if (!mqtt_.subscribed () && mqtt_.stats ().failures)
            text += 1 == mqtt_.stats ().failures ? tr (" (1 failed connection)")
                                                 : tr (" (%1 failed connections)").arg (mqtt_.stats ().failures);
          if (!only_my_call_ && feed_topic_ == HeardByMqtt::topic_for_sender (last_.call))
            text += tr (" PSK Reporter spots of other stations: Q65 and JT65 on 50 MHz and up only.");
        }
    }
  status_->setText (text);
  livecq_status_->setText (uses_livecq () ? livecq_text_ : QString {});
  livecq_status_->setVisible (uses_livecq () && !livecq_text_.isEmpty ());

  // is the feed delivering?
  QString banner;
  QString style;
  auto const t = clock_.elapsed ();
  if (!last_.call.trimmed ().isEmpty () && mqtt_.subscribed ())
    {
      if (Feed::Silent == feed_)
        {
          banner = tr ("PSK Reporter's live feed is silent (checked %1 UTC), so your reports cannot "
                       "be shown until it recovers.").arg (feed_checked_);
          if (reconnected_) banner += tr (" Reconnected to try another server.");
          style = "color: #b00020; font-weight: bold";
        }
      else if (mqtt_.checking ())
        {
          banner = tr ("Nothing for %1 for a while - checking whether the feed delivers at all...").arg (last_.call);
        }
      else if (Feed::Alive == feed_ && feed_topic_ == HeardByMqtt::topic_for_sender (last_.call)
               && t - own_ref_ms_ >= timing_.silent_after_ms)
        {
          banner = tr ("The feed is delivering (checked %1 UTC); no new reports of %2.").arg (feed_checked_, last_.call);
        }
    }
  banner_->setText (banner);
  banner_->setStyleSheet (style);
  banner_->setVisible (!banner.isEmpty ());
}
