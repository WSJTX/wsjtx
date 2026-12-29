// SPDX-License-Identifier: GPL-3.0-or-later
#include "CallRosterModel.hpp"

#include <QDateTime>
#include <QFont>
#include <QStringList>

#include <algorithm>

namespace
{
  QString signedSnr (int snr)
  {
    return snr >= 0 ? QStringLiteral ("+%1").arg (snr) : QString::number (snr);
  }

  QString formatDistance (int distanceKm, bool useMiles)
  {
    if (distanceKm < 0) return {};
    if (useMiles)
      {
        return QStringLiteral ("%1 mi").arg (qRound (distanceKm * 0.621371));
      }
    return QStringLiteral ("%1 km").arg (distanceKm);
  }

  QString formatAccessibleSpotAge (qint64 ageSeconds)
  {
    if (ageSeconds < 60)
      {
        return CallRosterModel::tr ("less than 1 minute");
      }
    qint64 const mins = ageSeconds / 60;
    return CallRosterModel::tr ("%n minute(s)", "", int (mins));
  }

  int wantedSortRank (CallRosterEntry const& e)
  {
    bool const newDxcc = e.workedDxccOnBandKnown && !e.workedDxccOnBand;
    bool const newGrid = e.workedGridOnBandKnown && !e.workedGridOnBand;
    bool const hasRule = !e.wantedRuleNames.isEmpty ();
    if (newDxcc && hasRule) return 0;
    if (newDxcc) return 1;
    if (hasRule && newGrid) return 2;
    if (hasRule) return 3;
    if (newGrid) return 4;
    if (e.workedCallOnBand) return 7;
    if (e.lotwUser) return 5;
    return 6;
  }
}

CallRosterModel::CallRosterModel (QObject * parent)
  : QAbstractTableModel {parent}
{
}

QVector<CallRosterModel::Column> CallRosterModel::defaultVisibleColumns ()
{
  return {Call, Calling, Snr, Freq, Grid, Dxcc, Age, Status};
}

QString CallRosterModel::txSlotText (bool even)
{
  return even ? tr ("Even", "Transmit period") : tr ("Odd", "Transmit period");
}

QString CallRosterModel::columnTitle (Column column)
{
  switch (column)
    {
    case Call: return tr ("Call");
    case Calling: return tr ("Calling");
    case Snr: return tr ("SNR");
    case Spot: return tr ("Spot");
    case Freq: return tr ("Freq");
    case Grid: return tr ("Grid");
    case Dxcc: return tr ("DXCC");
    case Age: return tr ("Age");
    case CqZone: return tr ("CQ");
    case ItuZone: return tr ("ITU");
    case Continent: return tr ("Cont");
    case State: return tr ("State");
    case Azimuth: return tr ("Az");
    case Distance: return tr ("Dist");
    case TxSlot: return tr ("Tx");
    case Status: return tr ("Status");
    case Points: return tr ("Pts");
    case Message: return tr ("Message");
    case ColumnCount: break;
    }
  return {};
}

QString CallRosterModel::formatAge (qint64 ageSeconds)
{
  if (ageSeconds < 0) ageSeconds = 0;
  if (ageSeconds < 60)
    {
      return QStringLiteral ("%1s").arg (ageSeconds);
    }
  qint64 const mins = ageSeconds / 60;
  qint64 const secs = ageSeconds % 60;
  if (mins < 60)
    {
      return secs == 0
        ? QStringLiteral ("%1m").arg (mins)
        : QStringLiteral ("%1m%2s").arg (mins).arg (secs, 2, 10, QLatin1Char ('0'));
    }
  qint64 const hrs = mins / 60;
  qint64 const remMins = mins % 60;
  return QStringLiteral ("%1h%2m").arg (hrs).arg (remMins, 2, 10, QLatin1Char ('0'));
}

QString CallRosterModel::formatSpot (int snr, qint64 ageSeconds)
{
  if (ageSeconds < 0) ageSeconds = 0;
  QString const ageText = ageSeconds < 60
    ? QStringLiteral ("<1m")
    : QStringLiteral ("%1m").arg (ageSeconds / 60);
  return QStringLiteral ("%1/%2").arg (signedSnr (snr), ageText);
}

QString CallRosterModel::baseMode (QString const& raw)
{
  auto mode = raw.trimmed ().toUpper ();
  if (auto const dash = mode.indexOf (QLatin1Char ('-')); dash > 0) mode.truncate (dash);
  static QStringList const bases {
    QStringLiteral ("Q65"), QStringLiteral ("JT4"), QStringLiteral ("JT65"), QStringLiteral ("JT9")};
  for (auto const& base : bases)
    {
      if (mode.size () == base.size () + 1 && mode.startsWith (base) && mode.back ().isLetter ())
        return base;
    }
  return mode;
}

