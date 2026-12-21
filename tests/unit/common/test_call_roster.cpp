// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include <QApplication>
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
#include <QTableView>
#include <QTemporaryDir>
#include <QToolButton>
#include <QWidget>

#include "models/CallRosterModel.hpp"
#include "models/CallRosterProxyModel.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "widgets/CallRosterWidget.hpp"
#include "widgets/Theme.hpp"
#include "widgets/activeStations.h"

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
  void dockReadinessIsWindowGuards ();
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
  auto * countLabel = roster->findChild<QLabel *> ("callRosterCountLabel");
  QVERIFY (filterEdit && closeBar && ageSpin && callBtn && countLabel);
  QVERIFY (!filterEdit->accessibleName ().isEmpty ());
  QVERIFY (!closeBar->accessibleName ().isEmpty ());
  QVERIFY (!ageSpin->accessibleName ().isEmpty ());
  QVERIFY (!countLabel->accessibleName ().isEmpty ());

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
