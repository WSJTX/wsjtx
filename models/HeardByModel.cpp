#include "HeardByModel.hpp"

#include <algorithm>
#include <vector>
#include <QDateTime>
#include <QRegularExpression>
#include <QStringList>

HeardByModel::HeardByModel (QObject * parent)
  : QAbstractTableModel {parent}
{
}

void HeardByModel::set_band_of (BandOf f)
{
  band_of_ = std::move (f);
}

void HeardByModel::set_distance_to (DistanceTo f)
{
  distance_to_ = std::move (f);
  recompute_distances ();
}

void HeardByModel::set_bearing_to (BearingTo f)
{
  bearing_to_ = std::move (f);
  recompute_distances ();
}

void HeardByModel::set_my_call (QString const& call)
{
  auto const c = call.trimmed ().toUpper ();
  if (c == my_call_) return;
  my_call_ = c;
  recompute_distances ();
}

void HeardByModel::set_only_sender (QString const& call)
{
  auto const c = call.trimmed ().toUpper ();
  if (c == only_sender_) return;
  only_sender_ = c;
  refresh (now_ ? now_ : -1);
}

void HeardByModel::set_max_shown (int n)
{
  if (n == max_shown_) return;
  max_shown_ = n;
  refresh (now_ ? now_ : -1);
}

void HeardByModel::set_sources (bool psk, bool livecq)
{
  if (psk == want_psk_ && livecq == want_livecq_) return;
  want_psk_ = psk;
  want_livecq_ = livecq;
  refresh (now_ ? now_ : -1);
}

// LiveCQ posts "--" when a decode has no grid; only a Maidenhead locator counts as one
static bool valid_grid (QString const& grid)
{
  static QRegularExpression const locator {"^[A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2}([0-9]{2}([A-Xa-x]{2})?)?)?$"};
  return locator.match (grid.trimmed ()).hasMatch ();
}

QString HeardByModel::target_grid (Row const& r) const
{
  return r.sender.isEmpty () || r.sender == my_call_ ? r.locator : r.sender_grid;
}

void HeardByModel::summarize (Row & r) const
{
  Spot const * newest = nullptr;
  Spot const * with_grid = nullptr;
  for (auto const& s : qAsConst (r.spots))
    {
      if (!newest || s.when () > newest->when ()) newest = &s;
      if (!s.sender_grid.isEmpty () && (!with_grid || s.when () > with_grid->when ())) with_grid = &s;
    }
  if (!newest) return;
  r.when = newest->when ();
  r.mode = newest->mode;
  r.frequency = newest->frequency;
  r.snr = newest->snr;
  r.source = newest->livecq_when ? HeardByReport::Source::LiveCq : HeardByReport::Source::PskReporter;
  r.sender_grid = with_grid ? with_grid->sender_grid : QString {};
  auto const grid = target_grid (r);
  r.distance = distance_to_ && !grid.isEmpty () ? distance_to_ (grid) : -1;
  r.bearing = bearing_to_ && !grid.isEmpty () ? bearing_to_ (grid) : -1;
}

void HeardByModel::recompute_distances ()
{
  for (auto it = groups_.begin (); it != groups_.end (); ++it)
    {
      auto const grid = target_grid (*it);
      it->distance = distance_to_ && !grid.isEmpty () ? distance_to_ (grid) : -1;
      it->bearing = bearing_to_ && !grid.isEmpty () ? bearing_to_ (grid) : -1;
    }
  refresh (now_ ? now_ : -1);
}

QString HeardByModel::base_mode (QString const& raw)
{
  auto mode = raw.trimmed ().toUpper ();
  if (auto const dash = mode.indexOf ('-'); dash > 0) mode.truncate (dash);   // LiveCQ's "Q65-60B"
  static QStringList const bases {"Q65", "JT4", "JT65", "JT9"};
  for (auto const& base : bases)
    if (mode.size () == base.size () + 1 && mode.startsWith (base) && mode.back ().isLetter ())
      return base;
  return mode;
}

void HeardByModel::set_filter (QString const& mode, QStringList const& bands)
{
  auto const m = base_mode (mode);
  if (m == mode_filter_ && bands == band_filter_) return;
  mode_filter_ = m;
  band_filter_ = bands;
  refresh (now_ ? now_ : -1);    // same clock as the last refresh
}

