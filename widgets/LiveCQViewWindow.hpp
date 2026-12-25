#ifndef LIVE_CQ_VIEW_WINDOW_HPP__
#define LIVE_CQ_VIEW_WINDOW_HPP__

#include <functional>
#include <optional>
#include <QDate>
#include <QElapsedTimer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "Network/LiveCQSpots.hpp"
#include "models/HeardByModel.hpp"

class QCheckBox;
class QFont;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QSettings;
class QTableView;
class WantedDaysControl;

//
// LiveCQViewWindow - LiveCQ's spots on the band in use.
//
// Only LiveCQ is used (no PSK Reporter).  The list is the band of the main
// window and nothing else is asked or kept: LiveCQ is asked for that band only,
// and the list starts again when the band changes.  "Only my call" (checked by
// default) limits the spots to our call; unchecked, every station's spots are
// listed with the sender's call and grid, and "Only wanted" hides the calls
// already worked on the band, according to the log and history files, on the
// days chosen with its "On days" box, if that box is checked (the box and the days are
// Active Stations' own: a change in either window is made in the other).
// "Most Recent" lists the newest spot of each transmitting station.  With "Only my call"
// unchecked a click or Enter on a row selects its station (station_clicked).
// LiveCQ is asked once a minute, only while the window is open and the main
// window is at 50 MHz or higher (it has no spots below). Changing callsign or reopening
// the window asks at once. A changed band or "Only my call" asks once livecq_min_gap_ms has
// passed since the last request.
//
class LiveCQViewWindow final
  : public QWidget
{
  Q_OBJECT

public:
  struct Timing
  {
    int livecq_every_ms {60 * 1000};        // between two requests to LiveCQ
    int livecq_min_gap_ms {5 * 1000};       // a changed question (band or choice) asks again, but not sooner
    int wanted_recheck_ms {5 * 1000};       // Only wanted is judged again (the log may have changed) this often
    int width_limit {0};                    // the widest the window is made again (0: the screen's)
  };

  struct Context
  {
    QString call;
    QString mode;               // e.g. "Q65", "FT8"
    QString band;               // WSJT-X band name of the Rx frequency
    quint64 dial_hz {0};        // the Rx dial frequency
  };
  using ContextProvider = std::function<Context ()>;

  // What the main window needs to call the selected station.
  struct Selection
  {
    QString call;
    QString grid;
    QString mode;               // as LiveCQ names it: "Q65-60B", "JT65B"
    QString sked;               // LiveCQ's skedfreq (MHz), as it gives it
    qint64 when {0};            // epoch seconds, within the period of the spot
  };

  // What calling the station means for the main window.
  struct StationPlan
  {
    QString mode;               // "Q65" or "JT65"
    int period {60};            // seconds
    int submode {0};            // 0 for A
    bool tx_first {false};      // we transmit in the first (even) period: the opposite of the station's
    bool needs_vhf_features {false};   // JT65B and C: the submode exists only with "Enable VHF and submode features"
    quint64 sked_hz {0};
  };

  // Nothing is planned for a station with no call, our own call (my_call), no time, no usable sked
  // frequency, or a mode that is not Q65 or JT65, nor for a Q65 submode the main window does not allow
  // for the period (A-D at 30 s, A-E at 60 s).  A Q65 mode with no period ("Q65B") has 30 s if
  // current_period is 30, else 60 s.
  static std::optional<StationPlan> plan (Selection const&, int current_period = 60, QString const& my_call = {});

  LiveCQViewWindow (QSettings *, QFont const&, ContextProvider,
                    HeardByModel::BandOf, QWidget * parent = nullptr);

  ~LiveCQViewWindow () override;

  void change_font (QFont const&);
  // The workspace controls monitoring because open background tabs receive hide events.
  void setWorkspaceActive (bool active);
  void set_wanted (HeardByModel::Wanted);
  // The days that count as worked for Only wanted: the chosen ones when "On days" is checked, else
  // none (every QSO counts).
  QSet<QDate> wanted_days () const;
  // Set the box and the days from outside (Active Stations shares them); wanted_days_changed ()
  // is not emitted for it.
  void set_wanted_days (bool on, QSet<QDate> const&);
  // "On days" or the chosen days were changed here.
  Q_SIGNAL void wanted_days_changed (bool on, QSet<QDate> const& days);
  // Selecting a station is available only when the list includes other stations.
  Q_SIGNAL void station_clicked (Selection const&);
  void set_user_agent (QByteArray const& agent) {livecq_.set_user_agent (agent);}

  // the boxes' choices, and for tests
  HeardByModel * model () {return &model_;}
  LiveCQSpots * livecq () {return &livecq_;}
  void set_timing (Timing const& t) {timing_ = t;}
  void set_only_my_call (bool);
  void set_only_wanted (bool);
  void set_hide_my_call (bool);
  void set_latest_only (bool);
  QString status_text () const;
  QString in_use_text () const;
  void tick ();                 // what the once-a-second timer does

  // true when the window is shown, false when it is hidden or closed
  Q_SIGNAL void visibility_changed (bool shown);

  void write_settings ();

protected:
  void showEvent (QShowEvent *) override;
  void hideEvent (QHideEvent *) override;
  void closeEvent (QCloseEvent *) override;
  void resizeEvent (QResizeEvent *) override;

private:
  bool eventFilter (QObject *, QEvent *) override;
  void select_station (QModelIndex const&);
  void restore_selection ();
  void read_settings ();
  void update_status ();
  void fit_width ();            // no wider than the columns need
  void apply_choices ();        // the model follows the boxes
  void fit_row_height ();
  void ask_livecq (Context const&);
  void set_monitoring (bool active);

  QSettings * settings_;
  ContextProvider context_;
  HeardByModel::BandOf band_of_;
  LiveCQSpots livecq_;
  Timing timing_;
  HeardByModel model_;
  QTableView * table_;
  struct SelectedSpot
  {
    HeardByModel::Row report;
    int column;
  };
  std::optional<SelectedSpot> selected_spot_;
  QHBoxLayout * second_ {nullptr};   // mode and band, and "Only my call" and "Only wanted"
  QHBoxLayout * third_ {nullptr};    // "On days", "Hide my call" and "Most Recent"
  QLabel * status_;
  QLabel * credit_;
  QLabel * in_use_;             // mode and band read from the main window
  QCheckBox * my_call_box_;
  QCheckBox * wanted_box_;
  WantedDaysControl * days_box_;
  QCheckBox * hide_mine_box_;
  QCheckBox * latest_box_;
  QLabel * livecq_status_;
  QPushButton * clear_button_;
  HeardByModel::Wanted wanted_;
  bool only_my_call_ {true};
  bool only_wanted_ {false};
  bool hide_my_call_ {false};
  bool latest_only_ {false};
  int user_width_ {0};          // the width the user (or the saved window) has, kept while the
                                // columns, and so the cap fit_width () sets, change
  bool fitting_ {false};        // fit_width () is resizing the window
  bool wanted_applied_ {false}; // what the model was last told
  QString livecq_key_;          // the last question asked
  QString held_band_;           // the band of the spots held
  qint64 livecq_asked_ms_ {-1};
  QString livecq_text_;
  QString livecq_count_text_;   // the last "n spots in the reply" text
  qint64 wanted_checked_ms_ {0};
  bool workspace_managed_ {false};
  QTimer timer_;
  Context last_;
  QElapsedTimer clock_;
};

#endif
