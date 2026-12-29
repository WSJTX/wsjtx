// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTcpServer>
#include <QTableView>
#include <QTemporaryDir>
#include <QToolButton>
#include <QWidget>

#include <atomic>

#include "Network/HeardByMqtt.hpp"
#include "models/CallRosterModel.hpp"
#include "models/CallRosterProxyModel.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "tests/ContextMenuTestSupport.hpp"
#include "widgets/CallRosterSpotDialog.hpp"
#include "widgets/CallRosterWidget.hpp"
#include "widgets/Theme.hpp"
#include "widgets/activeStations.h"
#include "heard_by_fake_broker.hpp"

namespace
{
  class CancelCatcherWidget : public QWidget
  {
  public:
    bool cancelReceived {false};

  protected:
    void keyPressEvent (QKeyEvent * event) override
    {
      if (event->matches (QKeySequence::Cancel))
        {
          cancelReceived = true;
          event->accept ();
          return;
        }
      QWidget::keyPressEvent (event);
    }
  };

  CallRosterEntry makeEntry (QString const& call, QString const& calling, int snr, int freq,
                             qint64 heardMs, QString const& grid = {}, QString const& dxcc = {},
                             bool ready = false)
  {
    CallRosterEntry e;
    e.call = call;
    e.calling = calling;
    e.message = QStringLiteral ("%1 %2 %3").arg (calling, call, grid).trimmed ();
    e.latestDecodeLine = QStringLiteral ("120000 %1  0.1 %2 ~  %3")
                           .arg (snr, 3).arg (freq, 4).arg (e.message);
    e.snr = snr;
    e.audioFreq = freq;
    e.lastHeardMs = heardMs;
    e.grid = grid;
    e.dxccName = dxcc;
    e.readyToCall = ready;
    return e;
  }
}

class TestCallRoster : public QObject
{
  Q_OBJECT

private slots:
  void modelUpsertAndMetadataRetention ();
  void modelAgeFormattingAndExpiry ();
  void modelSpotAttachmentAgingAndModeIsolation ();
  void proxySortingAndFilters ();
  void wantedAndDirectCallerFilterPrecedence ();
  void widgetDefaultsPersistenceAndArrlFooter ();
  void widgetAttachesToLiveRoster ();
  void widgetCallsOnlyTheSelectedDecode ();
  void contextMenuDistinguishesSelectionFromQuickCall ();
  void dockReadinessIsWindowGuards ();
  void narrowPanelKeepsFiltersAndActionsReachable ();
  void spotOptInDefaultsAndDialog ();
  void spotConsentToggleFlow ();
  void mqttLiveSpotIntegrationStallAndOutageRecovery ();
  void workspaceKeepsOptedInRosterLiveUntilClosed ();
  void sharedMqttFeedMatchesOrSeparatesByEndpoint ();
  void decodeHighlightStyleFollowsThemeAndToggles ();
  void accessibilityTextAndKeyboardShortcuts ();
};

void TestCallRoster::modelUpsertAndMetadataRetention ()
{
  CallRosterModel model;
  qint64 const t0 = 1765000000000LL;

  // Station heard WITHOUT a grid should still appear (unlike legacy ARRL Digi).
  auto e1 = makeEntry ("K1ABC", "W1AW", -12, 1450, t0, {}, "United States", false);
  e1.cqZone = 5;
  e1.ituZone = 8;
  model.upsertDecode (e1);
  QCOMPARE (model.rowCount (), 1);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Call)).toString (), QString ("K1ABC"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::Calling)).toString (), QString ("W1AW"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::Grid)).toString (), QString {});
  QCOMPARE (model.data (model.index (0, CallRosterModel::CqZone)).toString (), QString ("5"));

  // Next cycle includes a grid + CQ.
  auto e2 = makeEntry ("K1ABC", "CQ", -8, 1450, t0 + 15000, "FN42", "United States", true);
  e2.state = "MA";
  e2.points = 4;
  model.upsertDecode (e2);
  QCOMPARE (model.rowCount (), 1);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Grid)).toString (), QString ("FN42"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::State)).toString (), QString ("MA"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::Points)).toString (), QString ("4"));

  // Subsequent gridless RR73 decode must retain cached grid/state/points/DXCC.
  auto e3 = makeEntry ("K1ABC", "RR73", -6, 1450, t0 + 30000, {}, {}, true);
  e3.decodeId = 3;
  model.upsertDecode (e3);
  QCOMPARE (model.rowCount (), 1);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Calling)).toString (), QString ("RR73"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::Grid)).toString (), QString ("FN42"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::Dxcc)).toString (), QString ("United States"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::State)).toString (), QString ("MA"));
  QCOMPARE (model.data (model.index (0, CallRosterModel::Points)).toString (), QString ("4"));
  QVERIFY (model.headerData (CallRosterModel::TxSlot, Qt::Horizontal, Qt::ToolTipRole).toString ().contains ("Even"));

  // Distance honors km vs miles toggle in both display and tooltip.
  auto distEntry = e3;
  distEntry.distanceKm = 1000;
  distEntry.azimuth = 45;
  distEntry.lastHeardMs = t0 + 45000;
  model.upsertDecode (distEntry);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Distance)).toString (), QString ("1000 km"));
  QVERIFY (model.data (model.index (0, CallRosterModel::Call), Qt::ToolTipRole).toString ().contains ("1000 km @ 45°"));
  model.setUseMiles (true);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Distance)).toString (), QString ("621 mi"));
  QVERIFY (model.data (model.index (0, CallRosterModel::Call), Qt::ToolTipRole).toString ().contains ("621 mi @ 45°"));
  model.setUseMiles (false);

  model.upsertDecode (e2);
  QCOMPARE (model.entryForCall (" k1abc ")->decodeId, e3.decodeId);
  QCOMPARE (model.entryForCall ("K1ABC")->latestDecodeLine, e3.latestDecodeLine);

  QCOMPARE (model.data (model.index (0, CallRosterModel::Call), CallRosterModel::WorkedOnBandRole).toBool (), false);
  model.refreshPresentation ([] (CallRosterEntry& entry) { entry.workedCallOnBand = true; });
  QCOMPARE (model.data (model.index (0, CallRosterModel::Call), CallRosterModel::WorkedOnBandRole).toBool (), true);

  model.upsertDecode (makeEntry ("K1ABC", "CQ", -4, 1450, t0 + 60000, "FN52", "United States", true));
  auto const * moved = model.entryForCall ("K1ABC");
  QVERIFY (moved);
  QCOMPARE (moved->grid, QString ("FN52"));
  QVERIFY (moved->state.isEmpty ());
  QCOMPARE (moved->distanceKm, -1);
  QCOMPARE (moved->azimuth, -1);
  QCOMPARE (moved->points, -1);
}

void TestCallRoster::modelAgeFormattingAndExpiry ()
{
  QCOMPARE (CallRosterModel::formatAge (0), QString ("0s"));
  QCOMPARE (CallRosterModel::formatAge (45), QString ("45s"));
  QCOMPARE (CallRosterModel::formatAge (60), QString ("1m"));
  QCOMPARE (CallRosterModel::formatAge (95), QString ("1m35s"));

  CallRosterModel model;
  model.setMaxAgeSeconds (120);
  qint64 const t0 = 1765000000000LL;
  model.upsertDecode (makeEntry ("JA1AAA", "CQ", -10, 1200, t0, "PM95", "Japan", true));
  model.upsertDecode (makeEntry ("DL2BBB", "CQ", -4, 1800, t0 + 90000, "JO62", "Germany", true));

  model.tick (t0 + 100000);
  QCOMPARE (model.rowCount (), 2);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Age)).toString (), QString ("1m40s"));
  QCOMPARE (model.data (model.index (1, CallRosterModel::Age)).toString (), QString ("10s"));

  // At t0 + 125s, JA1AAA (age 125s > 120s) expires while DL2BBB (age 35s) remains.
  QSignalSpy removedSpy (&model, &QAbstractItemModel::rowsRemoved);
  model.tick (t0 + 125000);
  QCOMPARE (removedSpy.count (), 1);
  QCOMPARE (model.rowCount (), 1);
  QCOMPARE (model.data (model.index (0, CallRosterModel::Call)).toString (), QString ("DL2BBB"));

  // With the roster hidden, expiry can fall between reception and decode delivery.
  auto const report = makeEntry ("DL2BBB", "RR73", -5, 1800, t0 + 210000);
  model.upsertDecode (report, t0 + 211000);
  auto const * renewed = model.entryForCall ("DL2BBB");
  QVERIFY (renewed);
  QVERIFY (renewed->grid.isEmpty ());
  QCOMPARE (renewed->lastHeardMs, report.lastHeardMs);
  QCOMPARE (model.index (0, CallRosterModel::Age).data ().toString (), QString ("1s"));
}