bool HeardByModel::add_report (HeardByReport const& report)
{
  // the same call is spelled alike whichever source it came from
  auto const receiver = QString {report.receiver}.remove ('<').remove ('>').trimmed ().toUpper ();
  if (receiver.isEmpty () || !report.when) return false;
  if (report.when <= (HeardByReport::Source::LiveCq == report.source ? livecq_ignore_through_ : psk_ignore_through_))
    return false;                                  // dated no later than the newest spot of its source listed at Clear
  auto const sender_grid = valid_grid (report.sender_grid) ? report.sender_grid.trimmed () : QString {};
  auto const locator = valid_grid (report.locator) ? report.locator.trimmed () : QString {};
  if (report.id)
    {
      if (seen_.contains (report.id)) return false;
      if (seen_.size () > 100000) seen_.clear ();
      seen_.insert (report.id);
    }
  // a report dated well ahead would never expire and would stay at the top
  if (now_ && report.when > now_ + future_seconds)
    {
      seen_.remove (report.id);
      return false;
    }
  auto const sender = report.sender.trimmed ().toUpper ();
  Key const key {sender, receiver, band_of_ ? band_of_ (report.frequency) : QString {}
                 , base_mode (report.mode)};
  auto it = groups_.find (key);
  if (it == groups_.end ())
    {
      Row r;
      r.sender = sender;
      r.receiver = key.receiver;
      r.band = key.band;
      r.mode = report.mode;
      it = groups_.insert (key, r);
    }
  bool const livecq = HeardByReport::Source::LiveCq == report.source;
  auto const this_when = [livecq] (Spot const& s) {return livecq ? s.livecq_when : s.psk_when;};
  auto const other_when = [livecq] (Spot const& s) {return livecq ? s.psk_when : s.livecq_when;};
  // this source's report of a spot, again
  for (auto const& s : qAsConst (it->spots))
    if (this_when (s) == report.when) return false;
  if (!locator.isEmpty () && (it->locator.isEmpty () || report.when >= it->when)) it->locator = locator;
  auto const set_psk = [&report] (Spot & s) {
    s.psk_mode = report.mode;
    s.psk_frequency = report.frequency;
    s.psk_snr = report.snr;
  };
  // The other source already gave this spot (the nearest one it has not matched yet): one
  // spot.  LiveCQ's details win; it also has the sub-mode and the sender's grid.
  Spot * match = nullptr;
  for (auto & s : it->spots)
    {
      if (this_when (s) || !other_when (s)) continue;
      auto const gap = qAbs (report.when - other_when (s));
      if (gap <= same_spot_seconds && (!match || gap < qAbs (report.when - other_when (*match)))) match = &s;
    }
  if (match)
    {
      (livecq ? match->livecq_when : match->psk_when) = report.when;
      if (livecq)
        {
          match->mode = report.mode;
          match->frequency = report.frequency;
          match->snr = report.snr;
        }
      else
        {
          set_psk (*match);
        }
      if (!sender_grid.isEmpty () && (livecq || match->sender_grid.isEmpty ())) match->sender_grid = sender_grid;
      summarize (*it);
      return true;
    }
  // A new group when the list is full: the group heard least recently makes room, unless the
  // new spot is older than all of them (it would be the first to go, and is not kept).
  if (it->spots.isEmpty () && groups_.size () > max_groups)
    {
      auto oldest = groups_.end ();
      for (auto i = groups_.begin (); i != groups_.end (); ++i)
        if (!(i.key () == key) && (oldest == groups_.end () || i->when < oldest->when)) oldest = i;
      if (oldest != groups_.end () && oldest->when > report.when)
        {
          groups_.erase (it);
          seen_.remove (report.id);
          return false;
        }
      if (oldest != groups_.end ()) groups_.erase (oldest);
      it = groups_.find (key);
    }
  Spot spot;
  (livecq ? spot.livecq_when : spot.psk_when) = report.when;
  spot.mode = report.mode;
  spot.frequency = report.frequency;
  spot.snr = report.snr;
  spot.sender_grid = sender_grid;
  if (!livecq) set_psk (spot);
  it->spots.append (spot);
  if (it->spots.size () > max_spots)
    it->spots.erase (std::min_element (it->spots.begin (), it->spots.end (),
                                       [] (Spot const& x, Spot const& y) {return x.when () < y.when ();}));
  summarize (*it);
  ++total_;
  return true;
}

