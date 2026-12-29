// SPDX-License-Identifier: GPL-3.0-or-later
#include "CallRosterProxyModel.hpp"

#include "CallRosterModel.hpp"

CallRosterProxyModel::CallRosterProxyModel (QObject * parent)
  : QSortFilterProxyModel {parent}
{
  setSortRole (CallRosterModel::SortRole);
  setSortCaseSensitivity (Qt::CaseInsensitive);
  setDynamicSortFilter (true);
}

void CallRosterProxyModel::setReadyOnly (bool on)
{
  if (readyOnly_ == on) return;
  readyOnly_ = on;
  invalidateFilter ();
}

void CallRosterProxyModel::setHideWorkedOnBand (bool on)
{
  if (hideWorkedOnBand_ == on) return;
  hideWorkedOnBand_ = on;
  invalidateFilter ();
}

void CallRosterProxyModel::setWantedOnly (bool on)
{
  if (wantedOnly_ == on) return;
  wantedOnly_ = on;
  invalidateFilter ();
}

void CallRosterProxyModel::setHeardMeOnly (bool on)
{
  if (heardMeOnly_ == on) return;
  heardMeOnly_ = on;
  invalidateFilter ();
}

void CallRosterProxyModel::setSearchText (QString const& text)
{
  auto const trimmed = text.trimmed ();
  if (searchText_ == trimmed) return;
  searchText_ = trimmed;
  invalidateFilter ();
}

bool CallRosterProxyModel::filterAcceptsRowIgnoringHeardMe (int sourceRow, QModelIndex const& sourceParent) const
{
  auto const * m = sourceModel ();
  if (!m) return true;

  auto const idx = m->index (sourceRow, 0, sourceParent);
  if (!idx.data (CallRosterModel::VisibleByDecodeRulesRole).toBool ()) return false;
  if (idx.data (CallRosterModel::KeepCallerVisibleRole).toBool ()) return true;
  if (readyOnly_ && !idx.data (CallRosterModel::ReadyRole).toBool ())
    {
      return false;
    }
  if (hideWorkedOnBand_ && idx.data (CallRosterModel::WorkedOnBandRole).toBool ())
    {
      return false;
    }
  if (wantedOnly_ && !idx.data (CallRosterModel::WantedOnBandRole).toBool ()) return false;
  if (!searchText_.isEmpty ())
    {
      auto const hay = idx.data (CallRosterModel::SearchTextRole).toString ();
      if (!hay.contains (searchText_, Qt::CaseInsensitive))
        {
          return false;
        }
    }
  return true;
}

bool CallRosterProxyModel::filterAcceptsRow (int sourceRow, QModelIndex const& sourceParent) const
{
  if (!filterAcceptsRowIgnoringHeardMe (sourceRow, sourceParent)) return false;
  auto const * m = sourceModel ();
  if (!m || !heardMeOnly_) return true;
  auto const idx = m->index (sourceRow, 0, sourceParent);
  if (idx.data (CallRosterModel::KeepCallerVisibleRole).toBool ()) return true;
  return idx.data (CallRosterModel::HasSpotRole).toBool ();
}

int CallRosterProxyModel::rowCountWithoutHeardMe () const
{
  auto const * m = sourceModel ();
  if (!m) return 0;
  int count = 0;
  int const rows = m->rowCount ();
  for (int row = 0; row < rows; ++row)
    {
      if (filterAcceptsRowIgnoringHeardMe (row, {})) ++count;
    }
  return count;
}

bool CallRosterProxyModel::anySpotInSource () const
{
  auto const * m = sourceModel ();
  if (!m) return false;
  int const rows = m->rowCount ();
  for (int row = 0; row < rows; ++row)
    {
      auto const idx = m->index (row, 0);
      if (idx.data (CallRosterModel::VisibleByDecodeRulesRole).toBool ()
          && idx.data (CallRosterModel::HasSpotRole).toBool ())
        {
          return true;
        }
    }
  return false;
}

bool CallRosterProxyModel::lessThan (QModelIndex const& sourceLeft, QModelIndex const& sourceRight) const
{
  auto const leftVal = sourceLeft.data (CallRosterModel::SortRole);
  auto const rightVal = sourceRight.data (CallRosterModel::SortRole);

  bool const leftEmpty = !leftVal.isValid () || leftVal.isNull ()
                         || (leftVal.userType () == QMetaType::QString && leftVal.toString ().isEmpty ());
  bool const rightEmpty = !rightVal.isValid () || rightVal.isNull ()
                          || (rightVal.userType () == QMetaType::QString && rightVal.toString ().isEmpty ());

  // Keep missing values last in both sort directions.
  if (leftEmpty != rightEmpty)
    {
      bool const ascending = sortOrder () == Qt::AscendingOrder;
      return leftEmpty ? !ascending : ascending;
    }
  if (leftEmpty && rightEmpty)
    {
      // Stable deterministic tie-breaker by callsign.
      auto const leftCall = sourceLeft.sibling (sourceLeft.row (), CallRosterModel::Call).data (CallRosterModel::CallRole).toString ();
      auto const rightCall = sourceRight.sibling (sourceRight.row (), CallRosterModel::Call).data (CallRosterModel::CallRole).toString ();
      return leftCall.compare (rightCall, Qt::CaseInsensitive) < 0;
    }

  auto const col = static_cast<CallRosterModel::Column> (sourceLeft.column ());
  switch (col)
    {
    case CallRosterModel::Snr:
    case CallRosterModel::Freq:
    case CallRosterModel::CqZone:
    case CallRosterModel::ItuZone:
    case CallRosterModel::Azimuth:
    case CallRosterModel::Distance:
    case CallRosterModel::TxSlot:
    case CallRosterModel::Status:
    case CallRosterModel::Points:
      if (leftVal.toInt () != rightVal.toInt ())
        {
          return leftVal.toInt () < rightVal.toInt ();
        }
      break;
    case CallRosterModel::Age:
    case CallRosterModel::Spot:
      if (leftVal.toLongLong () != rightVal.toLongLong ())
        {
          return leftVal.toLongLong () < rightVal.toLongLong ();
        }
      break;
    default:
      {
        int const cmp = leftVal.toString ().compare (rightVal.toString (), Qt::CaseInsensitive);
        if (cmp != 0) return cmp < 0;
      }
      break;
    }

  auto const leftCall = sourceLeft.sibling (sourceLeft.row (), CallRosterModel::Call).data (CallRosterModel::CallRole).toString ();
  auto const rightCall = sourceRight.sibling (sourceRight.row (), CallRosterModel::Call).data (CallRosterModel::CallRole).toString ();
  return leftCall.compare (rightCall, Qt::CaseInsensitive) < 0;
}