void TestCallRoster::modelSpotAttachmentAgingAndModeIsolation ()
{
  QCOMPARE (CallRosterModel::formatSpot (2, 0), QString ("+2/<1m"));
  QCOMPARE (CallRosterModel::formatSpot (-11, 59), QString ("-11/<1m"));
  QCOMPARE (CallRosterModel::formatSpot (0, 60), QString ("+0/1m"));
  QCOMPARE (CallRosterModel::formatSpot (-18, 1250), QString ("-18/20m"));
  QCOMPARE (CallRosterModel::baseMode ("Q65-60B"), QString ("Q65"));
  QCOMPARE (CallRosterModel::baseMode ("JT65B"), QString ("JT65"));
  QCOMPARE (CallRosterModel::baseMode (" ft8 "), QString ("FT8"));
  QVERIFY (!CallRosterModel::defaultVisibleColumns ().contains (CallRosterModel::Spot));
  QCOMPARE (CallRosterModel::kDefaultSpotMaxAgeSeconds, 30 * 60);

  CallRosterModel model;
  QVERIFY (!model.spotsEnabled ());
  model.setSpotsEnabled (true);
  model.setActiveContext ("20m", "FT8");
  CallRosterPalette pal;
  pal.spotFg = QColor ("#0b7a3e");
  pal.spotStaleFg = QColor ("#6b7280");
  model.setPalette (pal);

  qint64 const t0Sec = 1765000000LL;
  qint64 const t0Ms = t0Sec * 1000LL;
  model.tick (t0Ms);

  // Spot cached before local decode arrives on 20m FT8.
  HeardByReport spot20Ft8;
  spot20Ft8.sender = "KD0BTO";
  spot20Ft8.receiver = "JA1XYZ";
  spot20Ft8.snr = -12;
  spot20Ft8.when = t0Sec - 120;
  spot20Ft8.frequency = 14074500;
  spot20Ft8.mode = "FT8";
  model.recordSpot (spot20Ft8, "20m");

  // Different mode on the same band (FT4) must not attach to FT8 rows.
  HeardByReport spot20Ft4 = spot20Ft8;
  spot20Ft4.receiver = "DL2AAA";
  spot20Ft4.snr = -4;
  spot20Ft4.mode = "FT4";
  model.recordSpot (spot20Ft4, "20m");

  // Spot on another band (15m) is cached across QSYs but not shown on 20m.
  HeardByReport spot15Ft8 = spot20Ft8;
  spot15Ft8.receiver = "G3BBB";
  spot15Ft8.snr = +1;
  spot15Ft8.frequency = 21074500;
  model.recordSpot (spot15Ft8, "15m");

  model.upsertDecode (makeEntry ("JA1XYZ", "CQ", -10, 1200, t0Ms, "PM95", "Japan", true), t0Ms);
  model.upsertDecode (makeEntry ("DL2AAA", "CQ", -6, 1500, t0Ms, "JO62", "Germany", true), t0Ms);
  model.upsertDecode (makeEntry ("G3BBB", "CQ", -8, 1800, t0Ms, "IO91", "England", true), t0Ms);

  auto const jaIdx = model.index (0, CallRosterModel::Spot);
  QCOMPARE (jaIdx.data ().toString (), QString ("-12/2m"));
  QCOMPARE (jaIdx.data (CallRosterModel::HasSpotRole).toBool (), true);
  QCOMPARE (jaIdx.data (CallRosterModel::SpotRecentRole).toBool (), true);
  QVERIFY (jaIdx.data (Qt::FontRole).value<QFont> ().bold ());
  QCOMPARE (jaIdx.data (Qt::ForegroundRole).value<QColor> (), pal.spotFg);
  QVERIFY (jaIdx.data (Qt::AccessibleTextRole).toString ().contains ("Heard you at -12 dB"));
  QVERIFY (model.index (1, CallRosterModel::Spot).data ().toString ().isEmpty ());
  QVERIFY (model.index (1, CallRosterModel::Spot).data (Qt::AccessibleTextRole).toString ().isEmpty ());
  QVERIFY (model.index (2, CallRosterModel::Spot).data ().toString ().isEmpty ());

  // Switching mode on the same band reattaches mode-matched spots without clearing stations.
  model.setActiveMode ("FT4");
  QVERIFY (model.index (0, CallRosterModel::Spot).data ().toString ().isEmpty ());
  QCOMPARE (model.index (1, CallRosterModel::Spot).data ().toString (), QString ("-4/2m"));
  model.setActiveMode ("FT8");
  QCOMPARE (model.index (0, CallRosterModel::Spot).data ().toString (), QString ("-12/2m"));

  // A tick within the same minute leaves the displayed spot unchanged.
  QSignalSpy dataSpy (&model, &QAbstractItemModel::dataChanged);
  model.tick (t0Ms + 10000);
  for (auto const& args : dataSpy)
    {
      auto const topLeft = args.at (0).toModelIndex ();
      auto const bottomRight = args.at (1).toModelIndex ();
      QVERIFY (topLeft.column () > CallRosterModel::Spot || bottomRight.column () < CallRosterModel::Spot);
    }

  // A cached report must not keep a silent station on the roster.
  model.tick (t0Ms + 125000);
  QCOMPARE (model.rowCount (), 0);

  // A new decode brings back the older report, now muted.
  model.upsertDecode (makeEntry ("JA1XYZ", "CQ", -10, 1200, t0Ms + 13 * 60 * 1000LL), t0Ms + 13 * 60 * 1000LL);
  model.tick (t0Ms + 13 * 60 * 1000LL);
  QCOMPARE (model.index (0, CallRosterModel::Spot).data ().toString (), QString ("-12/15m"));
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::HasSpotRole).toBool (), true);
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::SpotRecentRole).toBool (), false);
  QVERIFY (!model.index (0, CallRosterModel::Spot).data (Qt::FontRole).value<QFont> ().bold ());
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (Qt::ForegroundRole).value<QColor> (), pal.spotStaleFg);

  // Degraded feed dims fresh spots without erasing them and notes unavailability in tooltip.
  HeardByReport freshSpot = spot20Ft8;
  freshSpot.when = t0Sec + 13 * 60 - 30;
  model.recordSpot (freshSpot, "20m");
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::SpotRecentRole).toBool (), true);
  model.setSpotsFeedDegraded (true);
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::HasSpotRole).toBool (), true);
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::SpotRecentRole).toBool (), false);
  QVERIFY (!model.index (0, CallRosterModel::Spot).data (Qt::FontRole).value<QFont> ().bold ());
  QVERIFY (model.index (0, CallRosterModel::Spot).data (Qt::ToolTipRole).toString ().contains ("unavailable"));
  model.setSpotsFeedDegraded (false);

  // Spot expires after 30 minutes.
  qint64 const afterExpiryMs = (freshSpot.when + 31 * 60) * 1000LL;
  model.upsertDecode (makeEntry ("JA1XYZ", "CQ", -10, 1200, afterExpiryMs), afterExpiryMs);
  model.tick (afterExpiryMs);
  QVERIFY (model.index (0, CallRosterModel::Spot).data ().toString ().isEmpty ());
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::HasSpotRole).toBool (), false);

  // Switching to 15m clears stations but reattaches cached 15m spot when G3BBB is decoded again.
  model.setActiveContext ("15m", "FT8");
  QCOMPARE (model.rowCount (), 0);
  HeardByReport spot15Recent = spot15Ft8;
  spot15Recent.when = (afterExpiryMs / 1000) - 90;
  model.recordSpot (spot15Recent, "15m");
  model.upsertDecode (makeEntry ("G3BBB", "CQ", -7, 1500, afterExpiryMs), afterExpiryMs);
  QCOMPARE (model.index (0, CallRosterModel::Spot).data ().toString (), QString ("+1/1m"));

  // Spot sorting keeps unspotted stations last in both directions and Heard Me filters properly.
  CallRosterProxyModel proxy;
  proxy.setSourceModel (&model);
  HeardByReport spot15Weak = spot15Recent;
  spot15Weak.receiver = "K1AAA";
  spot15Weak.snr = -16;
  model.recordSpot (spot15Weak, "15m");
  model.upsertDecode (makeEntry ("K1AAA", "CQ", -9, 1000, afterExpiryMs), afterExpiryMs);
  model.upsertDecode (makeEntry ("VE3UNSPOTTED", "CQ", +5, 2000, afterExpiryMs), afterExpiryMs);

  proxy.sort (CallRosterModel::Spot, Qt::DescendingOrder);
  QCOMPARE (proxy.index (0, CallRosterModel::Call).data ().toString (), QString ("G3BBB"));
  QCOMPARE (proxy.index (1, CallRosterModel::Call).data ().toString (), QString ("K1AAA"));
  QCOMPARE (proxy.index (2, CallRosterModel::Call).data ().toString (), QString ("VE3UNSPOTTED"));
  proxy.sort (CallRosterModel::Spot, Qt::AscendingOrder);
  QCOMPARE (proxy.index (0, CallRosterModel::Call).data ().toString (), QString ("K1AAA"));
  QCOMPARE (proxy.index (1, CallRosterModel::Call).data ().toString (), QString ("G3BBB"));
  QCOMPARE (proxy.index (2, CallRosterModel::Call).data ().toString (), QString ("VE3UNSPOTTED"));

  proxy.setHeardMeOnly (true);
  QCOMPARE (proxy.rowCount (), 2);
  QCOMPARE (proxy.rowCountWithoutHeardMe (), 3);
  QVERIFY (proxy.anySpotInSource ());
  proxy.setSearchText ("UNSPOTTED");
  QCOMPARE (proxy.rowCount (), 0);
  QCOMPARE (proxy.rowCountWithoutHeardMe (), 1);
  QVERIFY (proxy.anySpotInSource ());
  proxy.setSearchText ("NOMATCH");
  QCOMPARE (proxy.rowCountWithoutHeardMe (), 0);
  proxy.setSearchText ({});
  proxy.setHeardMeOnly (false);

  // Out-of-band dial (empty active band) must never match spots from other bands.
  model.setActiveContext ({}, "FT8");
  QCOMPARE (model.rowCount (), 0);
  model.upsertDecode (makeEntry ("G3BBB", "CQ", -7, 1500, afterExpiryMs), afterExpiryMs);
  QVERIFY (model.index (0, CallRosterModel::Spot).data ().toString ().isEmpty ());
  QCOMPARE (model.index (0, CallRosterModel::Spot).data (CallRosterModel::HasSpotRole).toBool (), false);
  model.recordSpot (spot15Recent, "15m");
  QVERIFY (model.index (0, CallRosterModel::Spot).data ().toString ().isEmpty ());
}