QString CallRosterModel::normalizeCall (QString const& call)
{
  return call.trimmed ().toUpper ();
}

int CallRosterModel::rowCount (QModelIndex const& parent) const
{
  return parent.isValid () ? 0 : rows_.size ();
}

int CallRosterModel::columnCount (QModelIndex const& parent) const
{
  return parent.isValid () ? 0 : ColumnCount;
}

QVariant CallRosterModel::headerData (int section, Qt::Orientation orientation, int role) const
{
  if (orientation != Qt::Horizontal || section < 0 || section >= ColumnCount)
    {
      return {};
    }
  if (role == Qt::DisplayRole)
    {
      return columnTitle (static_cast<Column> (section));
    }
  if (role == Qt::ToolTipRole || role == Qt::AccessibleDescriptionRole)
    {
      switch (static_cast<Column> (section))
        {
        case Spot:
          return tr ("Latest PSK Reporter report of your signal by this station (dB / age). "
                     "Blank means no recent report; not all stations upload.");
        case Grid: return tr ("Maidenhead grid (* = new on band)");
        case Dxcc: return tr ("DXCC entity (* = new on band)");
        case TxSlot: return tr ("Station's transmit slot (Even = 1st, Odd = 2nd)");
        case Points: return tr ("ARRL International Digital Contest distance points");
        case Status: return tr ("Wanted rule matches (*), B4, and LoTW — click to sort by Wanted priority");
        default: break;
        }
    }
  return {};
}

