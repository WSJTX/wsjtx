#include "HeardByWindow.hpp"
#include "PanelControlRow.hpp"
#include "WindowGeometryGuard.hpp"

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
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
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

// Only a callsign goes into the feed's topic: a saved value with a wildcard ("+") would match
// every sender.
static bool valid_call (QString const& call)
{
  static QRegularExpression const callsign {"^[A-Z0-9]+(/[A-Z0-9]+)*$"};
  return callsign.match (call.trimmed ().toUpper ()).hasMatch ();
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
  , livecq_status_ {new QLabel}
  , clear_button_ {new QPushButton {tr ("Clear")}}
{
  clock_.start ();
  setWindowTitle (QApplication::applicationName () + " - " + tr ("Heard by"));
  banner_->setWordWrap (true);
  banner_->hide ();
  credit_->setText (tr ("Data from <a href=\"https://pskreporter.info/\">PSK Reporter</a> by Philip Gladstone. "
                        "Live spots from <a href=\"https://www.mqtt.pskreporter.info/\">mqtt.pskreporter.info</a> by Tom Fanning M0LTE. "
                        "Spots from <a href=\"https://w3sz.com/livecq.html\">LiveCQ</a>."));
  credit_->setOpenExternalLinks (true);
  credit_->setTextInteractionFlags (Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
  credit_->setFocusPolicy (Qt::StrongFocus);
  credit_->setWordWrap (true);               // so it can shrink with the window
  model_.set_band_of (std::move (band_of));
  model_.set_distance_to (std::move (distance_to));
  model_.set_bearing_to (std::move (bearing_to));
  table_->setModel (&model_);
  table_->setAccessibleName (tr ("Reception reports"));
  table_->setTabKeyNavigation (false);
  table_->setSelectionMode (QAbstractItemView::SingleSelection);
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
  status_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  in_use_->setMinimumWidth (1);               // may be squeezed
  in_use_->setAlignment (Qt::AlignLeft | Qt::AlignVCenter);
  status_->setWordWrap (true);

  auto * bottom = new QHBoxLayout;
  clear_button_->setObjectName ("clear");
  clear_button_->setFocusPolicy (Qt::StrongFocus);
  clear_button_->setMinimumWidth (1);             // may be squeezed, like the other controls
  clear_button_->setToolTip (tr ("<html><head/><body><p>Empty the list.</p>"
                                 "<p>Spots dated no later than the newest one listed from the same service (a service "
                                 "that listed none takes the other's time) are ignored from here on, so that the same "
                                 "spots do not come back. This lasts until the band or call changes or WSJT-X "
                                 "restarts.</p>"
                                 "<p>Reports that arrive late for spots dated up to that time are lost too.</p>"
                                 "</body></html>"));
  connect (clear_button_, &QPushButton::clicked, this, [this] {
      model_.tick ();                             // brings the clock up to date: a spot dated ahead is judged by it
      model_.clear_through_newest ();
      if (livecq_text_ == livecq_count_text_) livecq_text_.clear ();      // the count of a list that is gone
      update_status ();
    });
  bottom->addWidget (clear_button_);
  bottom->addWidget (status_, 1);
  credit_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  tls_box_->setToolTip (tr ("<html><head/><body><p>Connect to PSK Reporter's feed over TLS (port 1884), checking its "
                            "certificate.</p>"
                            "<p>If the encrypted connection cannot be made it is <b>not</b> replaced by a "
                            "plain one.</p>"
                            "</body></html>"));
  tls_box_->setObjectName ("tls");
  tls_box_->setFocusPolicy (Qt::StrongFocus);
  source_box_->setFocusPolicy (Qt::StrongFocus);
  source_box_->setAccessibleName (tr ("Spot source"));
  source_box_->addItem (tr ("LiveCQ + PSK Reporter"), int (Source::Both));
  source_box_->addItem (tr ("LiveCQ"), int (Source::LiveCq));
  source_box_->addItem (tr ("PSK Reporter"), int (Source::PskReporter));
  source_box_->setToolTip (tr ("<html><head/><body><p>Where the spots come from.</p>"
                               "<p>A spot that both report is listed once.</p></body></html>"));
  // the window may be narrowed until only the first columns show: these keep
  // their natural width but may be squeezed (a minimum of 0 would mean "not set")
  for (QWidget * w : {static_cast<QWidget *> (tls_box_), static_cast<QWidget *> (source_box_)})
    w->setMinimumWidth (1);
  livecq_status_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  livecq_status_->setWordWrap (true);
  auto * top = new PanelControlRow;
  top_ = top;
  top->addControl (tls_box_);
  auto * source_label = new QLabel {tr ("Source:")};
  source_label->setBuddy (source_box_);
  auto * source = new QHBoxLayout;
  source->addWidget (source_label);
  source->addWidget (source_box_);
  top->addLayout (source);
  if (isWindow ()) top->addStretch (1);
  auto * second = isWindow () ? new QHBoxLayout : top;
  second_ = second;
  second->addWidget (in_use_);
  second->addStretch (1);
  auto * layout = new QVBoxLayout {this};
  if (!isWindow ())
    {
      layout->setContentsMargins (4, 4, 4, 4);
      layout->setSpacing (2);
    }
  layout->addLayout (top);
  if (second != top) layout->addLayout (second);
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
    QSignalBlocker b1 {source_box_};
    source_box_->setCurrentIndex (source_box_->findData (int (source_)));
  }
  connect (source_box_, QOverload<int>::of (&QComboBox::currentIndexChanged), this, [this] (int) {
      set_source (Source (source_box_->currentData ().toInt ()));
    });
  connect (&livecq_, &LiveCQSpots::spots, this, [this] (QList<HeardByReport> const& list) {
      int kept = 0;
      for (auto const& r : list)
        {
          if (!on_band_in_use (r) || model_.ignored_since_clear (r)) continue;    // not counted: not listed
          model_.add_report (r);
          ++kept;
        }
      auto const since = model_.cleared () ? tr (" (spots up to Clear not counted)") : QString {};
      livecq_text_ = 1 == kept ? tr ("LiveCQ: 1 spot of this band in the reply of %1 UTC%2").arg (utc_now_hhmm (), since)
                               : tr ("LiveCQ: %1 spots of this band in the reply of %2 UTC%3")
                                 .arg (kept).arg (utc_now_hhmm (), since);
      livecq_count_text_ = livecq_text_;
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
          if (timer_.isActive ()) tick ();
        }
    });
  reconnect_timer_.setSingleShot (true);
  connect (&reconnect_timer_, &QTimer::timeout, this, &HeardByWindow::reconnect_if_still_silent);
  connect (&mqtt_, &HeardByMqtt::spot, this, [this] (QJsonObject const& s, bool) {on_spot (s); });
  connect (&mqtt_, &HeardByMqtt::status_changed, this, [this] {
      if (mqtt_.subscribed ()) own_ref_ms_ = clock_.elapsed ();      // a new silence starts now
      else reconnect_timer_.stop ();             // the connection the verdict was about is gone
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
  reconnect_timer_.stop ();
}

// The feed was silent when the reconnection was decided; if it delivers again meanwhile, or
// the connection is gone, nothing is done.
void HeardByWindow::reconnect_if_still_silent ()
{
  if (Feed::Silent != feed_ || !mqtt_.subscribed ()) return;
  if (mqtt_.checking ())                      // its answer may be that the feed delivers: wait for it
    {
      reconnect_timer_.start (qMax (1000, timing_.reconnect_delay_min_ms));
      return;
    }
  last_reconnect_ms_ = clock_.elapsed ();
  reconnected_ = true;
  mqtt_.reconnect (timing_.reconnect_every_ms);
}

// One line of text a row.  The style sheet's font is in the table's metrics only once the
// table is polished, so this is also done when the window is shown.
void HeardByWindow::fit_row_height ()
{
  table_->ensurePolished ();
  table_->verticalHeader ()->setMinimumSectionSize (1);          // else the size below is raised to the header's own minimum
  table_->verticalHeader ()->setDefaultSectionSize (table_->fontMetrics ().height () + 2);
}

void HeardByWindow::set_source (Source s)
{
  source_ = s;
  QSignalBlocker block {source_box_};
  source_box_->setCurrentIndex (source_box_->findData (int (s)));
  livecq_text_.clear ();
  apply_choices ();
  if (timer_.isActive ()) tick ();
}

void HeardByWindow::apply_choices ()
{
  model_.set_my_call (last_.call);
  model_.set_only_sender (last_.call);
  // the list is always the band in use; with none (the rig is outside every band) nothing
  // matches, whereas an empty filter would list every band
  model_.set_filter ({}, last_.band.isEmpty () ? QString {"?"} : last_.band);
  model_.set_sources (uses_psk (), uses_livecq ());
  // who heard us is what the list is about: the call and grid are always ours
  table_->setColumnHidden (HeardByModel::Sender, true);
  table_->setColumnHidden (HeardByModel::SenderGrid, true);
  // LiveCQ's own values are for LiveCQView
  for (auto c : {HeardByModel::SkedFreq, HeardByModel::RxFreq, HeardByModel::Dt})
    table_->setColumnHidden (c, true);
}

void HeardByWindow::ask_livecq (Context const& c)
{
  LiveCQSpots::Query q;
  // the band in use only; the server has the bands from 50 MHz up, so nothing is asked below
  // (or when the rig is outside every band: nothing would be kept)
  q.band_sum = c.dial_hz < 50000000 || c.band.isEmpty () ? 0u : LiveCQSpots::band_sum_for (c.dial_hz);
  if (!q.band_sum)
    {
      livecq_.abort ();
      livecq_key_.clear ();                       // asked again when a band with spots comes back
      livecq_text_ = c.dial_hz < 50000000 ? tr ("LiveCQ has spots on 50 MHz and up only")
                                          : c.band.isEmpty () ? tr ("No band in use")
                                                              : tr ("LiveCQ does not serve this band");
      return;
    }
  q.callsign = c.call;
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

// Only the band in use is kept; with none (the rig is outside every band) nothing is.
bool HeardByWindow::on_band_in_use (HeardByReport const& r) const
{
  return !last_.band.isEmpty () && band_of_ (r.frequency) == last_.band;
}

void HeardByWindow::on_spot (QJsonObject const& spot)
{
  auto const report = HeardByMqtt::report (spot);
  if (on_band_in_use (report)) model_.add_report (report);
  own_ref_ms_ = clock_.elapsed ();
  feed_ = Feed::Alive;
  reconnected_ = false;
  feed_checked_ = utc_now_hhmm ();
  mqtt_.cancel_check ();                        // a spot of our own answers it
  reconnect_timer_.stop ();                     // the feed delivers: no reconnection
}

void HeardByWindow::feed_checked (bool delivering)
{
  feed_checked_ = utc_now_hhmm ();
  feed_ = delivering ? Feed::Alive : Feed::Silent;
  if (delivering)
    {
      reconnected_ = false;
      reconnect_timer_.stop ();
    }
  else if (timing_.reconnect_on_silent
           && (last_reconnect_ms_ < 0 || clock_.elapsed () - last_reconnect_ms_ >= timing_.reconnect_every_ms))
    {
      if (!reconnect_timer_.isActive ())       // perhaps the other server delivers
        {
          auto const lo = timing_.reconnect_delay_min_ms;
          auto const span = qMax (0, timing_.reconnect_delay_max_ms - lo);
          reconnect_timer_.start (lo + int (QRandomGenerator::global ()->bounded (quint32 (span) + 1)));
        }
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
  if (isWindow ())
    {
      // The empty table's width cap would otherwise limit geometry restoration.
      setMaximumWidth (QWIDGETSIZE_MAX);
      if (!WindowGeometryGuard::restore (*this, settings_->value ("geometry").toByteArray ()))
        WindowGeometryGuard::restorePosition (*this, settings_->value ("window/pos"));
      if (settings_->contains ("geometry")) user_width_ = qMax (width (), settings_->value ("userWidth").toInt ());
    }
  tls_ = settings_->value ("tls", true).toBool ();
  auto const source = settings_->value ("source", int (Source::Both)).toInt ();
  source_ = source >= 0 && source <= int (Source::PskReporter) ? Source (source) : Source::Both;
}

void HeardByWindow::write_settings ()
{
  SettingsGroup g {settings_, "HeardBy"};
  if (isWindow ())
    {
      settings_->setValue ("window/pos", pos ());
      settings_->setValue ("geometry", saveGeometry ());
      settings_->setValue ("userWidth", qMax (user_width_, width ()));
    }
  settings_->setValue ("tls", tls_);
  settings_->setValue ("source", int (source_));
}

void HeardByWindow::setWorkspaceActive (bool active)
{
  workspace_managed_ = true;
  set_monitoring (active);
}

void HeardByWindow::set_monitoring (bool active)
{
  if (timer_.isActive () == active) return;
  if (active)
    {
      own_ref_ms_ = clock_.elapsed ();
      timer_.start ();
      tick ();
    }
  else
    {
      timer_.stop ();
      stop_feed ();
      livecq_.abort ();
      livecq_asked_ms_ = -1;
    }
}

void HeardByWindow::showEvent (QShowEvent * e)
{
  QWidget::showEvent (e);
  if (e->spontaneous ()) return;               // restored from minimized: nothing was let go
  fit_row_height ();
  if (!user_width_) user_width_ = width ();
  if (!workspace_managed_) set_monitoring (true);
  Q_EMIT visibility_changed (true);
}

void HeardByWindow::hideEvent (QHideEvent * e)
{
  if (e->spontaneous ())
    {
      QWidget::hideEvent (e);                  // minimized, or on another desktop: still listening
      return;
    }
  if (!workspace_managed_) set_monitoring (false);
  QWidget::hideEvent (e);
  Q_EMIT visibility_changed (false);
}

void HeardByWindow::closeEvent (QCloseEvent * e)
{
  set_monitoring (false);
  write_settings ();
  e->accept ();
}

void HeardByWindow::tick ()
{
  auto const c = context_ ();
  auto const grid_changed = c.grid != last_.grid;
  auto const call_changed = c.call != last_.call;
  // a moment outside every band does not clear the list; another band does
  auto const band_changed = !c.band.isEmpty () && c.band != held_band_;
  last_ = c;
  if (band_changed || call_changed) held_band_ = c.band;
  if (band_changed && !call_changed)
    {
      livecq_.abort ();                           // a reply for the band left must not arrive
      livecq_key_.clear ();                       // the new band is asked after the minimum gap
      livecq_text_.clear ();
      model_.clear ();                            // the list starts again: only the band in use is held
    }
  if (call_changed)
    {
      livecq_.abort ();                           // a reply for the old call must not arrive
      livecq_key_.clear ();
      livecq_asked_ms_ = -1;
      livecq_text_.clear ();
      model_.clear ();
      stop_feed ();
      own_ref_ms_ = clock_.elapsed ();
      last_check_ms_ = -1;
      last_reconnect_ms_ = -1;
      reconnected_ = false;
    }
  if (grid_changed) model_.recompute_distances ();
  apply_choices ();
  in_use_->setText (tr ("%1 on %2")
                    .arg (c.mode.isEmpty () ? tr ("no mode") : c.mode,
                          c.band.isEmpty () ? tr ("no band") : c.band));
  model_.tick ();                               // rebuilds only when spots came, changed or expired
  fit_width ();
  if (timer_.isActive () && !c.call.trimmed ().isEmpty ())
    {
      if (!valid_call (c.call))
        {
          livecq_.abort ();                      // nothing is sent for a call that is not one
          livecq_key_.clear ();
          livecq_text_ = tr ("My Call is not a valid callsign");
          if (mqtt_.running ()) stop_feed ();
          last_check_ms_ = -1;
          update_status ();
          return;
        }
      if (uses_livecq ())
        {
          ask_livecq (c);
        }
      else
        {
          livecq_.abort ();
          livecq_key_.clear ();                   // asked again, after the minimum gap, when LiveCQ is chosen
        }
      if (!uses_psk ())
        {
          if (mqtt_.running ()) stop_feed ();
          last_check_ms_ = -1;
          update_status ();
          return;
        }
      auto const topic = HeardByMqtt::topic_for_sender (c.call);
      if (mqtt_.running () && topic != feed_topic_)
        {
          stop_feed ();                  // another call
          last_check_ms_ = -1;
        }
      if (!mqtt_.running ())
        {
          own_ref_ms_ = clock_.elapsed ();
          feed_topic_ = topic;
          mqtt_.start (topic, c.call);
        }
      // our own subscription has been quiet for a while: is it the feed or us?
      auto const t = clock_.elapsed ();
      if (mqtt_.subscribed () && !mqtt_.checking ()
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
  if (!isWindow () || !layout ()) return;
  auto const margins = layout ()->contentsMargins ();
  auto const table = table_->horizontalHeader ()->length () + 2 * table_->frameWidth ()
    + style ()->pixelMetric (QStyle::PM_ScrollBarExtent);        // room for the vertical bar
  // (but not narrower than the controls above it)
  if (top_) top_->invalidate ();
  if (second_) second_->invalidate ();
  auto const cap = qMax (table, qMax (top_ ? top_->sizeHint ().width () : 0, second_ ? second_->sizeHint ().width () : 0)) + margins.left () + margins.right ();
  // The cap follows the columns (rows arrive after the window is made), so the window goes
  // back to the width it had when the cap allows it again.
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
  if (isWindow () && !fitting_ && isVisible () && e->size ().width () != e->oldSize ().width ()) user_width_ = width ();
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
      auto const spots = 1 == model_.rowCount () ? tr ("1 spot") : tr ("%1 spots").arg (model_.rowCount ());
      text = last_.band.isEmpty () ? tr ("No band in use.") : tr ("%1 of %2 on %3.").arg (spots, last_.call, last_.band);
      if (uses_psk () && !valid_call (last_.call))
        {
          text += tr (" PSK Reporter is not asked: My Call is not a valid callsign.");
        }
      else if (uses_psk ())
        {
          text += tr (" Live feed: %1").arg (mqtt_.status () + (mqtt_.encrypted () ? tr (" (encrypted)") : QString {}));
          if (!mqtt_.subscribed () && mqtt_.stats ().failures)
            text += 1 == mqtt_.stats ().failures ? tr (" (1 failed connection)")
                                                 : tr (" (%1 failed connections)").arg (mqtt_.stats ().failures);
        }
    }
  status_->setText (text);
  livecq_status_->setText (uses_livecq () ? livecq_text_ : QString {});
  livecq_status_->setVisible (uses_livecq () && !livecq_text_.isEmpty ());

  // is the feed delivering?
  QString banner;
  bool silent_banner {false};
  auto const t = clock_.elapsed ();
  if (!last_.call.trimmed ().isEmpty () && mqtt_.subscribed ())
    {
      if (Feed::Silent == feed_)
        {
          banner = tr ("PSK Reporter's live feed is silent (checked %1 UTC), so its reports of you cannot "
                       "be shown until it recovers.").arg (feed_checked_);
          if (reconnected_) banner += tr (" Reconnected to try another server.");
          silent_banner = true;
        }
      else if (mqtt_.checking ())
        {
          banner = tr ("Nothing from PSK Reporter for %1 for a while - checking whether its feed delivers at all...")
            .arg (last_.call);
        }
      else if (Feed::Alive == feed_ && t - own_ref_ms_ >= timing_.silent_after_ms)
        {
          banner = tr ("PSK Reporter's feed is delivering (checked %1 UTC), but no spots of %2 have come lately.")
            .arg (feed_checked_, last_.call);
        }
    }
  banner_->setText (banner);
  auto const desired_state = silent_banner ? QVariant {QStringLiteral ("invalidInput")} : QVariant {};
  if (banner_->property ("wsjtxState") != desired_state)
    {
      banner_->setProperty ("wsjtxState", desired_state);
      banner_->style ()->unpolish (banner_);
      banner_->style ()->polish (banner_);
    }
  banner_->setStyleSheet (silent_banner ? QStringLiteral ("font-weight: bold") : QString {});
  banner_->setVisible (!banner.isEmpty ());
}
