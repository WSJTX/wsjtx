// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CALL_ROSTER_WIDGET_HPP_
#define CALL_ROSTER_WIDGET_HPP_

#include <QElapsedTimer>
#include <QFont>
#include <QPersistentModelIndex>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <functional>

#include "Network/HeardByMqtt.hpp"
#include "models/CallRosterModel.hpp"
#include "models/CallRosterProxyModel.hpp"

class QAction;
class QCheckBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QSettings;
class QSpinBox;
class QTableView;
class QToolButton;

class CallRosterWidget final : public QWidget
{
  Q_OBJECT

public:
  using BandLookup = std::function<QString (quint64)>;

  static constexpr char const * kDefaultSpotHost = "mqtt.pskreporter.info";
  static constexpr quint16 kDefaultSpotPort = 1884;

  struct SpotTiming
  {
    int silentAfterMs {5 * 60 * 1000};
    int checkWindowMs {15 * 1000};
    int checkEveryMs {5 * 60 * 1000};
    int silentRetryMs {60 * 1000};
    bool reconnectOnSilent {true};
    int reconnectEveryMs {10 * 60 * 1000};
    int reconnectDelayMinMs {5 * 1000};
    int reconnectDelayMaxMs {60 * 1000};
  };

  enum class FeedState
  {
    Off,
    Idle,
    NoCall,
    Connecting,
    Live,
    Stalled,
    Unavailable
  };

  static HeardByMqtt::Options defaultSpotMqttOptions ();

  explicit CallRosterWidget (QSettings * settings, QFont const& defaultFont,
                             QWidget * parent = nullptr, CallRosterModel * model = nullptr);
  ~CallRosterWidget () override;

  void setArrlDigiMode (bool enabled);
  void setStationContext (QString const& myCall, QString const& myGrid,
                          QString const& band, QString const& mode, bool arrlDigi);
  void setBandLookup (BandLookup lookup);
  void setMqttShare (HeardByMqttShare * share);
  // Monitor while the roster page is selected in an open dock, including background tabs.
  void setWorkspaceActive (bool active);

  void changeFont (QFont const& defaultFont);
  void refreshThemeColors ();
  void clearStations ();

  void setRate (int rate);
  void setScore (int score);
  void setBandChanges (int bandChanges);

  bool readyOnly () const;
  bool hideWorkedOnBand () const;
  bool wantedOnly () const;
  bool heardMeOnly () const;
  bool pskSpotsEnabled () const;
  bool spotConsentAcknowledged () const;
  QString spotHost () const { return spotHost_; }
  quint16 spotPort () const { return spotPort_; }
  FeedState spotFeedState () const;
  bool quickFilterBarVisible () const;
  bool useDecodeHighlights () const;
  int maxAgeSeconds () const;

  void setReadyOnly (bool enabled);
  void setHideWorkedOnBand (bool enabled);
  void setWantedOnly (bool enabled);
  void setHeardMeOnly (bool enabled);
  void setMaxAgeSeconds (int seconds);
  void setPskSpotsEnabled (bool enabled);
  void setSpotEndpoint (QString const& host, quint16 port);
  void setQuickFilterBarVisible (bool visible);
  void setUseDecodeHighlights (bool enabled);
  void setCallEnabled (bool enabled);
  void setQuickCallEnabled (bool enabled);
  void setHiddenStationQuery (std::function<bool (QString const&)> query);
  void setHiddenPortableQuery (std::function<bool (QString const&)> query);
  void setKnownPrefixResolver (std::function<bool (QString const&)> resolver);
  void showCallStatus (QString const& text);
  void openSpotSettingsDialog ();

  void saveSettings ();

  // Exposed for deterministic tests.
  CallRosterModel * model () { return model_; }
  CallRosterProxyModel * proxyModel () { return &proxy_; }
  QTableView * tableView () { return table_; }
  HeardByMqtt * mqtt () { return &mqtt_; }
  void setMqttOptions (HeardByMqtt::Options const& options);
  void setSpotTiming (SpotTiming const& timing);
  void tickNow (qint64 nowMs);

signals:
  void callRequested (QString const& call, quint64 decodeId, Qt::KeyboardModifiers modifiers);
  void hideStationRequested (QString const& call, bool includePortable);
  void unhideStationRequested (QString const& call);
  void manageFiltersRequested ();

protected:
  void showEvent (QShowEvent * event) override;
  void hideEvent (QHideEvent * event) override;
  bool eventFilter (QObject * watched, QEvent * event) override;

private:
  struct CallTarget
  {
    QPersistentModelIndex index;
    QString call;
  };

  enum class FeedHealth { Unknown, Alive, Silent };