QVariant CallRosterModel::data (QModelIndex const& index, int role) const
{
  if (!index.isValid () || index.row () < 0 || index.row () >= rows_.size ()
      || index.column () < 0 || index.column () >= ColumnCount)
    {
      return {};
    }

  auto const& row = rows_.at (index.row ());
  auto const& e = row.entry;
  auto const col = static_cast<Column> (index.column ());
  qint64 const now = nowMs_ > 0 ? nowMs_ : QDateTime::currentMSecsSinceEpoch ();
  qint64 const ageSecs = e.lastHeardMs > 0 ? qMax<qint64> (0, (now - e.lastHeardMs) / 1000) : 0;
  bool const hasSpot = spotsEnabled_ && row.spot.has_value () && isSpotWithinWindow (*row.spot, now);
  bool const spotRecent = hasSpot && isSpotRecent (*row.spot, now);
  bool const isNewDxcc = e.workedDxccOnBandKnown && !e.workedDxccOnBand && !e.dxccName.isEmpty ();
  bool const isNewGrid = e.workedGridOnBandKnown && !e.workedGridOnBand && !e.grid.isEmpty ();

  switch (role)
    {
    case Qt::DisplayRole:
      switch (col)
        {
        case Call: return e.call;
        case Calling: return e.calling;
        case Snr: return signedSnr (e.snr);
        case Spot:
          if (!hasSpot) return {};
          return formatSpot (row.spot->snr, qMax<qint64> (0, (now - row.spot->whenMs) / 1000));
        case Freq: return QString::number (e.audioFreq);
        case Grid: return isNewGrid ? (QLatin1Char ('*') + e.grid) : e.grid;
        case Dxcc: return isNewDxcc ? (QLatin1Char ('*') + e.dxccName) : e.dxccName;
        case Age: return formatAge (ageSecs);
        case CqZone: return e.cqZone > 0 ? QString::number (e.cqZone) : QString {};
        case ItuZone: return e.ituZone > 0 ? QString::number (e.ituZone) : QString {};
        case Continent: return e.continent;
        case State: return e.state;
        case Azimuth: return e.azimuth >= 0 ? QStringLiteral ("%1°").arg (e.azimuth) : QString {};
        case Distance: return formatDistance (e.distanceKm, useMiles_);
        case TxSlot: return txSlotText (e.txEven);
        case Status: return statusSummary (e);
        case Points: return e.points >= 0 ? QString::number (e.points) : QString {};
        case Message: return e.message;
        case ColumnCount: break;
        }
      return {};

    case Qt::AccessibleTextRole:
      switch (col)
        {
        case Call:
          return e.workedCallOnBand ? tr ("%1, worked before").arg (e.call) : e.call;
        case Calling:
          return e.directedToMe ? tr ("Calling you, %1").arg (e.calling) : e.calling;
        case Spot:
          if (!hasSpot) return {};
          return tr ("Heard you at %1 dB, %2 ago")
            .arg (signedSnr (row.spot->snr),
                  formatAccessibleSpotAge (qMax<qint64> (0, (now - row.spot->whenMs) / 1000)));
        case Grid:
          return isNewGrid ? tr ("%1, new grid on band").arg (e.grid) : e.grid;
        case Dxcc:
          return isNewDxcc ? tr ("%1, new DXCC on band").arg (e.dxccName) : e.dxccName;
        case Status:
          {
            QStringList tags;
            for (auto const& rule : e.wantedRuleNames) tags << tr ("Wanted %1").arg (rule);
            if (e.workedCallOnBand) tags << tr ("Worked before");
            if (e.lotwUser) tags << QStringLiteral ("LoTW");
            return tags.join (QStringLiteral (", "));
          }
        default:
          return {};
        }

    case SortRole:
      switch (col)
        {
        case Call: return e.call;
        case Calling: return e.calling;
        case Snr: return e.snr;
        case Spot:
          if (!hasSpot) return {};
          // Sort primarily by SNR (higher = better), tie-break by recency.
          return (static_cast<qint64> (row.spot->snr) + 1000LL) * 100000000000LL
                 + (row.spot->whenMs / 1000);
        case Freq: return e.audioFreq;
        case Grid: return e.grid;
        case Dxcc: return e.dxccName;
        case Age: return ageSecs;
        case CqZone: return e.cqZone > 0 ? QVariant {e.cqZone} : QVariant {};
        case ItuZone: return e.ituZone > 0 ? QVariant {e.ituZone} : QVariant {};
        case Continent: return e.continent;
        case State: return e.state;
        case Azimuth: return e.azimuth >= 0 ? QVariant {e.azimuth} : QVariant {};
        case Distance: return e.distanceKm >= 0 ? QVariant {e.distanceKm} : QVariant {};
        case TxSlot: return e.txEven ? 0 : 1;
        case Status: return wantedSortRank (e);
        case Points: return e.points >= 0 ? QVariant {e.points} : QVariant {};
        case Message: return e.message;
        case ColumnCount: break;
        }
      return {};

    case Qt::TextAlignmentRole:
      switch (col)
        {
        case Snr:
        case Freq:
        case Age:
        case CqZone:
        case ItuZone:
        case Azimuth:
        case Distance:
        case Points:
          return int (Qt::AlignRight | Qt::AlignVCenter);
        case Spot:
        case TxSlot:
          return int (Qt::AlignHCenter | Qt::AlignVCenter);
        default:
          return int (Qt::AlignLeft | Qt::AlignVCenter);
        }

    case Qt::FontRole:
      {
        bool const bold = e.directedToMe
          || (col == Spot && spotRecent)
          || (col == Grid && isNewGrid)
          || (col == Dxcc && isNewDxcc)
          || (col == Status && !e.wantedRuleNames.isEmpty ())
          || (e.readyToCall && !e.workedCallOnBand && (col == Call || col == Calling));
        bool const strikeOut = col == Call && e.workedCallOnBand && !e.directedToMe;
        if (bold || strikeOut)
          {
            QFont f;
            if (bold) f.setBold (true);
            if (strikeOut) f.setStrikeOut (true);
            return f;
          }
        return {};
      }

    case Qt::BackgroundRole:
    case Qt::ForegroundRole:
      {
        auto const colors = cellColors (e, col, hasSpot, spotRecent);
        auto const color = role == Qt::BackgroundRole ? colors.background : colors.foreground;
        return color.isValid () ? QVariant {color} : QVariant {};
      }

    case Qt::ToolTipRole:
      {
        QStringList lines;
        if (!e.message.isEmpty ()) lines << e.message;
        QStringList meta;
        if (!e.dxccName.isEmpty ()) meta << e.dxccName;
        if (!e.grid.isEmpty ()) meta << e.grid;
        if (!e.state.isEmpty ()) meta << e.state;
        if (e.distanceKm >= 0 && e.azimuth >= 0)
          {
            meta << QStringLiteral ("%1 @ %2°").arg (formatDistance (e.distanceKm, useMiles_)).arg (e.azimuth);
          }
        if (!meta.isEmpty ()) lines << meta.join (QStringLiteral (" • "));
        auto const st = tooltipStatusSummary (e);
        if (!st.isEmpty ()) lines << st;
        if (hasSpot)
          {
            auto const spotTime = QDateTime::fromMSecsSinceEpoch (row.spot->whenMs, Qt::UTC)
                                    .toString (QStringLiteral ("HH:mm:ss 'UTC'"));
            auto line = tr ("Heard you: %1 dB at %2 (%3 %4)")
                          .arg (signedSnr (row.spot->snr), spotTime, row.spot->band, row.spot->mode);
            if (spotsFeedDegraded_) line += tr (" — spot feed unavailable");
            lines << line;
          }
        return lines.join (QLatin1Char ('\n'));
      }

    case CallRole:
      return e.call;
    case DecodeIdRole:
      return e.decodeId;
    case CallableRole:
      return e.callable;
    case HasSpotRole:
      return hasSpot;
    case SpotRecentRole:
      return spotRecent;
    case ReadyRole:
      return e.readyToCall || e.directedToMe;
    case WorkedOnBandRole:
      return e.workedCallOnBand;
    case WantedOnBandRole:
      return !wantedReasons (e).isEmpty ();
    case KeepCallerVisibleRole:
      return e.keepCallerVisible;
    case VisibleByDecodeRulesRole:
      return e.visibleByDecodeRules;
    case SearchTextRole:
      return QStringLiteral ("%1 %2 %3 %4 %5 %6")
        .arg (e.call, e.calling, e.grid, e.dxccName, e.state, e.message);

    default:
      return {};
    }
}

