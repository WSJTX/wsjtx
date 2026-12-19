// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CALL_ROSTER_MODEL_HPP_
#define CALL_ROSTER_MODEL_HPP_

#include <QAbstractTableModel>
#include <QColor>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

#include "DecodeHistory.hpp"
#include "DecodeOperatingContext.hpp"
#include "widgets/Theme.hpp"

struct CallRosterEntry
{
  QString call;
  QString calling;
  QString message;
  QString latestDecodeLine;
  QString policyDecodeLine;
  DecodeOperatingContext reception;
  QString recentGrid;
  DecodeRules::FactProvenance recentGridProvenance;
  quint64 decodeId {0};
  int snr {0};
  int audioFreq {0};
  float dt {0.f};
  bool txEven {false};
  bool readyToCall {false};
  bool directedToMe {false};
  bool keepCallerVisible {false};
  bool visibleByDecodeRules {true};
  bool filteredBeforeRules {false};
  bool callable {false};

  // Cached station metadata preserved across cycles even if later messages omit grid.
  QString grid;
  QString dxccName;
  QString dxccPrefix;
  QString continent;
  int cqZone {0};
  int ituZone {0};
  QString state;
  int azimuth {-1};
  int distanceKm {-1};
  int points {-1};

  bool workedCall {false};
  bool workedCallOnBand {false};
  bool workedDxcc {false};
  bool workedDxccOnBand {false};
  bool workedDxccOnBandKnown {false};
  bool workedGrid {false};
  bool workedGridOnBand {false};
  bool workedGridOnBandKnown {false};
  bool lotwUser {false};
  QStringList wantedRuleNames;

  // Optional decode highlight style resolved from DecodeHighlightingModel / HighlightingRules.
  std::optional<Theme::TextStyle> highlightStyle;
  std::optional<Theme::TextStyle> senderHighlightStyle;

  qint64 lastHeardMs {0};
};

struct CallRosterPalette
{
  QColor directedBg;
  QColor directedFg;
  QColor directedCellBg;
  QColor directedCellFg;
  QColor newEntityBg;
  QColor newEntityFg;
  QColor newGridBg;
  QColor newGridFg;
  QColor workedFg;
};

class CallRosterModel final : public QAbstractTableModel
{
  Q_OBJECT

public:
  enum Column
  {
    Call = 0,
    Calling,
    Snr,
    Freq,
    Grid,
    Dxcc,
    Age,
    CqZone,
    ItuZone,
    Continent,
    State,
    Azimuth,
    Distance,
    TxSlot,
    Status,
    Points,
    Message,
    ColumnCount
  };

  enum Role
  {
    SortRole = Qt::UserRole + 1,
    CallRole,
    DecodeIdRole,
    CallableRole,
    ReadyRole,
    WorkedOnBandRole,
    WantedOnBandRole,
    KeepCallerVisibleRole,
    VisibleByDecodeRulesRole,
    SearchTextRole
  };

  static constexpr int kDefaultMaxAgeSeconds = 120;
  static constexpr int kMaxAgeSeconds = 30 * 60;

  explicit CallRosterModel (QObject * parent = nullptr);

  static QVector<Column> defaultVisibleColumns ();
  static QString columnTitle (Column column);
  static QString txSlotText (bool even);
  static QString formatAge (qint64 ageSeconds);
  static QString normalizeCall (QString const& call);

  int rowCount (QModelIndex const& parent = {}) const override;
  int columnCount (QModelIndex const& parent = {}) const override;
  QVariant headerData (int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
  QVariant data (QModelIndex const& index, int role = Qt::DisplayRole) const override;

  void setMaxAgeSeconds (int seconds);
  int maxAgeSeconds () const { return maxAgeSeconds_; }

  void setUseDecodeHighlights (bool enabled);
  bool useDecodeHighlights () const { return useDecodeHighlights_; }

  void setUseMiles (bool miles);
  bool useMiles () const { return useMiles_; }

  void setPalette (CallRosterPalette const& palette);

  void upsertDecode (CallRosterEntry const& entry, qint64 processedMs = 0);
  void refreshPresentation (std::function<void (CallRosterEntry&)> const& refresh);
  void tick (qint64 nowMs);
  void clearStations ();

  int stationCount () const { return rows_.size (); }
  CallRosterEntry const * entryAt (int row) const;
  CallRosterEntry const * entryForCall (QString const& call) const;

private:
  void rebuildIndex ();
  void pruneStations (qint64 nowMs);
  StateColors cellColors (CallRosterEntry const& entry, Column column) const;
  QStringList wantedReasons (CallRosterEntry const& entry) const;
  QString statusSummary (CallRosterEntry const& e) const;
  QString tooltipStatusSummary (CallRosterEntry const& e) const;

  QVector<CallRosterEntry> rows_;
  QHash<QString, int> rowByCall_;
  int maxAgeSeconds_ {kDefaultMaxAgeSeconds};
  bool useDecodeHighlights_ {true};
  bool useMiles_ {false};
  qint64 nowMs_ {0};
  qint64 oldestStationMs_ {0};
  CallRosterPalette palette_;
};

#endif // CALL_ROSTER_MODEL_HPP_
