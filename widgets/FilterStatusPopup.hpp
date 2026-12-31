#ifndef FILTER_STATUS_POPUP_HPP_
#define FILTER_STATUS_POPUP_HPP_

#include <functional>

#include <QFrame>
#include <QList>
#include <QPointer>
#include <QString>
#include <QTimer>

class QCheckBox;
class QPushButton;
class QScrollArea;
class QToolButton;
class QVBoxLayout;
class QWidget;

struct ActiveFilterEntry
{
  QString id;
  QString label;
  QString actionLabel;
  std::function<void ()> onAction;
};

struct HiddenCallerEntry
{
  QString callsign;
  QString utcText;
  QString message;
  bool canUnhide {true};
};

struct RecentHiddenDecode
{
  quint64 id;
  QString utcText;
  QString band;
  QString mode;
  QString sender;
  QString message;
  QString reason;
  bool fromHiddenStation {false};
  bool canUnhide {false};
};

struct FilterStatusSnapshot
{
  bool bypass {false};
  QList<ActiveFilterEntry> activeFilters;
  QList<HiddenCallerEntry> hiddenCallers;
  QList<RecentHiddenDecode> recentHidden;
};

class FilterStatusPopup final
  : public QFrame
{
  Q_OBJECT

public:
  explicit FilterStatusPopup (QWidget * parent = nullptr);

  void setSnapshot (FilterStatusSnapshot const& snapshot);
  void queueSnapshot (std::function<FilterStatusSnapshot ()> snapshot);
  void popupAbove (QWidget * anchor);

signals:
  void bypassToggled (bool checked);
  void unhideStationRequested (QString const& callsign);
  void dismissHiddenCallersRequested ();
  void editFiltersRequested ();
  void openAdvancedRulesRequested ();

protected:
  void hideEvent (QHideEvent * event) override;
  void keyPressEvent (QKeyEvent * event) override;

private:
  struct RowData;
  class Row;
  void updateRows (QVBoxLayout * layout, QList<RowData> const& rows);
  void updateTabOrder ();
  void positionAboveAnchor ();

  QPointer<QWidget> anchor_;
  QRect last_anchor_rect_;
  QPointer<QWidget> previous_focus_;
  QTimer refresh_timer_;
  std::function<FilterStatusSnapshot ()> pending_snapshot_;
  QCheckBox * bypass_check_ {nullptr};
  QScrollArea * body_scroll_ {nullptr};
  QWidget * hidden_callers_section_ {nullptr};
  QToolButton * dismiss_button_ {nullptr};
  QPushButton * edit_button_ {nullptr};
  QPushButton * advanced_button_ {nullptr};
  QVBoxLayout * hidden_callers_layout_ {nullptr};
  QVBoxLayout * active_filters_layout_ {nullptr};
  QVBoxLayout * recent_hidden_layout_ {nullptr};
  QScrollArea * recent_scroll_ {nullptr};
};

#endif // FILTER_STATUS_POPUP_HPP_