void TestCallRoster::proxySortingAndFilters ()
{
  CallRosterModel model;
  CallRosterProxyModel proxy;
  proxy.setSourceModel (&model);

  qint64 const t0Sec = 1765000000LL;
  qint64 const t0Ms = t0Sec * 1000LL;

  auto a = makeEntry ("K1AAA", "CQ", -15, 1000, t0Ms - 40000, "FN42", "United States", true);
  auto b = makeEntry ("G3BBB", "W9XYZ", -2, 2000, t0Ms - 10000, {}, "England", false);
  auto c = makeEntry ("JA1CCC", "CQ DX", -8, 1500, t0Ms - 20000, "PM95", "Japan", true);
  c.workedCallOnBand = true;

  model.upsertDecode (a);
  model.upsertDecode (b);
  model.upsertDecode (c);

  model.tick (t0Ms);

  // Numeric SNR sort descending: G3BBB (-2), JA1CCC (-8), K1AAA (-15).
  proxy.sort (CallRosterModel::Snr, Qt::DescendingOrder);
  QCOMPARE (proxy.data (proxy.index (0, CallRosterModel::Call)).toString (), QString ("G3BBB"));
  QCOMPARE (proxy.data (proxy.index (1, CallRosterModel::Call)).toString (), QString ("JA1CCC"));
  QCOMPARE (proxy.data (proxy.index (2, CallRosterModel::Call)).toString (), QString ("K1AAA"));

  proxy.sort (CallRosterModel::Grid, Qt::DescendingOrder);
  QCOMPARE (proxy.index (0, CallRosterModel::Call).data ().toString (), c.call);
  QCOMPARE (proxy.index (2, CallRosterModel::Call).data ().toString (), b.call);
  proxy.sort (CallRosterModel::Grid, Qt::AscendingOrder);
  QCOMPARE (proxy.index (0, CallRosterModel::Call).data ().toString (), a.call);
  QCOMPARE (proxy.index (2, CallRosterModel::Call).data ().toString (), b.call);

  proxy.setReadyOnly (true);
  QCOMPARE (proxy.rowCount (), 2);
  proxy.setHideWorkedOnBand (true);
  QCOMPARE (proxy.rowCount (), 1);
  QCOMPARE (proxy.data (proxy.index (0, CallRosterModel::Call)).toString (), QString ("K1AAA"));
  proxy.setReadyOnly (false);
  proxy.setHideWorkedOnBand (false);
  proxy.setSearchText ("japan");
  QCOMPARE (proxy.rowCount (), 1);
  QCOMPARE (proxy.data (proxy.index (0, CallRosterModel::Call)).toString (), QString ("JA1CCC"));
  proxy.setSearchText ({});

  // Live SNR updates immediately move rows into the right order.
  proxy.sort (CallRosterModel::Snr, Qt::DescendingOrder);
  QCOMPARE (proxy.data (proxy.index (0, CallRosterModel::Call)).toString (), QString ("G3BBB"));
  a.snr = +10;
  a.lastHeardMs = t0Ms + 1000;
  model.upsertDecode (a);
  QCOMPARE (proxy.data (proxy.index (0, CallRosterModel::Call)).toString (), QString ("K1AAA"));
}

void TestCallRoster::wantedAndDirectCallerFilterPrecedence ()
{
  CallRosterModel model;
  CallRosterProxyModel proxy;
  proxy.setSourceModel (&model);
  qint64 const now = QDateTime::currentMSecsSinceEpoch ();
  auto unknown = makeEntry ("DL2AAA", "CQ", -4, 2000, now, "JO62", "Germany", true);
  auto wanted = makeEntry ("JA1BBB", "CQ", -8, 1500, now, "PM95", "Japan", true);
  wanted.workedDxccOnBandKnown = true;
  wanted.workedGridOnBandKnown = true;
  wanted.wantedRuleNames = QStringList {"Asia"};
  auto caller = makeEntry ("K1ABC", "W1AW", -5, 1000, now);
  caller.directedToMe = true;
  caller.keepCallerVisible = true;
  caller.workedCallOnBand = true;
  auto excluded = caller;
  excluded.call = "K2ABC";
  excluded.visibleByDecodeRules = false;

  model.upsertDecode (unknown);
  model.upsertDecode (wanted);
  model.upsertDecode (caller);
  model.upsertDecode (excluded);
  QCOMPARE (proxy.rowCount (), 3);
  QCOMPARE (model.index (0, CallRosterModel::Status).data ().toString (), QString {});
  QCOMPARE (model.index (1, CallRosterModel::Dxcc).data ().toString (), QString ("*Japan"));
  QCOMPARE (model.index (1, CallRosterModel::Dxcc).data (CallRosterModel::SortRole).toString (), QString ("Japan"));
  QVERIFY (model.index (1, CallRosterModel::Dxcc).data (Qt::FontRole).value<QFont> ().bold ());
  QCOMPARE (model.index (1, CallRosterModel::Grid).data ().toString (), QString ("*PM95"));
  QCOMPARE (model.index (1, CallRosterModel::Grid).data (CallRosterModel::SortRole).toString (), QString ("PM95"));
  QVERIFY (model.index (1, CallRosterModel::Grid).data (Qt::FontRole).value<QFont> ().bold ());
  QCOMPARE (model.index (1, CallRosterModel::Status).data ().toString (), QString ("*Asia"));
  auto const tip = model.index (1, CallRosterModel::Status).data (Qt::ToolTipRole).toString ();
  QVERIFY (tip.contains ("New DXCC") && tip.contains ("New grid") && tip.contains ("Wanted: Asia"));

  // Sorting by Status orders rows by Wanted priority (New DXCC/rule -> New grid -> LoTW -> plain -> B4).
  auto newGridOnly = makeEntry ("DL2AAA", "CQ", -9, 1400, now, "JO62", "Germany", true);
  newGridOnly.workedDxccOnBandKnown = true;
  newGridOnly.workedDxccOnBand = true;
  newGridOnly.workedGridOnBandKnown = true;
  newGridOnly.workedGridOnBand = false;
  auto b4 = makeEntry ("VE3JKL", "CQ", +2, 700, now, "FN03", "Canada", true);
  b4.workedCallOnBand = true;
  model.upsertDecode (newGridOnly);
  model.upsertDecode (b4);
  QVERIFY (model.index (model.rowCount () - 1, CallRosterModel::Call).data (Qt::FontRole).value<QFont> ().strikeOut ());
  proxy.sort (CallRosterModel::Status, Qt::AscendingOrder);
  QCOMPARE (proxy.index (0, CallRosterModel::Call).data ().toString (), QString ("JA1BBB"));
  QCOMPARE (proxy.index (1, CallRosterModel::Call).data ().toString (), QString ("DL2AAA"));
  QCOMPARE (proxy.index (proxy.rowCount () - 1, CallRosterModel::Call).data ().toString (), QString ("VE3JKL"));
  proxy.sort (CallRosterModel::Age, Qt::AscendingOrder);
  model.clearStations ();
  model.upsertDecode (unknown);
  model.upsertDecode (wanted);
  model.upsertDecode (caller);
  model.upsertDecode (excluded);
  proxy.setWantedOnly (true);
  QCOMPARE (proxy.rowCount (), 2);
  proxy.setHideWorkedOnBand (true);
  proxy.setSearchText ("DL2AAA");
  QCOMPARE (proxy.rowCount (), 1);
  QCOMPARE (proxy.index (0, CallRosterModel::Calling).data ().toString (), QString ("W1AW"));
  QCOMPARE (proxy.index (0, CallRosterModel::Call).data ().toString (), caller.call);

  // Directed callers show the destination callsign (plus exchange when present) and light up Calling.
  CallRosterPalette pal;
  pal.directedBg = QColor ("#ff6666");
  pal.directedFg = QColor ("#000000");
  pal.directedCellBg = QColor ("#e60000");
  pal.directedCellFg = QColor ("#ffffff");
  model.setPalette (pal);
  QCOMPARE (proxy.index (0, CallRosterModel::Calling).data (Qt::BackgroundRole).value<QColor> (),
            pal.directedCellBg);
  QCOMPARE (proxy.index (0, CallRosterModel::Calling).data (Qt::ForegroundRole).value<QColor> (),
            pal.directedCellFg);

  caller.calling = QStringLiteral ("W1AW -12");
  caller.lastHeardMs = now + 1000;
  model.upsertDecode (caller);
  QCOMPARE (proxy.index (0, CallRosterModel::Calling).data ().toString (), QString ("W1AW -12"));
  caller.calling = QStringLiteral ("W1AW 73");
  caller.lastHeardMs = now + 2000;
  model.upsertDecode (caller);
  QCOMPARE (proxy.index (0, CallRosterModel::Calling).data ().toString (), QString ("W1AW 73"));

  model.refreshPresentation ([] (CallRosterEntry& entry) { entry.keepCallerVisible = false; });
  QCOMPARE (proxy.rowCount (), 0);
}

