#include "FilterStatusPopup.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace
{
  QLabel * make_section_heading (QString const& text, QWidget * parent)
  {
    auto * label = new QLabel {text, parent};
    auto f = label->font ();
    f.setBold (true);
    label->setFont (f);
    return label;
  }

  QFrame * make_divider (QWidget * parent)
  {
    auto * line = new QFrame {parent};
    line->setFrameShape (QFrame::HLine);
    line->setFrameShadow (QFrame::Sunken);
    return line;
  }
}

struct FilterStatusPopup::RowData
{
  QString id;
  QString text;
  QString action_label {};
  QString accessible_action {};
  std::function<void ()> action {};
  Qt::TextFormat text_format {Qt::PlainText};
};

class FilterStatusPopup::Row final
  : public QWidget
{
public:
  Row (QString const& id, QWidget * parent)
    : QWidget {parent}
    , id {id}
  {
    auto * layout = new QHBoxLayout {this};
    layout->setContentsMargins (0, 0, 0, 0);
    layout->setSpacing (6);
    label_->setWordWrap (true);
    layout->addWidget (label_, 1);
    button_->setFocusPolicy (Qt::StrongFocus);
    layout->addWidget (button_);
    connect (button_, &QToolButton::clicked, this, [this] {
      auto action = action_;
      if (action) action ();
    });
  }

  void updateContent (RowData const& data, QWidget * fallback_focus)
  {
    label_->setTextFormat (data.text_format);
    label_->setText (data.text);
    label_->setEnabled (!data.id.isEmpty ());
    action_ = data.action;
    button_->setText (data.action_label);
    button_->setAccessibleName (data.accessible_action);
    bool const actionable = !data.action_label.isEmpty () && static_cast<bool> (action_);
    if (!actionable && button_->hasFocus ()) fallback_focus->setFocus (Qt::OtherFocusReason);
    button_->setVisible (actionable);
  }

  QString const id;
  QToolButton * actionButton () const {return button_->isHidden () ? nullptr : button_;}

private:
  QLabel * label_ {new QLabel {this}};
  QToolButton * button_ {new QToolButton {this}};
  std::function<void ()> action_;
};