void CallRosterModel::setMaxAgeSeconds (int seconds)
{
  auto const age = qBound (10, seconds, kMaxAgeSeconds);
  if (maxAgeSeconds_ == age) return;
  maxAgeSeconds_ = age;
  pruneStations (nowMs_);
}

void CallRosterModel::setSpotMaxAgeSeconds (int seconds)
{
  spotMaxAgeSeconds_ = qMax (30, seconds);
}

void CallRosterModel::setSpotsEnabled (bool enabled)
{
  if (spotsEnabled_ == enabled) return;
  spotsEnabled_ = enabled;
  if (!enabled)
    {
      spotsByContext_.clear ();
      spotsFeedDegraded_ = false;
      for (auto& row : rows_)
        {
          row.spot.reset ();
          row.lastDisplayedSpotMin = -1;
          row.lastDisplayedSpotRecent = false;
        }
    }
  if (!rows_.isEmpty ())
    {
      emit dataChanged (index (0, Spot), index (rows_.size () - 1, Spot),
                        {Qt::DisplayRole, Qt::AccessibleTextRole, Qt::ToolTipRole,
                         Qt::ForegroundRole, Qt::FontRole, SortRole, HasSpotRole, SpotRecentRole});
    }
}

void CallRosterModel::setSpotsFeedDegraded (bool degraded)
{
  if (spotsFeedDegraded_ == degraded) return;
  spotsFeedDegraded_ = degraded;
  qint64 const now = nowMs_ > 0 ? nowMs_ : QDateTime::currentMSecsSinceEpoch ();
  for (auto& row : rows_)
    {
      row.lastDisplayedSpotRecent = spotsEnabled_ && row.spot.has_value () && isSpotRecent (*row.spot, now);
    }
  if (!rows_.isEmpty ())
    {
      emit dataChanged (index (0, Spot), index (rows_.size () - 1, Spot),
                        {Qt::ForegroundRole, Qt::FontRole, Qt::ToolTipRole, SpotRecentRole});
    }
}

void CallRosterModel::setUseDecodeHighlights (bool enabled)
{
  if (useDecodeHighlights_ == enabled) return;
  useDecodeHighlights_ = enabled;
  if (!rows_.isEmpty ())
    {
      emit dataChanged (index (0, 0), index (rows_.size () - 1, ColumnCount - 1),
                        {Qt::ForegroundRole, Qt::BackgroundRole});
    }
}

void CallRosterModel::setUseMiles (bool miles)
{
  if (useMiles_ == miles) return;
  useMiles_ = miles;
  if (!rows_.isEmpty ())
    {
      emit dataChanged (index (0, Distance), index (rows_.size () - 1, Distance),
                        {Qt::DisplayRole});
      emit dataChanged (index (0, 0), index (rows_.size () - 1, ColumnCount - 1),
                        {Qt::ToolTipRole});
    }
}

void CallRosterModel::setActiveBand (QString const& band)
{
  setActiveContext (band, activeMode_);
}

void CallRosterModel::setActiveMode (QString const& mode)
{
  setActiveContext (activeBand_, mode);
}

void CallRosterModel::setActiveContext (QString const& band, QString const& mode)
{
  auto const trimmedBand = band.trimmed ();
  auto const normalizedMode = baseMode (mode);
  bool const bandChanged = trimmedBand != activeBand_;
  bool const modeChanged = normalizedMode != activeMode_;
  if (!bandChanged && !modeChanged) return;
  activeBand_ = trimmedBand;
  activeMode_ = normalizedMode;
  if (bandChanged)
    {
      clearStations ();
    }
  else
    {
      reattachSpots ();
    }
}

void CallRosterModel::setPalette (CallRosterPalette const& palette)
{
  palette_ = palette;
  if (!rows_.isEmpty ())
    {
      emit dataChanged (index (0, 0), index (rows_.size () - 1, ColumnCount - 1),
                        {Qt::ForegroundRole, Qt::BackgroundRole});
    }
}