void TestCallRoster::widgetDefaultsPersistenceAndArrlFooter ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  // Earlier builds store a 17-column header with different logical indices.
  QStandardItemModel previousModel {0, 17};
  QHeaderView previousHeader {Qt::Horizontal};
  previousHeader.setModel (&previousModel);
  previousHeader.hideSection (4); // Grid
  auto const previousState = previousHeader.saveState ();
  QString const previousColumns = QStringLiteral ("ActiveStations/CallRoster/Columns/");
  settings.setValue (previousColumns + "HeaderState", previousState);
  settings.setValue (previousColumns + "SortColumn", 3);
  settings.setValue (previousColumns + "SortOrder", int (Qt::DescendingOrder));

  {
    ActiveStations widget (&settings, QFont {});
    auto * roster = widget.callRoster ();
    QVERIFY (roster);
    auto * table = roster->tableView ();
    QVERIFY (table);

    QCOMPARE (table->horizontalHeader ()->sortIndicatorSection (), int (CallRosterModel::Age));
    QCOMPARE (table->horizontalHeader ()->sortIndicatorOrder (), Qt::AscendingOrder);
    auto const defaults = CallRosterModel::defaultVisibleColumns ();
    for (int col = 0; col < CallRosterModel::ColumnCount; ++col)
      {
        bool const expectVisible = defaults.contains (static_cast<CallRosterModel::Column> (col));
        QCOMPARE (!table->isColumnHidden (col), expectVisible);
      }

    // Quick filter bar is hidden by default to maximize table real estate.
    QVERIFY (!roster->quickFilterBarVisible ());
    auto * filterPill = roster->findChild<QToolButton *> ("callRosterActiveFilters");
    QVERIFY (filterPill);
    QVERIFY (filterPill->isHidden ());

    // All default visible columns fit within the default standalone window width,
    // and the Options button has visible button chrome (not flat text).
    int defaultWidthSum = 0;
    for (int col = 0; col < CallRosterModel::ColumnCount; ++col)
      if (!table->isColumnHidden (col)) defaultWidthSum += table->columnWidth (col);
    QVERIFY (defaultWidthSum <= widget.width ());
    auto * optionsBtn = roster->findChild<QPushButton *> ("callRosterOptionsButton");
    QVERIFY (optionsBtn && !optionsBtn->isFlat ());

    // ARRL Digi stats container is hidden by default and visible only in ARRL Digi mode,
    // automatically revealing Pts while ARRL Digi is active.
    auto * arrlFooter = roster->findChild<QWidget *> ("callRosterArrlFooter");
    QVERIFY (arrlFooter);
    QVERIFY (arrlFooter->isHidden ());
    QVERIFY (table->isColumnHidden (CallRosterModel::Points));
    widget.setArrlDigiMode (true);
    QVERIFY (!arrlFooter->isHidden ());
    QVERIFY (!table->isColumnHidden (CallRosterModel::Points));
    widget.setRate (42);
    widget.setScore (1234);
    widget.setBandChanges (9);
    QCOMPARE (roster->findChild<QLabel *> ("callRosterScore")->text (), QString ("1,234"));
    widget.setArrlDigiMode (false);
    QVERIFY (arrlFooter->isHidden ());
    QVERIFY (table->isColumnHidden (CallRosterModel::Points));

    qint64 const nowMs = QDateTime::currentMSecsSinceEpoch ();
    auto entry = makeEntry ("K1ABC", "CQ", -5, 1500, nowMs, "FN42", "United States", true);
    roster->model ()->upsertDecode (entry);

    // Active filter pill appears when a filter is enabled and clears filters when clicked.
    roster->setReadyOnly (true);
    roster->setWantedOnly (true);
    QVERIFY (!filterPill->isHidden ());
    filterPill->click ();
    QVERIFY (!roster->readyOnly ());
    QVERIFY (!roster->wantedOnly ());
    QVERIFY (filterPill->isHidden ());

    // Customize columns, sort, age, filters, and filter bar visibility, then persist.
    table->setColumnHidden (CallRosterModel::CqZone, false);
    table->setColumnHidden (CallRosterModel::Grid, true);
    table->horizontalHeader ()->moveSection (
      table->horizontalHeader ()->visualIndex (CallRosterModel::Snr), 1);
    table->sortByColumn (CallRosterModel::Snr, Qt::DescendingOrder);
    roster->setMaxAgeSeconds (300);
    roster->setReadyOnly (true);
    roster->setWantedOnly (true);
    roster->setQuickFilterBarVisible (true);
    // Enter ARRL Digi right before destruction: temporary auto-shown Pts must not
    // become permanently visible when reloaded outside ARRL Digi mode.
    widget.setArrlDigiMode (true);
    QVERIFY (!table->isColumnHidden (CallRosterModel::Points));
  }

  QCOMPARE (settings.value (previousColumns + "HeaderState").toByteArray (), previousState);
  QCOMPARE (settings.value (previousColumns + "SortColumn").toInt (), 3);
  QCOMPARE (settings.value (previousColumns + "SortOrder").toInt (), int (Qt::DescendingOrder));
  QVERIFY (!settings.contains (previousColumns + "CustomColumnWidths"));
  QVERIFY (!settings.contains (previousColumns + "ArrlAutoShownPoints"));

  // Reload from settings and verify everything persisted.
  {
    ActiveStations reloaded (&settings, QFont {});
    auto * roster = reloaded.callRoster ();
    auto * table = roster->tableView ();
    QVERIFY (!table->isColumnHidden (CallRosterModel::CqZone));
    QVERIFY (table->isColumnHidden (CallRosterModel::Grid));
    QVERIFY (table->isColumnHidden (CallRosterModel::Points));
    QCOMPARE (table->horizontalHeader ()->visualIndex (CallRosterModel::Snr), 1);
    QCOMPARE (table->horizontalHeader ()->sortIndicatorSection (), int (CallRosterModel::Snr));
    QCOMPARE (table->horizontalHeader ()->sortIndicatorOrder (), Qt::DescendingOrder);
    QCOMPARE (roster->maxAgeSeconds (), 300);
    QVERIFY (roster->readyOnly ());
    QVERIFY (roster->wantedOnly ());
    QVERIFY (roster->quickFilterBarVisible ());

    // Elastic columns absorb window width changes while compact columns stay constant.
    reloaded.resize (620, 320);
    reloaded.show ();
    QVERIFY (QTest::qWaitForWindowExposed (&reloaded));
    QApplication::processEvents ();

    // Showing and hiding a column must leave automatic sizing enabled.
    table->setColumnHidden (CallRosterModel::TxSlot, false);
    table->setColumnHidden (CallRosterModel::TxSlot, true);
    int const snrNarrow = table->columnWidth (CallRosterModel::Snr);
    int const dxccNarrow = table->columnWidth (CallRosterModel::Dxcc);
    int const statusNarrow = table->columnWidth (CallRosterModel::Status);

    reloaded.resize (960, 320);
    QTRY_VERIFY_WITH_TIMEOUT (table->columnWidth (CallRosterModel::Dxcc) > dxccNarrow + 80, 2000);
    QCOMPARE (table->columnWidth (CallRosterModel::Snr), snrNarrow);
    QVERIFY (table->columnWidth (CallRosterModel::Status) > statusNarrow + 60);

    // Manually resizing a column stops automatic resizing from overriding the user.
    table->setColumnWidth (CallRosterModel::Dxcc, 150);
    reloaded.resize (760, 320);
    QApplication::processEvents ();
    QCOMPARE (table->columnWidth (CallRosterModel::Dxcc), 150);
    reloaded.hide ();
  }
}

void TestCallRoster::widgetAttachesToLiveRoster ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);
  CallRosterModel model;
  model.setMaxAgeSeconds (60);
  qint64 const now = QDateTime::currentMSecsSinceEpoch ();
  model.upsertDecode (makeEntry ("K1AAA", "CQ", -8, 1000, now - 82000));
  model.upsertDecode (makeEntry ("G3BBB", "CQ", -9, 1500, now - 20000));
  QVERIFY (!model.entryForCall ("K1AAA"));
  {
    ActiveStations widget (&settings, QFont {}, nullptr, &model);
    QCOMPARE (widget.callRoster ()->model (), &model);
    QCOMPARE (widget.callRoster ()->maxAgeSeconds (), 60);
    QCOMPARE (widget.callRoster ()->proxyModel ()->rowCount (), 1);
    widget.erase ();
    widget.clearStations ();
    QVERIFY (model.entryForCall ("G3BBB"));
  }
  QVERIFY (model.entryForCall ("G3BBB"));
}

void TestCallRoster::contextMenuDistinguishesSelectionFromQuickCall ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);
  ActiveStations widget (&settings, QFont {});
  auto * roster = widget.callRoster ();
  auto * table = roster->tableView ();
  auto entry = makeEntry ("K1AAA", "CQ", -4, 1000, QDateTime::currentMSecsSinceEpoch (), "FN42");
  entry.decodeId = 12;
  entry.callable = true;
  roster->model ()->upsertDecode (entry);
  widget.show ();
  auto const point = table->visualRect (table->model ()->index (0, CallRosterModel::Call)).center ();
  QString const select {"Select K1AAA (no Tx)"};
  QString const call {"Call K1AAA and enable Tx"};
  auto const normal = ContextMenuTest::open (*table, point);
  QVERIFY (normal.contains (select));
  QVERIFY (!normal.contains (call));
  roster->setQuickCallEnabled (true);
  qRegisterMetaType<Qt::KeyboardModifiers> ("Qt::KeyboardModifiers");
  QSignalSpy calls {&widget, &ActiveStations::callRosterCallRequested};
  auto const quick = ContextMenuTest::open (*table, point, select);
  QCOMPARE (quick.mid (0, 3), QStringList ({select, call, ""}));
  QCOMPARE (calls.count (), 1);
  QCOMPARE (calls.first ().at (0).toString (), entry.call);
  QCOMPARE (calls.first ().at (2).value<Qt::KeyboardModifiers> (), Qt::AltModifier);
  ContextMenuTest::open (*table, point, call);
  QCOMPARE (calls.count (), 2);
  QCOMPARE (calls.last ().at (2).value<Qt::KeyboardModifiers> (), Qt::NoModifier);
  roster->setCallEnabled (false);
  auto const disabled = ContextMenuTest::open (*table, point);
  QVERIFY (!disabled.contains (select));
  QVERIFY (!disabled.contains (call));
  QVERIFY (disabled.contains ("Copy Callsign (K1AAA)"));
}

