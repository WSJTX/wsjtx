#ifndef HEARD_BY_WINDOW_HPP__
#define HEARD_BY_WINDOW_HPP__

#include <functional>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "Network/HeardByMqtt.hpp"
#include "Network/LiveCQSpots.hpp"
#include "models/HeardByModel.hpp"

class QCheckBox;
class QComboBox;
class QFont;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QSettings;
class QTableView;

//
// HeardByWindow - the stations that reported our signal, from PSK Reporter and
// LiveCQ.
//
// Source (LiveCQ, PSK Reporter or both) chooses what is listed.  The list is
// always our own call, on the band of the main window; only that band is held, so a
// change of band starts the list again and spots of other bands are dropped.
// LiveCQ is asked once a minute, only while the window is open and the main
// window is at 50 MHz or higher (it has no spots below). Changing callsign or reopening
// the window asks at once. A change of band (the list starts again), choosing LiveCQ again
// after PSK Reporter alone, or coming back from a band below 50 MHz, asks once livecq_min_gap_ms
// has passed since the last request.  The list is not cleared while the rig is outside every band.
// The Clear button empties the list (HeardByModel::clear_through_newest): reports of a service
// dated no later than the newest spot it had listed (a service with none listed takes the other's
// time) are then ignored until the band or call changes, so that the last hour LiveCQ returns
// does not bring the spots back.
//
// The PSK Reporter part:
// The reports come over PSK Reporter's live MQTT feed (HeardByMqtt),
// within a few minutes of being heard.  PSK Reporter's query endpoint
// is not used: with this many WSJT-X stations it would be a real load.
// So the list starts empty and fills as reports arrive; it is kept
// while WSJT-X runs on the same band and call, also when the window is closed and opened again.
//
// The feed can stop delivering while the connection stays up.  After
// silent_after_ms without a report of our own a look at the broker's
// own status topic (HeardByMqtt::check_feed) tells "nobody reports
// you" from "the feed is silent", shown in a banner.  Only our own
// call's spots are ever subscribed to.
// Nothing is asked of PSK Reporter unless this window is open.  Call,
// grid, mode and band come from the main window through the context
// callback, once a second.
//
class HeardByWindow final
  : public QWidget
{
  Q_OBJECT

public:
  struct Timing
  {
    int silent_after_ms {5 * 60 * 1000};    // own spots quiet this long: check the feed
    int check_window_ms {15 * 1000};        // how long the status topic is watched (it
                                            // publishes every ~2 s but delivery is bursty)
    int check_every_ms {10 * 60 * 1000};    // and how often at most
    int silent_retry_ms {60 * 1000};        // after a "silent" verdict: look again this often
    // The public name leads to one of two servers (London, Dallas).  When one
    // stops delivering, a new connection may be sent to the other: on a "silent"
    // verdict the connection is dropped and made again, at most this often.
    bool reconnect_on_silent {true};
    int reconnect_every_ms {10 * 60 * 1000};
    // The new connection is made a random time after the verdict (so that stations do not all
    // reconnect together after a shared outage), and not at all if the feed delivers again first.
    int reconnect_delay_min_ms {5 * 1000};
    int reconnect_delay_max_ms {60 * 1000};
    int livecq_every_ms {60 * 1000};        // between two requests to LiveCQ
    int livecq_min_gap_ms {5 * 1000};       // a changed choice asks again, but not sooner
    int width_limit {0};                    // the widest the window is made again (0: the screen's)
  };

  enum class Source {Both, LiveCq, PskReporter};

  struct Context
  {
    QString call;
    QString grid;
    QString mode;               // e.g. "Q65", "FT8"
    QString band;               // WSJT-X band name of the Rx frequency
    quint64 dial_hz {0};        // the Rx dial frequency
  };
  using ContextProvider = std::function<Context ()>;

  HeardByWindow (QSettings *, QFont const&, ContextProvider,
                 HeardByModel::BandOf, HeardByModel::DistanceTo,
                 HeardByModel::BearingTo = {}, QWidget * parent = nullptr);

  ~HeardByWindow () override;

  void change_font (QFont const&);
  // The workspace controls monitoring because open background tabs receive hide events.
  void setWorkspaceActive (bool active);
  void set_user_agent (QByteArray const& agent) {livecq_.set_user_agent (agent);}

  // for tests
  HeardByModel * model () {return &model_;}
  bool reconnect_armed () const {return reconnect_timer_.isActive ();}
  HeardByMqtt * mqtt () {return &mqtt_;}
  LiveCQSpots * livecq () {return &livecq_;}
  void set_source (Source);
  QString feed_topic () const {return feed_topic_;}
  void set_mqtt (HeardByMqtt::Options const& feed, Timing const&);
  QString status_text () const;
  QString in_use_text () const;
  QString banner_text () const;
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
  void set_monitoring (bool active);
  void read_settings ();
  void update_status ();
  void fit_width ();            // no wider than the columns need
  void stop_feed ();
  void reconnect_if_still_silent ();
  void apply_tls ();            // the feed's options follow the check box
  void apply_choices ();        // the model follows the call, the band and the source
  void fit_row_height ();
  void ask_livecq (Context const&);
  bool uses_psk () const {return Source::LiveCq != source_;}
  bool uses_livecq () const {return Source::PskReporter != source_;}
  void on_spot (QJsonObject const&);
  bool on_band_in_use (HeardByReport const&) const;
  void feed_checked (bool delivering);

  enum class Feed {Unknown, Alive, Silent};

  QSettings * settings_;
  ContextProvider context_;
  HeardByMqtt mqtt_;
  LiveCQSpots livecq_;
  Timing timing_;
  HeardByModel model_;
  HeardByModel::BandOf band_of_;
  QString held_band_;           // the band of the spots held
  QTableView * table_;
  QHBoxLayout * top_ {nullptr};  // the controls
  QHBoxLayout * second_ {nullptr};   // mode and band
  QLabel * banner_;             // is the feed delivering?
  QLabel * status_;
  QLabel * credit_;
  QLabel * in_use_;             // mode and band read from the main window
  QCheckBox * tls_box_;         // "Encrypted (TLS)", saved, on unless unchecked
  QComboBox * source_box_;
  QLabel * livecq_status_;
  QPushButton * clear_button_;  // see the class comment
  Source source_ {Source::Both};
  QString feed_topic_;          // what the feed is subscribed to
  int user_width_ {0};          // the width the user (or the saved window) has, kept while the
                                // columns, and so the cap fit_width () sets, change
  bool fitting_ {false};        // fit_width () is resizing the window
  QString livecq_key_;          // the last question asked
  qint64 livecq_asked_ms_ {-1};
  QString livecq_text_;
  QString livecq_count_text_;   // the last text that counted a reply's spots
  bool tls_ {true};
  bool workspace_managed_ {false};
  QTimer timer_;
  Context last_;
  QElapsedTimer clock_;
  qint64 own_ref_ms_ {0};       // last own spot, or when the subscription began
  qint64 last_check_ms_ {-1};
  qint64 last_reconnect_ms_ {-1};
  QTimer reconnect_timer_;           // a reconnection after a "silent" verdict, waiting its random delay
  bool reconnected_ {false};         // shown in the banner
  Feed feed_ {Feed::Unknown};
  QString feed_checked_;        // "HH:mm" UTC of the last check
};

#endif