FilterStatusPopup::FilterStatusPopup (QWidget * parent)
  : QFrame {parent, Qt::Popup | Qt::FramelessWindowHint}
{
  setObjectName (QStringLiteral ("filter_status_popup"));
  setAccessibleName (tr ("Active filters and hidden decodes"));
  setFrameShape (QFrame::StyledPanel);
  setFrameShadow (QFrame::Raised);
  setMinimumWidth (420);
  setMaximumWidth (540);

  refresh_timer_.setSingleShot (true);
  connect (&refresh_timer_, &QTimer::timeout, this, [this] {
    auto snapshot = std::move (pending_snapshot_);
    setSnapshot (snapshot ());
  });

  auto * root = new QVBoxLayout {this};
  root->setContentsMargins (10, 10, 10, 10);
  root->setSpacing (8);

  bypass_check_ = new QCheckBox {tr ("&Bypass filters (BP)"), this};
  bypass_check_->setObjectName (QStringLiteral ("filter_popup_bypass_check"));
  root->addWidget (bypass_check_);
  connect (bypass_check_, &QCheckBox::toggled, this, &FilterStatusPopup::bypassToggled);

  auto * bp_note = new QLabel {
    tr ("BP shows hidden stations on screen, but keeps them muted and skipped for automatic calling."),
    this};
  bp_note->setWordWrap (true);
  root->addWidget (bp_note);

  body_scroll_ = new QScrollArea {this};
  body_scroll_->setObjectName (QStringLiteral ("filter_popup_body_scroll"));
  body_scroll_->setWidgetResizable (true);
  body_scroll_->setFrameShape (QFrame::NoFrame);
  body_scroll_->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
  body_scroll_->setFocusPolicy (Qt::NoFocus);
  auto * body_container = new QWidget {body_scroll_};
  auto * body_layout = new QVBoxLayout {body_container};
  body_layout->setContentsMargins (0, 0, 0, 0);
  body_layout->setSpacing (8);

  hidden_callers_section_ = new QWidget {body_container};
  hidden_callers_section_->setObjectName (QStringLiteral ("filter_popup_hidden_callers_section"));
  auto * callers_outer = new QVBoxLayout {hidden_callers_section_};
  callers_outer->setContentsMargins (0, 0, 0, 0);
  callers_outer->setSpacing (4);
  callers_outer->addWidget (make_divider (hidden_callers_section_));
  auto * callers_header = new QHBoxLayout;
  callers_header->addWidget (make_section_heading (tr ("Hidden stations that called you"), hidden_callers_section_));
  callers_header->addStretch (1);
  auto * dismiss_btn = dismiss_button_ = new QToolButton {hidden_callers_section_};
  dismiss_btn->setObjectName (QStringLiteral ("filter_popup_dismiss_callers_button"));
  dismiss_btn->setText (tr ("Dismiss"));
  dismiss_btn->setAutoRaise (true);
  dismiss_btn->setFocusPolicy (Qt::StrongFocus);
  connect (dismiss_btn, &QToolButton::clicked, this, &FilterStatusPopup::dismissHiddenCallersRequested);
  callers_header->addWidget (dismiss_btn);
  callers_outer->addLayout (callers_header);
  hidden_callers_layout_ = new QVBoxLayout;
  hidden_callers_layout_->setSpacing (3);
  callers_outer->addLayout (hidden_callers_layout_);
  hidden_callers_section_->hide ();
  body_layout->addWidget (hidden_callers_section_);

  body_layout->addWidget (make_divider (body_container));
  body_layout->addWidget (make_section_heading (tr ("Active filters"), body_container));
  active_filters_layout_ = new QVBoxLayout;
  active_filters_layout_->setSpacing (3);
  body_layout->addLayout (active_filters_layout_);

  body_layout->addWidget (make_divider (body_container));
  body_layout->addWidget (make_section_heading (tr ("Recently hidden decodes"), body_container));
  recent_scroll_ = new QScrollArea {body_container};
  recent_scroll_->setObjectName (QStringLiteral ("filter_popup_recent_scroll"));
  recent_scroll_->setWidgetResizable (true);
  recent_scroll_->setFrameShape (QFrame::NoFrame);
  recent_scroll_->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
  recent_scroll_->setMaximumHeight (190);
  auto * recent_container = new QWidget {recent_scroll_};
  recent_hidden_layout_ = new QVBoxLayout {recent_container};
  recent_hidden_layout_->setContentsMargins (0, 0, 0, 0);
  recent_hidden_layout_->setSpacing (4);
  recent_scroll_->setWidget (recent_container);
  body_layout->addWidget (recent_scroll_);
  body_scroll_->setWidget (body_container);
  root->addWidget (body_scroll_, 1);

  root->addWidget (make_divider (this));
  auto * footer = new QHBoxLayout;
  auto * edit_btn = edit_button_ = new QPushButton {tr ("Edit Filters, Colors && Alerts…"), this};
  edit_btn->setObjectName (QStringLiteral ("filter_popup_edit_filters_button"));
  connect (edit_btn, &QPushButton::clicked, this, [this] {
      hide ();
      emit editFiltersRequested ();
    });
  auto * adv_btn = advanced_button_ = new QPushButton {tr ("Advanced Rules…"), this};
  adv_btn->setObjectName (QStringLiteral ("filter_popup_advanced_rules_button"));
  connect (adv_btn, &QPushButton::clicked, this, [this] {
      hide ();
      emit openAdvancedRulesRequested ();
    });
  footer->addWidget (edit_btn);
  footer->addStretch (1);
  footer->addWidget (adv_btn);
  root->addLayout (footer);
}

void FilterStatusPopup::updateRows (QVBoxLayout * layout, QList<RowData> const& rows)
{
  QHash<QString, Row *> existing;
  int focused_old_index {-1};
  auto * focused = focusWidget ();
  for (int index = 0; index < layout->count (); ++index)
    {
      auto * row = static_cast<Row *> (layout->itemAt (index)->widget ());
      if (focused && row->isAncestorOf (focused)) focused_old_index = index;
      existing.insert (row->id, row);
    }

  for (int index = 0; index < rows.size (); ++index)
    {
      auto const& data = rows[index];
      auto * row = existing.take (data.id);
      if (!row) row = new Row {data.id, layout->parentWidget ()};
      if (layout->indexOf (row) != index)
        {
          layout->removeWidget (row);
          layout->insertWidget (index, row);
        }
      row->updateContent (data, bypass_check_);
    }

  bool removed_focused {false};
  for (auto * row : existing)
    {
      if (focused && row->isAncestorOf (focused)) removed_focused = true;
      layout->removeWidget (row);
      row->hide ();
      row->deleteLater ();
    }
  if (removed_focused)
    {
      QWidget * next_focus {nullptr};
      if (focused_old_index >= 0)
        {
          for (int i = std::min (focused_old_index, layout->count () - 1); i < layout->count (); ++i)
            {
              auto * row = static_cast<Row *> (layout->itemAt (i)->widget ());
              if (auto * btn = row->actionButton ()) { next_focus = btn; break; }
            }
          if (!next_focus)
            {
              for (int i = std::min (focused_old_index, layout->count ()) - 1; i >= 0; --i)
                {
                  auto * row = static_cast<Row *> (layout->itemAt (i)->widget ());
                  if (auto * btn = row->actionButton ()) { next_focus = btn; break; }
                }
            }
        }
      (next_focus ? next_focus : static_cast<QWidget *> (bypass_check_))->setFocus (Qt::OtherFocusReason);
    }
}

