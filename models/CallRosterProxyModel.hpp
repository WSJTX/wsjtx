// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CALL_ROSTER_PROXY_MODEL_HPP_
#define CALL_ROSTER_PROXY_MODEL_HPP_

#include <QSortFilterProxyModel>
#include <QString>

class CallRosterProxyModel final : public QSortFilterProxyModel
{
  Q_OBJECT

public:
  explicit CallRosterProxyModel (QObject * parent = nullptr);

  void setReadyOnly (bool on);
  bool readyOnly () const { return readyOnly_; }

  void setHideWorkedOnBand (bool on);
  bool hideWorkedOnBand () const { return hideWorkedOnBand_; }

  void setWantedOnly (bool on);
  bool wantedOnly () const { return wantedOnly_; }

  void setHeardMeOnly (bool on);
  bool heardMeOnly () const { return heardMeOnly_; }

  void setSearchText (QString const& text);
  QString searchText () const { return searchText_; }

  // Rows that pass all active filters other than HeardMeOnly.
  int rowCountWithoutHeardMe () const;
  // True if any row visible under Decode Rules has a fresh spot.
  bool anySpotInSource () const;

protected:
  bool filterAcceptsRow (int sourceRow, QModelIndex const& sourceParent) const override;
  bool lessThan (QModelIndex const& sourceLeft, QModelIndex const& sourceRight) const override;

private:
  bool filterAcceptsRowIgnoringHeardMe (int sourceRow, QModelIndex const& sourceParent) const;
  bool readyOnly_ {false};
  bool hideWorkedOnBand_ {false};
  bool wantedOnly_ {false};
  bool heardMeOnly_ {false};
  QString searchText_;
};

#endif // CALL_ROSTER_PROXY_MODEL_HPP_