void CallRosterModel::upsertDecode (CallRosterEntry const& incoming, qint64 processedMs)
{
  auto const key = normalizeCall (incoming.call);
  if (key.isEmpty ()) return;

  if (processedMs > 0) nowMs_ = processedMs;
  qint64 const stamp = incoming.lastHeardMs > 0
                         ? incoming.lastHeardMs
                         : (nowMs_ > 0 ? nowMs_ : QDateTime::currentMSecsSinceEpoch ());
  if (nowMs_ == 0 || stamp > nowMs_) nowMs_ = stamp;
  pruneStations (nowMs_);
  if (nowMs_ - stamp > qint64 (maxAgeSeconds_) * 1000) return;

  auto it = rowByCall_.constFind (key);
  if (it != rowByCall_.constEnd ())
    {
      int const row = it.value ();
      auto& existing = rows_[row].entry;
      if (stamp < existing.lastHeardMs) return;
      existing.calling = incoming.calling;
      existing.message = incoming.message;
      existing.latestDecodeLine = incoming.latestDecodeLine;
      existing.policyDecodeLine = incoming.policyDecodeLine;
      existing.reception = incoming.reception;
      existing.recentGrid = incoming.recentGrid;
      existing.recentGridProvenance = incoming.recentGridProvenance;
      existing.decodeId = incoming.decodeId;
      existing.snr = incoming.snr;
      existing.audioFreq = incoming.audioFreq;
      existing.dt = incoming.dt;
      existing.txEven = incoming.txEven;
      existing.readyToCall = incoming.readyToCall;
      existing.directedToMe = incoming.directedToMe;
      existing.keepCallerVisible = incoming.keepCallerVisible;
      existing.visibleByDecodeRules = incoming.visibleByDecodeRules;
      existing.filteredBeforeRules = incoming.filteredBeforeRules;
      existing.callable = incoming.callable;
      existing.lastHeardMs = stamp;

      bool const changedGrid = !incoming.grid.isEmpty () && existing.grid != incoming.grid;
      if (!incoming.grid.isEmpty ())
        {
          existing.grid = incoming.grid;
          existing.workedGrid = incoming.workedGrid;
          existing.workedGridOnBand = incoming.workedGridOnBand;
          existing.workedGridOnBandKnown = incoming.workedGridOnBandKnown;
        }
      if (!incoming.dxccName.isEmpty ()) existing.dxccName = incoming.dxccName;
      if (!incoming.dxccPrefix.isEmpty ()) existing.dxccPrefix = incoming.dxccPrefix;
      if (!incoming.continent.isEmpty ()) existing.continent = incoming.continent;
      if (incoming.cqZone > 0) existing.cqZone = incoming.cqZone;
      if (incoming.ituZone > 0) existing.ituZone = incoming.ituZone;
      if (changedGrid || !incoming.state.isEmpty ()) existing.state = incoming.state;
      if (changedGrid || incoming.azimuth >= 0) existing.azimuth = incoming.azimuth;
      if (changedGrid || incoming.distanceKm >= 0) existing.distanceKm = incoming.distanceKm;
      if (changedGrid || incoming.points >= 0) existing.points = incoming.points;

      existing.workedCall = incoming.workedCall;
      existing.workedCallOnBand = incoming.workedCallOnBand;
      existing.workedDxcc = incoming.workedDxcc;
      existing.workedDxccOnBand = incoming.workedDxccOnBand;
      existing.workedDxccOnBandKnown = incoming.workedDxccOnBandKnown;
      existing.lotwUser = incoming.lotwUser;
      existing.highlightStyle = incoming.highlightStyle;
      existing.senderHighlightStyle = incoming.senderHighlightStyle;
      existing.wantedRuleNames = incoming.wantedRuleNames;

      if (auto spot = lookupSpot (key, nowMs_))
        {
          rows_[row].spot = spot;
          rows_[row].lastDisplayedSpotMin = qMax<qint64> (0, (nowMs_ - spot->whenMs) / 1000) / 60;
          rows_[row].lastDisplayedSpotRecent = isSpotRecent (*spot, nowMs_);
        }

      emit dataChanged (index (row, 0), index (row, ColumnCount - 1));
      return;
    }

  RowData rowData;
  rowData.entry = incoming;
  rowData.entry.call = key;
  rowData.entry.lastHeardMs = stamp;
  rowData.spot = lookupSpot (key, nowMs_);
  if (rowData.spot.has_value ())
    {
      rowData.lastDisplayedSpotMin = qMax<qint64> (0, (nowMs_ - rowData.spot->whenMs) / 1000) / 60;
      rowData.lastDisplayedSpotRecent = isSpotRecent (*rowData.spot, nowMs_);
    }
  oldestStationMs_ = rows_.isEmpty () ? stamp : qMin (oldestStationMs_, stamp);

  int const newRow = rows_.size ();
  beginInsertRows ({}, newRow, newRow);
  rows_.push_back (std::move (rowData));
  rowByCall_.insert (key, newRow);
  endInsertRows ();
}