void TestCallRoster::widgetCallsOnlyTheSelectedDecode ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);
  ActiveStations widget (&settings, QFont {});
  auto * roster = widget.callRoster ();
  auto * table = roster->tableView ();
  auto * button = roster->findChild<QPushButton *> ("callRosterCallButton");
  QVERIFY (button);
  QVERIFY (!button->isEnabled ());

  qint64 const now = QDateTime::currentMSecsSinceEpoch ();
  auto a = makeEntry ("K1AAA", "CQ", -4, 1000, now, "FN42", {}, true);
  a.decodeId = 1;
  a.callable = true;
  auto b = makeEntry ("G3BBB", "CQ", -9, 1500, now, "IO91", {}, true);
  b.decodeId = 2;
  b.callable = true;
  roster->model ()->upsertDecode (a);
  roster->model ()->upsertDecode (b);
  table->sortByColumn (CallRosterModel::Snr, Qt::DescendingOrder);
  widget.show ();

  qRegisterMetaType<Qt::KeyboardModifiers> ("Qt::KeyboardModifiers");
  QSignalSpy calls (&widget, &ActiveStations::callRosterCallRequested);
  QVERIFY (calls.isValid ());
  auto const pos = [&] (int row, CallRosterModel::Column column) {
    return table->visualRect (table->model ()->index (row, column)).center ();
  };
  auto const finishDoubleClick = [&] (QPoint const& point) {
    QMouseEvent event {QEvent::MouseButtonDblClick, QPointF {point},
                       QPointF {table->viewport ()->mapToGlobal (point)},
                       Qt::LeftButton, Qt::LeftButton, Qt::NoModifier};
    QApplication::sendEvent (table->viewport (), &event);
  };
  auto const topCall = pos (0, CallRosterModel::Call);
  QTest::mouseClick (table->viewport (), Qt::LeftButton, Qt::NoModifier, topCall);
  QVERIFY (button->isEnabled ());
  QCOMPARE (calls.count (), 0);

  b.snr = +5;
  b.decodeId = 3;
  b.lastHeardMs = now + 100;
  roster->model ()->upsertDecode (b);
  QCOMPARE (table->model ()->index (0, CallRosterModel::Call).data ().toString (), b.call);
  finishDoubleClick (topCall);
  QCOMPARE (calls.count (), 0);

  QTest::keyClick (table, Qt::Key_Return);
  QCOMPARE (calls.count (), 1);
  QCOMPARE (calls.last ().at (0).toString (), a.call);
  QCOMPARE (calls.last ().at (1).toULongLong (), a.decodeId);
  QCOMPARE (calls.last ().at (2).value<Qt::KeyboardModifiers> (), Qt::NoModifier);

  // Enter preserves keyboard modifiers (e.g., Alt+Enter to select without Tx),
  // and strips KeypadModifier on numeric keypad Enter so Alt+Keypad Enter matches AltModifier.
  QTest::keyClick (table, Qt::Key_Return, Qt::AltModifier);
  QCOMPARE (calls.count (), 2);
  QCOMPARE (calls.last ().at (2).value<Qt::KeyboardModifiers> (), Qt::AltModifier);
  QTest::keyClick (table, Qt::Key_Enter, Qt::AltModifier | Qt::KeypadModifier);
  QCOMPARE (calls.count (), 3);
  QCOMPARE (calls.last ().at (2).value<Qt::KeyboardModifiers> (), Qt::AltModifier);

  // Quick Call label updates clearly on the Call button.
  QCOMPARE (button->text (), QString ("Call"));
  roster->setQuickCallEnabled (true);
  QCOMPARE (button->text (), QString ("Call (Tx)"));
  roster->setQuickCallEnabled (false);

  button->click ();
  QCOMPARE (calls.count (), 4);
  QCOMPARE (calls.last ().at (0).toString (), a.call);

  auto const freq = pos (1, CallRosterModel::Freq);
  QTest::mouseClick (table->viewport (), Qt::LeftButton, Qt::NoModifier, freq);
  finishDoubleClick (freq);
  QCOMPARE (calls.count (), 4);

  auto const callsign = pos (1, CallRosterModel::Call);
  QTest::mouseClick (table->viewport (), Qt::LeftButton, Qt::NoModifier, callsign);
  finishDoubleClick (callsign);
  QCOMPARE (calls.count (), 5);
  QCOMPARE (calls.last ().at (0).toString (), a.call);

  auto * callStatusLabel = roster->findChild<QLabel *> ("callRosterCallStatusLabel");
  auto * countLabel = roster->findChild<QLabel *> ("callRosterCountLabel");
  QVERIFY (callStatusLabel && countLabel);

  // A fresher decode from the SAME station under the pointer succeeds instead of blocking intent.
  QTest::mouseClick (table->viewport (), Qt::LeftButton, Qt::NoModifier, callsign);
  a.decodeId = 4;
  ++a.lastHeardMs;
  roster->model ()->upsertDecode (a);
  finishDoubleClick (callsign);
  QCOMPARE (calls.count (), 6);
  QCOMPARE (calls.last ().at (0).toString (), a.call);
  QCOMPARE (calls.last ().at (1).toULongLong (), a.decodeId);
  QVERIFY (callStatusLabel->isHidden ());
  QVERIFY (countLabel->text ().contains ("stations"));

  // Row disappearing into empty viewport mid-double-click still reports guard status.
  roster->showCallStatus ({});
  QTest::mouseClick (table->viewport (), Qt::LeftButton, Qt::NoModifier, callsign);
  roster->setReadyOnly (true);
  a.readyToCall = false;
  a.decodeId = 5;
  ++a.lastHeardMs;
  roster->model ()->upsertDecode (a);
  finishDoubleClick (callsign);
  QCOMPARE (calls.count (), 6);
  QVERIFY (!callStatusLabel->isHidden ());
  roster->setReadyOnly (false);

  roster->setCallEnabled (false);
  QVERIFY (!button->isEnabled ());
  QTest::keyClick (table, Qt::Key_Return);
  QCOMPARE (calls.count (), 6);

  roster->setCallEnabled (true);
  roster->setMaxAgeSeconds (10);
  roster->tickNow (now + 10003);
  QVERIFY (!roster->model ()->entryForCall (a.call));
  QVERIFY (roster->model ()->entryForCall (b.call));
  QVERIFY (!button->isEnabled ());
  QTest::keyClick (table, Qt::Key_Return);
  QCOMPARE (calls.count (), 6);
}

void TestCallRoster::dockReadinessIsWindowGuards ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  // Standalone window saves geometry and handles Escape to close.
  QByteArray savedStandaloneGeometry;
  {
    ActiveStations standalone (&settings, QFont {});
    QVERIFY (standalone.isWindow ());
    standalone.resize (720, 400);
    standalone.show ();
    QVERIFY (standalone.isVisible ());
    QKeyEvent esc (QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent (&standalone, &esc);
    QVERIFY (!standalone.isVisible ());
  }
  savedStandaloneGeometry = settings.value ("ActiveStations/window/geometry").toByteArray ();
  QVERIFY (!savedStandaloneGeometry.isEmpty ());

  // Embedded child (docked host simulation) does NOT overwrite standalone geometry
  // and lets Escape propagate to its parent host.
  {
    CancelCatcherWidget host;
    auto * embedded = new ActiveStations (&settings, QFont {}, &host);
    QVERIFY (!embedded->isWindow ());
    embedded->resize (300, 200);
    host.show ();
    embedded->show ();
    QKeyEvent esc (QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent (embedded, &esc);
    QVERIFY (embedded->isVisible ());
    QVERIFY (host.cancelReceived);
    delete embedded;
  }
  QCOMPARE (settings.value ("ActiveStations/window/geometry").toByteArray (), savedStandaloneGeometry);
}

void TestCallRoster::narrowPanelKeepsFiltersAndActionsReachable ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
  QWidget host;
  host.setAttribute (Qt::WA_DontShowOnScreen);
  ActiveStations panel {&settings, QFont {}, &host};
  auto * roster = panel.callRoster ();
  roster->setQuickFilterBarVisible (true);
  roster->setPskSpotsEnabled (true);
  panel.setArrlDigiMode (true);
  panel.setScore (1234);
  host.resize (360, 520);
  panel.resize (host.size ());
  host.show ();
  QVERIFY (panel.minimumSizeHint ().width () <= host.width ());
  QVERIFY (roster->tableView ()->viewport ()->height () > 0);
  for (auto const name : {"callRosterReadyOnly", "callRosterHideWorked", "callRosterWantedOnly",
                          "callRosterHeardMeOnly", "callRosterFilterEdit", "callRosterCloseFilterBar",
                          "callRosterPskStatus", "callRosterArrlFooter", "callRosterCallButton",
                          "callRosterOptionsButton"})
    {
      auto * control = roster->findChild<QWidget *> (name);
      QVERIFY2 (control && control->isVisible (), name);
      QVERIFY2 (control->parentWidget ()->rect ().contains (control->geometry ()), name);
      QVERIFY2 (control->width () >= control->minimumSizeHint ().width (), name);
    }
}

void TestCallRoster::spotOptInDefaultsAndDialog ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  settings.setValue ("ActiveStations/CallRoster/PskSpotsEnabled", true);
  settings.setValue ("ActiveStations/CallRoster/HeardMeOnly", true);

  {
    ActiveStations widget (&settings, QFont {});
    auto * roster = widget.callRoster ();
    auto * table = roster->tableView ();

    // Strict opt-in: defaults OFF despite legacy PskSpotsEnabled=true.
    QVERIFY (!roster->pskSpotsEnabled ());
    QVERIFY (!roster->heardMeOnly ());
    QCOMPARE (roster->spotHost (), QString::fromLatin1 (CallRosterWidget::kDefaultSpotHost));
    QCOMPARE (roster->spotPort (), CallRosterWidget::kDefaultSpotPort);
    QVERIFY (roster->mqtt ()->options ().tls);
    QVERIFY (!roster->mqtt ()->running ());
    QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Off);

    // Zero clutter when off: Spot column, status button, and Heard Me checkbox are hidden.
    QVERIFY (table->isColumnHidden (CallRosterModel::Spot));
    auto * pskBtn = roster->findChild<QToolButton *> ("callRosterPskStatus");
    auto * cbHeardMe = roster->findChild<QCheckBox *> ("callRosterHeardMeOnly");
    QVERIFY (pskBtn && cbHeardMe);
    QVERIFY (pskBtn->isHidden ());
    QVERIFY (cbHeardMe->isHidden ());

    // Enabling spots auto-shows Spot column, status button, and Heard Me checkbox.
    roster->setPskSpotsEnabled (true);
    QCOMPARE (roster->maxAgeSeconds (), 120);
    QVERIFY (!table->isColumnHidden (CallRosterModel::Spot));
    QVERIFY (!pskBtn->isHidden ());
    QVERIFY (!cbHeardMe->isHidden ());
    roster->setHeardMeOnly (true);
    QVERIFY (roster->heardMeOnly ());

    // Disabling clears Heard Me and auto-hides the Spot column again.
    roster->setPskSpotsEnabled (false);
    QVERIFY (!roster->heardMeOnly ());
    QVERIFY (table->isColumnHidden (CallRosterModel::Spot));
    QVERIFY (pskBtn->isHidden ());
    QVERIFY (cbHeardMe->isHidden ());

    // Custom TLS port 1883 stays 1883 (never silently remapped to 1884) and disables
    // PSK Reporter's broker-specific status_topic probe on non-default hosts.
    roster->setSpotEndpoint ("spots.example.org", 1883);
    QCOMPARE (roster->spotPort (), quint16 {1883});
    QCOMPARE (roster->mqtt ()->options ().port_in_use (), quint16 {1883});
    QVERIFY (roster->mqtt ()->options ().tls);
    QVERIFY (roster->mqtt ()->options ().status_topic.isEmpty ());

    // Re-enable with custom endpoint + HeardMeOnly, then verify HeardMeOnly does NOT persist.
    roster->setSpotEndpoint ("spots.example.org", 2884);
    roster->setPskSpotsEnabled (true);
    roster->setHeardMeOnly (true);
    widget.saveSettings ();
  }

  {
    ActiveStations reloaded (&settings, QFont {});
    auto * roster = reloaded.callRoster ();
    QVERIFY (roster->pskSpotsEnabled ());
    QVERIFY (!roster->heardMeOnly ());
    QCOMPARE (roster->spotHost (), QString ("spots.example.org"));
    QCOMPARE (roster->spotPort (), quint16 {2884});
    QVERIFY (roster->mqtt ()->options ().tls);
    QVERIFY (!roster->tableView ()->isColumnHidden (CallRosterModel::Spot));
  }

  // Exercise CallRosterSpotDialog in both Consent and Settings modes.
  CallRosterSpotDialog::State dlgState;
  dlgState.enabled = false;
  dlgState.host = QString::fromLatin1 (CallRosterWidget::kDefaultSpotHost);
  dlgState.port = CallRosterWidget::kDefaultSpotPort;
  dlgState.defaultHost = QString::fromLatin1 (CallRosterWidget::kDefaultSpotHost);
  dlgState.defaultPort = CallRosterWidget::kDefaultSpotPort;
  dlgState.myCall = QStringLiteral ("KD0BTO");

  CallRosterSpotDialog consentDlg {CallRosterSpotDialog::Mode::Consent, dlgState};
  auto * advToggle = consentDlg.findChild<QToolButton *> ("callRosterSpotAdvancedToggle");
  auto * advSection = consentDlg.findChild<QWidget *> ("callRosterSpotAdvancedSection");
  auto * hostEdit = consentDlg.findChild<QLineEdit *> ("callRosterSpotHostEdit");
  auto * portSpin = consentDlg.findChild<QSpinBox *> ("callRosterSpotPortSpinBox");
  auto * resetBtn = consentDlg.findChild<QPushButton *> ("callRosterSpotResetButton");
  auto * explanation = consentDlg.findChild<QLabel *> ("callRosterSpotExplanation");
  auto * creditLabel = consentDlg.findChild<QLabel *> ("callRosterSpotCreditLabel");
  QVERIFY (advToggle && advSection && hostEdit && portSpin && resetBtn && explanation && creditLabel);
  QVERIFY (advSection->isHidden ());
  QVERIFY (explanation->text ().contains ("KD0BTO"));
  QVERIFY (explanation->text ().contains ("mqtt.pskreporter.info"));
  QVERIFY (creditLabel->text ().contains ("Philip Gladstone"));
  QVERIFY (creditLabel->text ().contains ("Tom Fanning M0LTE"));
  QCOMPARE (creditLabel->focusPolicy (), Qt::StrongFocus);

  advToggle->click ();
  QVERIFY (!advSection->isHidden ());
  hostEdit->setText ("relay.example.net");
  portSpin->setValue (8883);
  QVERIFY (explanation->text ().contains ("relay.example.net"));
  QCOMPARE (consentDlg.host (), QString ("relay.example.net"));
  QCOMPARE (consentDlg.port (), quint16 {8883});

  resetBtn->click ();
  QCOMPARE (consentDlg.host (), QString ("mqtt.pskreporter.info"));
  QCOMPARE (consentDlg.port (), quint16 {1884});

  hostEdit->setText ("   ");
  QCOMPARE (consentDlg.host (), QString ("mqtt.pskreporter.info"));
  QVERIFY (consentDlg.spotsEnabled ());
}