void HeardByModel::refresh (qint64 now_secs)
{
  now_ = now_secs >= 0 ? now_secs : QDateTime::currentSecsSinceEpoch ();
  for (auto it = groups_.begin (); it != groups_.end ();)
    {
      if (now_ - it->when > keep_seconds)
        {
          it = groups_.erase (it);
          continue;
        }
      // spots older than that go, one by one
      if (it->spots.size () > 1)
        {
          auto const before = it->spots.size ();
          it->spots.erase (std::remove_if (it->spots.begin (), it->spots.end (),
                                           [this] (Spot const& s) {return now_ - s.when () > keep_seconds;}),
                           it->spots.end ());
          if (it->spots.size () != before) summarize (*it);       // the grid may have been an expired spot's
        }
      ++it;
    }
  // One candidate for each spot the chosen sources have reported; only the newest max_shown_ of
  // them are made into rows (with the details their sources gave them).
  struct Candidate
  {
    Row const * group;
    Spot const * spot;
    qint64 when;
    quint64 frequency;
  };
  std::vector<Candidate> candidates;
  for (auto const& r : qAsConst (groups_))
    {
      if (!row_listed (r)) continue;
      for (auto const& s : r.spots)
        {
          if (!spot_allowed (s) || s.cleared) continue;
          auto const psk_only = !want_livecq_ && s.psk_when;
          candidates.push_back ({&r, &s, psk_only ? s.psk_when : (!want_psk_ && s.livecq_when ? s.livecq_when : s.when ()),
                                 psk_only ? s.psk_frequency : s.frequency});
        }
    }
  auto const newest_first = [] (Candidate const& a, Candidate const& b) {
      if (a.when != b.when) return a.when > b.when;
      if (a.group->sender != b.group->sender) return a.group->sender < b.group->sender;
      if (a.group->receiver != b.group->receiver) return a.group->receiver < b.group->receiver;
      return a.frequency < b.frequency;
    };
  auto const wanted_rows = std::min<std::size_t> (candidates.size (), max_shown_);
  // only the newest are listed: no need to order the rest
  std::partial_sort (candidates.begin (), candidates.begin () + wanted_rows, candidates.end (), newest_first);
  QList<Row> list;
  for (std::size_t i = 0; i < wanted_rows; ++i)
    {
      auto const& r = *candidates[i].group;
      auto const& s = *candidates[i].spot;
      Row shown = r;
      shown.spots = {s};
      shown.when = s.when ();
      shown.mode = s.mode;
      shown.frequency = s.frequency;
      shown.snr = s.snr;
      shown.sender_grid = s.sender_grid.isEmpty () ? r.sender_grid : s.sender_grid;
      shown.source = s.livecq_when ? HeardByReport::Source::LiveCq : HeardByReport::Source::PskReporter;
      if (!want_livecq_ && s.psk_when)
        {
          shown.when = s.psk_when;
          shown.mode = s.psk_mode;
          shown.frequency = s.psk_frequency;
          shown.snr = s.psk_snr;
          shown.source = HeardByReport::Source::PskReporter;
        }
      else if (!want_psk_ && s.livecq_when)
        {
          shown.when = s.livecq_when;
          shown.source = HeardByReport::Source::LiveCq;
        }
      // distance and bearing: the group's, unless this spot was heard from another grid
      // (a rover) than the group's newest
      shown.distance = r.distance;
      shown.bearing = r.bearing;
      if (!s.sender_grid.isEmpty () && s.sender_grid != r.sender_grid && !(r.sender.isEmpty () || r.sender == my_call_))
        {
          shown.distance = distance_to_ ? distance_to_ (s.sender_grid) : -1;
          shown.bearing = bearing_to_ ? bearing_to_ (s.sender_grid) : -1;
        }
      list << shown;
    }
  if (list.size () == shown_.size ())
    {
      // same rows: no reset, so a scrolled list stays where it is
      shown_ = list;
      if (!shown_.isEmpty ()) Q_EMIT dataChanged (index (0, 0), index (shown_.size () - 1, ColumnCount - 1));
      return;
    }
  beginResetModel ();
  shown_ = list;
  endResetModel ();
}

bool HeardByModel::row_listed (Row const& r) const
{
  // a report with no sender (the feed's "sc" missing) is taken as ours
  if (!only_sender_.isEmpty () && !r.sender.isEmpty () && r.sender != only_sender_) return false;
  if (!mode_filter_.isEmpty () && base_mode (r.mode) != mode_filter_) return false;
  return band_filter_.isEmpty () || band_filter_.contains (r.band);
}