void CallRosterModel::recordSpot (HeardByReport const& report, QString const& band)
{
  if (!spotsEnabled_) return;
  auto const receiverKey = normalizeCall (report.receiver);
  if (receiverKey.isEmpty () || report.when <= 0) return;

  qint64 const nowMs = nowMs_ > 0 ? nowMs_ : QDateTime::currentMSecsSinceEpoch ();
  if (report.when > nowMs / 1000 + kFutureSpotToleranceSeconds) return;
  qint64 const whenMs = report.when * 1000LL;
  QString const effectiveBand = band.trimmed ();
  QString const effectiveMode = baseMode (report.mode);
  auto const ctxKey = spotContextKey (effectiveBand, effectiveMode);
  auto& ctxMap = spotsByContext_[ctxKey];
  auto existingIt = ctxMap.find (receiverKey);
  if (existingIt != ctxMap.end () && existingIt->whenMs > whenMs)
    {
      return; // ignore out-of-order older spot
    }

  SpotRecord rec;
  rec.snr = report.snr;
  rec.whenMs = whenMs;
  rec.band = effectiveBand;
  rec.frequency = report.frequency;
  rec.mode = effectiveMode;
  ctxMap.insert (receiverKey, rec);

  if (activeBand_.isEmpty () || effectiveBand != activeBand_) return;
  if (!activeMode_.isEmpty () && !effectiveMode.isEmpty () && effectiveMode != activeMode_) return;

  auto rowIt = rowByCall_.constFind (receiverKey);
  if (rowIt != rowByCall_.constEnd ())
    {
      int const row = rowIt.value ();
      auto spot = lookupSpot (receiverKey, nowMs);
      rows_[row].spot = spot;
      if (spot.has_value ())
        {
          rows_[row].lastDisplayedSpotMin = qMax<qint64> (0, (nowMs - spot->whenMs) / 1000) / 60;
          rows_[row].lastDisplayedSpotRecent = isSpotRecent (*spot, nowMs);
        }
      else
        {
          rows_[row].lastDisplayedSpotMin = -1;
          rows_[row].lastDisplayedSpotRecent = false;
        }
      emit dataChanged (index (row, Spot), index (row, Spot),
                        {Qt::DisplayRole, Qt::AccessibleTextRole, Qt::ToolTipRole,
                         Qt::ForegroundRole, Qt::FontRole, SortRole, HasSpotRole, SpotRecentRole});
    }
}

void CallRosterModel::refreshPresentation (std::function<void (CallRosterEntry&)> const& refresh)
{
  if (rows_.isEmpty ()) return;
  for (auto& row : rows_) refresh (row.entry);
  emit dataChanged (index (0, Call), index (rows_.size () - 1, ColumnCount - 1));
}

void CallRosterModel::tick (qint64 nowMs)
{
  nowMs_ = nowMs;

  // Prune expired spots from cache.
  qint64 const spotCutoffMs = nowMs - static_cast<qint64> (spotMaxAgeSeconds_) * 1000LL;
  for (auto ctxIt = spotsByContext_.begin (); ctxIt != spotsByContext_.end (); )
    {
      auto& map = ctxIt.value ();
      for (auto it = map.begin (); it != map.end (); )
        {
          if (it->whenMs < spotCutoffMs) it = map.erase (it);
          else ++it;
        }
      if (map.isEmpty ()) ctxIt = spotsByContext_.erase (ctxIt);
      else ++ctxIt;
    }

  pruneStations (nowMs);
  if (rows_.isEmpty ()) return;

  // Emit Spot updates only when a row's displayed minute, freshness tier, or
  // presence actually changes, keeping the view and screen readers calm.
  int firstSpotChanged = -1;
  int lastSpotChanged = -1;
  for (int i = 0; i < rows_.size (); ++i)
    {
      auto& row = rows_[i];
      if (!row.spot.has_value ()) continue;
      if (!isSpotWithinWindow (*row.spot, nowMs))
        {
          row.spot.reset ();
          row.lastDisplayedSpotMin = -1;
          row.lastDisplayedSpotRecent = false;
          if (firstSpotChanged < 0) firstSpotChanged = i;
          lastSpotChanged = i;
          continue;
        }
      qint64 const mins = qMax<qint64> (0, (nowMs - row.spot->whenMs) / 1000) / 60;
      bool const recent = isSpotRecent (*row.spot, nowMs);
      if (mins != row.lastDisplayedSpotMin || recent != row.lastDisplayedSpotRecent)
        {
          row.lastDisplayedSpotMin = mins;
          row.lastDisplayedSpotRecent = recent;
          if (firstSpotChanged < 0) firstSpotChanged = i;
          lastSpotChanged = i;
        }
    }

  emit dataChanged (index (0, Age), index (rows_.size () - 1, Age),
                    {Qt::DisplayRole, SortRole});
  if (firstSpotChanged >= 0)
    {
      emit dataChanged (index (firstSpotChanged, Spot), index (lastSpotChanged, Spot),
                        {Qt::DisplayRole, Qt::AccessibleTextRole, Qt::ToolTipRole,
                         Qt::ForegroundRole, Qt::FontRole, SortRole, HasSpotRole, SpotRecentRole});
    }
}

