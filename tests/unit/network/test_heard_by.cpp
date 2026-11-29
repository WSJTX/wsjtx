// Tests for HeardByModel: a row for every spot, the same spot from two sources, filters, expiry, limits.
#include <QSet>
#include <QSignalSpy>
#include <QtTest>

#include "Network/HeardByReport.hpp"
#include "models/HeardByModel.hpp"

namespace
{
  using S = HeardByReport::Source;

  HeardByReport report (QString const& rx, qint64 when, quint64 f, int snr,
                        QString const& mode = "FT8", QString const& grid = "IN94")
  {
    HeardByReport r;
    r.receiver = rx; r.locator = grid; r.mode = mode; r.frequency = f; r.snr = snr; r.when = when;
    r.id = HeardByReport::id_of (rx, when, f);
    return r;
  }

  HeardByReport spot (QString const& sender, QString const& sender_grid, QString const& rx, QString const& rx_grid,
                      S source, qint64 when, QString const& mode, quint64 f = 144120478, int snr = -10)
  {
    HeardByReport r;
    r.sender = sender; r.sender_grid = sender_grid; r.receiver = rx; r.locator = rx_grid; r.source = source;
    r.when = when; r.mode = mode; r.frequency = f; r.snr = snr;
    r.id = HeardByReport::id_of (rx, when, f, sender + mode + QString::number (int (source)));
    return r;
  }

  QString band_of (quint64 f)
  {
    return f > 144000000 && f < 148000000 ? "2m" : f > 10000000000ULL ? "3cm" : f > 2000000000ULL ? "13cm" : f > 14000000 && f < 14350000 ? "20m" : QString {};
  }

  qint64 constexpr now = 1795011000;
}

