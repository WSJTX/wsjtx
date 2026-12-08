#include "HeardByModel.hpp"

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>
#include <QDateTime>
#include <QHash>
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

void HeardByModel::set_hidden_sender (QString const& call)
{
  auto const c = call.trimmed ().toUpper ();
  if (c == hidden_sender_) return;
  hidden_sender_ = c;
  refresh (now_ ? now_ : -1);
}

void HeardByModel::set_only_wanted (Wanted wanted)
{
  wanted_ = std::move (wanted);
  refresh (now_ ? now_ : -1);
}

void HeardByModel::set_keep_seconds (int n)
{
  if (n == keep_seconds_) return;
  keep_seconds_ = n;
  refresh (now_ ? now_ : -1);
}

void HeardByModel::set_latest_per_call (bool on)
{
  if (on == latest_per_call_) return;
  latest_per_call_ = on;
  refresh (now_ ? now_ : -1);
}

void HeardByModel::set_header_label (int column, QString const& label)
{
  if (column < 0 || column >= ColumnCount) return;
  header_labels_[column] = label;
  Q_EMIT headerDataChanged (Qt::Horizontal, column, column);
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
  for (auto const& s : std::as_const (r.spots))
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
  refresh (now_ ? now_ : -1);    // same clock as the last tick or refresh
}

namespace
{
  // The transmit period of a mode LiveCQ names ("Q65-60B", "JT65B"), 0 if the name does not say.
  int period_seconds (QString const& mode)
  {
    auto const m = mode.trimmed ().toUpper ();
    if (m.startsWith ("JT65")) return 60;
    if (m.startsWith ("Q65-"))
      {
        int n = 0;
        for (int i = 4; i < m.size () && m[i].isDigit () && n <= 3600; ++i) n = n * 10 + m[i].digitValue ();
        return n <= 3600 ? n : 0;                  // (the name comes from a server)
      }
    return 0;
  }

  // Seconds between the times the two sources give for one spot if they can be the same spot,
  // else -1.  When the mode's period is known (LiveCQ's "Q65-60B" says it) the spot is the
  // transmission of one slot: LiveCQ dates it at the slot's start and PSK Reporter clients at
  // the start or at the decode, most of a period on, so the slot decides.  Otherwise the times
  // must be within same_spot_seconds.
  qint64 same_spot_gap (qint64 psk_when, qint64 livecq_when, QString const& livecq_mode)
  {
    auto const gap = qAbs (psk_when - livecq_when);
    auto const period = period_seconds (livecq_mode);
    if (period > 0)
      {
        // A client may date the decode a few seconds into the next slot.  A station does not
        // transmit in two successive slots and nothing is decoded in a slot's first seconds, so
        // those seconds belong to the slot before.
        auto const start = livecq_when - livecq_when % period;
        return psk_when >= start && psk_when < start + period + HeardByModel::late_decode_seconds ? gap : -1;
      }
    return gap <= HeardByModel::same_spot_seconds ? gap : -1;
  }
}

HeardByModel::Key HeardByModel::key_of (HeardByReport const& report, QString const& receiver) const
{
  return {report.sender.trimmed ().toUpper (), receiver, band_of_ ? band_of_ (report.frequency) : QString {}
          , base_mode (report.mode)};
}

bool HeardByModel::within_cutoff (HeardByReport const& report) const
{
  return report.when <= (HeardByReport::Source::LiveCq == report.source ? livecq_ignore_through_
                                                                         : psk_ignore_through_);
}

// The spot of the group that the other source gave and this report is the other half of: the
// nearest in time, a spot not cleared before one that is.  A report within the cutoff may
// only join a spot that came after Clear.
int HeardByModel::match_index (QList<Spot> const& spots, HeardByReport const& report, bool late) const
{
  bool const livecq = HeardByReport::Source::LiveCq == report.source;
  int match = -1;
  qint64 best = 0;
  for (int i = 0; i < spots.size (); ++i)
    {
      auto const& s = spots[i];
      auto const this_when = livecq ? s.livecq_when : s.psk_when;
      auto const other_when = livecq ? s.psk_when : s.livecq_when;
      if (this_when || !other_when) continue;
      if (late && s.before_clear) continue;
      auto const gap = livecq ? same_spot_gap (other_when, report.when, report.mode)
                              : same_spot_gap (report.when, other_when, s.mode);
      if (gap < 0) continue;
      if (match < 0 || (spots[match].cleared && !s.cleared) || (spots[match].cleared == s.cleared && gap < best))
        {
          match = i;
          best = gap;
        }
    }
  return match;
}