void CallRosterModel::pruneStations (qint64 nowMs)
{
  qint64 const rowCutoffMs = nowMs - static_cast<qint64> (maxAgeSeconds_) * 1000LL;
  if (rows_.isEmpty () || oldestStationMs_ >= rowCutoffMs) return;

  oldestStationMs_ = nowMs;
  for (int row = rows_.size () - 1; row >= 0;)
    {
      auto const heardMs = rows_.at (row).entry.lastHeardMs;
      if (heardMs >= rowCutoffMs)
        {
          oldestStationMs_ = qMin (oldestStationMs_, heardMs);
          --row;
          continue;
        }
      auto const last = row;
      while (row > 0 && rows_.at (row - 1).entry.lastHeardMs < rowCutoffMs) --row;
      beginRemoveRows ({}, row, last);
      rows_.remove (row, last - row + 1);
      rebuildIndex ();
      endRemoveRows ();
      --row;
    }
}

void CallRosterModel::clearStations ()
{
  if (rows_.isEmpty ()) return;
  beginResetModel ();
  rows_.clear ();
  rowByCall_.clear ();
  oldestStationMs_ = 0;
  endResetModel ();
}

void CallRosterModel::clearAll ()
{
  spotsByContext_.clear ();
  clearStations ();
}

CallRosterEntry const * CallRosterModel::entryAt (int row) const
{
  if (row < 0 || row >= rows_.size ()) return nullptr;
  return &rows_.at (row).entry;
}

CallRosterEntry const * CallRosterModel::entryForCall (QString const& call) const
{
  return entryAt (rowByCall_.value (normalizeCall (call), -1));
}

std::optional<CallRosterModel::SpotRecord> CallRosterModel::spotAt (int row) const
{
  if (row < 0 || row >= rows_.size ()) return std::nullopt;
  return rows_.at (row).spot;
}

void CallRosterModel::rebuildIndex ()
{
  rowByCall_.clear ();
  rowByCall_.reserve (rows_.size ());
  for (int i = 0; i < rows_.size (); ++i)
    {
      rowByCall_.insert (rows_.at (i).entry.call, i);
    }
}

void CallRosterModel::reattachSpots ()
{
  if (rows_.isEmpty ()) return;
  qint64 const now = nowMs_ > 0 ? nowMs_ : QDateTime::currentMSecsSinceEpoch ();
  for (auto& row : rows_)
    {
      row.spot = lookupSpot (row.entry.call, now);
      if (row.spot.has_value ())
        {
          row.lastDisplayedSpotMin = qMax<qint64> (0, (now - row.spot->whenMs) / 1000) / 60;
          row.lastDisplayedSpotRecent = isSpotRecent (*row.spot, now);
        }
      else
        {
          row.lastDisplayedSpotMin = -1;
          row.lastDisplayedSpotRecent = false;
        }
    }
  emit dataChanged (index (0, Spot), index (rows_.size () - 1, Spot),
                    {Qt::DisplayRole, Qt::AccessibleTextRole, Qt::ToolTipRole,
                     Qt::ForegroundRole, Qt::FontRole, SortRole, HasSpotRole, SpotRecentRole});
}

QString CallRosterModel::statusSummary (CallRosterEntry const& e) const
{
  QStringList tags;
  for (auto const& rule : e.wantedRuleNames) tags << (QLatin1Char ('*') + rule);
  if (e.workedCallOnBand) tags << tr ("B4");
  if (e.lotwUser) tags << QStringLiteral ("LoTW");
  return tags.join (QLatin1Char (' '));
}

QString CallRosterModel::tooltipStatusSummary (CallRosterEntry const& e) const
{
  auto tags = wantedReasons (e);
  if (e.workedCallOnBand) tags << tr ("B4");
  if (e.lotwUser) tags << QStringLiteral ("LoTW");
  return tags.join (QStringLiteral (" · "));
}

