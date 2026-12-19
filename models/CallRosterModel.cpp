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
  if (role == Qt::ToolTipRole)
    {
      switch (static_cast<Column> (section))
        {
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

  auto const& e = rows_.at (index.row ());
  auto const col = static_cast<Column> (index.column ());
  qint64 const now = nowMs_ > 0 ? nowMs_ : QDateTime::currentMSecsSinceEpoch ();
  qint64 const ageSecs = e.lastHeardMs > 0 ? qMax<qint64> (0, (now - e.lastHeardMs) / 1000) : 0;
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
        case TxSlot:
          return int (Qt::AlignHCenter | Qt::AlignVCenter);
        default:
          return int (Qt::AlignLeft | Qt::AlignVCenter);
        }

    case Qt::FontRole:
      {
        bool const bold = e.directedToMe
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
        auto const colors = cellColors (e, col);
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
        return lines.join (QLatin1Char ('\n'));
      }

    case CallRole:
      return e.call;
    case DecodeIdRole:
      return e.decodeId;
    case CallableRole:
      return e.callable;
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
      auto& existing = rows_[row];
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

      emit dataChanged (index (row, 0), index (row, ColumnCount - 1));
      return;
    }

  auto rowData = incoming;
  rowData.call = key;
  rowData.lastHeardMs = stamp;
  oldestStationMs_ = rows_.isEmpty () ? stamp : qMin (oldestStationMs_, stamp);

  int const newRow = rows_.size ();
  beginInsertRows ({}, newRow, newRow);
  rows_.push_back (std::move (rowData));
  rowByCall_.insert (key, newRow);
  endInsertRows ();
}

void CallRosterModel::refreshPresentation (std::function<void (CallRosterEntry&)> const& refresh)
{
  if (rows_.isEmpty ()) return;
  for (auto& row : rows_) refresh (row);
  emit dataChanged (index (0, Call), index (rows_.size () - 1, ColumnCount - 1));
}

void CallRosterModel::tick (qint64 nowMs)
{
  nowMs_ = nowMs;

  pruneStations (nowMs);
  if (rows_.isEmpty ()) return;

  emit dataChanged (index (0, Age), index (rows_.size () - 1, Age),
                    {Qt::DisplayRole, SortRole});
}

void CallRosterModel::pruneStations (qint64 nowMs)
{
  qint64 const rowCutoffMs = nowMs - static_cast<qint64> (maxAgeSeconds_) * 1000LL;
  if (rows_.isEmpty () || oldestStationMs_ >= rowCutoffMs) return;

  oldestStationMs_ = nowMs;
  for (int row = rows_.size () - 1; row >= 0;)
    {
      auto const heardMs = rows_.at (row).lastHeardMs;
      if (heardMs >= rowCutoffMs)
        {
          oldestStationMs_ = qMin (oldestStationMs_, heardMs);
          --row;
          continue;
        }
      auto const last = row;
      while (row > 0 && rows_.at (row - 1).lastHeardMs < rowCutoffMs) --row;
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

CallRosterEntry const * CallRosterModel::entryAt (int row) const
{
  if (row < 0 || row >= rows_.size ()) return nullptr;
  return &rows_.at (row);
}

CallRosterEntry const * CallRosterModel::entryForCall (QString const& call) const
{
  return entryAt (rowByCall_.value (normalizeCall (call), -1));
}

void CallRosterModel::rebuildIndex ()
{
  rowByCall_.clear ();
  rowByCall_.reserve (rows_.size ());
  for (int i = 0; i < rows_.size (); ++i)
    {
      rowByCall_.insert (rows_.at (i).call, i);
    }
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

StateColors CallRosterModel::cellColors (CallRosterEntry const& e, Column col) const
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
  return colors;
}
