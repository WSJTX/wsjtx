#include "LiveCQViewWindow.hpp"
#include "PanelControlRow.hpp"
#include "WindowGeometryGuard.hpp"

#include <functional>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDateTime>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScreen>
#include <QSettings>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QVBoxLayout>

#include "SettingsGroup.hpp"
#include "WantedDaysControl.hpp"
#include "qt_helpers.hpp"

namespace
{
  QString utc_now_hhmm ()
  {
    return QDateTime::currentDateTimeUtc ().toString ("HH:mm");
  }

  // Rows of our own call are drawn in italics and with the text colour halfway to the background
  // colour: less prominent than the others, whatever the colours of the style in use are.
  class OwnCallDelegate final : public QStyledItemDelegate
  {
  public:
    OwnCallDelegate (std::function<bool (int)> own, QObject * parent)
      : QStyledItemDelegate {parent}
      , own_ {std::move (own)}
    {
    }

  protected:
    void initStyleOption (QStyleOptionViewItem * option, QModelIndex const& index) const override
    {
      QStyledItemDelegate::initStyleOption (option, index);
      if (!own_ (index.row ())) return;
      option->font.setItalic (true);
      auto const text = option->palette.color (QPalette::Text);
      auto const base = option->palette.color (QPalette::Base);
      option->palette.setColor (QPalette::Text, QColor {(text.red () + base.red ()) / 2,
                                                        (text.green () + base.green ()) / 2,
                                                        (text.blue () + base.blue ()) / 2});
    }

  private:
    std::function<bool (int)> own_;
  };
}

// A call goes to LiveCQ only if it is one (as Heard by does for its feed).
static bool valid_call (QString const& call)
{
  static QRegularExpression const callsign {"^[A-Z0-9]+(/[A-Z0-9]+)*$"};
  return callsign.match (call.trimmed ().toUpper ()).hasMatch ();
}

