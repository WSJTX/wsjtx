#ifndef HEARD_BY_MODEL_HPP__
#define HEARD_BY_MODEL_HPP__

#include <functional>
#include <QAbstractTableModel>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include "Network/HeardByReport.hpp"

//
// HeardByModel - spots: one row for every spot (or every sender's newest, see
// set_latest_per_call), newest first.  The reports
// come from PSK Reporter and from LiveCQ; the same spot from both is one
// spot.  Spots are kept per sender, receiver, band and mode (the group),
// and a group's grid and distances are those of its newest spot with a grid.
// A row carries its own spot's details.
// Reports may be added at any time; the visible list (filtered, old spots
// dropped) is rebuilt by refresh(), which the window calls once a second so
// the view is not reset per report.
//
class HeardByModel final
  : public QAbstractTableModel
{
  Q_OBJECT

public:
  // SkedFreq, RxFreq and Dt are LiveCQ's own values, as its feed gives them
  enum Column {When, Ago, Sender, SenderGrid, Receiver, Locator, Snr, Distance, Band, Mhz, Mode, Bearing, Origin,
               SkedFreq, RxFreq, Dt, ColumnCount};

  // One spot.  Each source's time for it is kept (0 if that source has not reported
  // it), to tell the same spot from two spots of one.  mode, frequency and snr are
  // LiveCQ's when it reported the spot, else PSK Reporter's; the psk_ ones are
  // PSK Reporter's own, shown when only that source is chosen.
  struct Spot
  {
    qint64 psk_when {0};
    qint64 livecq_when {0};
    QString mode;
    quint64 frequency {0};
    int snr {0};
    QString sender_grid;
    QString psk_mode;
    quint64 psk_frequency {0};
    int psk_snr {0};
    QString sked;               // LiveCQ's skedfreq, rxfreq and dt
    QString rx_offset;
    QString dt;
    bool cleared {false};       // cleared by clear_through_newest (): not listed; a report of the other source that is not
                                // dated within the cutoff joins it
    bool before_clear {false};  // held when clear_through_newest () was last called
    qint64 when () const {return qMax (psk_when, livecq_when);}
  };

  struct Row
  {
    QString sender;
    QString sender_grid;
    HeardByReport::Source source {HeardByReport::Source::PskReporter};   // of the latest spot
    QList<Spot> spots;          // those kept (the newest max_spots)
    QString receiver;
    QString locator;
    QString band;
    QString mode;
    quint64 frequency {0};
    int snr {0};
    QString sked;               // LiveCQ's values, set on the rows listed only
    QString rx_offset;
    QString dt;
    qint64 when {0};            // epoch seconds
    double distance {-1};       // km to the other station, < 0 unknown
    double bearing {-1};        // true bearing from us, degrees 0-359, < 0 unknown
  };

  static int constexpr keep_seconds = 6 * 3600;
  static int constexpr max_groups = 2000;
  static int constexpr future_seconds = 600;   // reports dated further ahead than this are not kept
  static int constexpr max_shown = 200;       // rows listed: the newest (the spots kept are many more)
  static int constexpr max_spots = 720;    // kept for each sender, receiver, band and mode

  // Band name for a frequency in Hz (empty if none) and distance in km
  // from our grid to a locator (< 0 if unknown).  Supplied by the
  // window so that the model needs nothing of Configuration.
  using BandOf = std::function<QString (quint64)>;
  using DistanceTo = std::function<double (QString const&)>;
  // Great-circle true bearing in degrees (0 = north, 90 = east) from our
  // grid to a locator (< 0 if unknown).
  using BearingTo = std::function<double (QString const&)>;

  // The same spot as the two sources date it: within same_spot_seconds, or, where LiveCQ's
  // mode names the period (Q65-60B, JT65B), in the same slot, PSK Reporter's time also if it is
  // less than late_decode_seconds into the next one (a slow machine dates the decode late).
  static int constexpr same_spot_seconds = 20;
  static int constexpr late_decode_seconds = 5;

  // A predicate on (call, band): true = listed.  The window decides what "wanted" means.
  using Wanted = std::function<bool (QString const& call, QString const& band)>;

  explicit HeardByModel (QObject * parent = nullptr);

  // Our call: a row whose sender is this call is a report of us, and its
  // distance and bearing are to the receiver; for any other sender they are
  // to the sender.
  void set_my_call (QString const&);
  // Show only the spots of this sender (empty = all); reports with no sender are kept too.
  void set_only_sender (QString const&);
  // Hide the spots of this sender (empty = none); reports with no sender are kept.
  void set_hidden_sender (QString const&);
  // With a predicate, show only the calls it says are wanted.
  void set_only_wanted (Wanted);
  // Show only the spots that these sources have reported.
  void set_sources (bool psk_reporter, bool livecq);
  // List at most this many rows, the newest (default max_shown); tests raise it.
  void set_max_shown (int);
  // how long spots are kept (seconds, default keep_seconds)
  void set_keep_seconds (int);
  // List only the newest spot of each transmitting station (the sender), whatever its band, mode
  // or receiver.  Of spots of a sender dated alike (one transmission heard by several stations,
  // which LiveCQ dates at the start of its slot) the one listed is that of the receiver whose
  // call comes first alphabetically.
  void set_latest_per_call (bool);
  // A column's title in place of the usual one.
  void set_header_label (int column, QString const&);

  void set_band_of (BandOf);
  void set_distance_to (DistanceTo);
  void set_bearing_to (BearingTo);
  // Show only this mode / these bands (empty = all).  More than one
  // band covers a satellite whose uplink and downlink are on two bands.
  void set_filter (QString const& mode, QStringList const& bands);
  void set_filter (QString const& mode, QString const& band)
  {
    set_filter (mode, band.isEmpty () ? QStringList {} : QStringList {band});
  }
  // Distances and bearings depend on our grid: call when it changes.
  void recompute_distances ();

  // False if the report was not kept: it was already seen (a reconnect or a repeated reply may
  // repeat some), has no time or is dated well ahead of the last tick or refresh, repeats a
  // spot of the same source and time, is dated within the cutoff of clear_through_newest ()
  // and is not the other half of a spot listed since, or starts a group in a full list while
  // older than all.  A report of a spot that the other source already gave (the same sender,
  // receiver, band and mode, dated alike, see same_spot_seconds, and not yet matched by this
  // source) returns true but is not counted again; LiveCQ's details for that spot then win.
  bool add_report (HeardByReport const&);

  // Drop old rows and spots, apply the filters, sort newest first.  now_secs < 0 = now.
  void refresh (qint64 now_secs = -1);
  // The once-a-second call: rebuilds only if a spot was added or changed since the last refresh or
  // one has expired, else just moves the Ago column on.  The filters and choices rebuild at once when set.
  void tick (qint64 now_secs = -1);
  // The list starts again, and any cutoff of clear_through_newest () goes.
  void clear ();
  // Empty the list: the spots it would show (also those past the newest max_shown) stay held,
  // marked cleared, so that the other source's report of one of them is matched to it and not
  // listed.  A report of either source dated no later than the newest spot that source had
  // listed is ignored from here on, until clear (): LiveCQ's last hour does not bring the
  // cleared spots back.  The exception is the other source's report of a spot that came after
  // Clear, which still joins it.  A source with none listed (not chosen, not asked yet) takes
  // the other's time; a spot dated ahead of the clock sets none, and neither does the half of
  // a merged spot from a source not chosen.  The time is the spot's own, not the time of the
  // call: a spot is dated at its period's start.  Spots a source choice hid are cleared too if
  // they are no newer than the cutoffs, the others stay held.  A spot not cleared is matched
  // before a cleared one that also fits.
  // With every_sender every row held is cleared and sets the cutoffs, whatever the sender, mode
  // and band filters list.
  void clear_through_newest (bool every_sender = false);
  // True if the report would not be listed: dated within the cutoff and not the other half of
  // a spot that came after Clear, or the other half of a cleared spot (the decision add_report makes).
  bool ignored_since_clear (HeardByReport const&) const;
  // True while a cutoff is in force.
  bool cleared () const {return psk_ignore_through_ || livecq_ignore_through_;}

  int total () const {return total_;}            // reports counted
  int all_groups () const {return groups_.size ();}  // before the filter
  Row const& visible (int i) const {return shown_[i];}

  // "Q65A" -> "Q65", "Q65-60B" -> "Q65" etc.: the mode of a row, whatever the sub-mode.
  static QString base_mode (QString const&);

  int rowCount (QModelIndex const& = {}) const override {return shown_.size ();}
  int columnCount (QModelIndex const& = {}) const override {return ColumnCount;}
  QVariant data (QModelIndex const&, int role) const override;
  QVariant headerData (int section, Qt::Orientation, int role) const override;

private:
  struct Key
  {
    QString sender, receiver, band, mode;
    bool operator== (Key const& o) const
    {
      return sender == o.sender && receiver == o.receiver && band == o.band && mode == o.mode;
    }
  };
  friend uint qHash (Key const& k, uint seed)
  {
    return qHash (k.receiver, seed) ^ qHash (k.band, seed + 1) ^ qHash (k.mode, seed + 2)
      ^ qHash (k.sender, seed + 3);
  }

  QHash<Key, Row> groups_;
  QList<Row> shown_;
  QSet<qint64> seen_;
  QString my_call_;
  int max_shown_ {max_shown};
  int keep_seconds_ {keep_seconds};
  bool latest_per_call_ {false};
  QHash<int, QString> header_labels_;
  QString only_sender_;
  QString hidden_sender_;
  bool want_psk_ {true};
  bool want_livecq_ {true};
  Wanted wanted_;
  QString mode_filter_;
  QStringList band_filter_;
  BandOf band_of_;
  DistanceTo distance_to_;
  BearingTo bearing_to_;
  QString target_grid (Row const&) const;
  void summarize (Row &) const;   // the row's details are those of its newest spot (and grid)
  qint64 now_ {0};
  bool dirty_ {true};                  // spots were added or changed since the last refresh
  qint64 next_expiry_ {0};             // the first time a spot is dropped
  qint64 last_tick_ {0};               // the clock of the last tick or refresh
  qint64 psk_ignore_through_ {0};      // PSK Reporter reports dated up to this are ignored
  qint64 livecq_ignore_through_ {0};   // and LiveCQ's (clear_through_newest)
  int total_ {0};
  void drop_all ();
  Key key_of (HeardByReport const&, QString const& receiver) const;
  bool within_cutoff (HeardByReport const&) const;     // dated no later than its source's cutoff
  int match_index (QList<Spot> const&, HeardByReport const&, bool late) const;
  bool row_listed (Row const&) const;    // passes the sender, mode and band filters
  bool spot_allowed (Spot const&) const; // reported by a chosen source
};

#endif