void FilterStatusPopup::setSnapshot (FilterStatusSnapshot const& snapshot)
{
  refresh_timer_.stop ();
  pending_snapshot_ = {};
  QSignalBlocker const blocker {bypass_check_};
  bypass_check_->setChecked (snapshot.bypass);
  auto const old_size = size ();

  QList<RowData> callers;
  for (auto const& caller : snapshot.hiddenCallers)
    {
      RowData row {
        caller.callsign, tr ("%1 (%2 UTC): %3").arg (caller.callsign, caller.utcText, caller.message)
      };
      if (caller.canUnhide)
        {
          row.action_label = tr ("Unhide");
          row.accessible_action = tr ("Unhide %1").arg (caller.callsign);
          row.action = [this, call = caller.callsign] { emit unhideStationRequested (call); };
        }
      callers.append (std::move (row));
    }
  updateRows (hidden_callers_layout_, callers);
  if (callers.isEmpty () && hidden_callers_section_->isAncestorOf (focusWidget ()))
    bypass_check_->setFocus (Qt::OtherFocusReason);
  hidden_callers_section_->setVisible (!callers.isEmpty ());

  QList<RowData> filters;
  for (auto const& entry : snapshot.activeFilters)
    {
      filters.append ({
        entry.id, entry.label, entry.actionLabel,
        tr ("%1 %2").arg (entry.actionLabel, entry.label), entry.onAction
      });
    }
  if (filters.isEmpty ()) filters.append ({{}, tr ("No display filters are active.")});
  updateRows (active_filters_layout_, filters);

  auto * scroll_bar = recent_scroll_->verticalScrollBar ();
  auto const old_scroll = scroll_bar->value ();
  QWidget * top_row {nullptr};
  int offset {0};
  if (old_scroll > 0)
    for (int index = 0; index < recent_hidden_layout_->count (); ++index)
      {
        auto * row = recent_hidden_layout_->itemAt (index)->widget ();
        if (row->geometry ().bottom () >= old_scroll)
          {
            top_row = row;
            offset = old_scroll - row->y ();
            break;
          }
      }

  QList<RowData> recent;
  for (auto const& item : snapshot.recentHidden)
    {
      QString meta = item.reason;
      QStringList context;
      if (!item.band.isEmpty ()) context << item.band;
      if (!item.mode.isEmpty ()) context << item.mode;
      if (!context.isEmpty ())
        meta = context.join (QLatin1Char (' ')) + QStringLiteral (" · ") + meta;
      RowData row {
        QString::number (item.id),
        QStringLiteral ("<b>%1</b> %2<br/><small>%3</small>")
          .arg (item.utcText.toHtmlEscaped (), item.message.toHtmlEscaped (), meta.toHtmlEscaped ()),
        {}, {}, {}, Qt::RichText
      };
      if (item.canUnhide)
        {
          row.action_label = tr ("Unhide");
          row.accessible_action = tr ("Unhide %1").arg (item.sender);
          row.action = [this, call = item.sender] { emit unhideStationRequested (call); };
        }
      recent << std::move (row);
    }
  if (recent.isEmpty ()) recent.append ({{}, tr ("No decodes have been hidden in this session.")});
  updateRows (recent_hidden_layout_, recent);
  recent_scroll_->setMaximumHeight (snapshot.recentHidden.isEmpty () ? 40 : 190);
  updateTabOrder ();

  if (auto * container = body_scroll_->widget ())
    {
      container->adjustSize ();
      body_scroll_->setMinimumHeight (0);
      body_scroll_->setMaximumHeight (QWIDGETSIZE_MAX);
    }
  adjustSize ();
  positionAboveAnchor ();
  if (isVisible () && size () != old_size) positionAboveAnchor ();
  auto * focus = focusWidget ();
  recent_hidden_layout_->activate ();
  if (top_row && recent_hidden_layout_->indexOf (top_row) >= 0)
    scroll_bar->setValue (top_row->y () + offset);
  if (recent_scroll_->isAncestorOf (focus)) recent_scroll_->ensureWidgetVisible (focus, 0, 0);
}

