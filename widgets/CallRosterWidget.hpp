// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CALL_ROSTER_WIDGET_HPP_
#define CALL_ROSTER_WIDGET_HPP_

#include <QFont>
#include <QPersistentModelIndex>
#include <QString>
#include <QTimer>
#include <QWidget>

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
  explicit CallRosterWidget (QSettings * settings, QFont const& defaultFont,
                             QWidget * parent = nullptr, CallRosterModel * model = nullptr);
  ~CallRosterWidget () override;

  void setArrlDigiMode (bool enabled);

  void changeFont (QFont const& defaultFont);
  void refreshThemeColors ();
  void clearStations ();

  void setRate (int rate);
  void setScore (int score);
  void setBandChanges (int bandChanges);

  bool readyOnly () const;
  bool hideWorkedOnBand () const;
  bool wantedOnly () const;
  bool quickFilterBarVisible () const;
  bool useDecodeHighlights () const;
  int maxAgeSeconds () const;

  void setReadyOnly (bool enabled);
  void setHideWorkedOnBand (bool enabled);
  void setWantedOnly (bool enabled);
  void setMaxAgeSeconds (int seconds);
  void setQuickFilterBarVisible (bool visible);
  void setUseDecodeHighlights (bool enabled);
  void setCallEnabled (bool enabled);
  void setQuickCallEnabled (bool enabled);
  void showCallStatus (QString const& text);

  void saveSettings ();

  // Exposed for deterministic tests.
  CallRosterModel * model () { return model_; }
  CallRosterProxyModel * proxyModel () { return &proxy_; }
  QTableView * tableView () { return table_; }
  void tickNow (qint64 nowMs);

signals:
  void callRequested (QString const& call, quint64 decodeId, Qt::KeyboardModifiers modifiers);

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

  void buildUi ();
  void buildOptionsMenu ();
  void applyDefaultColumns ();
  void syncColumnActions ();
  void applyEffectiveFont ();
  void fitRowHeight ();
  void fitElasticColumns ();
  void loadSettings ();
  void updateStatusStrip ();
  void updateCallAction ();
  void clearAllFilters ();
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
  QTimer tickTimer_;
  QTimer callStatusTimer_;
  CallTarget pressedCall_;
  CallTarget pressedButtonCall_;
  bool callEnabled_ {true};
  bool quickCallEnabled_ {false};

  bool arrlDigiMode_ {false};
  bool arrlAutoShownPoints_ {false};
  bool userResizedColumns_ {false};
  bool adjustingColumns_ {false};

  // Optional collapsible quick-filter bar (hidden by default)
  QWidget * filterBar_ {nullptr};
  QCheckBox * cbReadyOnly_ {nullptr};
  QCheckBox * cbHideWorked_ {nullptr};
  QCheckBox * cbWantedOnly_ {nullptr};
  QLineEdit * filterEdit_ {nullptr};

  // Main table
  QTableView * table_ {nullptr};

  // Slim bottom status strip
  QLabel * callStatusLabel_ {nullptr};
  QWidget * statusBar_ {nullptr};
  QLabel * countLabel_ {nullptr};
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
  QAction * actShowFilterBar_ {nullptr};
  QAction * actUseDecodeHighlights_ {nullptr};
  QSpinBox * ageSpinBox_ {nullptr};
};

#endif // CALL_ROSTER_WIDGET_HPP_