void TestCallRoster::spotConsentToggleFlow ()
{
  using namespace fake_broker;
  Broker broker {{[] (Broker& br, Conn& c) {
    if (br.handshake (c)) br.listen (c, 3000);
  }}};
  broker.start_and_wait ();

  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  ActiveStations widget (&settings, QFont {});
  auto * roster = widget.callRoster ();
  auto * actSpots = roster->findChild<QAction *> ("callRosterPskSpotsAction");
  QVERIFY (actSpots);
  QVERIFY (!roster->spotConsentAcknowledged ());
  QVERIFY (!roster->pskSpotsEnabled ());

  roster->setMqttOptions (fast (broker.port ()));
  widget.setStationContext ("W1AW", "FN31", "20m", "FT8", false);
  widget.show ();
  QVERIFY (QTest::qWaitForWindowExposed (&widget));

  // First trigger opens consent dialog: rejecting leaves spots off with 0 connections.
  bool sawRejectModal = false;
  QTimer::singleShot (0, [&] {
      if (auto * dlg = qobject_cast<CallRosterSpotDialog *> (QApplication::activeModalWidget ()))
        {
          sawRejectModal = true;
          dlg->reject ();
        }
    });
  actSpots->trigger ();
  QVERIFY (sawRejectModal);
  QVERIFY (!roster->pskSpotsEnabled ());
  QVERIFY (!actSpots->isChecked ());
  QVERIFY (!roster->spotConsentAcknowledged ());
  QCOMPARE (broker.connections (), 0);

  // Accepting consent dialog acknowledges consent and enables spots.
  bool sawAcceptModal = false;
  QTimer::singleShot (0, [&] {
      if (auto * dlg = qobject_cast<CallRosterSpotDialog *> (QApplication::activeModalWidget ()))
        {
          sawAcceptModal = true;
          dlg->accept ();
        }
    });
  actSpots->trigger ();
  QVERIFY (sawAcceptModal);
  QVERIFY (roster->spotConsentAcknowledged ());
  QVERIFY (roster->pskSpotsEnabled ());
  QVERIFY (actSpots->isChecked ());
  QVERIFY (roster->mqtt ()->options ().tls);

  // Toggling off and back on after consent does not re-open the consent dialog.
  actSpots->trigger ();
  QVERIFY (!roster->pskSpotsEnabled ());
  actSpots->trigger ();
  QVERIFY (roster->pskSpotsEnabled ());
  QCOMPARE (QApplication::activeModalWidget (), nullptr);

  widget.hide ();
  broker.finish ();
}