  void buildUi ();
  void buildOptionsMenu ();
  void applyDefaultColumns ();
  void syncColumnActions ();
  void applyEffectiveFont ();
  void fitRowHeight ();
  void fitElasticColumns ();
  void loadSettings ();
  void setMonitoring (bool active);
  void syncMqttFeed ();
  void handleSpotToggleTriggered (bool checked);
  void updateStatusStrip ();
  void updateHeardMeNotice ();
  void updatePskStatusIndicator ();
  void updateCallAction ();
  void clearAllFilters ();
  void onSpotJson (QJsonObject const& spot);
  void onFeedChecked (bool delivering);
  void reconnectIfStillSilent ();
  void announcePolite (QWidget * source, QString const& text);
  QString spotStatusSummary (FeedState state) const;
  QString spotStatusDetail (FeedState state) const;
  CallTarget callTarget (QModelIndex const& index) const;
  CallTarget selectedCall () const;
  void requestCall (CallTarget const& target, Qt::KeyboardModifiers modifiers);
  void showHeaderContextMenu (QPoint const& pos);
  void showTableContextMenu (QPoint const& pos);
  void chooseCustomFont ();
  void resetCustomFont ();

  QSettings * settings_ {nullptr};
  QFont defaultFont_;
  QFont customFont_;
  bool useCustomFont_ {false};

  CallRosterModel * model_;
  CallRosterProxyModel proxy_;
  HeardByMqtt mqtt_;
  BandLookup bandLookup_;
  SpotTiming spotTiming_;
  QElapsedTimer feedClock_;
  bool workspaceManaged_ {false};
  QTimer tickTimer_;
  QTimer callStatusTimer_;
  QTimer reconnectTimer_;
  CallTarget pressedCall_;
  CallTarget pressedButtonCall_;
  std::function<bool (QString const&)> hiddenStationQuery_;
  std::function<bool (QString const&)> hiddenPortableQuery_;
  std::function<bool (QString const&)> knownPrefixResolver_;
  bool callEnabled_ {true};
  bool quickCallEnabled_ {false};

  QString myCall_;
  QString activeBand_;
  QString activeMode_;
  QString subscribedTopic_;
  QString spotHost_ {QString::fromLatin1 (kDefaultSpotHost)};
  quint16 spotPort_ {kDefaultSpotPort};
  bool pskSpotsEnabled_ {false};
  bool spotConsentAcknowledged_ {false};
  bool spotAutoShownColumn_ {false};
  FeedHealth feedHealth_ {FeedHealth::Unknown};
  FeedState lastAnnouncedFeedState_ {FeedState::Off};
  qint64 ownSpotRefMs_ {0};
  qint64 lastFeedCheckMs_ {-1};
  qint64 lastSilentReconnectMs_ {-1};
  int failuresAtStart_ {0};
  bool reconnectedOnSilent_ {false};
  QString lastSpotUtc_;
  QString lastCheckUtc_;

  bool arrlDigiMode_ {false};
  bool arrlAutoShownPoints_ {false};
  bool userResizedColumns_ {false};
  bool adjustingColumns_ {false};

  // Optional collapsible quick-filter bar (hidden by default)
  QWidget * filterBar_ {nullptr};
  QCheckBox * cbReadyOnly_ {nullptr};
  QCheckBox * cbHideWorked_ {nullptr};
  QCheckBox * cbWantedOnly_ {nullptr};
  QCheckBox * cbHeardMe_ {nullptr};
  QLineEdit * filterEdit_ {nullptr};

  // Main table
  QTableView * table_ {nullptr};

  // Non-blocking empty-state recovery notice when Heard Me hides all local rows
  QWidget * heardMeNoticeBar_ {nullptr};
  QLabel * heardMeNoticeLabel_ {nullptr};
  QPushButton * showLocalStationsButton_ {nullptr};

  // Slim bottom status strip
  QLabel * callStatusLabel_ {nullptr};
  QWidget * statusBar_ {nullptr};
  QLabel * countLabel_ {nullptr};
  QLabel * pskStatusSep_ {nullptr};
  QToolButton * pskStatusButton_ {nullptr};
  QWidget * arrlStatsContainer_ {nullptr};
  QLabel * rateValue_ {nullptr};
  QLabel * scoreValue_ {nullptr};
  QLabel * bandChangesValue_ {nullptr};
  QToolButton * activeFiltersButton_ {nullptr};
  QPushButton * callButton_ {nullptr};
  QPushButton * optionsButton_ {nullptr};

  // Options menu & actions
  QMenu * optionsMenu_ {nullptr};
  QMenu * columnsMenu_ {nullptr};
  QVector<QAction *> columnActions_;
  QAction * actReadyOnly_ {nullptr};
  QAction * actHideWorked_ {nullptr};
  QAction * actWantedOnly_ {nullptr};
  QAction * actHeardMeOnly_ {nullptr};
  QAction * actShowFilterBar_ {nullptr};
  QAction * actPskSpots_ {nullptr};
  QAction * actPskSpotSettings_ {nullptr};
  QAction * actUseDecodeHighlights_ {nullptr};
  QSpinBox * ageSpinBox_ {nullptr};
};

#endif // CALL_ROSTER_WIDGET_HPP_