class TestHeardBy : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void model_has_a_row_for_every_spot_and_ignores_repeats ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "IN94" ? 1000.0 : -1.0;});
    m.set_bearing_to ([] (QString const& g) {return g == "IN94" ? 252.6 : -1.0;});
    QVERIFY (m.add_report (report ("F6BLP", now - 600, 10489541745ULL, 9)));
    QVERIFY (m.add_report (report ("F6BLP", now - 300, 10489541745ULL, 11)));
    QVERIFY (!m.add_report (report ("F6BLP", now - 300, 10489541745ULL, 11)));   // same report again
    QVERIFY (m.add_report (report ("DK3RW", now - 200, 2400041745ULL, 4, "FT8", "JO40")));
    QVERIFY (m.add_report (report ("F6BLP", now - 900, 10489541745ULL, 15)));   // an older one is a spot too
    m.refresh (now);
    QCOMPARE (m.rowCount (), 4);
    QCOMPARE (m.total (), 4);
    QCOMPARE (m.visible (0).receiver, QString {"DK3RW"});                        // newest first
    QCOMPARE (m.visible (1).snr, 11);
    QCOMPARE (m.visible (2).snr, 9);
    QCOMPARE (m.visible (3).snr, 15);
    QCOMPARE (m.visible (1).band, QString {"3cm"});
    QCOMPARE (m.index (1, HeardByModel::Distance).data ().toInt (), 1000);
    QCOMPARE (m.index (0, HeardByModel::Distance).data ().toString (), QString {});  // unknown grid
    QCOMPARE (m.index (1, HeardByModel::Ago).data ().toString (), QString {"5m"});
    // the bearing is rounded, with a degree sign; blank when unknown
    QCOMPARE (m.headerData (HeardByModel::Bearing, Qt::Horizontal, Qt::DisplayRole).toString (), QString {"Brg"});
    QCOMPARE (m.index (1, HeardByModel::Bearing).data ().toString (), QString::fromUtf8 ("253\xC2\xB0"));
    QCOMPARE (m.index (0, HeardByModel::Bearing).data ().toString (), QString {});
  }

  // 359.6 rounds to 360, which is north again: shown as 0, never 360; and a
  // new grid of ours gives new bearings.
  void bearing_wraps_and_follows_our_grid ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    double bearing = 359.6;
    m.set_bearing_to ([&bearing] (QString const&) {return bearing;});
    QVERIFY (m.add_report (report ("DK3RW", now - 60, 2400041745ULL, 4, "FT8", "JO40")));
    m.refresh (now);
    QCOMPARE (m.index (0, HeardByModel::Bearing).data ().toString (), QString::fromUtf8 ("0\xC2\xB0"));
    bearing = 90.0;                                      // our grid changed
    m.recompute_distances ();
    QCOMPARE (m.index (0, HeardByModel::Bearing).data ().toString (), QString::fromUtf8 ("90\xC2\xB0"));
  }

  void refresh_with_the_same_rows_does_not_reset_the_view ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (report ("A1AAA", now - 10, 14074000, 1));
    QSignalSpy resets {&m, &QAbstractItemModel::modelReset};
    QSignalSpy changes {&m, &QAbstractItemModel::dataChanged};
    m.refresh (now);
    QCOMPARE (resets.count (), 1);                    // a row appeared
    m.refresh (now + 1);
    QCOMPARE (resets.count (), 1);                    // same rows: updated in place
    QCOMPARE (changes.count (), 1);
  }

  void model_filters_by_mode_and_band ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (report ("A1AAA", now - 10, 14074000, 1, "FT8"));
    m.add_report (report ("B1BBB", now - 20, 14076000, 2, "Q65"));
    m.add_report (report ("C1CCC", now - 30, 10489541745ULL, 3, "FT8"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 3);
    m.set_filter ("FT8", "");
    QCOMPARE (m.rowCount (), 2);
    m.set_filter ("Q65A", "");                       // sub-mode letter follows the mode
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).receiver, QString {"B1BBB"});
    m.set_filter ("", "3cm");
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).receiver, QString {"C1CCC"});
    m.set_filter ("", "");
    QCOMPARE (m.rowCount (), 3);
    QCOMPARE (m.all_groups (), 3);
  }

  void model_drops_old_rows_and_clears ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (report ("OLD1", now - HeardByModel::keep_seconds - 60, 14074000, 1));
    m.add_report (report ("NEW1", now - 60, 14074000, 1));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).receiver, QString {"NEW1"});
    m.clear ();
    QCOMPARE (m.rowCount (), 0);
    QCOMPARE (m.total (), 0);
    QVERIFY (m.add_report (report ("NEW1", now - 60, 14074000, 1)));             // seen-set cleared too
  }

  // Clear lists nothing of what was listed; each source's reports up to its newest listed spot
  // are ignored (the spot's own time, not the time of the call), and a spot one source gave
  // alone is still matched when the other source reports it.
  void clear_through_newest_keeps_the_cleared_spots_out ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    auto const fresh = [] (HeardByReport r) {r.id = 0; return r;};        // so that the repeat check does not decide
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 300, "Q65"));
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 100, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    m.clear_through_newest ();
    QCOMPARE (m.rowCount (), 0);
    // what LiveCQ's next reply brings of the older spots does not come back
    QVERIFY (!m.add_report (fresh (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 300, "Q65-60B"))));
    QVERIFY (!m.add_report (fresh (spot ("K1ABC", "FN42", "SM5ABC", "JO89", S::LiveCq, now - 100, "Q65-60B"))));
    QVERIFY (!m.add_report (fresh (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 100, "Q65-60B"))));
    // each source has its own cutoff: PSK Reporter's is now - 300, so this one is new
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "OH2LIY", "KP20", S::PskReporter, now - 200, "Q65")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    // PSK Reporter's report of the spot LiveCQ gave alone, dated a little later: the same spot
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 100 + 13, "Q65")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);                                          // still only OH2LIY
    // a newer spot is listed
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 40, "Q65-60B")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    // clearing again with nothing new keeps the cutoffs
    m.clear_through_newest ();
    m.clear_through_newest ();
    QCOMPARE (m.rowCount (), 0);
    QVERIFY (!m.add_report (fresh (spot ("K1ABC", "FN42", "HB9ABC", "JN47", S::LiveCq, now - 45, "Q65-60B"))));
    QVERIFY (!m.add_report (fresh (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 50, "Q65-60B"))));
    // clear () forgets them
    m.clear ();
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 300, "Q65-60B")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
  }

  // The spots the list would show are all cleared, also those past the newest max_shown.
  void clear_through_newest_clears_the_spots_past_the_shown_ones_too ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_max_shown (1);
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 300, "Q65"));
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 100, "Q65"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    m.clear_through_newest ();
    QCOMPARE (m.rowCount (), 0);                       // the older spot does not move up
  }

  // Only what the chosen sources list is cleared and sets a cutoff.
  void clear_through_newest_leaves_a_source_that_is_not_chosen_alone ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_sources (false, true);                                    // LiveCQ only
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 30, "Q65"));    // held, not listed
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 200, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    m.clear_through_newest ();
    QCOMPARE (m.rowCount (), 0);
    // another receiver's LiveCQ spot dated after the one listed, before the hidden PSK spot
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 100, "Q65-60B")));
    m.set_sources (true, true);
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);                                    // it and the PSK spot, never listed before
    QCOMPARE (m.visible (0).receiver, QString {"DK3RW"});
  }

  // The other half of a merged spot, from a source that is not chosen, sets no cutoff.
  void the_hidden_half_of_a_merged_spot_sets_no_cutoff ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_sources (false, true);                                    // LiveCQ only
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 200, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 190, "Q65"));    // the same spot
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    m.clear_through_newest ();
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::PskReporter, now - 192, "Q65")));    // not the spot above
  }

  // A chosen source with nothing listed takes the other's cutoff: LiveCQ may not have been
  // asked yet when Clear is used, and its reply is the last hour.
  void a_source_with_nothing_listed_takes_the_cutoff_of_the_other ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 100, "Q65"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    m.clear_through_newest ();
    QVERIFY (!m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 150, "Q65-60B")));   // the hour before
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 40, "Q65-60B")));     // newer
    // a source that is not chosen takes it as well, for when it is chosen later
    HeardByModel n;
    n.set_band_of (band_of);
    n.set_sources (false, true);
    n.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 100, "Q65-60B"));
    n.refresh (now);
    n.clear_through_newest ();
    QVERIFY (!n.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 150, "Q65")));   // taken from LiveCQ's
    QVERIFY (n.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 40, "Q65")));
  }

  // The cutoff holds for a source chosen after Clear, and a spot held but hidden at Clear is not
  // a spot "listed since".
  void the_cutoff_holds_for_a_source_chosen_later_and_for_hidden_spots ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_sources (true, false);                                    // PSK Reporter alone
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 100, "Q65"));
    m.refresh (now);
    m.clear_through_newest ();
    m.set_sources (true, true);
    QVERIFY (!m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 150, "Q65-60B")));   // LiveCQ's last hour
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 40, "Q65-60B")));
    // LiveCQ alone: a PSK Reporter spot held but not listed, then Clear
    HeardByModel n;
    n.set_band_of (band_of);
    n.set_sources (false, true);
    n.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 40, "Q65-60B"));
    n.add_report (spot ("K1ABC", "FN42", "OH2LIY", "KP20", S::PskReporter, now - 50, "Q65"));      // hidden
    n.refresh (now);
    n.clear_through_newest ();
    // LiveCQ's report of the hidden spot is dated within the cutoff: it was never listed, but it
    // is older than what was
    QVERIFY (!n.add_report (spot ("K1ABC", "FN42", "OH2LIY", "KP20", S::LiveCq, now - 60, "Q65-60B")));
    // the same for a hidden PSK Reporter half dated after the cutoff: it was held before Clear
    HeardByModel q;
    q.set_band_of (band_of);
    q.set_sources (false, true);
    auto const slot = now - 120;                                    // a minute boundary
    q.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot, "Q65-60B"));
    q.add_report (spot ("K1ABC", "FN42", "OH2LIY", "KP20", S::PskReporter, slot + 50, "Q65"));      // hidden
    q.refresh (now);
    q.clear_through_newest ();
    QVERIFY (!q.add_report (spot ("K1ABC", "FN42", "OH2LIY", "KP20", S::LiveCq, slot, "Q65-60B")));
    // spots a source choice hid that are no newer than the cutoffs do not come back with the source
    HeardByModel r;
    r.set_band_of (band_of);
    r.refresh (now);                                                // (the clock of these tests)
    r.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 900, "Q65-60B"));
    r.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 120, "Q65"));
    r.set_sources (true, false);
    r.refresh (now);
    QCOMPARE (r.rowCount (), 1);
    r.clear_through_newest ();
    r.set_sources (true, true);
    r.refresh (now);
    QCOMPARE (r.rowCount (), 0);
  }

  // ignored_since_clear says the same as add_report: the other half of a cleared spot that is not
  // dated within the cutoff is joined to it, and is not listed.
  void the_other_half_of_a_cleared_spot_is_not_listed ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    auto const slot = now - 120;                                    // a minute boundary
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 300, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, slot + 50, "Q65"));
    m.refresh (now);
    m.clear_through_newest ();                                      // LiveCQ's cutoff is now - 300
    HeardByReport twin = spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot, "Q65-60B");
    QVERIFY (m.ignored_since_clear (twin));
    QVERIFY (m.add_report (twin));                                  // joins the cleared spot
    m.refresh (now);
    QCOMPARE (m.rowCount (), 0);
  }

  // A spot dated ahead of the clock is cleared but sets no cutoff.
  void a_spot_dated_ahead_does_not_hide_the_ones_that_follow ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.refresh (now);
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now + 400, "Q65")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    m.clear_through_newest ();
    QCOMPARE (m.rowCount (), 0);
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 10, "Q65")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
  }

  // The once-a-second tick does not rebuild the list when nothing was added or expired: it
  // moves the Ago column on when a minute passes, and nothing else.
  void tick_rebuilds_only_for_new_spots_or_expiry ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 100, "Q65"));
    m.tick (now);                                                   // the added spot: rebuilt
    QCOMPARE (m.rowCount (), 1);
    QSignalSpy resets {&m, &QAbstractItemModel::modelReset};
    QSignalSpy changes {&m, &QAbstractItemModel::dataChanged};
    m.tick (now + 5);                                               // same minute (100 s ago, then 105 s)
    QCOMPARE (changes.count () + resets.count (), 0);
    m.tick (now + 25);                                              // 125 s: the minute moved
    QCOMPARE (resets.count (), 0);
    QCOMPARE (changes.count (), 1);
    QCOMPARE (changes.at (0).at (0).toModelIndex ().column (), int (HeardByModel::Ago));
    QCOMPARE (changes.at (0).at (1).toModelIndex ().column (), int (HeardByModel::Ago));
    QCOMPARE (m.data (m.index (0, HeardByModel::Ago), Qt::DisplayRole).toString (), QString {"2m"});
    // a spot added: the next tick rebuilds
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now + 20, "Q65"));
    m.tick (now + 26);
    QCOMPARE (m.rowCount (), 2);
    // the other source's report of a listed spot changes its row at the next tick
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now + 10, "Q65-60B")));
    m.tick (now + 27);
    QCOMPARE (m.visible (0).mode, QString {"Q65-60B"});
    // a spot expires: the tick drops it
    m.tick (now - 100 + HeardByModel::keep_seconds + 1);
    QCOMPARE (m.rowCount (), 1);
  }

  // LiveCQ dates a Q65-60 spot at its slot's start; a legacy PSK Reporter client dates it at the
  // decode, some 50 s later: the slot decides, whichever order the reports come in.
  void a_q65_60_spot_is_matched_on_its_slot_not_on_the_time ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    auto const slot = now - 120;                                    // a minute boundary
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot, "Q65-60B")));
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot + 60, "Q65-60B")));
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, slot + 55, "Q65")));    // the first slot's
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, slot + 110, "Q65")));   // the second's
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);                                    // not four, and not the first twin on the second slot
    // the other order: PSK Reporter first
    HeardByModel n;
    n.set_band_of (band_of);
    QVERIFY (n.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, slot + 50, "Q65")));
    QVERIFY (n.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot, "Q65-60B")));
    n.refresh (now);
    QCOMPARE (n.rowCount (), 1);
    // another slot is another spot
    QVERIFY (n.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot + 60, "Q65-60B")));
    n.refresh (now);
    QCOMPARE (n.rowCount (), 2);
    // a slow machine dates the decode a few seconds into the next slot: still the slot's spot,
    // but not later than late_decode_seconds
    HeardByModel p;
    p.set_band_of (band_of);
    int const late = HeardByModel::late_decode_seconds;
    QCOMPARE (late, 5);                                             // (the tests below stand on it)
    QVERIFY (p.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot, "Q65-60B")));
    QVERIFY (p.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, slot + 60 + late - 1, "Q65")));
    p.refresh (now);
    QCOMPARE (p.rowCount (), 1);
    HeardByModel q;                                                 // too late: the next slot's own
    q.set_band_of (band_of);
    QVERIFY (q.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, slot, "Q65-60B")));
    QVERIFY (q.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, slot + 60 + late, "Q65")));
    q.refresh (now);
    QCOMPARE (q.rowCount (), 2);
    // the period comes from the mode name
    struct {char const * mode; char const * psk_mode; int period;} const modes[] = {
      {"JT65B", "JT65", 60}, {"Q65-15C", "Q65", 15}, {"Q65-30A", "Q65", 30}, {"Q65-120D", "Q65", 120}
      , {"Q65-300E", "Q65", 300}};
    for (auto const& md : modes)
      {
        auto const start = now - now % 3600 - 3600;                 // on every one's slot boundary
        HeardByModel a;
        a.set_band_of (band_of);
        QVERIFY (a.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, start, md.mode)));
        QVERIFY (a.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, start + md.period - 1, md.psk_mode)));
        a.refresh (now);
        QVERIFY2 (1 == a.rowCount (), md.mode);                     // the decode at the end of the slot
        HeardByModel b;
        b.set_band_of (band_of);
        QVERIFY (b.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, start, md.mode)));
        QVERIFY (b.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, start + md.period + late, md.psk_mode)));
        b.refresh (now);
        QVERIFY2 (2 == b.rowCount (), md.mode);                     // the next slot's
      }
  }

  // The other source's report of a spot listed since Clear joins it even when it is dated within
  // that source's cutoff (LiveCQ dates a spot at its period's start, before PSK Reporter's decode).
  void a_twin_within_the_cutoff_joins_a_spot_listed_since_clear ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 100, "Q65"));    // PSK cutoff now - 100
    m.add_report (spot ("K1ABC", "FN42", "G4XYZ", "IO91", S::LiveCq, now - 60, "Q65-60B"));      // LiveCQ cutoff now - 60
    m.refresh (now);
    m.clear_through_newest ();
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 50, "Q65")));
    HeardByReport twin = spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 60, "Q65-60B");   // its slot start
    QVERIFY (!m.ignored_since_clear (twin));
    QVERIFY (m.add_report (twin));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).mode, QString {"Q65-60B"});                // LiveCQ's details joined it
    // a report that is no spot's twin is still ignored, and is not counted as one
    HeardByReport other = spot ("K1ABC", "FN42", "OH2LIY", "KP20", S::LiveCq, now - 70, "Q65-60B");
    QVERIFY (m.ignored_since_clear (other));
    QVERIFY (!m.add_report (other));
  }

  // A report is not hidden by a cleared spot when a listed one fits.
  void a_listed_spot_is_matched_before_a_cleared_one ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 100, "Q65"));    // (no period: the 20 s rule)
    m.refresh (now);
    m.clear_through_newest ();                                          // cutoffs now - 100
    // a listed LiveCQ-only spot 15 s later, then PSK Reporter's report between the two
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::LiveCq, now - 85, "Q65")));
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "F6BLP", "IN94", S::PskReporter, now - 94, "Q65")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    m.set_sources (true, false);                                        // PSK Reporter only: shows a spot it reported
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);                                        // it joined the listed spot (gap 9), not the cleared (gap 6)
    QCOMPARE (m.visible (0).when, now - 94);
  }

  void the_same_spot_from_both_sources_is_one_spot_and_livecq_details_win ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    // PSK Reporter first (mode "Q65"), then LiveCQ 10 s apart ("Q65-60B", sender grid)
    QVERIFY (m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 100, "Q65")));
    QVERIFY (m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12XX", S::LiveCq, now - 110, "Q65-60B")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.total (), 1);
    QCOMPARE (m.visible (0).mode, QString {"Q65-60B"});
    QCOMPARE (m.visible (0).sender_grid, QString {"FN04"});
    QVERIFY (S::LiveCq == m.visible (0).source);
    QCOMPARE (m.visible (0).when, now - 100);                                    // the later time is kept
    // each source matches a spot once: another PSK Reporter report near it is another spot
    QVERIFY (m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 105, "Q65")));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.visible (0).mode, QString {"Q65-60B"});                          // the newest spot's details
    // a minute later it is another spot, from either source
    QVERIFY (m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12XX", S::LiveCq, now - 40, "Q65-60B")));
    QVERIFY (m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now + 20, "Q65")));
    // another receiver or sender is another group
    QVERIFY (m.add_report (spot ("VE3WY", "FN04", "DK3RW", "JO40", S::LiveCq, now - 40, "Q65-60B")));
    QVERIFY (m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 40, "Q65-60B")));
    m.refresh (now + 30);
    QCOMPARE (m.rowCount (), 6);
    QCOMPARE (m.total (), 6);
  }

  // PSK Reporter uploads in batches, so its copies of older spots come after LiveCQ has moved on
  void a_late_batch_from_the_other_source_is_not_counted_again ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 180, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 120, "Q65-60B"));
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 180, "Q65"));   // the older one
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 120, "Q65"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.total (), 2);
    // and the other way round, LiveCQ's reply being newest first
    m.add_report (spot ("K1ABC", "", "W9IP", "FN12", S::PskReporter, now - 180, "Q65"));
    m.add_report (spot ("K1ABC", "", "W9IP", "FN12", S::PskReporter, now - 120, "Q65"));
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 120, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 180, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.total (), 4);
    QCOMPARE (m.rowCount (), 4);
  }

  void spots_of_one_source_are_all_kept_whether_close_together_or_old ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    // two reports of one source 10 s apart (FT8 is 15 s) are two spots
    m.add_report (spot ("K1ABC", "", "W9IP", "FN12", S::PskReporter, now - 110, "FT8"));
    m.add_report (spot ("K1ABC", "", "W9IP", "FN12", S::PskReporter, now - 100, "FT8"));
    // an old LiveCQ spot is another spot, and the newer ones keep their details
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 1100, "FT8"));
    m.add_report (spot ("K1ABC", "", "W9IP", "FN12", S::PskReporter, now - 50, "FT8"));   // no grid
    m.refresh (now);
    QCOMPARE (m.rowCount (), 4);
    QCOMPARE (m.visible (0).when, now - 50);
    QCOMPARE (m.visible (0).sender_grid, QString {"FN42"});                      // the group's grid fills a gap
    // asking LiveCQ again for the same hour adds nothing
    auto again = spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 1100, "FT8");
    again.id = 0;                                                                // (not caught by its id)
    QVERIFY (!m.add_report (again));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 4);
    QCOMPARE (m.total (), 4);
  }

  // LiveCQ's copy of an older spot must not put its details over a newer spot's
  void an_older_copy_does_not_overwrite_the_newer_spot_and_a_grid_gets_a_distance ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "FN04" ? 500.0 : -1.0;});
    auto old_spot = spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 300, "Q65");
    old_spot.snr = -20;
    auto new_spot = spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 240, "Q65");
    new_spot.snr = -12;
    m.add_report (old_spot);
    m.add_report (new_spot);
    // LiveCQ, newest first; its newer spot has no grid, the older one has
    auto lc_new = spot ("VE3WY", "", "W9IP", "FN12", S::LiveCq, now - 240, "Q65-60B");
    lc_new.snr = -13;
    auto lc_old = spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 300, "Q65-60B");
    lc_old.snr = -21;
    m.add_report (lc_new);
    m.add_report (lc_old);
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.visible (0).snr, -13);                                           // the newer spot's, not the older one's
    QCOMPARE (m.visible (0).when, now - 240);
    QCOMPARE (m.visible (1).snr, -21);
    QCOMPARE (m.visible (0).sender_grid, QString {"FN04"});                      // the group's grid fills the gap
    QCOMPARE (m.visible (0).distance, 500.0);
    QCOMPARE (m.visible (1).distance, 500.0);
  }

  // a rover: each spot has the distance of the grid it was heard from
  void each_spot_has_the_distance_of_its_own_grid ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "FN20" ? 100.0 : g == "FN31" ? 200.0 : -1.0;});
    m.add_report (spot ("K1ROV", "FN20", "W9IP", "FN12", S::LiveCq, now - 120, "Q65-60B"));
    m.add_report (spot ("K1ROV", "FN31", "W9IP", "FN12", S::LiveCq, now - 60, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.visible (0).sender_grid, QString {"FN31"});
    QCOMPARE (m.visible (0).distance, 200.0);
    QCOMPARE (m.visible (1).sender_grid, QString {"FN20"});
    QCOMPARE (m.visible (1).distance, 100.0);
  }

  void a_grid_from_the_other_source_gets_a_distance ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "FN04" ? 500.0 : -1.0;});
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::LiveCq, now - 100, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::PskReporter, now - 100, "Q65"));    // the feed's "sl"
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).sender_grid, QString {"FN04"});
    QCOMPARE (m.visible (0).distance, 500.0);
  }

  void the_same_spot_window_ends_after_same_spot_seconds ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    int const w = HeardByModel::same_spot_seconds;
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 1000, "Q65"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 1000 + w, "Q65"));      // the same spot (a mode whose period is unknown)
    m.add_report (spot ("K2ZZ", "", "W9IP", "FN12", S::PskReporter, now - 1000, "Q65"));
    m.add_report (spot ("K2ZZ", "FN20", "W9IP", "FN12", S::LiveCq, now - 1000 + w + 1, "Q65"));   // one second too far
    m.refresh (now);
    QCOMPARE (m.rowCount (), 3);                                                 // VE3WY once, K2ZZ twice
  }

  void the_nearest_unmatched_spot_is_the_match ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 110, "Q65"));
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 100, "Q65"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 98, "Q65-60B"));    // nearest: -100
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 112, "Q65-60B"));   // nearest left: -110
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.total (), 2);
    QCOMPARE (m.visible (0).when, now - 98);                                     // -100 with -98
    QCOMPARE (m.visible (1).when, now - 110);                                    // -110 with -112 (the later of the two)
  }

  void spots_older_than_six_hours_go_but_the_newer_ones_stay ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - HeardByModel::keep_seconds - 600, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 60, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).when, now - 60);
  }

  void the_most_spots_kept_for_a_group_are_the_newest_whatever_the_order ()
  {
    for (bool newest_first : {true, false})
      {
        HeardByModel m;
        m.set_max_shown (1000000);
        m.set_band_of (band_of);
        int const n = HeardByModel::max_spots + 20;                              // 20 s apart: within 6 hours
        for (int i = 0; i < n; ++i)
          m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 20 * (newest_first ? i : n - 1 - i), "Q65-60B"));
        m.refresh (now);
        QCOMPARE (m.rowCount (), int (HeardByModel::max_spots));
        QCOMPARE (m.visible (0).when, now);
        QCOMPARE (m.visible (m.rowCount () - 1).when, now - 20 * (HeardByModel::max_spots - 1));
      }
  }

  void a_full_list_makes_room_for_a_newer_group_but_not_for_an_older_one ()
  {
    HeardByModel m;
    m.set_max_shown (1000000);
    m.set_band_of (band_of);
    for (int i = 0; i < HeardByModel::max_groups; ++i)
      m.add_report (spot (QString {"S%1"}.arg (i), "", "W9IP", "FN12", S::PskReporter, now - 1000 + i % 500, "Q65"));
    m.refresh (now);
    QCOMPARE (m.all_groups (), int (HeardByModel::max_groups));
    auto const old_spot = spot ("OLD", "", "W9IP", "FN12", S::PskReporter, now - 5000, "Q65");
    QVERIFY (!m.add_report (old_spot));                                          // older than all: not kept
    QCOMPARE (m.all_groups (), int (HeardByModel::max_groups));
    QVERIFY (m.add_report (spot ("NEW", "", "W9IP", "FN12", S::PskReporter, now, "Q65")));
    QCOMPARE (m.all_groups (), int (HeardByModel::max_groups));
    m.refresh (now);
    QSet<QString> senders;
    for (int i = 0; i < m.rowCount (); ++i) senders << m.visible (i).sender;
    QVERIFY (senders.contains ("NEW"));
    QVERIFY (senders.contains ("S499"));                                         // heard at now - 501: stays
    int oldest_left = 0;                                                         // heard at now - 1000: one made room
    for (auto const& s : {"S0", "S500", "S1000", "S1500"}) oldest_left += senders.contains (s);
    QCOMPARE (oldest_left, 3);
    // the refused spot was not remembered as seen: it is accepted once there is room
    m.refresh (now + HeardByModel::keep_seconds + 10);
    QCOMPARE (m.all_groups (), 0);
    QVERIFY (m.add_report (old_spot));
  }

  void a_report_dated_well_ahead_is_not_kept ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.refresh (now);
    QVERIFY (!m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::PskReporter, now + 3600, "Q65")));
    QCOMPARE (m.all_groups (), 0);
    QVERIFY (m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::PskReporter, now + 20, "Q65")));
    QCOMPARE (m.all_groups (), 1);
  }

  void a_receiver_call_is_spelled_alike_from_both_sources ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "", " w9ip ", "FN12", S::PskReporter, now - 100, "Q65"));
    m.add_report (spot ("VE3WY", "FN04", "<W9IP>", "FN12", S::LiveCq, now - 100, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.total (), 1);
    QCOMPARE (m.visible (0).receiver, QString {"W9IP"});
  }

  void the_source_choice_picks_spots_and_their_own_details ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    // CX9BT heard by DL6ZG: LiveCQ has three spots, PSK Reporter the middle one (with its own dB, mode, MHz)
    m.add_report (spot ("CX9BT", "GF15", "DL6ZG", "JO21", S::LiveCq, now - 60, "Q65-60C", 144120478, -10));
    m.add_report (spot ("CX9BT", "GF15", "DL6ZG", "JO21", S::LiveCq, now - 175, "Q65-60C", 144120478, -10));
    m.add_report (spot ("CX9BT", "GF15", "DL6ZG", "JO21", S::LiveCq, now - 300, "Q65-60C", 144120478, -10));
    m.add_report (spot ("CX9BT", "", "DL6ZG", "JO21", S::PskReporter, now - 170, "Q65", 144120999, -30));
    m.add_report (spot ("CX9BT", "", "DL6ZG", "JO21", S::PskReporter, now - 400, "Q65", 144120999, -31));   // PSK Reporter only
    m.add_report (spot ("CX9BT", "GF15", "PA0TBR", "JO21", S::LiveCq, now - 60, "Q65-60C"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 5);                                                 // the shared spot once
    QCOMPARE (m.visible (2).mode, QString {"Q65-60C"});                          // shared: LiveCQ's details
    QCOMPARE (m.visible (2).when, now - 170);                                    // and the later of the two times
    QVERIFY (S::LiveCq == m.visible (2).source);
    QVERIFY (S::PskReporter == m.visible (4).source);                            // PSK Reporter's own, with both chosen
    m.set_sources (true, false);
    QCOMPARE (m.rowCount (), 2);                                                 // the shared one and the PSK Reporter only
    QCOMPARE (m.visible (0).when, now - 170);                                    // PSK Reporter's own time for it
    QVERIFY (S::PskReporter == m.visible (0).source);
    QCOMPARE (m.visible (0).snr, -30);
    QCOMPARE (m.visible (0).mode, QString {"Q65"});
    QCOMPARE (m.visible (0).frequency, quint64 {144120999});
    QCOMPARE (m.visible (1).when, now - 400);                                    // the PSK Reporter only spot, as it gave it
    QCOMPARE (m.visible (1).snr, -31);
    QCOMPARE (m.visible (1).mode, QString {"Q65"});
    QCOMPARE (m.visible (1).frequency, quint64 {144120999});
    m.set_sources (false, true);
    QCOMPARE (m.rowCount (), 4);
    QVERIFY (S::LiveCq == m.visible (3).source);
    QCOMPARE (m.visible (2).snr, -10);
    QCOMPARE (m.visible (2).when, now - 175);                                    // LiveCQ's own time for it, not the later of the two
    m.set_sources (false, false);
    QCOMPARE (m.rowCount (), 0);
    m.set_sources (true, true);
    QCOMPARE (m.rowCount (), 5);
  }

  // a LiveCQ spot that matches a PSK Reporter one changes the row in place: same count, no reset
  void a_matching_report_from_the_other_source_updates_the_row_in_place ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "", "W9IP", "FN12", S::PskReporter, now - 100, "Q65", 144120999, -30));
    m.refresh (now);
    QSignalSpy resets {&m, &QAbstractItemModel::modelReset};
    QSignalSpy changed {&m, &QAbstractItemModel::dataChanged};
    QVERIFY (m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 95, "Q65-60B", 144120478, -12)));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (resets.count (), 0);
    QVERIFY (changed.count () >= 1);
    QCOMPARE (m.visible (0).snr, -12);
    QCOMPARE (m.visible (0).mode, QString {"Q65-60B"});
  }

  // receivers may give 8 or 10 characters of locator
  void a_ten_character_receiver_locator_is_kept ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return "FN20xr45ab" == g ? 1234.0 : -1.0;});
    m.set_my_call ("K1ABC");                                     // our own spots are measured to the receiver
    m.add_report (spot ("K1ABC", "", "W9IP", "FN20xr45ab", S::PskReporter, now - 100, "Q65"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).locator, QString {"FN20xr45ab"});
    QCOMPARE (m.visible (0).distance, 1234.0);
  }

  // a rover's own spots: the distance is to the receiver whichever grid we were in
  void our_own_spots_from_several_grids_are_all_measured_to_the_receiver ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "JO40" ? 7000.0 : g == "FN20" ? 1.0 : g == "FN31" ? 2.0 : -1.0;});
    m.set_my_call ("K1ABC");
    m.add_report (spot ("K1ABC", "FN20", "DK3RW", "JO40", S::LiveCq, now - 120, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN31", "DK3RW", "JO40", S::LiveCq, now - 60, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.visible (0).distance, 7000.0);
    QCOMPARE (m.visible (1).distance, 7000.0);
  }

  void a_report_refused_for_its_date_is_accepted_when_the_clock_has_caught_up ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.refresh (now);
    auto const ahead = spot ("VE3WY", "FN04", "W9IP", "FN12", S::PskReporter, now + 3600, "Q65");
    QVERIFY (!m.add_report (ahead));
    m.refresh (now + 3600);
    QVERIFY (m.add_report (ahead));                                              // the same report: not remembered as seen
    QCOMPARE (m.all_groups (), 1);
    QVERIFY (!m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::PskReporter, 0, "Q65")));   // no time
    QCOMPARE (m.all_groups (), 1);
  }

  // LiveCQ posts "--" when a decode has no grid
  void a_no_grid_placeholder_is_not_a_grid ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "FN42" ? 300.0 : -1.0;});
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::PskReporter, now - 100, "Q65"));
    m.add_report (spot ("K1ABC", "--", "W9IP", "FN12", S::LiveCq, now - 100, "Q65-60B"));    // the same spot
    m.add_report (spot ("K1ABC", "--", "W9IP", "FN12", S::LiveCq, now - 40, "Q65-60B"));     // a later one, no grid
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.visible (0).sender_grid, QString {"FN42"});                      // the group's, not "--"
    QCOMPARE (m.visible (1).sender_grid, QString {"FN42"});
    QCOMPARE (m.visible (0).distance, 300.0);
  }

  // ... and as the receiver's locator: our own spots measure to the receiver
  void a_no_grid_placeholder_as_the_receivers_locator_has_no_distance ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_my_call ("K1ABC");
    m.set_distance_to ([] (QString const&) {return 500.0;});            // answers for anything, even "--"
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "--", S::LiveCq, now - 100, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 90, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    QCOMPARE (m.visible (0).distance, 500.0);                           // JO40
    QCOMPARE (m.visible (1).distance, -1.0);                            // "--"
  }

  void a_group_forgets_the_grid_of_a_spot_that_has_expired ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "FN20" ? 100.0 : -1.0;});
    m.add_report (spot ("K1ROV", "FN20", "W9IP", "FN12", S::LiveCq, now - HeardByModel::keep_seconds - 600, "Q65-60B"));
    m.add_report (spot ("K1ROV", "--", "W9IP", "FN12", S::LiveCq, now - 60, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).sender_grid, QString {});
    QCOMPARE (m.visible (0).distance, -1.0);
  }

  void only_the_newest_rows_are_listed ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    for (int i = 0; i < HeardByModel::max_shown + 100; ++i)
      m.add_report (spot (QString {"S%1"}.arg (i), "FN04", "W9IP", "FN12", S::PskReporter, now - 1000 + i, "Q65"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), int (HeardByModel::max_shown));
    QCOMPARE (m.all_groups (), HeardByModel::max_shown + 100);                   // all are kept
    QCOMPARE (m.visible (0).sender, QString {"S299"});                           // the newest
    QCOMPARE (m.visible (HeardByModel::max_shown - 1).sender, QString {"S100"});
    m.set_max_shown (50);
    QCOMPARE (m.rowCount (), 50);
    QCOMPARE (m.visible (49).sender, QString {"S250"});
    m.set_max_shown (1000000);
    QCOMPARE (m.rowCount (), HeardByModel::max_shown + 100);
  }

  // the keep time can be shortened (LiveCQView holds one hour)
  void spots_older_than_the_keep_time_are_dropped ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_keep_seconds (3600);
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 1800, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 3000, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 2);
    m.refresh (now + 1000);                                                        // the older is now 4000 s old
    QCOMPARE (m.rowCount (), 1);
    m.refresh (now + 3000);
    QCOMPARE (m.rowCount (), 0);
  }

  void the_list_can_be_limited_to_one_sender_and_to_wanted_calls ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 100, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 90, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 30, "JT65B"));   // JT65: another group
    m.refresh (now);
    QCOMPARE (m.rowCount (), 3);
    m.add_report (spot ("", "", "G4XYZ", "IO91", S::PskReporter, now - 20, "Q65"));   // no sender: taken as ours
    m.refresh (now);
    QCOMPARE (m.rowCount (), 4);
    m.set_only_sender (" k1abc ");
    QCOMPARE (m.rowCount (), 2);
    m.set_only_sender ({});
    QCOMPARE (m.rowCount (), 4);
    // wanted: the predicate gets the call and the band of the group
    QStringList asked;
    m.set_only_wanted ([&asked] (QString const& call, QString const& band) {
        asked << call + "@" + band;
        return call == "VE3WY";
      });
    QCOMPARE (m.rowCount (), 3);                                                 // VE3WY twice and the one with no sender
    QVERIFY (asked.contains ("K1ABC@2m"));
    QCOMPARE (asked.count ("VE3WY@2m"), 1);                                      // two groups, one question
    m.set_only_wanted ({});
    QCOMPARE (m.rowCount (), 4);
    // band filter: another band is hidden
    m.set_filter ({}, QString {"70cm"});
    QCOMPARE (m.rowCount (), 0);
  }

  // LiveCQ's own sked frequency, audio offset and dT are carried to the row as given, and a column's title can be set.
  void livecqs_own_values_are_listed_as_given ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    auto r = spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 100, "Q65-60B");
    r.sked = "1296.070";
    r.rx_offset = "-1234";
    r.dt = "2.50";
    QVERIFY (m.add_report (r));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.index (0, HeardByModel::SkedFreq).data ().toString (), QString {"1296.070"});
    QCOMPARE (m.index (0, HeardByModel::RxFreq).data ().toString (), QString {"-1234"});
    QCOMPARE (m.index (0, HeardByModel::Dt).data ().toString (), QString {"2.50"});
    QCOMPARE (m.headerData (HeardByModel::Dt, Qt::Horizontal, Qt::DisplayRole).toString (), QString {"dT"});
    QCOMPARE (m.headerData (HeardByModel::Locator, Qt::Horizontal, Qt::DisplayRole).toString (), QString {"Rx grid"});
    m.set_header_label (HeardByModel::Locator, "Rx Grid");
    QCOMPARE (m.headerData (HeardByModel::Locator, Qt::Horizontal, Qt::DisplayRole).toString (), QString {"Rx Grid"});
    // a row listed for PSK Reporter alone has none of LiveCQ's values
    HeardByModel p;
    p.set_band_of (band_of);
    p.set_sources (true, false);
    p.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::PskReporter, now - 100, "Q65"));
    auto both = spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 100, "Q65-60B");
    both.sked = "1296.070";
    both.dt = "2.50";
    p.add_report (both);
    p.refresh (now);
    QCOMPARE (p.rowCount (), 1);
    QCOMPARE (p.visible (0).source, HeardByReport::Source::PskReporter);
    QCOMPARE (p.visible (0).sked, QString {});
    QCOMPARE (p.visible (0).dt, QString {});
  }

  // One row for each transmitting station; the stations that heard it make no difference.
  void most_recent_only_lists_the_newest_spot_of_each_station ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 300, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 100, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "G4XYZ", "IO91", S::LiveCq, now - 200, "JT65B"));   // another receiver and mode
    m.add_report (spot ("N1AA", "FN31", "W9IP", "FN12", S::LiveCq, now - 250, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 150, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 50, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 80, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 7);
    m.set_latest_per_call (true);
    QCOMPARE (m.rowCount (), 3);                                                 // K1ABC, VE3WY, N1AA
    QCOMPARE (m.visible (0).sender, QString {"K1ABC"});
    QCOMPARE (m.visible (0).when, now - 50);
    QCOMPARE (m.visible (1).sender, QString {"VE3WY"});                          // the newest of the three
    QCOMPARE (m.visible (1).when, now - 100);
    QCOMPARE (m.visible (2).sender, QString {"N1AA"});
    m.set_only_sender ("K1ABC");                                                 // our own spots, heard by two stations
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).receiver, QString {"W9IP"});
    QCOMPARE (m.visible (0).when, now - 50);
    m.set_only_sender ({});
    m.set_latest_per_call (false);
    QCOMPARE (m.rowCount (), 7);                                                 // all the spots again
  }

  // A hidden sender is left out before the newest max_shown rows are taken, and before the newest of each sender.
  void a_hidden_sender_is_left_out_before_the_row_limit ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_max_shown (1);
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 200, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 20, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.visible (0).sender, QString {"K1ABC"});
    m.set_hidden_sender ("k1abc");
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).sender, QString {"VE3WY"});                          // not an empty list
    m.set_max_shown (10);
    m.set_latest_per_call (true);
    QCOMPARE (m.rowCount (), 1);
    m.set_hidden_sender ({});
    QCOMPARE (m.rowCount (), 2);
  }

  // The newest spot of each sender is taken before the newest max_shown rows: the busy stations do not crowd the others out.
  void most_recent_only_is_applied_before_the_row_limit ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_max_shown (3);
    m.set_latest_per_call (true);
    m.add_report (spot ("N1AA", "FN31", "W9IP", "FN12", S::LiveCq, now - 250, "Q65-60B"));
    for (auto const age : {10, 20, 30, 40})
      m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - age, "Q65-60B"));
    m.add_report (spot ("K1ABC", "FN42", "W9IP", "FN12", S::LiveCq, now - 60, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 3);
    QCOMPARE (m.visible (0).sender, QString {"VE3WY"});
    QCOMPARE (m.visible (1).sender, QString {"K1ABC"});
    QCOMPARE (m.visible (2).sender, QString {"N1AA"});
  }

  // One transmission, dated alike, heard by several stations: one row.
  void a_transmission_heard_by_several_stations_is_one_row_under_most_recent ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 60, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "DK3RW", "JO40", S::LiveCq, now - 60, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "AA1XX", "FN20", S::LiveCq, now - 60, "Q65-60B"));
    m.refresh (now);
    QCOMPARE (m.rowCount (), 3);
    m.set_latest_per_call (true);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).receiver, QString {"AA1XX"});                        // the first by call
    // the same receiver, time and frequency in two modes: the same row every run
    HeardByModel n;
    n.set_band_of (band_of);
    n.set_latest_per_call (true);
    n.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 60, "Q65-60B"));
    n.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12", S::LiveCq, now - 60, "JT65B"));
    n.refresh (now);
    QCOMPARE (n.rowCount (), 1);
    QCOMPARE (n.visible (0).mode, QString {"JT65B"});
  }

  void distance_and_bearing_are_to_the_sender_unless_the_sender_is_us ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "FN04" ? 500.0 : g == "FN12XX" ? 900.0 : -1.0;});
    m.set_my_call ("w3sz");
    m.add_report (spot ("VE3WY", "FN04", "W9IP", "FN12XX", S::LiveCq, now - 100, "Q65-60B"));
    m.add_report (spot ("W3SZ", "FN20", "W9IP", "FN12XX", S::PskReporter, now - 90, "Q65"));
    m.refresh (now);
    QCOMPARE (m.visible (1).sender, QString {"VE3WY"});
    QCOMPARE (m.visible (1).distance, 500.0);                                    // to the station heard
    QCOMPARE (m.visible (0).sender, QString {"W3SZ"});
    QCOMPARE (m.visible (0).distance, 900.0);                                    // to whoever heard us
    m.set_my_call ("VE3WY");                                                     // follows a changed call
    m.refresh (now);
    QCOMPARE (m.visible (1).distance, 900.0);
    QCOMPARE (HeardByModel::base_mode ("Q65-60B"), QString {"Q65"});
    QCOMPARE (HeardByModel::base_mode ("JT65B"), QString {"JT65"});
    QCOMPARE (HeardByModel::base_mode ("Q65"), QString {"Q65"});
  }

  // set up as Heard by does (our own call only): an own spot that both services report is one row
  void our_own_spot_from_both_services_is_one_row_with_the_distance_to_the_receiver ()
  {
    HeardByModel m;
    m.set_band_of (band_of);
    m.set_distance_to ([] (QString const& g) {return g == "JO40" ? 7000.0 : g == "FN42" ? 1.0 : -1.0;});
    m.set_my_call ("K1ABC");
    m.set_only_sender ("K1ABC");
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::PskReporter, now - 100, "Q65"));
    m.add_report (spot ("K1ABC", "FN42", "DK3RW", "JO40", S::LiveCq, now - 100, "Q65-60B"));
    m.add_report (spot ("VE3WY", "FN04", "DK3RW", "JO40", S::LiveCq, now - 100, "Q65-60B"));   // not ours
    m.refresh (now);
    QCOMPARE (m.rowCount (), 1);
    QCOMPARE (m.visible (0).distance, 7000.0);
    QCOMPARE (m.visible (0).receiver, QString {"DK3RW"});
  }

  void model_limits_rows_and_ignores_empty_receiver ()
  {
    HeardByModel m;
    m.set_max_shown (1000000);
    QVERIFY (!m.add_report (report ("", now - 1000, 14074000, 1)));
    for (int i = 0; i < HeardByModel::max_groups + 20; ++i)
      m.add_report (report (QString {"S%1"}.arg (i), now - 1000 + i % 900, 14074000, 0));
    m.refresh (now);
    QCOMPARE (m.rowCount (), int (HeardByModel::max_groups));
  }
};

QTEST_MAIN (TestHeardBy)
#include "test_heard_by.moc"