void TestCallRoster::mqttLiveSpotIntegrationStallAndOutageRecovery ()
{
  using namespace fake_broker;
  using FeedState = CallRosterWidget::FeedState;

  qint64 const nowSec = QDateTime::currentSecsSinceEpoch ();
  std::atomic<bool> sendRecovery {false};
  Broker broker {{[nowSec] (Broker& br, Conn& c) {
    if (!br.handshake (c)) return;
    QJsonObject validSpot {
      {"sc", "W1AW"}, {"rc", "JA1XYZ"}, {"md", "FT8"}, {"rp", -11},
      {"f", 14074500.0}, {"t", double (nowSec - 30)}, {"b", "20m"}};
    QJsonObject emptySender {
      {"sc", ""}, {"rc", "DL2AAA"}, {"md", "FT8"}, {"rp", -3},
      {"f", 14074500.0}, {"t", double (nowSec - 20)}, {"b", "20m"}};
    QJsonObject wrongSender {
      {"sc", "K9OTHER"}, {"rc", "DL2AAA"}, {"md", "FT8"}, {"rp", -2},
      {"f", 14074500.0}, {"t", double (nowSec - 15)}, {"b", "20m"}};
    QJsonObject wrongMode {
      {"sc", "W1AW"}, {"rc", "DL2AAA"}, {"md", "FT4"}, {"rp", -4},
      {"f", 14080500.0}, {"t", double (nowSec - 10)}, {"b", "20m"}};

    Broker::send (c, Broker::publish ("pskr/filter/v2/20m/FT8//DL2AAA/FN31/JO62/291/230", json (emptySender)));
    Broker::send (c, Broker::publish ("pskr/filter/v2/20m/FT8/K9OTHER/DL2AAA/EN52/JO62/291/230", json (wrongSender)));
    Broker::send (c, Broker::publish ("pskr/filter/v2/20m/FT4/W1AW/DL2AAA/FN31/JO62/291/230", json (wrongMode)));
    Broker::send (c, Broker::publish ("pskr/filter/v2/20m/FT8/W1AW/JA1XYZ/FN31/PM95/291/339", json (validSpot)));

    // First connection simulates a stalled leaf (unchanged status_topic).
    br.listen (c, 30000, [] (Conn& conn, QString const& topic) {
        Broker::send (conn, Broker::publish (topic, "2026-12-21T00:00:00Z"));
        Broker::send (conn, Broker::publish (topic, "2026-12-21T00:00:00Z"));
      });
  }, [nowSec, &sendRecovery] (Broker& br, Conn& c) {
    if (!br.handshake (c)) return;
    while (!sendRecovery && br.running () && c.s->state () == QAbstractSocket::ConnectedState)
      br.listen (c, 50);
    if (!br.running () || c.s->state () != QAbstractSocket::ConnectedState) return;
    QJsonObject recovery {
      {"sc", "W1AW"}, {"rc", "JA1XYZ"}, {"md", "FT8"}, {"rp", -7},
      {"f", 14074500.0}, {"t", double (nowSec + 10)}, {"b", "20m"}};
    Broker::send (c, Broker::publish ("pskr/filter/v2/20m/FT8/W1AW/JA1XYZ/FN31/PM95/291/339", json (recovery)));
    br.listen (c, 30000);
  }}};
  broker.start_and_wait ();

  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  ActiveStations widget (&settings, QFont {});
  auto * roster = widget.callRoster ();
  auto * model = roster->model ();
  auto * pskBtn = roster->findChild<QToolButton *> ("callRosterPskStatus");
  auto * noticeBar = roster->findChild<QWidget *> ("callRosterHeardMeNoticeBar");
  auto * noticeLabel = roster->findChild<QLabel *> ("callRosterHeardMeNoticeLabel");
  auto * showLocalBtn = roster->findChild<QPushButton *> ("callRosterShowLocalButton");
  QVERIFY (pskBtn && noticeBar && noticeLabel && showLocalBtn);

  roster->setMqttOptions (fast (broker.port ()));
  CallRosterWidget::SpotTiming timing;
  timing.checkWindowMs = 250;
  timing.silentRetryMs = 60000;
  timing.reconnectOnSilent = true;
  timing.reconnectEveryMs = 60000;
  timing.reconnectDelayMinMs = 80;
  timing.reconnectDelayMaxMs = 120;
  roster->setSpotTiming (timing);
  widget.setBandLookup ([] (quint64 hz) {
      return (hz >= 14000000ULL && hz <= 14350000ULL) ? QStringLiteral ("20m") : QString {};
    });
  widget.setStationContext ("W1AW", "FN31", "20m", "FT8", false);

  qint64 const nowMs = nowSec * 1000LL;
  model->upsertDecode (makeEntry ("JA1XYZ", "CQ", -9, 1200, nowMs, "PM95", "Japan", true), nowMs);
  model->upsertDecode (makeEntry ("DL2AAA", "CQ", -5, 1600, nowMs, "JO62", "Germany", true), nowMs);

  // Showing with spots disabled makes zero connections.
  widget.show ();
  QVERIFY (QTest::qWaitForWindowExposed (&widget));
  QVERIFY (!roster->mqtt ()->running ());
  QCOMPARE (broker.connections (), 0);

  // Opt in: connects, attaches JA1XYZ FT8 spot, rejects empty/wrong sender and FT4 spot.
  roster->setPskSpotsEnabled (true);
  QTRY_VERIFY_WITH_TIMEOUT (roster->mqtt ()->subscribed (), 3000);
  QCOMPARE (broker.topics ().value (0), HeardByMqtt::topic_for_sender ("W1AW"));
  QTRY_VERIFY_WITH_TIMEOUT (model->spotAt (0).has_value (), 3000);
  QCOMPARE (model->spotAt (0)->snr, -11);
  QVERIFY (!model->spotAt (1).has_value ());
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Live);
  QVERIFY (pskBtn->text ().contains ("Live"));
  QVERIFY (pskBtn->toolTip ().contains ("Philip Gladstone"));
  QVERIFY (pskBtn->toolTip ().contains ("Tom Fanning M0LTE"));

  // The health check marks the feed Stalled. A new subscription alone must not clear that verdict.
  auto * mqtt = roster->mqtt ();
  QSignalSpy checks {mqtt, &HeardByMqtt::feed_checked};
  QStringList unexpectedReconnectStatuses;
  QObject reconnectContext;
  auto const reconnectObserver = connect (mqtt, &HeardByMqtt::status_changed, &reconnectContext, [&] (QString const& status) {
      if (!checks.isEmpty () && roster->spotFeedState () != FeedState::Stalled)
        unexpectedReconnectStatuses << status;
    });
  timing.silentAfterMs = 0;
  roster->setSpotTiming (timing);
  roster->tickNow (QDateTime::currentMSecsSinceEpoch ());
  QVERIFY (mqtt->checking ());
  QTRY_VERIFY_WITH_TIMEOUT (!checks.isEmpty (), 5000);
  QCOMPARE (checks.first ().at (0).toBool (), false);
  QCOMPARE (roster->spotFeedState (), FeedState::Stalled);
  QVERIFY (pskBtn->text ().contains ("Stalled"));
  QVERIFY (model->spotsFeedDegraded ());
  QVERIFY (model->index (0, CallRosterModel::Spot).data (CallRosterModel::HasSpotRole).toBool ());
  QVERIFY (!model->index (0, CallRosterModel::Spot).data (CallRosterModel::SpotRecentRole).toBool ());

  QTRY_COMPARE_WITH_TIMEOUT (mqtt->stats ().connects, 2, 5000);
  QCOMPARE (broker.connections (), 2);
  QVERIFY (mqtt->subscribed ());
  QVERIFY2 (unexpectedReconnectStatuses.isEmpty (), qPrintable (unexpectedReconnectStatuses.join ('\n')));
  QCOMPARE (roster->spotFeedState (), FeedState::Stalled);
  QCOMPARE (mqtt->stats ().failures, 0);
  disconnect (reconnectObserver);

  sendRecovery = true;
  QTRY_VERIFY_WITH_TIMEOUT (model->spotAt (0).has_value () && model->spotAt (0)->snr == -7, 5000);
  QCOMPARE (roster->spotFeedState (), FeedState::Live);
  QVERIFY (!model->spotsFeedDegraded ());
  QVERIFY (model->index (0, CallRosterModel::Spot).data (CallRosterModel::SpotRecentRole).toBool ());

  // When a spotted station exists (JA1XYZ) but another filter (search text) hides it while
  // DL2AAA still matches search text, Heard Me notice must reflect that other filters hid the
  // spotted station—and when search text hides ALL rows, Heard Me notice stays hidden.
  auto * filterEdit = roster->findChild<QLineEdit *> ("callRosterFilterEdit");
  QVERIFY (filterEdit);
  roster->setHeardMeOnly (true);
  filterEdit->setText ("DL2");
  QVERIFY (noticeBar->isVisible ());
  QVERIFY (noticeLabel->text ().contains ("other filters", Qt::CaseInsensitive));
  filterEdit->setText ("NOMATCH");
  QVERIFY (!noticeBar->isVisible ());
  filterEdit->clear ();
  roster->setHeardMeOnly (false);

  // Switching to Q65 mode or hiding the window stops the feed cleanly as Idle (never Unavailable).
  widget.setupUi (ActiveStations::DisplayMode::Q65);
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Idle);
  widget.setupUi (ActiveStations::DisplayMode::Standard);
  QTRY_VERIFY_WITH_TIMEOUT (roster->mqtt ()->subscribed (), 3000);

  // Outage: switch to an unreachable port -> Unavailable (never stuck on Connecting…),
  // local stations stay visible, and Heard Me empty state offers one-click recovery
  // that preserves other active filters.
  quint16 deadPort = 0;
  {
    QTcpServer closed;
    QVERIFY (closed.listen (QHostAddress::LocalHost, 0));
    deadPort = closed.serverPort ();
  }
  auto deadOpts = fast (deadPort);
  deadOpts.connect_timeout_ms = 300;
  roster->setMqttOptions (deadOpts);
  QTRY_COMPARE_WITH_TIMEOUT (roster->spotFeedState (), CallRosterWidget::FeedState::Unavailable, 3000);
  QVERIFY (pskBtn->text ().contains ("Unavailable"));
  QVERIFY (!pskBtn->text ().contains ("Connecting"));

  // Remove the spotted station so Heard Me hides the remaining local station.
  model->clearStations ();
  model->upsertDecode (makeEntry ("DL2AAA", "CQ", -5, 1600, QDateTime::currentMSecsSinceEpoch (), "JO62", "Germany", true));
  roster->setReadyOnly (true);
  roster->setHeardMeOnly (true);
  QCOMPARE (roster->proxyModel ()->rowCount (), 0);
  QVERIFY (noticeBar->isVisible ());
  QVERIFY (noticeLabel->text ().contains ("unavailable", Qt::CaseInsensitive));

  // Clicking "Show all local stations" clears ONLY Heard Me while preserving CQ/Ready.
  showLocalBtn->click ();
  QVERIFY (!roster->heardMeOnly ());
  QVERIFY (roster->readyOnly ());
  QCOMPARE (roster->proxyModel ()->rowCount (), 1);
  QVERIFY (!noticeBar->isVisible ());

  widget.hide ();
  broker.finish ();
}

void TestCallRoster::workspaceKeepsOptedInRosterLiveUntilClosed ()
{
  using namespace fake_broker;
  Broker broker {{[] (Broker& br, Conn& c) {
    if (br.handshake (c)) br.listen (c, 30000);
  }}};
  broker.start_and_wait ();
  HeardByMqttShare share;
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings {dir.filePath ("settings.ini"), QSettings::IniFormat};
  ActiveStations widget {&settings, QFont {}};
  auto * roster = widget.callRoster ();
  widget.setMqttShare (&share);
  roster->setMqttOptions (fast (broker.port ()));
  widget.setStationContext ("W1AW", "FN31", "20m", "FT8", false);
  roster->setWorkspaceActive (false);
  widget.show ();
  roster->setWorkspaceActive (true);
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Off);
  QCOMPARE (share.active_connections (), 0);
  roster->setPskSpotsEnabled (true);
  QTRY_VERIFY_WITH_TIMEOUT (roster->mqtt ()->subscribed (), 5000);
  widget.hide ();
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Live);
  QCOMPARE (share.active_connections (), 1);
  widget.show ();
  QVERIFY (roster->mqtt ()->subscribed ());
  QCOMPARE (broker.connections (), 1);

  roster->setWorkspaceActive (false);
  QCOMPARE (share.active_connections (), 0);
  widget.setStationContext ("K1ABC", "FN42", "20m", "FT8", false);
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Idle);
  QVERIFY (!roster->mqtt ()->running ());
}

void TestCallRoster::sharedMqttFeedMatchesOrSeparatesByEndpoint ()
{
  using namespace fake_broker;
  qint64 const nowSec = QDateTime::currentSecsSinceEpoch ();

  Broker broker1 {{[nowSec] (Broker& br, Conn& c) {
    if (!br.handshake (c)) return;
    QJsonObject sp {{"sc", "W1AW"}, {"rc", "G3XYZ"}, {"md", "FT8"}, {"rp", -8},
                    {"f", 14074500.0}, {"t", double (nowSec)}, {"b", "20m"}};
    Broker::send (c, Broker::publish ("pskr/filter/v2/20m/FT8/W1AW/G3XYZ/FN31/IO91/291/223", json (sp)));
    br.listen (c, 4000);
  }, [] (Broker& br, Conn& c) {
    if (br.handshake (c)) br.listen (c, 4000);
  }}};
  Broker broker2 {{[] (Broker& br, Conn& c) {
    if (br.handshake (c)) br.listen (c, 4000);
  }}};
  broker1.start_and_wait ();
  broker2.start_and_wait ();

  HeardByMqttShare share;
  auto const opts1 = fast (broker1.port ());
  HeardByMqtt heardByClient {opts1};
  heardByClient.set_share (&share);
  QSignalSpy heardBySpots {&heardByClient, &HeardByMqtt::spot};
  heardByClient.start (HeardByMqtt::topic_for_sender ("W1AW"), "W1AW");
  QTRY_VERIFY_WITH_TIMEOUT (heardBySpots.count () >= 1, 3000);
  QCOMPARE (share.active_connections (), 1);
  QCOMPARE (broker1.connections (), 1);

  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);
  ActiveStations widget (&settings, QFont {});
  auto * roster = widget.callRoster ();
  CallRosterWidget::SpotTiming timing;
  timing.reconnectOnSilent = false;
  roster->setSpotTiming (timing);
  roster->setMqttOptions (opts1);
  widget.setMqttShare (&share);
  widget.setBandLookup ([] (quint64 hz) {
      return (hz >= 14000000ULL && hz <= 14350000ULL) ? QStringLiteral ("20m") : QString {};
    });
  widget.setStationContext ("W1AW", "FN31", "20m", "FT8", false);
  roster->setPskSpotsEnabled (true);
  widget.show ();

  // Matching endpoint shares the single existing connection.
  QTRY_VERIFY_WITH_TIMEOUT (roster->mqtt ()->subscribed (), 3000);
  QCOMPARE (share.active_connections (), 1);
  QCOMPARE (broker1.connections (), 1);

  // Resubscribing to a silent shared feed does not establish delivery.
  roster->mqtt ()->check_feed (100);
  QTRY_COMPARE_WITH_TIMEOUT (roster->spotFeedState (), CallRosterWidget::FeedState::Stalled, 3000);
  heardByClient.reconnect ();
  QVERIFY (!roster->mqtt ()->subscribed ());
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Stalled);
  QTRY_VERIFY_WITH_TIMEOUT (roster->mqtt ()->subscribed (), 3000);
  QCOMPARE (broker1.connections (), 2);
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Stalled);
  QVERIFY (roster->model ()->spotsFeedDegraded ());

  // Pointing Call Roster at a different endpoint opens a second distinct connection.
  roster->setMqttOptions (fast (broker2.port ()));
  QTRY_VERIFY_WITH_TIMEOUT (roster->mqtt ()->subscribed () && broker2.connections () == 1, 3000);
  QCOMPARE (roster->spotFeedState (), CallRosterWidget::FeedState::Live);
  QCOMPARE (share.active_connections (), 2);

  heardByClient.stop ();
  QCOMPARE (share.active_connections (), 1);
  widget.hide ();
  QCOMPARE (share.active_connections (), 0);
  broker1.finish ();
  broker2.finish ();
}