void FilterStatusPopup::queueSnapshot (std::function<FilterStatusSnapshot ()> snapshot)
{
  pending_snapshot_ = std::move (snapshot);
  if (!refresh_timer_.isActive ()) refresh_timer_.start ();
}

void FilterStatusPopup::updateTabOrder ()
{
  QList<QWidget *> controls {bypass_check_};
  if (!hidden_callers_section_->isHidden ()) controls << dismiss_button_;
  for (auto * layout : {hidden_callers_layout_, active_filters_layout_, recent_hidden_layout_})
    {
      if (layout == recent_hidden_layout_) controls << recent_scroll_;
      for (int index = 0; index < layout->count (); ++index)
        {
          auto * row = static_cast<Row *> (layout->itemAt (index)->widget ());
          if (auto * action = row->actionButton ()) controls << action;
        }
    }
  controls << edit_button_ << advanced_button_;
  for (qsizetype index = 1; index < controls.size (); ++index)
    setTabOrder (controls[index - 1], controls[index]);
}

void FilterStatusPopup::hideEvent (QHideEvent * event)
{
  refresh_timer_.stop ();
  pending_snapshot_ = {};
  last_anchor_rect_ = {};
  auto restore = previous_focus_;
  previous_focus_.clear ();
  QFrame::hideEvent (event);
  if (restore && restore->isVisible () && !QApplication::activeModalWidget ()
      && (!QApplication::focusWidget () || QApplication::focusWidget () == this))
    restore->setFocus (Qt::PopupFocusReason);
}

void FilterStatusPopup::popupAbove (QWidget * anchor)
{
  anchor_ = anchor;
  last_anchor_rect_ = {};
  previous_focus_ = QApplication::focusWidget ();
  adjustSize ();
  positionAboveAnchor ();
  show ();
  raise ();
  recent_scroll_->verticalScrollBar ()->setValue (0);
  bypass_check_->setFocus (Qt::PopupFocusReason);
}

void FilterStatusPopup::positionAboveAnchor ()
{
  QPoint anchor_tl;
  bool have_anchor {false};
  QScreen * screen {nullptr};
  if (anchor_ && anchor_->isVisible ())
    {
      anchor_tl = anchor_->mapToGlobal (QPoint {0, 0});
      last_anchor_rect_ = QRect {anchor_tl, anchor_->size ()};
      have_anchor = true;
      screen = QGuiApplication::screenAt (anchor_tl);
      if (!screen) screen = anchor_->screen ();
    }
  else if (last_anchor_rect_.isValid ())
    {
      anchor_tl = last_anchor_rect_.topLeft ();
      have_anchor = true;
      screen = QGuiApplication::screenAt (anchor_tl);
    }
  else if (auto * p = parentWidget ())
    {
      anchor_tl = p->mapToGlobal (QPoint {12, p->height () - 28});
      have_anchor = true;
      screen = QGuiApplication::screenAt (anchor_tl);
      if (!screen) screen = p->screen ();
    }
  if (!screen) screen = QGuiApplication::primaryScreen ();
  if (screen)
    {
      auto const avail = screen->availableGeometry ();
      int const max_h = qMax (200, avail.height () - 16);
      auto const preferred_h = sizeHint ().height ();
      int const clamped_h = qMin (preferred_h, max_h);
      if (height () != clamped_h || maximumHeight () != max_h)
        {
          setMaximumHeight (max_h);
          resize (qBound (minimumWidth (), width (), qMin (maximumWidth (), avail.width () - 8)), clamped_h);
        }
      QPoint target = have_anchor ? QPoint {anchor_tl.x (), anchor_tl.y () - height () - 4} : avail.topLeft ();
      target.setX (qBound (avail.left () + 4, target.x (), qMax (avail.left () + 4, avail.right () - width () - 4)));
      target.setY (qBound (avail.top () + 4, target.y (), qMax (avail.top () + 4, avail.bottom () - height () - 4)));
      move (target);
      return;
    }
  if (have_anchor) move (QPoint {anchor_tl.x (), anchor_tl.y () - height () - 4});
}

void FilterStatusPopup::keyPressEvent (QKeyEvent * event)
{
  if (event->key () == Qt::Key_Escape)
    {
      event->accept ();
      hide ();
      return;
    }
  QFrame::keyPressEvent (event);
}

#include "moc_FilterStatusPopup.cpp"