QStringList CallRosterModel::wantedReasons (CallRosterEntry const& e) const
{
  QStringList reasons;
  if (e.workedDxccOnBandKnown && !e.workedDxccOnBand) reasons << tr ("New DXCC");
  if (e.workedGridOnBandKnown && !e.workedGridOnBand) reasons << tr ("New grid");
  for (auto const& rule : e.wantedRuleNames) reasons << tr ("Wanted: %1").arg (rule);
  return reasons;
}

StateColors CallRosterModel::cellColors (CallRosterEntry const& e, Column col,
                                         bool hasSpot, bool spotRecent) const
{
  StateColors colors;
  if (e.directedToMe) colors = {palette_.directedBg, palette_.directedFg};
  else if (e.workedCallOnBand) colors.foreground = palette_.workedFg;
  else if (e.workedDxccOnBandKnown && !e.workedDxccOnBand) colors = {palette_.newEntityBg, palette_.newEntityFg};
  else if (e.workedGridOnBandKnown && !e.workedGridOnBand) colors = {palette_.newGridBg, palette_.newGridFg};

  auto const apply = [&colors] (std::optional<Theme::TextStyle> const& style) {
    if (!style) return;
    auto const rendered = Theme::renderText (*style);
    if (rendered.background.isValid ()) colors = rendered;
    else if (rendered.foreground.isValid ()) colors.foreground = rendered.foreground;
  };
  if (useDecodeHighlights_)
    {
      apply (e.highlightStyle);
      if (col == Call) apply (e.senderHighlightStyle);
    }
  if (e.directedToMe && col == Calling && palette_.directedCellBg.isValid ())
    {
      colors = {palette_.directedCellBg, palette_.directedCellFg};
    }
  if (colors.background.isValid ())
    {
      colors.foreground = Theme::effectiveForeground (colors.background, colors.foreground);
    }
  else if (col == Dxcc && e.workedDxccOnBandKnown && !e.workedDxccOnBand && palette_.newEntityFg.isValid ())
    {
      colors.foreground = palette_.newEntityFg;
    }
  else if (col == Grid && e.workedGridOnBandKnown && !e.workedGridOnBand && palette_.newGridFg.isValid ())
    {
      colors.foreground = palette_.newGridFg;
    }
  else if (col == Spot && hasSpot)
    {
      if (spotRecent && palette_.spotFg.isValid ())
        {
          colors.foreground = palette_.spotFg;
        }
      else if (!spotRecent && palette_.spotStaleFg.isValid ())
        {
          colors.foreground = palette_.spotStaleFg;
        }
    }
  return colors;
}

bool CallRosterModel::isSpotWithinWindow (SpotRecord const& s, qint64 nowMs) const
{
  return s.whenMs > 0
         && (nowMs - s.whenMs) <= static_cast<qint64> (spotMaxAgeSeconds_) * 1000LL
         && (s.whenMs - nowMs) <= static_cast<qint64> (kFutureSpotToleranceSeconds) * 1000LL;
}

bool CallRosterModel::isSpotRecent (SpotRecord const& s, qint64 nowMs) const
{
  if (spotsFeedDegraded_ || !isSpotWithinWindow (s, nowMs)) return false;
  int const freshSecs = qMin (kFreshSpotMaxAgeSeconds, spotMaxAgeSeconds_);
  return (nowMs - s.whenMs) <= static_cast<qint64> (freshSecs) * 1000LL;
}

QString CallRosterModel::spotContextKey (QString const& band, QString const& mode)
{
  return band + QLatin1Char ('|') + mode;
}

std::optional<CallRosterModel::SpotRecord> CallRosterModel::lookupSpot (
  QString const& normalizedCall, qint64 nowMs) const
{
  if (!spotsEnabled_ || activeBand_.isEmpty ()) return std::nullopt;
  if (!activeMode_.isEmpty ())
    {
      auto ctxIt = spotsByContext_.constFind (spotContextKey (activeBand_, activeMode_));
      if (ctxIt != spotsByContext_.constEnd ())
        {
          auto cIt = ctxIt->constFind (normalizedCall);
          if (cIt != ctxIt->constEnd () && isSpotWithinWindow (*cIt, nowMs)) return *cIt;
        }
      return std::nullopt;
    }
  std::optional<SpotRecord> best;
  auto const bandPrefix = activeBand_ + QLatin1Char ('|');
  for (auto ctxIt = spotsByContext_.constBegin (); ctxIt != spotsByContext_.constEnd (); ++ctxIt)
    {
      if (!ctxIt.key ().startsWith (bandPrefix)) continue;
      auto cIt = ctxIt->constFind (normalizedCall);
      if (cIt != ctxIt->constEnd () && isSpotWithinWindow (*cIt, nowMs))
        {
          if (!best || cIt->whenMs > best->whenMs) best = *cIt;
        }
    }
  return best;
}
