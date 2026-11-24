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
class QSettings;
class QTableView;

//
// HeardByWindow - the stations that reported our signal, from PSK Reporter and
// LiveCQ, and LiveCQ's spots of other stations on the band in use.
//
// Source (LiveCQ, PSK Reporter or both), "only my call" and "only wanted"
// choose what is listed.  The list is always the band of the main window.
// "Only my call" is about LiveCQ: checked, the list is the stations that
// reported our signal; unchecked, LiveCQ also gives the spots of every station.
// PSK Reporter is always asked for our own call only.  With PSK Reporter as the only source the list is always our
// own call, "only my call" is not shown, and neither is "only wanted", which
// is for the other stations (it hides calls already worked on the band,
// according to the log and history files, on the days chosen in Active Stations).
// LiveCQ is asked once a minute, only while the window is shown and the main
// window is at 50 MHz or higher (it has no spots below), and one more time when
// the question changes (the band, or the call with Only my call), once
// livecq_min_gap_ms has passed since the last.
//
// The PSK Reporter part:
// The reports come over PSK Reporter's live MQTT feed (HeardByMqtt),
// within a few minutes of being heard.  PSK Reporter's query endpoint
// is not used: with this many WSJT-X stations it would be a real load.
// So the list starts empty and fills as reports arrive; it is kept
// while WSJT-X runs, also when the window is closed and opened again.
//
// The feed can stop delivering while the connection stays up.  After
// silent_after_ms without a report of our own a look at the broker's
// own status topic (HeardByMqtt::check_feed) tells "nobody reports
// you" from "the feed is silent", shown in a banner.
// Nothing is asked of PSK Reporter unless this window is shown.  Call,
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
  void set_wanted (HeardByModel::Wanted);
  void set_user_agent (QByteArray const& agent) {livecq_.set_user_agent (agent);}

  // the boxes' choices, and for tests
  HeardByModel * model () {return &model_;}
  HeardByMqtt * mqtt () {return &mqtt_;}
  LiveCQSpots * livecq () {return &livecq_;}
  void set_source (Source);
  void set_only_my_call (bool);
  void set_only_wanted (bool);
  QString feed_topic () const {return feed_topic_;}
  void set_mqtt (HeardByMqtt::Options const& feed, Timing const&);
  QString status_text () const;
  QString in_use_text () const;
  QString banner_text () const;
  void tick ();                 // what the once-a-second timer does

  // true when the window is shown, false when it is hidden or closed
  Q_SIGNAL void visibility_changed (bool shown);

protected:
  void showEvent (QShowEvent *) override;
  void hideEvent (QHideEvent *) override;
  void closeEvent (QCloseEvent *) override;
  void resizeEvent (QResizeEvent *) override;

private:
  void read_settings ();
  void write_settings ();
  void update_status ();
  void fit_width ();            // no wider than the columns need
  void stop_feed ();
  void apply_tls ();            // the feed's options follow the tick box
  void apply_choices ();        // the model follows the boxes
  void fit_row_height ();
  void ask_livecq (Context const&);
  bool uses_psk () const {return Source::LiveCq != source_;}
  // PSK Reporter alone shows our own call whatever "Only my call" says
  bool own_call_only () const {return only_my_call_ || Source::PskReporter == source_;}
  bool wanted_applies () const {return only_wanted_ && !own_call_only ();}
  bool uses_livecq () const {return Source::PskReporter != source_;}
  void on_spot (QJsonObject const&);
  void feed_checked (bool delivering);

  enum class Feed {Unknown, Alive, Silent};

  QSettings * settings_;
  ContextProvider context_;
  HeardByMqtt mqtt_;
  LiveCQSpots livecq_;
  Timing timing_;
  HeardByModel model_;
  QTableView * table_;
  QHBoxLayout * top_ {nullptr};  // the controls
  QHBoxLayout * second_ {nullptr};   // mode and band, and "Only my call" and "Only wanted"
  QLabel * banner_;             // is the feed delivering?
  QLabel * status_;
  QLabel * credit_;
  QLabel * in_use_;             // mode and band read from the main window
  QCheckBox * tls_box_;         // "Encrypted (TLS)", saved, on unless unchecked
  QComboBox * source_box_;
  QCheckBox * my_call_box_;
  QCheckBox * wanted_box_;
  QLabel * livecq_status_;
  HeardByModel::Wanted wanted_;
  Source source_ {Source::Both};
  bool only_my_call_ {true};
  bool only_wanted_ {false};
  QString feed_topic_;          // what the feed is subscribed to
  int user_width_ {0};          // the width the user (or the saved window) has, kept while the
                                // columns, and so the cap fit_width () sets, change
  bool fitting_ {false};        // fit_width () is resizing the window
  bool wanted_applied_ {false}; // what the model was last told
  QString livecq_key_;          // the last question asked
  qint64 livecq_asked_ms_ {-1};
  QString livecq_text_;
  bool tls_ {true};
  QTimer timer_;
  Context last_;
  QElapsedTimer clock_;
  qint64 own_ref_ms_ {0};       // last own spot, or when the subscription began
  qint64 last_check_ms_ {-1};
  qint64 last_reconnect_ms_ {-1};
  bool reconnect_pending_ {false};   // done from tick (), not from inside the feed's signal
  bool reconnected_ {false};         // shown in the banner
  Feed feed_ {Feed::Unknown};
  QString feed_checked_;        // "HH:mm" UTC of the last check
};

#endif