bool HeardByModel::spot_allowed (Spot const& s) const
{
  return (want_psk_ && s.psk_when) || (want_livecq_ && s.livecq_when);
}

void HeardByModel::clear ()
{
  psk_ignore_through_ = livecq_ignore_through_ = 0;
  drop_all ();
}

void HeardByModel::clear_through_newest ()
{
  // a spot dated ahead (a clock that is fast) is cleared but sets no cutoff: it would hide the
  // real spots that follow
  auto const cap = now_ ? now_ : QDateTime::currentSecsSinceEpoch ();
  for (auto & row : groups_)
    {
      if (!row_listed (row)) continue;
      for (auto & s : row.spots)
        {
          if (!spot_allowed (s) || s.cleared) continue;
          s.cleared = true;
          // only the times of the chosen sources: the other one's half of a merged spot is not "listed"
          if (want_psk_ && s.psk_when <= cap) psk_ignore_through_ = qMax (psk_ignore_through_, s.psk_when);
          if (want_livecq_ && s.livecq_when <= cap) livecq_ignore_through_ = qMax (livecq_ignore_through_, s.livecq_when);
        }
    }
  // a chosen source with nothing listed (not asked yet, or it failed) takes the other's cutoff: its
  // next reply is the last hour, and would bring back everything the list had
  if (want_psk_ && want_livecq_)
    {
      if (!psk_ignore_through_) psk_ignore_through_ = livecq_ignore_through_;
      if (!livecq_ignore_through_) livecq_ignore_through_ = psk_ignore_through_;
    }
  total_ = 0;
  refresh (now_ ? now_ : -1);                   // same clock as the last refresh
}

void HeardByModel::drop_all ()
{
  groups_.clear ();
  seen_.clear ();
  total_ = 0;
  refresh ();
}

QVariant HeardByModel::headerData (int section, Qt::Orientation orientation, int role) const
{
  if (Qt::Horizontal == orientation && Qt::DisplayRole == role)
    {
      switch (section)
        {
        case When: return tr ("UTC");
        case Ago: return tr ("Ago");
        case Sender: return tr ("Call");
        case SenderGrid: return tr ("Grid");
        case Receiver: return tr ("Heard by");
        case Locator: return tr ("Rx grid");
        case Origin: return tr ("Source");
        case Band: return tr ("Band");
        case Mhz: return tr ("MHz");
        case Mode: return tr ("Mode");
        case Snr: return tr ("dB");
        case Distance: return tr ("km");
        case Bearing: return tr ("Brg");
        }
    }
  return {};
}

QVariant HeardByModel::data (QModelIndex const& index, int role) const
{
  if (!index.isValid () || index.row () >= shown_.size ()) return {};
  auto const& r = shown_[index.row ()];
  if (Qt::TextAlignmentRole == role)
    {
      switch (index.column ())
        {
        case Ago: case Mhz: case Snr: case Distance: case Bearing:
          return int (Qt::AlignRight | Qt::AlignVCenter);
        default: return int (Qt::AlignLeft | Qt::AlignVCenter);
        }
    }
  if (role != Qt::DisplayRole) return {};
  switch (index.column ())
    {
    case When: return QDateTime::fromSecsSinceEpoch (r.when, Qt::UTC).toString ("HH:mm:ss");
    case Ago:
      {
        auto const m = qMax<qint64> (0, (now_ - r.when) / 60);
        return m < 120 ? tr ("%1m").arg (m) : tr ("%1h").arg (m / 60);
      }
    case Sender: return r.sender;
    case SenderGrid: return r.sender_grid;
    case Origin: return HeardByReport::Source::LiveCq == r.source ? tr ("LiveCQ") : tr ("PSK Reporter");
    case Receiver: return r.receiver;
    case Locator: return r.locator;
    case Band: return r.band;
    case Mhz: return r.frequency ? QString::number (r.frequency / 1e6, 'f', 4) : QString {};
    case Mode: return r.mode;
    case Snr: return r.snr;
    case Distance: return r.distance < 0 ? QVariant {QString {}} : QVariant {qRound (r.distance)};
    case Bearing: return r.bearing < 0 ? QString {} : tr ("%1°").arg (qRound (r.bearing) % 360);
    }
  return {};
}