bool HeardByModel::ignored_since_clear (HeardByReport const& report) const
{
  auto const receiver = QString {report.receiver}.remove ('<').remove ('>').trimmed ().toUpper ();
  bool const late = within_cutoff (report);
  auto const it = groups_.constFind (key_of (report, receiver));
  auto const match = it == groups_.constEnd () ? -1 : match_index (it->spots, report, late);
  if (late) return match < 0;
  return match >= 0 && it->spots[match].cleared;      // the other half of a cleared spot: not listed either
}

bool HeardByModel::add_report (HeardByReport const& report)
{
  // the same call is spelled alike whichever source it came from
  auto const receiver = QString {report.receiver}.remove ('<').remove ('>').trimmed ().toUpper ();
  if (receiver.isEmpty () || !report.when) return false;
  // Dated no later than the cutoff of its source: ignored, unless it is the other source's report
  // of a spot listed since Clear.
  bool const late = within_cutoff (report);
  if (late)
    {
      auto const found = groups_.constFind (key_of (report, receiver));
      if (found == groups_.constEnd () || match_index (found->spots, report, true) < 0) return false;
    }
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
  Key const key = key_of (report, receiver);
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
  // this source's report of a spot, again
  for (auto const& s : std::as_const (it->spots))
    if (this_when (s) == report.when) return false;
  if (!locator.isEmpty () && (it->locator.isEmpty () || report.when >= it->when)) it->locator = locator;
  auto const set_psk = [&report] (Spot & s) {
    s.psk_mode = report.mode;
    s.psk_frequency = report.frequency;
    s.psk_snr = report.snr;
  };
  // The other source already gave this spot: one spot.  LiveCQ's details win; it also has the
  // sub-mode and the sender's grid.
  auto const match_i = match_index (it->spots, report, late);
  Spot * const match = match_i < 0 ? nullptr : &it->spots[match_i];
  if (match)
    {
      (livecq ? match->livecq_when : match->psk_when) = report.when;
      if (livecq)
        {
          match->mode = report.mode;
          match->frequency = report.frequency;
          match->snr = report.snr;
          match->sked = report.sked;
          match->rx_offset = report.rx_offset;
          match->dt = report.dt;
        }
      else
        {
          set_psk (*match);
        }
      if (!sender_grid.isEmpty () && (livecq || match->sender_grid.isEmpty ())) match->sender_grid = sender_grid;
      summarize (*it);
      dirty_ = true;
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
  if (livecq)
    {
      spot.sked = report.sked;
      spot.rx_offset = report.rx_offset;
      spot.dt = report.dt;
    }
  spot.sender_grid = sender_grid;
  if (!livecq) set_psk (spot);
  it->spots.append (spot);
  if (it->spots.size () > max_spots)
    it->spots.erase (std::min_element (it->spots.begin (), it->spots.end (),
                                       [] (Spot const& x, Spot const& y) {return x.when () < y.when ();}));
  summarize (*it);
  ++total_;
  dirty_ = true;
  return true;
}

void HeardByModel::tick (qint64 now_secs)
{
  auto const t = now_secs >= 0 ? now_secs : QDateTime::currentSecsSinceEpoch ();
  if (dirty_ || t >= next_expiry_)
    {
      refresh (t);
      return;
    }
  // Nothing was added or has expired and the filters are as they were: the rows stand.  Only
  // the Ago column moves on, when a row's minute does.
  bool moved = false;
  for (auto const& r : std::as_const (shown_))
    if (qMax<qint64> (0, (t - r.when) / 60) != qMax<qint64> (0, (last_tick_ - r.when) / 60))
      {
        moved = true;
        break;
      }
  now_ = t;
  last_tick_ = t;
  if (moved && !shown_.isEmpty ()) Q_EMIT dataChanged (index (0, Ago), index (shown_.size () - 1, Ago));
}

void HeardByModel::refresh (qint64 now_secs)
{
  now_ = now_secs >= 0 ? now_secs : QDateTime::currentSecsSinceEpoch ();
  for (auto it = groups_.begin (); it != groups_.end ();)
    {
      if (now_ - it->when > keep_seconds_)
        {
          it = groups_.erase (it);
          continue;
        }
      // spots older than that go, one by one
      if (it->spots.size () > 1)
        {
          auto const before = it->spots.size ();
          it->spots.erase (std::remove_if (it->spots.begin (), it->spots.end (),
                                           [this] (Spot const& s) {return now_ - s.when () > keep_seconds_;}),
                           it->spots.end ());
          if (it->spots.size () != before) summarize (*it);       // the grid may have been an expired spot's
        }
      ++it;
    }
  // when the next spot expires: nothing needs doing before
  next_expiry_ = std::numeric_limits<qint64>::max ();
  for (auto const& r : std::as_const (groups_))
    for (auto const& s : r.spots)
      next_expiry_ = qMin (next_expiry_, s.when () + keep_seconds_ + 1);
  dirty_ = false;
  last_tick_ = now_;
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
  // the same sender on the same band comes in many groups (receivers, modes): asked once
  QHash<QString, bool> wanted_answers;
  auto const wanted = [this, &wanted_answers] (Row const& r) {
      if (!wanted_ || r.sender.isEmpty ()) return true;
      auto const key = r.sender + '|' + r.band;
      auto it = wanted_answers.find (key);
      if (it == wanted_answers.end ()) it = wanted_answers.insert (key, wanted_ (r.sender, r.band));
      return it.value ();
    };
  for (auto const& r : std::as_const (groups_))
    {
      if (!row_listed (r) || !wanted (r)) continue;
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
      if (a.frequency != b.frequency) return a.frequency < b.frequency;
      return a.group->mode < b.group->mode;
    };
  if (latest_per_call_)
    {
      QHash<QString, std::size_t> newest;
      for (std::size_t i = 0; i < candidates.size (); ++i)
        {
          auto it = newest.find (candidates[i].group->sender);
          if (it == newest.end ()) newest.insert (candidates[i].group->sender, i);
          else if (newest_first (candidates[i], candidates[it.value ()])) it.value () = i;
        }
      std::vector<Candidate> latest;
      latest.reserve (newest.size ());
      for (auto i : std::as_const (newest)) latest.push_back (candidates[i]);
      candidates.swap (latest);
    }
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
      shown.sked = s.sked;
      shown.rx_offset = s.rx_offset;
      shown.dt = s.dt;
      shown.sender_grid = s.sender_grid.isEmpty () ? r.sender_grid : s.sender_grid;
      shown.source = s.livecq_when ? HeardByReport::Source::LiveCq : HeardByReport::Source::PskReporter;
      if (!want_livecq_ && s.psk_when)
        {
          shown.when = s.psk_when;
          shown.mode = s.psk_mode;
          shown.frequency = s.psk_frequency;
          shown.snr = s.psk_snr;
          shown.sked.clear ();                    // LiveCQ's values are not this source's
          shown.rx_offset.clear ();
          shown.dt.clear ();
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
  if (!hidden_sender_.isEmpty () && r.sender == hidden_sender_) return false;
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

void HeardByModel::clear_through_newest (bool every_sender)
{
  // a spot dated ahead (a clock that is fast) is cleared but sets no cutoff: it would hide the
  // real spots that follow
  auto const cap = now_ ? now_ : QDateTime::currentSecsSinceEpoch ();
  for (auto & row : groups_)
    {
      if (!every_sender && !row_listed (row)) continue;
      for (auto & s : row.spots)
        {
          s.before_clear = true;
          if (!spot_allowed (s) || s.cleared) continue;
          s.cleared = true;
          // only the times of the chosen sources: the other one's half of a merged spot is not "listed"
          if (want_psk_ && s.psk_when <= cap) psk_ignore_through_ = qMax (psk_ignore_through_, s.psk_when);
          if (want_livecq_ && s.livecq_when <= cap) livecq_ignore_through_ = qMax (livecq_ignore_through_, s.livecq_when);
        }
    }
  // a source with nothing listed (not chosen, not asked yet, or it failed) takes the other's cutoff:
  // LiveCQ's reply is the last hour, and would bring back everything the list had
  if (!psk_ignore_through_) psk_ignore_through_ = livecq_ignore_through_;
  if (!livecq_ignore_through_) livecq_ignore_through_ = psk_ignore_through_;
  // spots a source choice hid that are no newer than the cutoffs would come back with the source
  for (auto & row : groups_)
    {
      if (!every_sender && !row_listed (row)) continue;
      for (auto & s : row.spots)
        if ((!s.psk_when || s.psk_when <= psk_ignore_through_) && (!s.livecq_when || s.livecq_when <= livecq_ignore_through_))
          s.cleared = true;
    }
  total_ = 0;
  refresh (now_ ? now_ : -1);                   // same clock as the last tick or refresh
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
      auto const label = header_labels_.constFind (section);
      if (label != header_labels_.constEnd ()) return *label;
      switch (section)
        {
        case SkedFreq: return tr ("SkedFreq");
        case RxFreq: return tr ("RxFreq");
        case Dt: return tr ("dT");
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
        case Ago: case Mhz: case Snr: case Distance: case Bearing: case SkedFreq: case RxFreq: case Dt:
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
    case SkedFreq: return r.sked;
    case RxFreq: return r.rx_offset;
    case Dt: return r.dt;
    }
  return {};
}