LiveCQViewWindow::LiveCQViewWindow (QSettings * settings, QFont const& font,
                                    ContextProvider context, HeardByModel::BandOf band_of,
                                    QWidget * parent)
  : QWidget {parent}
  , settings_ {settings}
  , context_ {std::move (context)}
  , band_of_ {band_of}
  , table_ {new QTableView}
  , status_ {new QLabel}
  , credit_ {new QLabel}
  , in_use_ {new QLabel}
  , my_call_box_ {new QCheckBox {tr ("Only my call")}}
  , wanted_box_ {new QCheckBox {tr ("Only wanted")}}
  , days_box_ {new WantedDaysControl}
  , hide_mine_box_ {new QCheckBox {tr ("Hide my call")}}
  , latest_box_ {new QCheckBox {tr ("Most Recent")}}
  , livecq_status_ {new QLabel}
  , clear_button_ {new QPushButton {tr ("Clear")}}
{
  clock_.start ();
  setWindowTitle (QApplication::applicationName () + " - " + tr ("LiveCQView"));
  credit_->setText (tr ("Spots from <a href=\"https://w3sz.com/livecq.html\">LiveCQ</a>."));
  credit_->setOpenExternalLinks (true);
  credit_->setTextInteractionFlags (Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
  credit_->setFocusPolicy (Qt::StrongFocus);
  credit_->setWordWrap (true);               // so it can shrink with the window
  model_.set_band_of (std::move (band_of));
  model_.set_sources (false, true);
  model_.set_keep_seconds (3600);                // LiveCQ is asked for the last hour: nothing older is held
  table_->setModel (&model_);
  table_->setAccessibleName (tr ("LiveCQ spots"));
  table_->setTabKeyNavigation (false);
  table_->installEventFilter (this);
  table_->setSelectionMode (QAbstractItemView::SingleSelection);
  table_->setItemDelegate (new OwnCallDelegate {[this] (int row) {
      return !only_my_call_ && row >= 0 && row < model_.rowCount ()
        && 0 == model_.visible (row).sender.compare (last_.call.trimmed (), Qt::CaseInsensitive);
    }, table_});
  table_->setToolTip (tr ("<html><head/><body>"
                          "<p>With <i>Only my call</i> unchecked, click a row to load that station. "
                          "Or select a spot with the arrow keys or Space, then press Enter.</p>"
                          "<p>Its call, grid, sked frequency, mode and period are transferred to the main window. "
                          "Tx is not enabled.</p></body></html>"));
  table_->setEditTriggers (QAbstractItemView::NoEditTriggers);
  table_->setShowGrid (false);
  table_->verticalHeader ()->hide ();
  table_->verticalHeader ()->setSectionResizeMode (QHeaderView::Fixed);   // one line a row, see change_font
  table_->horizontalHeader ()->setStretchLastSection (false);
  table_->horizontalHeader ()->setSectionResizeMode (QHeaderView::ResizeToContents);
  table_->setColumnHidden (HeardByModel::Origin, true);                   // always LiveCQ
  // LiveCQ's own values are shown, not the distance, band, frequency and bearing the other lists work out
  for (auto c : {HeardByModel::Distance, HeardByModel::Band, HeardByModel::Mhz, HeardByModel::Bearing})
    table_->setColumnHidden (c, true);
  model_.set_header_label (HeardByModel::Receiver, tr ("Spotter"));
  model_.set_header_label (HeardByModel::Locator, tr ("Rx Grid"));
  {
    static HeardByModel::Column const order[] = {
      HeardByModel::When, HeardByModel::Ago, HeardByModel::SkedFreq, HeardByModel::RxFreq,
      HeardByModel::Sender, HeardByModel::SenderGrid, HeardByModel::Mode, HeardByModel::Snr, HeardByModel::Dt,
      HeardByModel::Receiver, HeardByModel::Locator};
    auto * header = table_->horizontalHeader ();
    int position = 0;
    for (auto c : order) header->moveSection (header->visualIndex (c), position++);
  }
  connect (table_->horizontalHeader (), &QHeaderView::sectionResized, this, [this] {fit_width (); });
  // The window may be narrowed until only the first columns show (the
  // table then scrolls), so no label sets a minimum width.
  // (a minimum width of 0 would mean "not set"; Ignored really drops the hint)
  status_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  in_use_->setMinimumWidth (1);               // may be squeezed, like the boxes beside it
  in_use_->setAlignment (Qt::AlignLeft | Qt::AlignVCenter);
  status_->setWordWrap (true);
  credit_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  livecq_status_->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
  my_call_box_->setObjectName ("mycall");
  wanted_box_->setObjectName ("wanted");
  hide_mine_box_->setObjectName ("hidemine");
  latest_box_->setObjectName ("latest");
  for (auto * box : {my_call_box_, wanted_box_, hide_mine_box_, latest_box_})
    box->setFocusPolicy (Qt::StrongFocus);
  my_call_box_->setToolTip (tr ("<html><head/><body><p>Check to show only the spots of your own call.</p>"
                                "<p>Unchecked, the spots of all stations on the band of the main window are shown.</p>"
                                "</body></html>"));
  wanted_box_->setToolTip (tr ("<html><head/><body><p>Check to hide calls already worked on this band, according to "
                               "your log and history files.</p>"
                               "<p>If <i>On days</i> is checked, only the QSOs made on those days count.</p>"
                               "</body></html>"));
  hide_mine_box_->setToolTip (tr ("<html><head/><body><p>Check to hide the spots of your own call.</p>"
                                  "</body></html>"));
  latest_box_->setToolTip (tr ("<html><head/><body><p>Check to show only the most recent spot of each transmitting "
                               "station, whoever heard it.</p>"
                               "<p>Unchecked, every spot the other choices allow is shown.</p></body></html>"));
  // these keep their natural width but may be squeezed (a minimum of 0 would mean "not set")
  for (QWidget * w : {static_cast<QWidget *> (my_call_box_), static_cast<QWidget *> (wanted_box_),
                      static_cast<QWidget *> (hide_mine_box_), static_cast<QWidget *> (latest_box_)})
    w->setMinimumWidth (1);
  livecq_status_->setWordWrap (true);
  auto * second = new PanelControlRow;
  second_ = second;
  second->addWidget (in_use_);
  second->addControl (my_call_box_);
  second->addControl (wanted_box_);
  if (isWindow ()) second->addStretch (1);
  auto * third = isWindow () ? new PanelControlRow : second;
  third_ = third;
  third->addWidget (days_box_);
  third->addControl (hide_mine_box_);
  third->addControl (latest_box_);
  third->addStretch (1);
  clear_button_->setObjectName ("clear");
  clear_button_->setFocusPolicy (Qt::StrongFocus);
  clear_button_->setMinimumWidth (1);             // may be squeezed, like the other controls
  clear_button_->setToolTip (tr ("<html><head/><body><p>Empty the list.</p>"
                                 "<p>Spots dated no later than the newest one held (of any station) are ignored from "
                                 "here on, so that the same spots do not come back. This lasts until the band changes, "
                                 "the call changes with <i>Only my call</i> checked, or WSJT-X restarts.</p>"
                                 "<p>Reports that arrive late for spots dated up to that time are lost too.</p>"
                                 "</body></html>"));
  connect (clear_button_, &QPushButton::clicked, this, [this] {
      model_.tick ();                             // brings the clock up to date: a spot dated ahead is judged by it
      model_.clear_through_newest (true);         // every station's held spots, whichever are listed
      if (livecq_text_ == livecq_count_text_) livecq_text_.clear ();      // the count of a list that is gone
      update_status ();
    });
  auto * bottom = new QHBoxLayout;
  bottom->addWidget (clear_button_);
  bottom->addWidget (status_, 1);
  auto * layout = new QVBoxLayout {this};
  if (!isWindow ())
    {
      layout->setContentsMargins (4, 4, 4, 4);
      layout->setSpacing (2);
    }
  layout->addLayout (second);
  if (third != second) layout->addLayout (third);
  layout->addWidget (table_);
  layout->addLayout (bottom);
  layout->addWidget (livecq_status_);
  layout->addWidget (credit_);

  change_font (font);
  read_settings ();
  {
    QSignalBlocker b1 {my_call_box_}, b2 {wanted_box_}, b3 {latest_box_}, b4 {hide_mine_box_};
    hide_mine_box_->setChecked (hide_my_call_);
    my_call_box_->setChecked (only_my_call_);
    wanted_box_->setChecked (only_wanted_);
    latest_box_->setChecked (latest_only_);
  }
  connect (my_call_box_, &QCheckBox::toggled, this, &LiveCQViewWindow::set_only_my_call);
  connect (wanted_box_, &QCheckBox::toggled, this, &LiveCQViewWindow::set_only_wanted);
  connect (hide_mine_box_, &QCheckBox::toggled, this, &LiveCQViewWindow::set_hide_my_call);
  connect (latest_box_, &QCheckBox::toggled, this, &LiveCQViewWindow::set_latest_only);
  connect (table_, &QTableView::clicked, this, &LiveCQViewWindow::select_station);
  connect (table_->selectionModel (), &QItemSelectionModel::selectionChanged, this,
           [this] (QItemSelection const& selected) {
             if (selected.isEmpty ()) selected_spot_.reset ();
             else
               {
                 auto const index = selected.first ().topLeft ();
                 selected_spot_ = SelectedSpot {model_.visible (index.row ()), index.column ()};
               }
           });
  connect (&model_, &QAbstractItemModel::dataChanged, this, &LiveCQViewWindow::restore_selection);
  connect (&model_, &QAbstractItemModel::modelReset, this, &LiveCQViewWindow::restore_selection);
  connect (days_box_, &WantedDaysControl::changed, this, [this] {
      if (wanted_applied_) model_.refresh ();        // the calls wanted are those not worked on the days
      update_status ();
      Q_EMIT wanted_days_changed (days_box_->on (), days_box_->choice ().days);
    });
  connect (&livecq_, &LiveCQSpots::spots, this, [this] (QList<HeardByReport> const& list) {
      int kept = 0;
      for (auto const& r : list)
        {
          // only the band in use is kept (a reply may hold spots of other bands; a change of band
          // clears the list and drops the request still waiting)
          if (last_.band.isEmpty () || band_of_ (r.frequency) != last_.band || model_.ignored_since_clear (r)) continue;
          model_.add_report (r);
          ++kept;
        }
      auto const since = model_.cleared () ? tr (" (spots up to Clear not counted)") : QString {};
      livecq_text_ = 1 == kept ? tr ("LiveCQ: 1 spot of this band in the reply of %1 UTC%2").arg (utc_now_hhmm (), since)
                               : tr ("LiveCQ: %1 spots of this band in the reply of %2 UTC%3")
                                 .arg (kept).arg (utc_now_hhmm (), since);
      livecq_count_text_ = livecq_text_;
      model_.tick ();                             // rebuilds, as spots were added
      update_status ();
    });
  connect (&livecq_, &LiveCQSpots::failed, this, [this] (QString const& why) {
      livecq_text_ = why;
      update_status ();
    });
  apply_choices ();
  timer_.setInterval (1000);
  connect (&timer_, &QTimer::timeout, this, &LiveCQViewWindow::tick);
  update_status ();
}

// Children and members outlive each other in the wrong order (the table is destroyed after
// model_, and a reply must not reach a half-destroyed window), so let go first.
LiveCQViewWindow::~LiveCQViewWindow ()
{
  timer_.stop ();
  disconnect (&livecq_, nullptr, this, nullptr);
  table_->horizontalHeader ()->disconnect (this);
  table_->setModel (nullptr);
}

// One line of text a row.  The style sheet's font is in the table's metrics only once the
// table is polished, so this is also done when the window is shown.
void LiveCQViewWindow::fit_row_height ()
{
  table_->ensurePolished ();
  table_->verticalHeader ()->setMinimumSectionSize (1);          // else the size below is raised to the header's own minimum
  table_->verticalHeader ()->setDefaultSectionSize (table_->fontMetrics ().height () + 2);
}

// (the predicate is installed here, not only by apply_choices (), which pushes it only when the choice changes)
void LiveCQViewWindow::set_wanted (HeardByModel::Wanted wanted)
{
  wanted_ = std::move (wanted);
  wanted_applied_ = !only_my_call_ && only_wanted_;
  model_.set_only_wanted (wanted_applied_ ? wanted_ : HeardByModel::Wanted {});
  apply_choices ();
}

std::optional<LiveCQViewWindow::StationPlan> LiveCQViewWindow::plan (Selection const& selection, int current_period,
                                                                      QString const& my_call)
{
  static QRegularExpression const q65 {R"(^Q65(?:-(30|60))?([A-F])$)"};
  static QRegularExpression const jt65 {R"(^JT65([A-C])?$)"};
  if (selection.call.trimmed ().isEmpty ()
      || 0 == selection.call.trimmed ().compare (my_call.trimmed (), Qt::CaseInsensitive)) return std::nullopt;
  auto const mode = selection.mode.trimmed ().toUpper ();
  StationPlan result;
  if (auto const m = q65.match (mode); m.hasMatch ())
    {
      result.mode = "Q65";
      result.period = m.captured (1).isEmpty () ? (30 == current_period ? 30 : 60) : m.captured (1).toInt ();
      result.submode = m.captured (2).at (0).unicode () - 'A';
      // the highest submode the main window allows for the period (on_sbTR_valueChanged): A-D at 30 s, A-E at 60 s
      if (result.submode > (30 == result.period ? 3 : 4)) return std::nullopt;
    }
  else if (auto const m = jt65.match (mode); m.hasMatch ())
    {
      result.mode = "JT65";
      result.period = 60;
      result.submode = m.captured (1).isEmpty () ? 0 : m.captured (1).at (0).unicode () - 'A';
      result.needs_vhf_features = 0 != result.submode;
    }
  else
    {
      return std::nullopt;
    }
  // the station transmits in the even period when the period its spot falls in is an even one, whatever
  // second of it the spot is dated; we take the other
  if (selection.when <= 0) return std::nullopt;
  result.tx_first = 0 != (selection.when / result.period) % 2;
  bool ok = false;
  auto const mhz = selection.sked.trimmed ().toDouble (&ok);
  if (!ok || !LiveCQSpots::usable_sked_mhz (mhz)) return std::nullopt;     // no frequency to go to
  result.sked_hz = static_cast<quint64> (qRound64 (mhz * 1e6));
  return result;
}

QSet<QDate> LiveCQViewWindow::wanted_days () const
{
  return days_box_->days ();
}

void LiveCQViewWindow::set_wanted_days (bool on, QSet<QDate> const& days)
{
  if (days_box_->on () == on && days_box_->choice ().days == days) return;
  days_box_->set ({on, days});
  if (wanted_applied_) model_.refresh ();
  update_status ();
}

void LiveCQViewWindow::set_only_my_call (bool on)
{
  only_my_call_ = on;
  QSignalBlocker block {my_call_box_};
  my_call_box_->setChecked (on);
  // the spots held stay: the list is the same ones filtered by sender, and the new question's
  // reply is added to them
  livecq_key_.clear ();                         // asked again, after the minimum gap
  livecq_text_.clear ();
  apply_choices ();
  if (timer_.isActive ()) tick ();
}

void LiveCQViewWindow::set_only_wanted (bool on)
{
  only_wanted_ = on;
  QSignalBlocker block {wanted_box_};
  wanted_box_->setChecked (on);
  apply_choices ();
  update_status ();
}

void LiveCQViewWindow::set_hide_my_call (bool on)
{
  hide_my_call_ = on;
  QSignalBlocker block {hide_mine_box_};
  hide_mine_box_->setChecked (on);
  apply_choices ();
  update_status ();
}

void LiveCQViewWindow::set_latest_only (bool on)
{
  latest_only_ = on;
  QSignalBlocker block {latest_box_};
  latest_box_->setChecked (on);
  apply_choices ();
  update_status ();
}

void LiveCQViewWindow::apply_choices ()
{
  model_.set_latest_per_call (latest_only_);
  // with no call to ask for nothing matches, whereas an empty filter would list every sender
  model_.set_only_sender (!only_my_call_ ? QString {} : last_.call.trimmed ().isEmpty () ? QString {"?"} : last_.call);
  // the band in use; with none (the rig is outside every band) nothing matches, whereas an
  // empty filter would list every band
  model_.set_filter ({}, last_.band.isEmpty () ? QString {"?"} : last_.band);
  model_.set_hidden_sender (hide_my_call_ && !only_my_call_ ? last_.call : QString {});
  auto const applies = only_wanted_ && !only_my_call_;
  if (applies != wanted_applied_)
    {
      wanted_applied_ = applies;
      model_.set_only_wanted (applies ? wanted_ : HeardByModel::Wanted {});
    }
  wanted_box_->setVisible (!only_my_call_);
  days_box_->setVisible (!only_my_call_);
  hide_mine_box_->setVisible (!only_my_call_);
  // who heard us is what the list is about when it is our call: the call and grid are ours
  table_->setColumnHidden (HeardByModel::Sender, only_my_call_);
  table_->setColumnHidden (HeardByModel::SenderGrid, only_my_call_);
}

void LiveCQViewWindow::setWorkspaceActive (bool active)
{
  workspace_managed_ = true;
  set_monitoring (active);
}

void LiveCQViewWindow::set_monitoring (bool active)
{
  if (timer_.isActive () == active) return;
  if (active)
    {
      timer_.start ();
      tick ();
    }
  else
    {
      timer_.stop ();
      livecq_.abort ();
      livecq_key_.clear ();
      livecq_asked_ms_ = -1;
    }
}

void LiveCQViewWindow::ask_livecq (Context const& c)
{
  LiveCQSpots::Query q;
  // the band in use only (and none when the rig is outside every band: nothing would be kept)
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

void LiveCQViewWindow::change_font (QFont const& font)
{
  table_->setStyleSheet (font_as_stylesheet (font));
  fit_row_height ();
  updateGeometry ();
}

void LiveCQViewWindow::read_settings ()
{
  SettingsGroup g {settings_, "LiveCQView"};
  if (isWindow ())
    {
      // The empty table's width cap would otherwise limit geometry restoration.
      setMaximumWidth (QWIDGETSIZE_MAX);
      if (!WindowGeometryGuard::restore (*this, settings_->value ("geometry").toByteArray ()))
        WindowGeometryGuard::restorePosition (*this, settings_->value ("window/pos"));
      if (settings_->contains ("geometry")) user_width_ = qMax (width (), settings_->value ("userWidth").toInt ());
    }
  only_my_call_ = settings_->value ("onlyMyCall", true).toBool ();
  only_wanted_ = settings_->value ("onlyWanted", false).toBool ();
  hide_my_call_ = settings_->value ("hideMyCall", false).toBool ();
  latest_only_ = settings_->value ("latestOnly", false).toBool ();
}

void LiveCQViewWindow::write_settings ()
{
  SettingsGroup g {settings_, "LiveCQView"};
  if (isWindow ())
    {
      settings_->setValue ("window/pos", pos ());
      settings_->setValue ("geometry", saveGeometry ());
      settings_->setValue ("userWidth", qMax (user_width_, width ()));
    }
  settings_->setValue ("onlyMyCall", only_my_call_);
  settings_->setValue ("onlyWanted", only_wanted_);
  settings_->setValue ("hideMyCall", hide_my_call_);
  settings_->setValue ("latestOnly", latest_only_);
}

void LiveCQViewWindow::restore_selection ()
{
  // A full list can replace the report at a still-valid model index.
  if (!selected_spot_) return;
  auto const& spot = selected_spot_->report;
  for (int i = 0; i < model_.rowCount (); ++i)
    {
      auto const& row = model_.visible (i);
      if (row.when != spot.when || row.sender != spot.sender || row.receiver != spot.receiver
          || row.band != spot.band || row.mode != spot.mode || row.sked != spot.sked) continue;
      auto const index = model_.index (i, selected_spot_->column);
      if (!table_->selectionModel ()->isSelected (index)) table_->setCurrentIndex (index);
      return;
    }
  selected_spot_.reset ();
  table_->clearSelection ();
}

void LiveCQViewWindow::select_station (QModelIndex const& index)
{
  if (only_my_call_ || !index.isValid () || index.row () >= model_.rowCount ()) return;
  auto const& row = model_.visible (index.row ());
  Q_EMIT station_clicked ({row.sender, row.sender_grid, row.mode, row.sked, row.when});
}

bool LiveCQViewWindow::eventFilter (QObject * watched, QEvent * event)
{
  if (watched == table_ && event->type () == QEvent::KeyPress)
    {
      auto const * key = static_cast<QKeyEvent *> (event);
      if ((key->key () == Qt::Key_Return || key->key () == Qt::Key_Enter)
          && !(key->modifiers () & ~Qt::KeypadModifier))
        {
          auto const index = table_->currentIndex ();
          if (!key->isAutoRepeat () && table_->selectionModel ()->isSelected (index))
            select_station (index);
          return true;
        }
    }
  return QWidget::eventFilter (watched, event);
}

void LiveCQViewWindow::showEvent (QShowEvent * e)
{
  QWidget::showEvent (e);
  if (e->spontaneous ()) return;               // restored from minimized: nothing was let go
  fit_row_height ();
  if (!user_width_) user_width_ = width ();
  if (!workspace_managed_) set_monitoring (true);
  Q_EMIT visibility_changed (true);
}

void LiveCQViewWindow::hideEvent (QHideEvent * e)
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

void LiveCQViewWindow::closeEvent (QCloseEvent * e)
{
  set_monitoring (false);
  write_settings ();
  e->accept ();
}

void LiveCQViewWindow::tick ()
{
  auto const c = context_ ();
  auto const call_changed = c.call != last_.call;
  // a moment outside every band does not clear the list; another band does
  auto const band_changed = !c.band.isEmpty () && c.band != held_band_;
  last_ = c;
  if (call_changed && !only_my_call_) model_.refresh ();       // the rows of our call are drawn apart
  auto const own_call_changed = call_changed && only_my_call_;
  if (own_call_changed || band_changed) held_band_ = c.band;
  // The question of every station's spots does not name our call: when only the call changes
  // the spots held and the schedule stand (a spot that has left LiveCQ's newest 200 would not
  // come back).
  if (own_call_changed || band_changed)
    {
      livecq_.abort ();                           // a reply for the old call or band must not arrive
      livecq_key_.clear ();
      if (own_call_changed) livecq_asked_ms_ = -1;
      model_.clear ();                            // the list starts again
      livecq_text_.clear ();
    }
  apply_choices ();
  in_use_->setText (tr ("%1 on %2")
                    .arg (c.mode.isEmpty () ? tr ("no mode") : c.mode,
                          c.band.isEmpty () ? tr ("no band") : c.band));
  model_.tick ();                                 // rebuilds only when spots came, changed or expired
  // Only wanted depends on the log and history files, which tell the model nothing: asked
  // again now and then, and only while it applies.
  if (wanted_applied_ && clock_.elapsed () - wanted_checked_ms_ >= timing_.wanted_recheck_ms)
    {
      wanted_checked_ms_ = clock_.elapsed ();
      model_.refresh ();
    }
  fit_width ();
  if (timer_.isActive () && (!only_my_call_ || !c.call.trimmed ().isEmpty ()))
    {
      if (only_my_call_ && !valid_call (c.call))
        {
          livecq_.abort ();                       // nothing is sent for a call that is not one
          livecq_key_.clear ();
          livecq_text_ = tr ("My Call is not a valid callsign");
        }
      else
        {
          ask_livecq (c);
        }
    }
  update_status ();
}

// Wider than the columns need is only empty space: cap the window there.
void LiveCQViewWindow::fit_width ()
{
  if (!isWindow () || !layout ()) return;
  auto const margins = layout ()->contentsMargins ();
  auto const table = table_->horizontalHeader ()->length () + 2 * table_->frameWidth ()
    + style ()->pixelMetric (QStyle::PM_ScrollBarExtent);        // room for the vertical bar
  // (but not narrower than the controls above it)
  if (second_) second_->invalidate ();
  if (third_) third_->invalidate ();
  auto const controls = qMax (second_ ? second_->sizeHint ().width () : 0, third_ ? third_->sizeHint ().width () : 0);
  auto const cap = qMax (table, controls) + margins.left () + margins.right ();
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

void LiveCQViewWindow::resizeEvent (QResizeEvent * e)
{
  QWidget::resizeEvent (e);
  if (isWindow () && !fitting_ && isVisible () && e->size ().width () != e->oldSize ().width ()) user_width_ = width ();
}

QString LiveCQViewWindow::status_text () const
{
  return status_->text ();
}

QString LiveCQViewWindow::in_use_text () const
{
  return in_use_->text ();
}

void LiveCQViewWindow::update_status ()
{
  QString text;
  if (only_my_call_ && last_.call.trimmed ().isEmpty ())
    {
      text = tr ("Set your call in Settings");
    }
  else
    {
      auto const band = last_.band.isEmpty () ? tr ("no band") : last_.band;
      auto const spots = 1 == model_.rowCount () ? tr ("1 spot") : tr ("%1 spots").arg (model_.rowCount ());
      text = only_my_call_ ? tr ("%1 of %2 on %3.").arg (spots, last_.call, band)
                           : tr ("%1 on %2.").arg (spots, band);
    }
  status_->setText (text);
  livecq_status_->setText (livecq_text_);
  livecq_status_->setVisible (!livecq_text_.isEmpty ());
}