void TestCallRoster::decodeHighlightStyleFollowsThemeAndToggles ()
{
  Theme theme {*qApp};
  auto const font = qApp->font ();
  auto const restore = qScopeGuard ([&] {
    theme.apply (Theme::Id::Light, font);
    qApp->setStyleSheet ({});
  });

  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  theme.apply (Theme::Id::Light, font);
  ActiveStations widget (&settings, font);
  auto * roster = widget.callRoster ();
  auto * model = roster->model ();

  // Build an entry styled via DecodeHighlightingModel (simulating New DXCC)
  auto const items = DecodeHighlightingModel::default_items ();
  auto const resolved = DecodeHighlightingModel::resolve_colors (
    items, {DecodeHighlightingModel::Highlight::DXCC}, {}, {});
  auto const style = DecodeHighlightingModel::presentation (resolved);

  qint64 const nowMs = QDateTime::currentMSecsSinceEpoch ();
  auto entry = makeEntry ("SV9CVY", "CQ", -7, 1500, nowMs, "KM25", "Crete", true);
  entry.highlightStyle = style;
  Theme::TextStyle const senderStyle {{QColor {"#233d4d"}, QColor {"#ffffff"}}};
  entry.senderHighlightStyle = senderStyle;
  model->upsertDecode (entry);

  auto const lightExpected = Theme::renderText (style);
  QCOMPARE (model->data (model->index (0, CallRosterModel::Snr), Qt::BackgroundRole).value<QColor> (),
            lightExpected.background);
  auto const callIndex = model->index (0, CallRosterModel::Call);
  auto const senderExpected = Theme::renderText (senderStyle);
  QCOMPARE (callIndex.data (Qt::BackgroundRole).value<QColor> (), senderExpected.background);
  QCOMPARE (callIndex.data (Qt::ForegroundRole).value<QColor> (), senderExpected.foreground);

  // Switching to NightRed adapts the row color cleanly without non-red channels.
  theme.apply (Theme::Id::NightRed, font);
  widget.refreshThemeColors ();
  auto const nightBg = model->data (model->index (0, CallRosterModel::Call), Qt::BackgroundRole).value<QColor> ();
  auto const nightFg = model->data (model->index (0, CallRosterModel::Call), Qt::ForegroundRole).value<QColor> ();
  QVERIFY (nightBg.isValid () && nightBg.green () == 0 && nightBg.blue () == 0);
  QVERIFY (nightFg.isValid () && nightFg.green () == 0 && nightFg.blue () == 0);

  // Turning off Use Decode Highlight Colors falls back to pure-red CallRosterPalette in NightRed.
  roster->setUseDecodeHighlights (false);
  QVERIFY (!model->data (model->index (0, CallRosterModel::Call), Qt::BackgroundRole).isValid ());
  auto checkNightRedPure = [&] (int row, CallRosterModel::Column col) {
    auto const c = model->data (model->index (row, col), Qt::ForegroundRole).value<QColor> ();
    QVERIFY (c.isValid () && c.red () > 0 && c.green () == 0 && c.blue () == 0);
  };
  auto fallbackEntity = makeEntry ("JA1ENT", "CQ", -8, 1300, nowMs, "PM95", "Japan", true);
  fallbackEntity.workedDxccOnBandKnown = true;
  auto fallbackGrid = makeEntry ("DL2GRD", "CQ", -6, 1400, nowMs, "JO62", "Germany", true);
  fallbackGrid.workedDxccOnBandKnown = true;
  fallbackGrid.workedDxccOnBand = true;
  fallbackGrid.workedGridOnBandKnown = true;
  auto fallbackWorked = makeEntry ("W1WRK", "CQ", -2, 1600, nowMs, "FN31", "United States", true);
  fallbackWorked.workedCallOnBand = true;
  model->upsertDecode (fallbackEntity);
  model->upsertDecode (fallbackGrid);
  model->upsertDecode (fallbackWorked);
  checkNightRedPure (1, CallRosterModel::Call);
  checkNightRedPure (2, CallRosterModel::Call);
  checkNightRedPure (3, CallRosterModel::Call);

  // Turning back on restores decode highlight. Refreshing policy repaints the existing row.
  roster->setUseDecodeHighlights (true);
  QVERIFY (model->data (model->index (0, CallRosterModel::Call), Qt::BackgroundRole).isValid ());
  model->refreshPresentation ([] (CallRosterEntry& decoded) {
    decoded.highlightStyle.reset ();
    decoded.senderHighlightStyle.reset ();
  });
  QVERIFY (!model->data (model->index (0, CallRosterModel::Call), Qt::BackgroundRole).isValid ());
}

void TestCallRoster::accessibilityTextAndKeyboardShortcuts ()
{
  QTemporaryDir dir;
  QVERIFY (dir.isValid ());
  QSettings settings (dir.filePath ("settings.ini"), QSettings::IniFormat);

  ActiveStations widget (&settings, QFont {});
  auto * roster = widget.callRoster ();
  auto * model = roster->model ();
  auto * table = roster->tableView ();

  roster->setPskSpotsEnabled (true);
  model->setActiveContext (QStringLiteral ("20m"), QStringLiteral ("FT8"));

  qint64 const now = QDateTime::currentMSecsSinceEpoch ();
  auto caller = makeEntry ("JA1XYZ", "W1AW -12", -8, 1245, now, "PM95", "Japan", true);
  caller.callable = true;
  caller.directedToMe = true;
  caller.workedDxccOnBandKnown = true;
  caller.workedDxccOnBand = false;
  caller.workedGridOnBandKnown = true;
  caller.workedGridOnBand = false;
  caller.wantedRuleNames = QStringList {QStringLiteral ("Island")};
  caller.lotwUser = true;
  model->upsertDecode (caller, now);

  HeardByReport sp;
  sp.sender = QStringLiteral ("W1AW");
  sp.receiver = QStringLiteral ("JA1XYZ");
  sp.snr = +2;
  sp.when = (now / 1000) - 30;
  sp.mode = QStringLiteral ("FT8");
  model->recordSpot (sp, QStringLiteral ("20m"));
  model->tick (now);

  auto b4 = makeEntry ("VE3JKL", "CQ", +4, 650, now - 5000, "FN03", "Canada", true);
  b4.workedCallOnBand = true;
  model->upsertDecode (b4, now);

  QCOMPARE (model->index (0, CallRosterModel::Calling).data (Qt::AccessibleTextRole).toString (),
            QString ("Calling you, W1AW -12"));
  QCOMPARE (model->index (0, CallRosterModel::Dxcc).data (Qt::AccessibleTextRole).toString (),
            QString ("Japan, new DXCC on band"));
  QCOMPARE (model->index (0, CallRosterModel::Grid).data (Qt::AccessibleTextRole).toString (),
            QString ("PM95, new grid on band"));
  QCOMPARE (model->index (0, CallRosterModel::Spot).data (Qt::AccessibleTextRole).toString (),
            QString ("Heard you at +2 dB, less than 1 minute ago"));
  QVERIFY (model->index (1, CallRosterModel::Spot).data (Qt::AccessibleTextRole).toString ().isEmpty ());
  QCOMPARE (model->index (0, CallRosterModel::Status).data (Qt::AccessibleTextRole).toString (),
            QString ("Wanted Island, LoTW"));
  QCOMPARE (model->index (1, CallRosterModel::Call).data (Qt::AccessibleTextRole).toString (),
            QString ("VE3JKL, worked before"));
  QCOMPARE (model->index (1, CallRosterModel::Status).data (Qt::AccessibleTextRole).toString (),
            QString ("Worked before"));

  auto * filterEdit = roster->findChild<QLineEdit *> ("callRosterFilterEdit");
  auto * closeBar = roster->findChild<QToolButton *> ("callRosterCloseFilterBar");
  auto * ageSpin = roster->findChild<QSpinBox *> ("callRosterAgeSpinBox");
  auto * callBtn = roster->findChild<QPushButton *> ("callRosterCallButton");
  auto * pskBtn = roster->findChild<QToolButton *> ("callRosterPskStatus");
  auto * showLocalBtn = roster->findChild<QPushButton *> ("callRosterShowLocalButton");
  auto * countLabel = roster->findChild<QLabel *> ("callRosterCountLabel");
  QVERIFY (filterEdit && closeBar && ageSpin && callBtn && pskBtn && showLocalBtn && countLabel);
  QVERIFY (!filterEdit->accessibleName ().isEmpty ());
  QVERIFY (!closeBar->accessibleName ().isEmpty ());
  QVERIFY (!ageSpin->accessibleName ().isEmpty ());
  QVERIFY (!pskBtn->accessibleName ().isEmpty ());
  QCOMPARE (pskBtn->focusPolicy (), Qt::StrongFocus);
  QCOMPARE (showLocalBtn->focusPolicy (), Qt::StrongFocus);
  QVERIFY (!countLabel->accessibleName ().isEmpty ());
  roster->setPskSpotsEnabled (false);

  widget.show ();
  QVERIFY (QTest::qWaitForWindowExposed (&widget));
  table->selectRow (0);
  QVERIFY (callBtn->accessibleDescription ().contains ("JA1XYZ"));

  // Escape in filterEdit clears search text first, then returns focus to the table.
  roster->setQuickFilterBarVisible (true);
  filterEdit->setFocus ();
  filterEdit->setText ("JA1");
  QTest::keyClick (filterEdit, Qt::Key_Escape);
  QVERIFY (filterEdit->text ().isEmpty ());
  QTest::keyClick (filterEdit, Qt::Key_Escape);
  QVERIFY (table->hasFocus ());
  widget.hide ();
}

QTEST_MAIN (TestCallRoster)
#include "test_call_roster.moc"
